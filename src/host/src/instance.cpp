#include "tickink/host/instance.hpp"

#include <chrono>
#include <cstdint>
#include <system_error>
#include <thread>
#include <utility>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "tickink/platform/path.hpp"

namespace tickink::host {

namespace {

constexpr const char* kStarting = "starting";
constexpr const char* kReady = "ready";
// 另一个实例可能正在启动，或者正在接管一份陈旧记录。最多等这么久。
constexpr auto kWaitLimit = std::chrono::seconds(5);

// pid 还在、对得上号，却不应答：不覆盖记录，让用户确认之后自己处理。
std::string unresponsiveMessage(const InstanceRecord& record, const std::filesystem::path& file) {
    return "the instance for this library (pid " + std::to_string(record.pid) +
           ") is not responding. Make sure it has exited, then delete " + platform::displayPath(file) + " and try again";
}

}  // namespace

std::string encodeRecord(const InstanceRecord& record) {
    const nlohmann::json json = {
        {"pid", record.pid},
        {"port", record.port},
        {"startedAt", record.startedAt},
        {"exe", record.exe},
        {"state", record.state},
    };
    return json.dump();
}

std::optional<InstanceRecord> decodeRecord(const std::string& text) {
    nlohmann::json json;
    try {
        json = nlohmann::json::parse(text);
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
    if (!json.is_object() || !json.contains("pid") || !json["pid"].is_number_unsigned()) return std::nullopt;

    InstanceRecord record;
    record.pid = json["pid"].get<std::uint64_t>();
    if (const auto port = json.find("port"); port != json.end() && port->is_number_integer()) {
        record.port = port->get<int>();
    }
    if (const auto value = json.find("startedAt"); value != json.end() && value->is_string()) {
        record.startedAt = value->get<std::string>();
    }
    if (const auto value = json.find("exe"); value != json.end() && value->is_string()) {
        record.exe = value->get<std::string>();
    }
    if (const auto value = json.find("state"); value != json.end() && value->is_string()) {
        record.state = value->get<std::string>();
    }
    return record;
}

InstanceProbes systemProbes() {
    InstanceProbes probes;
    probes.identity = [](std::uint64_t pid) { return platform::queryProcess(pid); };
    probes.ping = [](int port, std::uint64_t pid) {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(std::chrono::milliseconds(300));
        client.set_read_timeout(std::chrono::milliseconds(500));
        client.set_write_timeout(std::chrono::milliseconds(300));
        const auto response = client.Get("/api/ping");
        if (!response || response->status != 200) return false;
        // 端口上应答的必须就是记录里的那个进程。
        try {
            const nlohmann::json json = nlohmann::json::parse(response->body);
            return json.contains("pid") && json["pid"] == pid;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    };
    probes.sleep = [](int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); };
    return probes;
}

RecordKind judgeRecord(const std::optional<InstanceRecord>& record, const std::string& selfExe,
                       const InstanceProbes& probes) {
    if (!record || record->pid == 0) return RecordKind::Unreadable;

    const std::optional<platform::ProcessIdentity> live = probes.identity(record->pid);
    if (!live) return RecordKind::Dead;

    // “对得上号”要两项都比：可执行文件路径和启动时间。
    if (!platform::sameExecutable(live->exe, record->exe) || live->startedAt != record->startedAt) {
        return RecordKind::Reused;
    }
    if (!platform::sameExecutable(live->exe, selfExe)) return RecordKind::Foreign;
    if (record->state != kReady || record->port <= 0) return RecordKind::Starting;
    return probes.ping(record->port, record->pid) ? RecordKind::Live : RecordKind::Unresponsive;
}

InstanceGuard::InstanceGuard(platform::InstanceFile file, platform::ProcessIdentity self)
    : file_(std::move(file)), self_(std::move(self)) {}

std::error_code InstanceGuard::write(const char* state) {
    InstanceRecord record;
    record.pid = self_.pid;
    record.port = port_;
    record.startedAt = self_.startedAt;
    record.exe = self_.exe;
    record.state = state;
    return file_.write(encodeRecord(record));
}

std::error_code InstanceGuard::setPort(int port) {
    port_ = port;
    return write(kReady);
}

AcquireResult acquireInstance(const std::filesystem::path& file, platform::ProcessIdentity self,
                              const InstanceProbes& probes) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);  // 已经存在不算错误

    const auto deadline = std::chrono::steady_clock::now() + kWaitLimit;
    for (;;) {
        platform::InstanceFile taken = platform::InstanceFile::take(file);

        if (taken.status() == platform::InstanceFile::Status::Owned) {
            if (!taken.fresh()) {
                // 接管的是别人留下的记录。先看它写了什么：里面的实例还活着，就不能盖掉它。
                const std::optional<InstanceRecord> old = decodeRecord(taken.existing());
                const RecordKind kind = judgeRecord(old, self.exe, probes);
                if (kind == RecordKind::Live) {
                    // 记录没人握着，但实例在服务：复用它。不删记录，只放开句柄。
                    return {AcquireResult::Status::UseExisting, old->port, std::string(), InstanceGuard()};
                }
                if (kind == RecordKind::Unresponsive) {
                    return {AcquireResult::Status::Failed, 0, unresponsiveMessage(*old, file), InstanceGuard()};
                }
                if (kind == RecordKind::Foreign) {
                    return {AcquireResult::Status::Failed, 0,
                            "this library is served by another TickInk: " + old->exe, InstanceGuard()};
                }
            }
            // 新建的，或者一份没人要的陈旧记录。
            InstanceGuard guard(std::move(taken), self);
            if (std::error_code err = guard.markStarting(); err) {
                return {AcquireResult::Status::Failed, 0,
                        "cannot write the instance record: " + platform::displayPath(file) + " (" + err.message() + ")",
                        InstanceGuard()};
            }
            return {AcquireResult::Status::Acquired, 0, std::string(), std::move(guard)};
        }

        if (taken.status() == platform::InstanceFile::Status::Error) {
            if (std::chrono::steady_clock::now() >= deadline) {
                return {AcquireResult::Status::Failed, 0,
                        "cannot access the instance record: " + platform::displayPath(file), InstanceGuard()};
            }
            probes.sleep(50);
            continue;
        }

        // 有活着的进程握着这份记录，按它写的内容判断。
        const std::optional<InstanceRecord> record = decodeRecord(taken.existing());
        const RecordKind kind = judgeRecord(record, self.exe, probes);
        switch (kind) {
            case RecordKind::Live:
                return {AcquireResult::Status::UseExisting, record->port, std::string(), InstanceGuard()};
            case RecordKind::Unresponsive: {
                // 覆盖的话会出现两个进程同时服务一个库，编号分配会撞号。
                return {AcquireResult::Status::Failed, 0, unresponsiveMessage(*record, file), InstanceGuard()};
            }
            case RecordKind::Foreign:
                return {AcquireResult::Status::Failed, 0,
                        "this library is served by another TickInk: " + record->exe, InstanceGuard()};
            default:
                break;
        }

        // 记录是陈旧的，却还有进程握着它：多半是那个进程正在接管，或者刚写了一半。等一会儿再看。
        if (std::chrono::steady_clock::now() >= deadline) {
            std::string message;
            if (kind == RecordKind::Starting) {
                message = "the instance for this library (pid " + std::to_string(record->pid) +
                          ") did not finish starting. Make sure it has exited, then delete " +
                          platform::displayPath(file) + " and try again";
            } else {
                message = "the instance record is locked by another process: " + platform::displayPath(file);
            }
            return {AcquireResult::Status::Failed, 0, std::move(message), InstanceGuard()};
        }
        probes.sleep(50);
    }
}

}  // namespace tickink::host
