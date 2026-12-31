#include "tickink/platform/process.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

#include <signal.h>
#include <unistd.h>

namespace tickink::platform {

namespace {

constexpr std::size_t kMaxPath = 4096;

}  // namespace

std::optional<ProcessIdentity> queryProcess(std::uint64_t pid) {
    const long nativePid = static_cast<long>(pid);
    if (nativePid <= 0) return std::nullopt;

    // kill(pid, 0) 不发信号，只检查进程在不在。失败一律当作查不到（EPERM 也一样：进程在，只是看不见）。
    // 真正拦住第二个实例的是实例文件上的 flock，这里只影响给用户看的提示措辞。
    if (::kill(static_cast<pid_t>(nativePid), 0) != 0) return std::nullopt;

    ProcessIdentity identity;
    identity.pid = pid;

    const std::string prefix = "/proc/" + std::to_string(nativePid);
    std::string target(kMaxPath, '\0');
    const ssize_t length = ::readlink((prefix + "/exe").c_str(), target.data(), target.size());
    if (length > 0) {
        target.resize(static_cast<std::size_t>(length));
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::canonical(std::filesystem::path(target), ec);
        if (!ec) identity.exe = real.native();
    }

    // 第 22 个字段是启动以来的时钟滴答数。进程名可能带空格和括号，所以要跳到最后一个 ')' 之后。
    std::ifstream stat(prefix + "/stat");
    std::string line;
    if (std::getline(stat, line)) {
        const std::size_t end = line.rfind(')');
        if (end != std::string::npos) {
            std::istringstream fields(line.substr(end + 1));
            std::string field;
            for (int index = 3; index <= 22 && fields >> field; ++index) {
                if (index == 22) identity.startedAt = field;
            }
        }
    }
    return identity;
}

std::filesystem::path executableDirectory() {
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : self.parent_path();
}

ProcessIdentity currentProcess() {
    ProcessIdentity identity;
    identity.pid = static_cast<std::uint64_t>(::getpid());
    if (auto self = queryProcess(identity.pid)) identity = std::move(*self);
    return identity;
}

bool sameExecutable(std::string_view a, std::string_view b) {
    return a == b;
}

}  // namespace tickink::platform
