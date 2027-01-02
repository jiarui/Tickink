#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/frontmatter/value.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/links.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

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

// 一条关系在持有方的每个集合里各扫一遍，合起来的指向。单篇的追溯、整条关系和投影共用这一份扫描。
// 只有原始邻接：作废不作废、有没有来源这些判断不在这里，由界面在投影上算。
struct RelationScan {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    // 按扫描顺序的边：(持有方, 被指向方)。持有方按集合、快照顺序，目标照它文件里写的先后。投影的增量合并靠这个顺序。
    std::vector<std::pair<std::size_t, std::size_t>> edges;
    std::vector<RelationTrace::Missing> missing;
};

// field 是关系所在的字段，为空是文件夹里的层级。only 给了就只扫这些下标的文档（投影的增量），要排好序。
RelationScan allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field,
                          const std::vector<std::size_t>* only = nullptr);

// 一份快照上的查询只读视图：所有的读都从这里算，不改也不缓存快照。Library 只负责取快照并转发；
// 测试可以拿一份现成的快照直接用它，不必建整库。一个对象只在一个线程里用，一次请求建一个。
class QueryService {
public:
    // links 是正文链接图的缓存（Library 持有的那一份）：用到时从它取这份快照的图，同一份快照上的请求共用；
    // 不传时用到才在这份快照上现算。log 是投影的版本日志：投影带 since 时据此只算变化的部分，不传时一律回整份。
    explicit QueryService(std::shared_ptr<const LibraryState> snapshot, const LinkGraphCache* links = nullptr,
                          const ProjectionLog* log = nullptr);

    // 一条查询。形状不对抛 BAD_REQUEST；类型、集合不存在的错按范围解析来；字段和关系的错在各条计划里。
    QueryResult run(const Query& query) const;

private:
    // 正文链接的图：有缓存就从缓存取这份快照的，没有就现建；都只在第一次用到时做。
    const LinkGraph& linkGraph() const;

    std::shared_ptr<const LibraryState> state_;
    const LinkGraphCache* links_ = nullptr;
    const ProjectionLog* log_ = nullptr;
    mutable std::shared_ptr<const LinkGraph> graph_;
};

}  // namespace tickink
