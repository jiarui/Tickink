#include "tickink/platform/process.hpp"

#include <cctype>
#include <filesystem>
#include <system_error>

#include "tickink/platform/path.hpp"

#include <windows.h>

namespace tickink::platform {

namespace {

std::optional<ProcessIdentity> describe(HANDLE handle, std::uint64_t pid) {
    ProcessIdentity identity;
    identity.pid = pid;

    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (::GetProcessTimes(handle, &creation, &exitTime, &kernel, &user)) {
        ULARGE_INTEGER value{};
        value.LowPart = creation.dwLowDateTime;
        value.HighPart = creation.dwHighDateTime;
        identity.startedAt = std::to_string(value.QuadPart);
    }

    // 查询结果可能是短名或者大小写不同的写法，换成真实路径，两次启动同一个 exe 才比得相等。
    std::wstring image(32768, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (::QueryFullProcessImageNameW(handle, 0, image.data(), &length)) {
        image.resize(length);
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::canonical(std::filesystem::path(image), ec);
        if (!ec) {
            if (auto utf8 = tryPathToUtf8(real)) identity.exe = std::move(*utf8);
        }
    }
    return identity;
}

}  // namespace

std::optional<ProcessIdentity> queryProcess(std::uint64_t pid) {
    if (pid == 0 || pid > 0xFFFFFFFFull) return std::nullopt;
    HANDLE handle = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) return std::nullopt;

    // 进程对象在所有句柄关掉之前都在，所以还要看它是不是真的还在跑。
    DWORD exitCode = 0;
    if (!::GetExitCodeProcess(handle, &exitCode) || exitCode != STILL_ACTIVE) {
        ::CloseHandle(handle);
        return std::nullopt;
    }

    std::optional<ProcessIdentity> identity = describe(handle, pid);
    ::CloseHandle(handle);
    return identity;
}

std::filesystem::path executableDirectory() {
    std::wstring image(32768, L'\0');
    const DWORD length = ::GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
    if (length == 0) return std::filesystem::path();
    image.resize(length);
    return std::filesystem::path(image).parent_path();
}

ProcessIdentity currentProcess() {
    const std::uint64_t pid = ::GetCurrentProcessId();
    ProcessIdentity identity;
    identity.pid = pid;
    if (auto self = queryProcess(pid)) identity = std::move(*self);
    return identity;
}

bool sameExecutable(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const unsigned char x = static_cast<unsigned char>(a[i]);
        const unsigned char y = static_cast<unsigned char>(b[i]);
        if (x == y) continue;
        if (std::tolower(x) != std::tolower(y)) return false;
    }
    return true;
}

}  // namespace tickink::platform
