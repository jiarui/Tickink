#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/library/links.hpp"
#include "tickink/model/trace.hpp"

namespace tickink {

struct LibraryState;
struct DocumentData;
struct LibrarySkeleton;

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
std::vector<std::string> idsOf(const frontmatter::KeyBlock* block);

// 同样的编号逐个交给 fn，不建列表也不复制字符串：整条关系、投影每篇都要走一遍这个，一万篇上省下的分配有值。
// 去空白、去重、顺序都和 idsOf 一样。fn 返回 false 表示不再往下看。block 为空时一次也不调用。
template <typename Fn>
void forEachId(const frontmatter::KeyBlock* block, Fn&& fn) {
    if (block == nullptr) return;
    const ConfigValue& value = block->value;
    const auto trimmed = [](const ConfigValue& item) {
        const std::string_view text = item.text;
        const std::size_t begin = text.find_first_not_of(" 	");
        if (begin == std::string_view::npos) return std::string_view();
        return text.substr(begin, text.find_last_not_of(" 	") - begin + 1);
    };
    if (value.isScalar()) {
        const std::string_view id = trimmed(value);
        if (!id.empty()) fn(id);
        return;
    }
    if (!value.isSequence()) return;
    for (std::size_t j = 0; j < value.sequence.size(); ++j) {
        const ConfigValue& item = value.sequence[j];
        if (!item.isScalar()) continue;
        const std::string_view id = trimmed(item);
        if (id.empty()) continue;
        // 和前面出现过的比一遍就知道是不是重复，列表一般只有几项，比先收一张表省。
        bool duplicate = false;
        for (std::size_t i = 0; i < j; ++i) {
            if (value.sequence[i].isScalar() && trimmed(value.sequence[i]) == id) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate && !fn(id)) return;
    }
}

// 一个类型的全部集合，按名字排。
std::vector<std::string> collectionsOfType(const LibrarySkeleton& skeleton, const std::string& typeName);

// 一条关系在持有方的每个集合里各扫一遍，合起来的指向。单篇的追溯和整条关系共用这一份扫描。
// 只有原始邻接：作废不作废、有没有来源这些判断不在这里，由界面在投影上算。
struct RelationScan {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<RelationTrace::Missing> missing;
};

// field 是关系所在的字段，为空是文件夹里的层级。
RelationScan allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field);

// 一份快照上的追溯只读视图：关系图和各组的结果都从快照现算，不改也不缓存快照。
// Library 只负责取快照并转发；测试可以拿一份现成的快照直接用它，不必建整库。
// 一个对象只在一个线程里用，一次请求建一个。
class TraceService {
public:
    // links 是正文链接图的缓存（Library 持有的那一份）：用到时从它取这份快照的图，同一份快照上的请求共用；
    // 不传时用到才在这份快照上现算。
    explicit TraceService(std::shared_ptr<const LibraryState> snapshot, const LinkGraphCache* links = nullptr);

    // 一组节点的追溯：顺序照请求，找不到的编号不在结果里；一条关系在一个集合里只扫一遍，整批节点共用。
    // pageSize 越界抛 BAD_REQUEST。
    std::vector<NodeTrace> traces(const TraceRequest& request) const;
    // 一篇文档的追溯。文档不存在时抛 DOC_NOT_FOUND，pageSize 越界抛 BAD_REQUEST。
    DocumentTrace trace(const DocId& id, int pageSize, TraceGrouping grouping = TraceGrouping::PerCollection) const;
    // 整条关系。类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段、by 不是枚举字段抛 BAD_REQUEST。
    // field 也可以是 kChildrenRelation（文件夹里的层级）或 kLinksRelation（正文链接）；missingOnly 时只算 missing。
    RelationTrace relation(const std::string& type, const std::string& field, const std::optional<std::string>& by,
                           bool missingOnly = false) const;
    // 按编号取追溯里的行，顺序照请求；找不到的编号不在结果里。
    std::vector<TraceRow> traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by) const;

private:
    // 正文链接的图：有缓存就从缓存取这份快照的，没有就现建；都只在第一次用到时做。
    const LinkGraph& linkGraph() const;

    std::shared_ptr<const LibraryState> state_;
    const LinkGraphCache* links_ = nullptr;
    mutable std::shared_ptr<const LinkGraph> graph_;
};

}  // namespace tickink
