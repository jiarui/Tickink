#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "tickink/platform/instance_file.hpp"
#include "tickink/platform/process.hpp"

namespace tickink::host {

// .tickink/instance.json 的内容。
struct InstanceRecord {
    std::uint64_t pid = 0;
    int port = 0;
    std::string startedAt;
    std::string exe;
    std::string state;  // starting 或 ready
};

std::string encodeRecord(const InstanceRecord& record);
std::optional<InstanceRecord> decodeRecord(const std::string& text);

// 判断实例记录时要看的几样东西。测试里换成假的。
struct InstanceProbes {
    // pid 对应的进程；已经不存在时返回空。
    std::function<std::optional<platform::ProcessIdentity>(std::uint64_t pid)> identity;
    // 那个端口上是不是这个 pid 的实例在应答 /api/ping。
    std::function<bool(int port, std::uint64_t pid)> ping;
    std::function<void(int milliseconds)> sleep;
};
InstanceProbes systemProbes();

enum class RecordKind {
    Unreadable,    // 记录读不出来
    Dead,          // pid 已经不存在
    Reused,        // pid 还在，但可执行文件路径或启动时间对不上：pid 被别的进程复用了，或者记录来自另一台机器
    Starting,      // 是活的实例，但还没开始服务
    Live,          // 已有实例在服务
    Unresponsive,  // pid 还在、对得上号，但 ping 无响应
    Foreign,       // 对得上号，但它是另一个位置的 TickInk
};

// 设计文档 3.2 第 2 步的判断。只看 pid 不够：Windows 上 pid 会被频繁复用。
RecordKind judgeRecord(const std::optional<InstanceRecord>& record, const std::string& selfExe,
                       const InstanceProbes& probes);

// 归本进程的实例记录。活着的时候握着它的句柄，别的进程改不了、删不了；进程被强杀时句柄随进程关闭。
class InstanceGuard {
public:
    InstanceGuard() = default;
    InstanceGuard(platform::InstanceFile file, platform::ProcessIdentity self);

    // 写入 pid、启动时间和 exe 路径，标记为 starting；端口要等绑定之后才填。
    std::error_code markStarting() { return write(kStarting); }

    // 记下端口，并标记为 ready。
    std::error_code setPort(int port);

    // 删除记录。进程退出时调用。
    void dispose() noexcept { file_.dispose(); }

private:
    static constexpr const char* kStarting = "starting";
    static constexpr const char* kReady = "ready";

    std::error_code write(const char* state);

    platform::InstanceFile file_;
    platform::ProcessIdentity self_;
    int port_ = 0;
};

struct AcquireResult {
    enum class Status : std::uint8_t { Acquired, UseExisting, Failed };
    Status status = Status::Failed;
    int port = 0;       // UseExisting：已有实例的端口
    std::string message;  // Failed：给人看的英文说明
    InstanceGuard guard;  // Acquired：归本进程的记录
};

// 抢占实例记录。同一时间一个知识库只允许一个实例，靠它保证，不靠端口探测。
AcquireResult acquireInstance(const std::filesystem::path& file, platform::ProcessIdentity self,
                              const InstanceProbes& probes);

}  // namespace tickink::host
