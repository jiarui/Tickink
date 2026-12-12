#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace tickink::platform {

// 一个进程的身份。pid 在 Windows 上会被频繁复用，只凭 pid 认不出一个进程。
struct ProcessIdentity {
    std::uint64_t pid = 0;
    std::string exe;        // 可执行文件的真实路径，UTF-8
    std::string startedAt;  // 启动时间，进程存活期间不变。格式由平台决定，只用来比较相等
};

ProcessIdentity currentProcess();

// 本进程的可执行文件所在的位置。呈现插件在它旁边的 plugins/ 下。
std::filesystem::path executableDirectory();

// 进程不存在（或已经结束）时返回空。
std::optional<ProcessIdentity> queryProcess(std::uint64_t pid);

// Windows 的路径不分大小写，所以比较也不分大小写。
bool sameExecutable(std::string_view a, std::string_view b);

}  // namespace tickink::platform
