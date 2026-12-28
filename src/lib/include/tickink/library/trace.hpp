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

// 这一篇是不是作废了：类型里显式声明的生命周期字段声明了 dropped、这一篇在这个字段上的值又在列表里才算，
// 没值的当作没作废。作废的文档不参与任何判断；单篇的追溯、整条关系和按判断筛选共用这一份。
bool isDropped(const TypeDef* type, const DocumentData& doc);

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
// 引用字段里它是编号；判断按归属分桶、比锚点，读的也是它。
std::vector<std::string> idsOf(const frontmatter::KeyBlock* block);

// 一个类型的全部集合，按名字排。
std::vector<std::string> collectionsOfType(const LibrarySkeleton& skeleton, const std::string& typeName);

// 一条关系在持有方的每个集合里各扫一遍，合起来的指向。单篇的追溯、整条关系和“没有被指向”的筛选共用这一份扫描；
// 判断里“有谁指向这一篇”的形状也从它读。
struct RelationScan {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<std::size_t> unset;  // 字段没设置的、不作废的文档
    std::vector<RelationTrace::Missing> missing;
};

// field 是关系所在的字段，为空是文件夹里的层级。
RelationScan allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field);

// 一份快照上的追溯只读视图：关系图、环和各组的结果都从快照现算，不改也不缓存快照。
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
                           bool withCycles, bool missingOnly = false) const;
    // 这条关系里没有任何未作废的文档指向的：没有任务落实的需求。同一次扫描是整条关系的一部分，给列表上的
    // unreferenced 条件用。类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段抛 BAD_REQUEST。
    std::vector<DocId> unreferenced(const std::string& type, const std::string& field) const;
    // 这条关系上没到的被指向文档：指着它的准则（不作废的持有方，按各自的判断算）没有全部满足，或者一条都没有。
    // 关系必须写在带 judgment 字段的类型上。给 unreached 条件用。
    // 类型不存在抛 TYPE_NOT_FOUND；字段不存在、不是引用字段，或者类型里没有 judgment 字段，抛 BAD_REQUEST。
    std::vector<DocId> unreached(const std::string& type, const std::string& field) const;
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
