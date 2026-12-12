#include "tickink/platform/instance_file.hpp"

#include <algorithm>
#include <utility>

#include <windows.h>

namespace tickink::platform {

namespace {

HANDLE native(std::intptr_t handle) {
    return reinterpret_cast<HANDLE>(handle);
}

std::error_code lastErrorCode() {
    return std::error_code(static_cast<int>(::GetLastError()), std::system_category());
}

std::string readAll(HANDLE handle) {
    LARGE_INTEGER size{};
    std::string out;
    if (!::GetFileSizeEx(handle, &size) || size.QuadPart <= 0) return out;
    out.resize(static_cast<std::size_t>(size.QuadPart));

    LARGE_INTEGER zero{};
    ::SetFilePointerEx(handle, zero, nullptr, FILE_BEGIN);
    std::size_t offset = 0;
    while (offset < out.size()) {
        DWORD got = 0;
        const DWORD amount = static_cast<DWORD>(out.size() - offset);
        if (!::ReadFile(handle, out.data() + offset, amount, &got, nullptr) || got == 0) break;
        offset += got;
    }
    out.resize(offset);
    return out;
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
    // 不删记录，只放开句柄：删不删由持有者明确决定。
    if (handle_ != -1) {
        ::CloseHandle(native(handle_));
        handle_ = -1;
    }
}

InstanceFile InstanceFile::take(const std::filesystem::path& path) {
    // 记录可能刚好被持有者删掉（它正常退出了），所以整段重来几次。
    constexpr int kAttempts = 20;

    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        // 1) 独占创建。只许别人读，不许改和删；这个句柄一直握到进程退出。
        HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr,
                                      CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            InstanceFile file;
            file.path_ = path;
            file.handle_ = reinterpret_cast<std::intptr_t>(handle);
            file.fresh_ = true;
            file.status_ = Status::Owned;
            return file;
        }

        // 2) 已经有记录。用和新建时同一种句柄去打开：有活着的持有者时，它握着的句柄不许别人写和删，
        //    这里就会被拒；打开成功就说明没人持有，接管它。接管之后握着的也是这种句柄，
        //    别的进程照样读得到记录，才发现得出“已有实例在服务”。
        handle = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            InstanceFile file;
            file.path_ = path;
            file.handle_ = reinterpret_cast<std::intptr_t>(handle);
            file.status_ = Status::Owned;
            file.existing_ = readAll(handle);
            return file;
        }

        // 3) 被拒，说明有活着的持有者。只读打开，看它写了什么。
        handle = ::CreateFileW(path.c_str(), GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            InstanceFile file;
            file.path_ = path;
            file.status_ = Status::HeldByOther;
            file.existing_ = readAll(handle);
            ::CloseHandle(handle);
            return file;
        }

        if (::GetLastError() != ERROR_FILE_NOT_FOUND) break;
        ::Sleep(25);
    }
    return InstanceFile();
}

std::error_code InstanceFile::write(std::string_view data) {
    if (status_ != Status::Owned || handle_ == -1) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    HANDLE handle = native(handle_);

    LARGE_INTEGER zero{};
    if (!::SetFilePointerEx(handle, zero, nullptr, FILE_BEGIN)) return lastErrorCode();
    if (!::SetEndOfFile(handle)) return lastErrorCode();

    while (!data.empty()) {
        DWORD written = 0;
        const DWORD amount = static_cast<DWORD>((std::min)(data.size(), std::size_t{1} << 30));
        if (!::WriteFile(handle, data.data(), amount, &written, nullptr)) return lastErrorCode();
        if (written == 0) return std::make_error_code(std::errc::io_error);
        data.remove_prefix(written);
    }
    if (!::FlushFileBuffers(handle)) return lastErrorCode();
    return {};
}

void InstanceFile::dispose() noexcept {
    if (handle_ == -1) return;
    if (status_ == Status::Owned) {
        // 在自己的句柄上标记删除，句柄关闭时文件才消失，中间不留别人能抢占的空档。
        FILE_DISPOSITION_INFO info{};
        info.DeleteFile = TRUE;
        ::SetFileInformationByHandle(native(handle_), FileDispositionInfo, &info, sizeof(info));
    }
    ::CloseHandle(native(handle_));
    handle_ = -1;
}

}  // namespace tickink::platform
