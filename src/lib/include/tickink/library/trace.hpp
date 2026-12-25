#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/trace.hpp"

namespace tickink {

struct LibraryState;
struct DocumentData;
struct LibrarySkeleton;

// 这一篇是不是作废了：类型里显式声明的生命周期字段声明了 dropped、这一篇在这个字段上的值又在列表里才算，
// 没值的当作没作废。作废的文档不参与任何判断；单篇的追溯、整条关系和按判断筛选共用这一份。
bool isDropped(const TypeDef* type, const DocumentData& doc);

// 一条判断的对象和它的作用域在全库里对不对。holder 是写这个判断字段的类型：作用域的锚点字段在它上面，
// 没有作用域时不用。对是空；不对时返回原因，文档的问题和求值共用这一份声明：
// 对不上的判断判不了，绝不说成不满足，也绝不退回全库。
std::optional<JudgmentProblem> conditionProblem(const LibrarySkeleton& skeleton, const std::string& holder,
                                                const JudgmentTarget& target);

// 每种判断在当前库里全部合法的对象候选，按界面语言排好名字。前端的下拉直接读这一份，不再自己推规则。
// 给了 holder 时每项另带作用域的锚点候选：这个对象配这个持有方类型时合法的锚点字段。holder 不是类型名时抛 TYPE_NOT_FOUND。
std::vector<JudgmentOption> judgmentOptions(const LibrarySkeleton& skeleton, std::string_view lang,
                                            const std::optional<std::string>& holder = std::nullopt);

// 一份快照上的追溯只读视图：关系图、环和各组的结果都从快照现算，不改也不缓存快照。
// Library 只负责取快照并转发；测试可以拿一份现成的快照直接用它，不必建整库。
class TraceService {
public:
    explicit TraceService(std::shared_ptr<const LibraryState> snapshot);

    // 一组节点的追溯：顺序照请求，找不到的编号不在结果里；一条关系在一个集合里只扫一遍，整批节点共用。
    // pageSize 越界抛 BAD_REQUEST。
    std::vector<NodeTrace> traces(const TraceRequest& request) const;
    // 一篇文档的追溯。文档不存在时抛 DOC_NOT_FOUND，pageSize 越界抛 BAD_REQUEST。
    DocumentTrace trace(const DocId& id, int pageSize, TraceGrouping grouping = TraceGrouping::PerCollection) const;
    // 整条关系。类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段、by 不是枚举字段抛 BAD_REQUEST。
    RelationTrace relation(const std::string& type, const std::string& field, const std::optional<std::string>& by,
                           bool withCycles) const;
    // 这条关系里没有任何文档指向的：没有任务落实的需求。同一次扫描是整条关系的一部分，给列表上的“未覆盖”筛选用。
    // 类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段抛 BAD_REQUEST。
    std::vector<DocId> uncovered(const std::string& type, const std::string& field) const;
    // 同一份扫描，不看 evidence：没有任何未作废的持有方指向它。给 unreferenced 条件用。
    std::vector<DocId> unreferenced(const std::string& type, const std::string& field) const;
    // 按编号取追溯里的行，顺序照请求；找不到的编号不在结果里。
    std::vector<TraceRow> traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by) const;

private:
    std::shared_ptr<const LibraryState> state_;
};

}  // namespace tickink
