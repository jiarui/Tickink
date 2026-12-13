#include "tickink/platform/instance_file.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

namespace tickink::platform {

namespace {

std::error_code errnoCode() {
    return std::error_code(errno, std::generic_category());
}

std::string readAll(int fd) {
    std::string out;
    char buffer[4096];
    if (::lseek(fd, 0, SEEK_SET) < 0) return out;
    while (true) {
        const ssize_t got = ::read(fd, buffer, sizeof(buffer));
        if (got < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (got == 0) break;
        out.append(buffer, static_cast<std::size_t>(got));
    }
    return out;
}

// fd 按平台句柄存成 intptr_t，关掉之后置回 -1。
void closeHandle(std::intptr_t& fd) {
    if (fd < 0) return;
    ::close(static_cast<int>(fd));
    fd = -1;
}

}  // namespace

InstanceFile::InstanceFile(InstanceFile&& other) noexcept
    : path_(std::move(other.path_)),
      handle_(std::exchange(other.handle_, std::intptr_t{-1})),
      status_(std::exchange(other.status_, Status::Error)),
      fresh_(std::exchange(other.fresh_, false)),
      existing_(std::move(other.existing_)) {}

InstanceFile& InstanceFile::operator=(InstanceFile&& other) noexcept {
    if (this != &other) {
        dispose();
        path_ = std::move(other.path_);
        handle_ = std::exchange(other.handle_, std::intptr_t{-1});
        status_ = std::exchange(other.status_, Status::Error);
        fresh_ = std::exchange(other.fresh_, false);
        existing_ = std::move(other.existing_);
    }
    return *this;
}

InstanceFile::~InstanceFile() {
    // 不删记录，只放开锁：删不删由持有者明确决定。
    closeHandle(handle_);
}

InstanceFile InstanceFile::take(const std::filesystem::path& path) {
    // 记录可能刚好被持有者删掉（它正常退出了），所以整段重来几次。
    constexpr int kAttempts = 20;

    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        // 1) 独占创建，再用 flock 把它锁住。锁随文件描述符关闭而释放，进程退出时自动放开。
        int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (fd >= 0) {
            // 只创建不锁是不够的：另一个进程能打开这份记录并抢到锁，进而把它当成陈旧记录接管。
            if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
                const int reason = errno;
                ::close(fd);
                // 记录已经被别人锁住：回到下面“已经有记录”的分支，按持有者的状态判断。
                if (reason == EWOULDBLOCK) continue;
                break;
            }
            InstanceFile file;
            file.path_ = path;
            file.handle_ = fd;
            file.fresh_ = true;
            file.status_ = Status::Owned;
            return file;
        }
        if (errno != EEXIST) break;

        // 2) 已经有记录。能加上锁，说明没有活着的持有者，接管它。
        fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            if (errno == ENOENT) continue;
            break;
        }
        if (::flock(fd, LOCK_EX | LOCK_NB) == 0) {
            InstanceFile file;
            file.path_ = path;
            file.handle_ = fd;
            file.status_ = Status::Owned;
            file.existing_ = readAll(fd);
            return file;
        }
        if (errno == EWOULDBLOCK) {
            // 3) 有活着的持有者。只读内容。
            InstanceFile file;
            file.path_ = path;
            file.status_ = Status::HeldByOther;
            file.existing_ = readAll(fd);
            ::close(fd);
            return file;
        }
        ::close(fd);
        break;
    }
    return InstanceFile();
}

std::error_code InstanceFile::write(std::string_view data) {
    if (status_ != Status::Owned || handle_ < 0) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    if (::ftruncate(handle_, 0) != 0) return errnoCode();
    if (::lseek(handle_, 0, SEEK_SET) < 0) return errnoCode();
    while (!data.empty()) {
        const ssize_t written = ::write(handle_, data.data(), data.size());
        if (written < 0) {
            if (errno == EINTR) continue;
            return errnoCode();
        }
        if (written == 0) return std::make_error_code(std::errc::io_error);
        data.remove_prefix(static_cast<std::size_t>(written));
    }
    return {};
}

void InstanceFile::dispose() noexcept {
    if (handle_ < 0) return;
    if (status_ == Status::Owned) ::unlink(path_.c_str());
    closeHandle(handle_);
}

}  // namespace tickink::platform
