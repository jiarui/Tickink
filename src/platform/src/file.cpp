#include "tickink/platform/file.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fstream>
#include <thread>

#include "tickink/platform/path.hpp"

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace tickink::platform {

namespace {

#ifdef _WIN32
constexpr int kBinary = _O_BINARY;
constexpr int kWriteOnly = _O_WRONLY;
#else
constexpr int kBinary = 0;
constexpr int kWriteOnly = O_WRONLY;
#endif

// 单次写入的上限。Windows 的 _write 只接受 32 位的长度，顺带把两个平台的行为拉齐。
constexpr std::size_t kChunk = std::size_t{1} << 30;

std::error_code errnoCode() {
    return std::error_code(errno, std::generic_category());
}

#ifdef _WIN32
std::error_code lastErrorCode() {
    return std::error_code(static_cast<int>(::GetLastError()), std::system_category());
}
#endif

std::error_code writeChunks(int fd, std::string_view data) {
    while (!data.empty()) {
        const std::size_t amount = (std::min)(data.size(), kChunk);
#ifdef _WIN32
        const int written = ::_write(fd, data.data(), static_cast<unsigned int>(amount));
#else
        const ssize_t written = ::write(fd, data.data(), amount);
#endif
        if (written < 0) {
            if (errno == EINTR) continue;
            return errnoCode();
        }
        if (written == 0) return std::make_error_code(std::errc::io_error);
        data.remove_prefix(static_cast<std::size_t>(written));
    }
    return {};
}

}  // namespace

bool isFileExistsError(const std::error_code& ec) {
    if (ec == std::errc::file_exists) return true;
#ifdef _WIN32
    return ec.value() == ERROR_FILE_EXISTS || ec.value() == ERROR_ALREADY_EXISTS;
#else
    return false;
#endif
}

#ifdef _WIN32
std::error_code readFile(const std::filesystem::path& path, std::string& out) {
    // 读一律用完全共享：文件被编辑器、同步软件或者另一个 TickInk 占着也要读得出来。
    // C++ 的流默认不和带 DELETE 访问权的句柄共享，实例记录就属于这一种。
    HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return lastErrorCode();

    std::error_code ec;
    out.clear();
    LARGE_INTEGER size{};
    if (::GetFileSizeEx(handle, &size) && size.QuadPart > 0) {
        out.resize(static_cast<std::size_t>(size.QuadPart));
        std::size_t offset = 0;
        while (offset < out.size()) {
            DWORD got = 0;
            const DWORD amount = static_cast<DWORD>((std::min)(out.size() - offset, std::size_t{1} << 30));
            if (!::ReadFile(handle, out.data() + offset, amount, &got, nullptr) || got == 0) {
                ec = got == 0 ? std::make_error_code(std::errc::io_error) : lastErrorCode();
                out.resize(offset);
                break;
            }
            offset += got;
        }
    }
    ::CloseHandle(handle);
    return ec;
}
#else
std::error_code readFile(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::make_error_code(std::errc::io_error);
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) return std::make_error_code(std::errc::io_error);
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0) in.read(out.data(), size);
    if (!in) return std::make_error_code(std::errc::io_error);
    return {};
}
#endif

namespace {

// 普通的覆盖写，只给临时文件用。临时文件不是文档，残留下来也可以直接盖掉。
// 写完之后落盘：不然改名成功、内容还在缓存里，掉电就会得到一份空文件。
std::error_code writePlain(const std::filesystem::path& target, std::string_view data) {
#ifdef _WIN32
    const int fd = ::_wopen(target.c_str(), kWriteOnly | O_CREAT | O_TRUNC | kBinary, _S_IREAD | _S_IWRITE);
#else
    const int fd = ::open(target.c_str(), kWriteOnly | O_CREAT | O_TRUNC | kBinary | O_CLOEXEC, 0666);
#endif
    if (fd < 0) return errnoCode();
    std::error_code ec = writeChunks(fd, data);
#ifdef _WIN32
    if (::_commit(fd) != 0 && !ec) ec = errnoCode();
    if (::_close(fd) != 0 && !ec) ec = errnoCode();
#else
    if (::fsync(fd) != 0 && !ec) ec = errnoCode();
    if (::close(fd) != 0 && !ec) ec = errnoCode();
#endif
    return ec;
}

}  // namespace

std::error_code writeFileAtomic(const std::filesystem::path& target, std::string_view data) {
    const std::string name = pathToUtf8(target.filename());
    const std::filesystem::path temp = target.parent_path() / utf8ToPath("." + name + ".tmp");
    if (std::error_code ec = writePlain(temp, data)) return ec;
    // 目标被云同步软件或编辑器占着时改名会失败，稍等重试几次再报错。
    constexpr int kAttempts = 5;
    for (int attempt = 0;; ++attempt) {
        std::error_code ec;
        std::filesystem::rename(temp, target, ec);
        if (!ec) {
#ifndef _WIN32
            // 目录项也要落盘：只刷了临时文件的内容，掉电后可能还看不到这次改名。
            const int dir = ::open(target.parent_path().c_str(), O_RDONLY | O_CLOEXEC);
            if (dir >= 0) {
                (void)::fsync(dir);
                (void)::close(dir);
            }
#endif
            return {};
        }
        if (attempt + 1 >= kAttempts) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return ec;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::error_code createNewFile(const std::filesystem::path& target, std::string_view data) {
#ifdef _WIN32
    const int fd = ::_wopen(target.c_str(), kWriteOnly | O_CREAT | O_EXCL | kBinary, _S_IREAD | _S_IWRITE);
#else
    const int fd = ::open(target.c_str(), kWriteOnly | O_CREAT | O_EXCL | kBinary | O_CLOEXEC, 0666);
#endif
    if (fd < 0) return errnoCode();
    std::error_code ec = writeChunks(fd, data);
#ifdef _WIN32
    if (::_commit(fd) != 0 && !ec) ec = errnoCode();
    if (::_close(fd) != 0 && !ec) ec = errnoCode();
#else
    if (::fsync(fd) != 0 && !ec) ec = errnoCode();
    if (::close(fd) != 0 && !ec) ec = errnoCode();
#endif
    if (ec) {
        // 不留半截文件。
        std::error_code ignored;
        std::filesystem::remove(target, ignored);
    }
    return ec;
}

namespace {

// 一次不覆盖的改名，文件和目录都行。
std::error_code renameOnce(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef _WIN32
    // 不带 MOVEFILE_REPLACE_EXISTING 时，目标已存在它自己就失败。
    if (!::MoveFileExW(from.c_str(), to.c_str(), 0)) {
        std::error_code ec = lastErrorCode();
        if (ec.value() == ERROR_ALREADY_EXISTS) ec = std::error_code(ERROR_FILE_EXISTS, std::system_category());
        return ec;
    }
    return {};
#else
#if defined(__linux__) && defined(SYS_renameat2)
    // RENAME_NOREPLACE：(1 << 0)，数值取自 linux/fs.h。
    if (::syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), 1 << 0) == 0) return {};
    const int reason = errno;
    if (reason == EEXIST) return errnoCode();
    if (reason != EINVAL && reason != ENOSYS && reason != ENOTSUP) return errnoCode();
#endif
    std::error_code ec;
    if (std::filesystem::is_directory(from, ec) && !ec) {
        // 目录不能 link()：链接数要变，内核不给。先看目标在不在再改名。两步之间别的进程建出同名目录时，
        // rename 会悄悄换掉一个空目录，本机单用户的知识库里不为此再加锁。
        if (std::filesystem::exists(to, ec)) return ec ? ec : std::make_error_code(std::errc::file_exists);
        std::filesystem::rename(from, to, ec);
        return ec;
    }
    // 内核或文件系统不支持时退回 link() 加 unlink()：link 在目标已存在时失败，同样是一步完成的。
    if (::link(from.c_str(), to.c_str()) != 0) return errnoCode();
    std::filesystem::remove(from, ec);
    return {};
#endif
}

}  // namespace

std::error_code renameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to) {
    // 目标被云同步软件或编辑器占着时改名会失败，稍等重试几次再报错。目标已存在不重试：那不是等一等就会变的。
    constexpr int kAttempts = 5;
    for (int attempt = 0;; ++attempt) {
        const std::error_code ec = renameOnce(from, to);
        if (!ec || isFileExistsError(ec) || attempt + 1 >= kAttempts) return ec;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::error_code removeFile(const std::filesystem::path& path) {
    // 文件被云同步软件或编辑器占着时删不掉，稍等重试几次再报错。和改名一样。
    constexpr int kAttempts = 5;
    for (int attempt = 0;; ++attempt) {
        std::error_code ec;
        if (std::filesystem::remove(path, ec)) return {};
        if (!ec) return std::make_error_code(std::errc::no_such_file_or_directory);
        // 本来就不在，重试没有意义。
        if (ec == std::errc::no_such_file_or_directory) return ec;
        if (attempt + 1 >= kAttempts) return ec;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::filesystem::path canonicalPath(const std::filesystem::path& path, std::error_code& ec) {
    return std::filesystem::canonical(path, ec);
}

#ifdef _WIN32
bool isJunction(const std::filesystem::path& path) {
    // 目录联接的重解析点标签是 IO_REPARSE_TAG_MOUNT_POINT。云同步软件的占位文件也带重解析点，
    // 标签不同，不能一概跳过，否则放在 OneDrive 里的知识库会一篇都看不到。
    WIN32_FIND_DATAW data{};
    const HANDLE found = ::FindFirstFileW(path.c_str(), &data);
    if (found == INVALID_HANDLE_VALUE) return false;
    ::FindClose(found);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
}
#else
bool isJunction(const std::filesystem::path&) { return false; }
#endif

}  // namespace tickink::platform
