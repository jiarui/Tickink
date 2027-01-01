#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tickink {

// 每次进程启动生成的版本 epoch（32 位十六进制字符串）。令牌里带着它，引擎重启后版本号即使又从 1 数起，
// 旧进程发出去的令牌也对不上新进程的 epoch，不会被当成同一段版本序列。
inline std::string newProjectionEpoch() {
    const auto now = static_cast<std::uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::random_device device;
    const auto r1 = (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
    const auto r2 = (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
    // 同一进程里快速连续构造两个日志实例时，时钟可能还没走到下一个刻度；进程内计数保证它们的 epoch 不同。
    static std::atomic<std::uint64_t> counter{0};
    const std::uint64_t tick = now ^ counter.fetch_add(1, std::memory_order_relaxed);
    const auto mixed = [](std::uint64_t value) {
        value += 0x9e3779b97f4a7c15ull;
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
        return value ^ (value >> 31);
    };
    const std::uint64_t a = mixed(r1 ^ tick);
    const std::uint64_t b = mixed(r2 ^ (tick >> 17) ^ a);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(32, '0');
    for (int i = 0; i < 16; ++i) {
        const int shift = 60 - 4 * i;
        out[static_cast<std::size_t>(i)] = kHex[(a >> shift) & 0xf];
        out[static_cast<std::size_t>(16 + i)] = kHex[(b >> shift) & 0xf];
    }
    return out;
}

// 投影的版本日志：每个版本记着它相对上一个版本改了什么，投影请求带上 since 时据此只回变化的部分。
// 一次保存换入一篇是一个版本；一次重扫换入几篇是一个版本；全量重建（文件增删、配置变了、启动）是一个
// “什么都没保证”的版本，之前的 since 一律覆盖不到。版本号跟着快照走（LibraryState::projectionVersion），
// 请求方拿到的版本号和它手里的文档一定是同一份快照上的，中间有人保存过也不会错位。
struct ProjectionVersion {
    std::uint64_t number = 0;
    // 对外的版本令牌：<epoch>:<number>，不透明，调用方原样带回作 since。
    std::string token;
    // 换入的文档的路径：这些文档的字段值和它们作为持有方的边可能变了。整库重建时为空而 rebuilt 为真。
    std::vector<std::string> changed;
    bool rebuilt = false;
};

// 只记最近的一段：再往前的版本对应的增量没人会要（前端每次保存后立刻重取，落后太多说明标签页睡了一阵）。
// 写在发布快照之前、读在读到快照之后，两边各在各的锁里，所以自己带一把锁就够了。
class ProjectionLog {
public:
    static constexpr std::size_t kCapacity = 256;

    // 一般不给 epoch：默认每次构造生成一个随机值。测试可以给固定值核对不同实例（不同次启动）之间的隔离。
    explicit ProjectionLog(std::string epoch = newProjectionEpoch()) : epoch_(std::move(epoch)) {}

    // 全量重建：新版本什么都不保证。
    ProjectionVersion rebuilt() {
        std::lock_guard<std::mutex> lock(mutex_);
        return push(ProjectionVersion{++current_, {}, {}, true});
    }

    // 换入几篇：新版本只改了这几篇。
    ProjectionVersion changed(std::vector<std::string> paths) {
        std::lock_guard<std::mutex> lock(mutex_);
        return push(ProjectionVersion{++current_, {}, std::move(paths), false});
    }

    // 令牌的形状：<十六进制 epoch>:<十进制序号>。形状不对是请求写错，调用方报 BAD_REQUEST；
    // 形状对但 epoch 不是这个日志的，是别的进程发出来的，当作覆盖不到回整份。
    static bool wellFormed(std::string_view token) { return parse(token).has_value(); }

    // 从 since 之后到 upto 为止的全部变化（含 upto）。覆盖得到（epoch 相同、没被挤出日志、其间没有整库重建）
    // 时给出变化了的路径（同一篇改了几次就出现几次，调用方按集合用，不必去重）；覆盖不到时没有值，调用方回整份。
    // since 等于 upto 时是空的集合，什么都没变。
    std::optional<std::vector<std::string>> since(std::string_view since, std::string_view upto) const {
        const std::optional<Token> from = parse(since);
        const std::optional<Token> to = parse(upto);
        // upto 是快照上的令牌，空（测试直接建的快照）或者形状不对时没有可比的范围。
        if (!from || !to) return std::nullopt;
        if (from->epoch != epoch_ || to->epoch != epoch_) return std::nullopt;  // 引擎重启过，或者拿的是别段进程的令牌
        if (from->number > to->number) return std::nullopt;
        if (from->number == to->number) return std::vector<std::string>{};
        std::lock_guard<std::mutex> lock(mutex_);
        if (versions_.empty()) return std::nullopt;
        const std::uint64_t oldest = versions_.front().number;
        if (from->number + 1 < oldest) return std::nullopt;  // 要的那一段已经挤出去了
        std::vector<std::string> out;
        const std::size_t start = static_cast<std::size_t>(from->number + 1 - oldest);
        for (std::size_t i = start; i < versions_.size(); ++i) {
            if (versions_[i].number > to->number) break;
            if (versions_[i].rebuilt) return std::nullopt;
            for (const std::string& path : versions_[i].changed) out.push_back(path);
        }
        return out;
    }

private:
    struct Token {
        std::string_view epoch;
        std::uint64_t number = 0;
    };

    static std::optional<Token> parse(std::string_view token) {
        const std::size_t colon = token.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 == token.size()) return std::nullopt;
        const std::string_view epoch = token.substr(0, colon);
        for (const char c : epoch) {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
        }
        std::uint64_t number = 0;
        for (const char c : token.substr(colon + 1)) {
            if (c < '0' || c > '9') return std::nullopt;
            const auto digit = static_cast<std::uint64_t>(c - '0');
            if (number > (UINT64_MAX - digit) / 10) return std::nullopt;
            number = number * 10 + digit;
        }
        return Token{epoch, number};
    }

    // 调用方拿着锁：编号和入队在同一把锁里，并发的写才不会把编号插乱。
    ProjectionVersion push(ProjectionVersion version) {
        version.token = epoch_ + ':' + std::to_string(version.number);
        versions_.push_back(version);
        if (versions_.size() > kCapacity) versions_.pop_front();
        return version;
    }

    std::string epoch_;
    mutable std::mutex mutex_;
    std::uint64_t current_ = 0;
    std::deque<ProjectionVersion> versions_;
};

}  // namespace tickink
