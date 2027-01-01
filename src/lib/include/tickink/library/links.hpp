#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/render/render.hpp"

namespace tickink {

struct LibraryState;
struct DocumentData;

// 没有对应的文档。
inline constexpr std::size_t kNoDoc = static_cast<std::size_t>(-1);

// 一个链接目标解析之后的结果。只认事实、不带副作用：渲染时由调用方把 Unavailable 转成警告，图层按同一份结果建边，
// 所以“预览里能点开的”和“图上连着的”永远是同一批。
struct LinkResolution {
    render::LinkTarget::Kind kind = render::LinkTarget::Kind::External;
    // 最终写进 HTML 的地址。空（只在被拦下的 javascript、vbscript 上出现）表示渲染器不写 href/src 属性。
    std::string href;
    std::string docId;  // Kind::Document：目标文档的句柄
    std::size_t doc = kNoDoc;  // Kind::Document：目标在快照 docs 里的下标
    std::string anchor;  // Kind::Document：# 后面的部分，没有 # 时为空
    // 只写了 #锚点、# 前面什么都没有：解析到这一篇自己，页内跳转。图上不算一条边，免得每篇都指向自己。
    bool pureAnchor = false;
    // Kind::Unavailable 的原因：notFound、deleted 或 ambiguous。写的是“编号.md”时是引用解析的结论，
    // 其余（路径找不到、百分号编码解不出合法 UTF-8）都是 notFound。
    std::string reason;
};

// 解析正文里的一个链接目标：带协议的是外部地址；形如“编号.md”的按身份键全库找，不管它在哪个集合；
// 其余按相对路径找文档，找不到文档而在附件目录下的算附件；都不是就是不可用。判断要全库索引，所以离不开快照。
LinkResolution resolveLink(const LibraryState& state, const DocumentData& doc, std::string_view target);

// 一个写出来形如“编号.md”的链接目标（# 和 ? 后面的不算，百分号编码先还原，路径里不能有斜杠）里的编号。
// 不是这种形式、或者主干不是合法编号时没有。渲染时按编号找的和分配编号时要钉住的是同一批，两边都从这里认，
// 悬空的编号链接才不会在下一次新建时被别的文档拿走。
std::optional<std::string> linkedDocumentNumber(std::string_view target);

// 一份快照里正文链接解析之后的邻接：谁从正文链到谁。它取决于正文，而只改一篇正文时快照走的是只换这一篇的快路，
// 所以不进快照，由 LinkGraphCache 按快照建一次。外部地址和附件既不成边也不算断链。
// 三张表都按文档在 docs 里的下标直接索引：键本来就是 0 到 n-1，比在树里查快，也不用一篇一个节点。
struct LinkGraph {
    // 来源的下标 → 目标的下标，按正文里首次出现的顺序；同一个目标连写几次只算一条。
    std::vector<std::vector<std::size_t>> outgoing;
    // 目标的下标 → 来源的下标，按快照里的顺序（集合、编号）。
    std::vector<std::vector<std::size_t>> incoming;
    struct Missing {
        std::string target;  // 正文里写的地址
        std::string reason;  // notFound、deleted 或 ambiguous
    };
    // 来源的下标 → 解析不到内部文档的链接，按正文里的顺序。
    std::vector<std::vector<Missing>> missing;
};

// typeName 为空是全库的来源；写了就只收这个类型的文档作为来源（整条关系是按类型读的）。
LinkGraph linkGraphOf(const LibraryState& state, const std::string& typeName = {});

// 图按快照上的正文链接缓存：图只取决于各篇文档的正文链接和它们的位置，建一遍要解析全库的正文链接，而追溯、
// backlinks 和 @links 关系每个请求都要用它，所以同一份链接只建一次。认的是 LibraryState::linksStamp：只换入一篇、
// 它的正文链接没变的快照沿用旧的代号，图就不重建；全量重建和链接变了的保存换一个新的。存的是代号的弱引用，
// 按它比对，也不把旧快照留在内存里。不放进快照本身：那样每次保存都得带上它。
class LinkGraphCache {
public:
    // 这份快照的图，没有就建。几个线程同时第一次要时只建一次。快照没有代号（测试直接建的）时每次都重建。
    std::shared_ptr<const LinkGraph> get(const std::shared_ptr<const LibraryState>& state) const;
    // 到现在为止建过几次图：测试用来看保存之后有没有重建。
    std::size_t builds() const;

private:
    mutable std::mutex mutex_;
    mutable std::weak_ptr<const void> cachedFor_;
    mutable std::shared_ptr<const LinkGraph> graph_;
    mutable std::size_t builds_ = 0;
};

}  // namespace tickink
