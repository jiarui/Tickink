#include "internal.hpp"

#include <algorithm>

#include "tickink/model/error.hpp"

namespace tickink {

std::optional<std::vector<std::size_t>> changedSince(const LibraryState& state, const ProjectionLog* log,
                                                     const std::optional<std::string>& since) {
    if (!since) return std::nullopt;
    // 令牌的形状不对是请求写错；形状对但覆盖不到（没有日志、别的进程的令牌、挤出窗口、其间整库重建）回整份。
    if (!ProjectionLog::wellFormed(*since)) {
        throwError(errors::kBadRequest, "'since' must be a version token from an earlier projection", {{"param", "since"}});
    }
    if (log == nullptr) return std::nullopt;
    const std::optional<std::vector<std::string>> changed = log->since(*since, state.projectionVersion);
    if (!changed) return std::nullopt;
    // 按路径查下标，不遍历全库：增量本来就是为几百上千篇里只改了一篇的时候省事。
    std::vector<std::size_t> out;
    for (const std::string& path : *changed) {
        const auto found = state.skeleton->byPath.find(path);
        if (found != state.skeleton->byPath.end()) out.push_back(found->second);
    }
    std::sort(out.begin(), out.end());
    // 同一篇在窗口里改了几次，日志会给出几次；文档清单按集合给，一篇只出现一次；边那边按持有方去重。
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

}  // namespace tickink
