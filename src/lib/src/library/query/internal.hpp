#pragma once

// 读侧的算子：求值器的几条计划和彼此共用的内部声明。只在 library/query/ 之内用，不出库。

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/library/document.hpp"
#include "tickink/library/links.hpp"
#include "tickink/library/query.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// ---- 范围 ----

// 解析好的范围：哪些集合，以及快照里每个下标的文档在不在范围内。集合按名字排，和 docs 的顺序一致，
// 所以按集合逐段走就是快照顺序。
struct ResolvedScope {
    std::vector<const CollectionDef*> collections;
    std::vector<char> member;

    bool contains(std::size_t index) const { return index < member.size() && member[index] != 0; }
    std::size_t docCount() const;
};

// 集合不存在抛 COLLECTION_NOT_FOUND，类型不存在抛 TYPE_NOT_FOUND。一个集合都没有的类型是空范围，不是错。
ResolvedScope resolveScope(const LibraryState& state, const Scope& scope);

// 范围里出现的不重复的类型，按第一次出现的顺序。配置有错误的集合读不出类型，那一项是空指针。
std::vector<const TypeDef*> typesIn(const LibraryState& state, const ResolvedScope& scope);

// ---- 关系目录 ----

bool isRef(const FieldDef& field);

// 引用字段的期望类型：写了有效的 of 是它们，没写或者写错的是字段所在的类型（一个）。
// 它只决定类型相符不符、关系怎么分组；去哪个集合找编号永远是全库。
std::vector<std::string> targetsOf(const FieldDef& field, const TypeDef& holder);

// 引用字段指向的类型是不是只有这一个：没写，或者只写了一个。要选定一个类型才能做的事只认这一种。
std::optional<std::string> soleTarget(const FieldDef& field, const TypeDef& holder);

// 引用字段是不是指向这个类型的文档。
bool pointsAt(const TypeDef& holder, const FieldDef& field, const std::string& docType);

// 这一篇的上级：它所在的文件夹以那一篇的编号命名。序号够集合要求的位数才算本集合的编号。
std::optional<std::string> parentOf(const DocumentData& doc, const CollectionDef& collection);

// 一条具名关系：类型.字段、@children（文件夹里的层级）或 @links（正文链接）。
struct NamedRelation {
    const TypeDef* holder = nullptr;
    const FieldDef* field = nullptr;
    bool children = false;
    bool links = false;
};

// 解析并校验。不是这几种写法抛 BAD_REQUEST；类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段抛 BAD_REQUEST。
NamedRelation parseRelation(const LibrarySkeleton& skeleton, const std::string& relation);

// 一个节点的各组组头：键、方向、关系写在谁身上、到哪里找。还没有文档，也没有篇数。
// 一个类型里的关系只写一份规则，面板和追溯视图都从这里读。
std::vector<TraceGroup> groupHeaders(const LibrarySkeleton& skeleton, const DocumentData& node, TraceGrouping grouping);

// 哪些类型被引用字段指着、哪些类型自己有引用字段。列出来的每一篇能不能展开只取决于这两样和带不带编号。
struct Reach {
    std::set<std::string> pointed;
    std::set<std::string> withRefs;
};
Reach reachOf(const LibrarySkeleton& skeleton);

// ---- 展开 ----

// 一条关系在一个集合里的指向，扫一遍得到；文件夹里的层级没有字段，用空指针。
// only 给了就只扫这些下标的文档（投影的增量只访问换入的那几篇），要排好序。
RelationScan pointingsOf(const LibraryState& state, const std::string& collection, const FieldDef* field,
                         const std::vector<std::size_t>* only = nullptr);

// 追溯的核心：一批节点的各组组头和每组找到的文档，不截断、不看范围。trace 计划和 list 的 * 展开共用。
struct NodeGroups {
    std::size_t node;
    std::vector<TraceGroup> groups;
    // 和 groups 一一对应：每组找到的文档在快照 docs 里的下标，按集合、编号排。
    std::vector<std::vector<std::size_t>> found;
};

// direction 挑哪几面的组：forward 只有上游，reverse 只有下游，both 全部（相关只在 both 里）。
std::vector<NodeGroups> traceCore(const LibraryState& state, const std::vector<DocId>& ids, Expand::Direction direction,
                                  TraceGrouping grouping, const LinkGraph& links);

// 展开当筛选：沿这条关系和 target 相连的文档下标（排好序、去重），关系的另一侧。具名关系按方向取一侧，* 取全部邻域。
// links 只在关系是 * 或 @links 时要；别的关系不碰正文链接的图，调用方给空指针。
std::vector<std::size_t> expandSet(const LibraryState& state, const Expand& expand, const LinkGraph* links);

// ---- 几条计划 ----

// 追溯的分组键里有 collection 就是持有方的每个集合各一组，否则一条关系一组。
TraceGrouping groupingOf(const std::vector<std::string>& keys);

// 追溯：一批节点的邻域。结果只在范围内（scope 管的是出来的那一侧），每组带篇数、第一页和找不到的编号。
QueryResult runTrace(const LibraryState& state, const Query& query, const LinkGraph& links);

// 整条关系：谁指向谁，按被指向的文档分组。关系写在 expand 里，类型要和范围一致，范围是全库时取关系的类型。
// links 只在关系是 @links 时要。
QueryResult runRelation(const LibraryState& state, const Query& query, const LinkGraph* links);

// 投影：每个类型选字段的文档清单加若干条整条关系的边，带版本令牌。log 为空时 since 一律覆盖不到，回整份。
QueryResult runProjection(const LibraryState& state, const Query& query, const ProjectionLog* log);

// ---- 筛选 ----

struct Column {
    enum class Kind : std::uint8_t { Id, Folder, Tags, Field };
    Kind kind = Kind::Field;
    const FieldDef* field = nullptr;
};

// 一个列名：系统列 id、folder、tags 之外，必须是类型里声明的字段。
Column columnOf(std::string_view name, const TypeDef& type);

bool isList(const Column& column);
bool isStrings(const Column& column);
bool isEnum(const Column& column);
bool isSortable(const Column& column);

bool containsValue(const std::vector<std::string>& list, std::string_view value);
bool containsAll(const std::vector<std::string>& list, const std::vector<std::string>& wanted);

// 一个条件连同它查好的列和预先解析过的值。条件不随文档变，而这些在每篇文档上都要用：按名字找字段、
// 把编号规范成身份键、把区间的两头解析成数字，都只做一次，不在每篇上重做。
struct CompiledCondition {
    const Condition* condition;
    // 类型里没有这个字段时是空值：这个类型的文档一篇也不命中这条条件。
    std::optional<Column> column;
    std::vector<std::string> idKeys;  // in.id、in.<引用字段>：条件里的值规范成身份键
    std::optional<Number> from;       // 数字区间的两头
    std::optional<Number> to;
};

// 查询里和类型对过的一部分：条件都合法，列和值都查好了。
struct CompiledType {
    const TypeDef* type = nullptr;
    std::vector<CompiledCondition> conditions;
    std::vector<Column> sortColumns;
};

// 范围里每种类型编一遍，再核对：一条条件在所有类型里都找不到字段是 unknown field；一条条件在声明了它的类型上
// 不合法是 BAD_REQUEST。排序列在每个还有文档可能命中的类型里都得有、种类相同，枚举的取值表也要相同：条件把范围
// 收窄到声明了它的类型，过不了条件的类型不参与这项核对。
std::vector<CompiledType> compileForScope(const Query& query, const std::vector<const TypeDef*>& types);

// 这个类型还有没有文档能过全部条件：有一条条件的字段它没有，就一篇也不会出来。排序列的核对和聚合的维度都只看
// 这样的类型。
bool isActive(const CompiledType& compiled);

bool conditionHolds(const DocumentData& doc, const CompiledCondition& compiled);

// 编号集带了值就先换成集合：区间里每篇查一次，别在线性找里比。
std::unordered_set<std::string> idSetOf(const Query& query);

// 展开当筛选的那一半：和 target 相连的文档句柄。空指针是没有展开。
using SemiJoin = std::unordered_set<std::string>;

// 和条件无关的那几样：关键字、子文件夹、带没带问题、编号集、展开。tags 的条件单独算，聚合标签时要把它摘出去。
bool globallyMatches(const DocumentData& doc, const Query& query, const std::unordered_set<std::string>* idFilter,
                     const SemiJoin* semiJoin);

bool matches(const DocumentData& doc, const CompiledType& compiled, const Query& query,
             const std::unordered_set<std::string>* idFilter, const SemiJoin* semiJoin, std::string_view skip);

// 分页参数：page 从 1 起；pageSize 不写是 50，写了要在范围内。追溯的每组行数下限是 0。
void validatePaging(const Query& query, int minPageSize);
int pageSizeOf(const Query& query);

// ---- 行 ----

// 读一个字段的标量取值，没有或者不是标量时为空。
std::string scalarValueOf(const DocumentData& doc, const FieldDef* field);

// 紧凑的一行。byField 给了就把那个枚举字段的取值另放在 value 里。
TraceRow rowOf(const DocumentData& doc, const FieldDef* byField, const Reach& reach);

// ---- 聚合 ----

Facets runFacets(const LibraryState& state, const Query& query, const ResolvedScope& scope,
                 const std::vector<CompiledType>& types, const SemiJoin* semiJoin);

// ---- 同步 ----

// since 覆盖得到就给出变化了的文档下标（排好序）；形状不对抛 BAD_REQUEST；覆盖不到是空值，调用方回整份。
std::optional<std::vector<std::size_t>> changedSince(const LibraryState& state, const ProjectionLog* log,
                                                     const std::optional<std::string>& since);

}  // namespace tickink
