#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace tickink {

// 投影的版本日志：每个版本记着它相对上一个版本改了什么，投影请求带上 since 时据此只回变化的部分。
// 一次保存换入一篇是一个版本；一次重扫换入几篇是一个版本；全量重建（文件增删、配置变了、启动）是一个
// “什么都没保证”的版本，之前的 since 一律覆盖不到。版本号跟着快照走（LibraryState::projectionVersion），
// 请求方拿到的版本号和它手里的文档一定是同一份快照上的，中间有人保存过也不会错位。
struct ProjectionVersion {
    std::uint64_t number = 0;
    // 换入的文档的路径：这些文档的字段值和它们作为持有方的边可能变了。整库重建时为空而 rebuilt 为真。
    std::vector<std::string> changed;
    bool rebuilt = false;
};

// 只记最近的一段：再往前的版本对应的增量没人会要（前端每次保存后立刻重取，落后太多说明标签页睡了一阵）。
// 写在发布快照之前、读在读到快照之后，两边各在各的锁里，所以自己带一把锁就够了。
class ProjectionLog {
public:
    static constexpr std::size_t kCapacity = 256;

    // 全量重建：新版本什么都不保证。
    ProjectionVersion rebuilt() {
        std::lock_guard<std::mutex> lock(mutex_);
        return push(ProjectionVersion{++current_, {}, true});
    }

    // 换入几篇：新版本只改了这几篇。
    ProjectionVersion changed(std::vector<std::string> paths) {
        std::lock_guard<std::mutex> lock(mutex_);
        return push(ProjectionVersion{++current_, std::move(paths), false});
    }

    // 从 since 之后到 upto 为止的全部变化（含 upto）。覆盖得到（没被挤出日志、其间没有整库重建）时给出
    // 变化了的路径（同一篇改了几次就出现几次，调用方按集合用，不必去重）；覆盖不到时没有值，调用方回整份。
    // since 等于 upto 时是空的集合，什么都没变。
    std::optional<std::vector<std::string>> since(std::uint64_t since, std::uint64_t upto) const {
        if (since > upto) return std::nullopt;  // 引擎重启过，版本从头数
        if (since == upto) return std::vector<std::string>{};
        std::lock_guard<std::mutex> lock(mutex_);
        if (versions_.empty()) return std::nullopt;
        const std::uint64_t oldest = versions_.front().number;
        if (since + 1 < oldest) return std::nullopt;  // 要的那一段已经挤出去了
        std::vector<std::string> out;
        for (std::size_t i = static_cast<std::size_t>(since + 1 - oldest); i < versions_.size(); ++i) {
            if (versions_[i].number > upto) break;
            if (versions_[i].rebuilt) return std::nullopt;
            for (const std::string& path : versions_[i].changed) out.push_back(path);
        }
        return out;
    }

private:
    // 调用方拿着锁：编号和入队在同一把锁里，并发的写才不会把编号插乱。
    ProjectionVersion push(ProjectionVersion version) {
        versions_.push_back(version);
        if (versions_.size() > kCapacity) versions_.pop_front();
        return version;
    }

    mutable std::mutex mutex_;
    std::uint64_t current_ = 0;
    std::deque<ProjectionVersion> versions_;
};

}  // namespace tickink
