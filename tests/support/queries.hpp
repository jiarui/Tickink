#pragma once

// 测试里拼查询的辅助：和前端 lib/query/ 的构造函数同一份清单，再加几个按旧读接口口径取结果的薄函数
// （旧接口的几处边角行为——单篇追溯找不到时报 DOC_NOT_FOUND、按编号取行顺序照请求——在这里补回来），
// 好让原先按旧接口写的用例少动。引擎自己只有 Library::run 一个读入口。
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "tickink/library/library.hpp"
#include "tickink/library/projection.hpp"
#include "tickink/model/error.hpp"

namespace tickink::test {

// 一条查询的结果里取那一支：形状对不上是测试写错了。
template <typename T>
T runAs(Library& library, const Query& query, bool refresh) {
    return std::get<T>(library.run(query, refresh));
}

// ---- 构造函数，同前端 lib/query/build.ts。----

inline Query listQuery(Query query) { return query; }

inline Query neighbourhood(const std::vector<DocId>& ids, TraceGrouping grouping, int pageSize) {
    Query query;
    Expand expand;
    expand.relation = "*";
    expand.direction = Expand::Direction::Both;
    expand.target = ids;
    query.expand.push_back(std::move(expand));
    query.groupBy = std::vector<std::string>{"relation"};
    if (grouping == TraceGrouping::PerCollection) query.groupBy->push_back("collection");
    query.fields = Fields::Compact;
    query.pageSize = pageSize;
    return query;
}

inline Query wholeRelation(const std::string& type, const std::string& field, const std::optional<std::string>& by,
                           bool missingOnly) {
    Query query;
    Expand expand;
    expand.relation = type + "." + field;
    expand.by = by;
    expand.missingOnly = missingOnly;
    query.expand.push_back(std::move(expand));
    query.groupBy = std::vector<std::string>{"target"};
    query.fields = Fields::Ids;
    return query;
}

// ---- 旧读接口的口径。----

inline Page<std::shared_ptr<const DocSummary>> query(Library& library, Query query, bool refresh) {
    return runAs<Page<std::shared_ptr<const DocSummary>>>(library, query, refresh);
}

// 聚合不看排序和分页：旧接口收下就忽略，这里去掉。
inline Facets facets(Library& library, Query query, bool refresh) {
    query.groupBy = std::vector<std::string>();
    query.sort.clear();
    query.page = 1;
    query.pageSize.reset();
    return runAs<Facets>(library, query, refresh);
}

inline std::vector<DocRef> titles(Library& library, const std::string& collection, bool refresh) {
    Query query;
    query.scope = Scope::collection(collection);
    query.fields = Fields::Titles;
    return runAs<std::vector<DocRef>>(library, query, refresh);
}

struct TraceSpec {
    std::vector<DocId> ids;
    TraceGrouping grouping = TraceGrouping::PerCollection;
    int pageSize = 0;
};

// 单篇：至少一行（0 是只要组头，只给批量的那个入口）；找不到报 DOC_NOT_FOUND。
inline DocumentTrace trace(Library& library, const DocId& id, int pageSize, bool refresh,
                           TraceGrouping grouping = TraceGrouping::PerCollection) {
    if (pageSize < 1) throwError(errors::kBadRequest, "pageSize must be between 1 and " + std::to_string(kMaxPageSize));
    const std::vector<NodeTrace> nodes = runAs<std::vector<NodeTrace>>(library, neighbourhood({id}, grouping, pageSize), refresh);
    if (nodes.empty()) throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    return nodes.front().trace;
}

// 一批：一个编号都没给是空结果。
inline std::vector<NodeTrace> traces(Library& library, const TraceSpec& spec, bool refresh) {
    if (spec.ids.empty()) return {};
    return runAs<std::vector<NodeTrace>>(library, neighbourhood(spec.ids, spec.grouping, spec.pageSize), refresh);
}

inline RelationTrace relation(Library& library, const std::string& type, const std::string& field,
                              const std::optional<std::string>& by, bool refresh, bool missingOnly = false) {
    return runAs<RelationTrace>(library, wholeRelation(type, field, by, missingOnly), refresh);
}

// 按编号取行：一次最多 500 个，顺序照请求，找不到的不在里面。
inline std::vector<TraceRow> rows(Library& library, const std::vector<DocId>& ids, const std::optional<std::string>& by,
                                  bool refresh) {
    if (ids.size() > static_cast<std::size_t>(kMaxPageSize)) {
        throwError(errors::kBadRequest, "'id' may be repeated at most " + std::to_string(kMaxPageSize) + " times");
    }
    if (ids.empty()) return {};
    Query query;
    query.ids = ids;
    query.fields = Fields::Compact;
    query.by = by;
    query.pageSize = kMaxPageSize;
    const Page<TraceRow> page = runAs<Page<TraceRow>>(library, query, refresh);
    std::map<std::string, TraceRow> byId;
    for (const TraceRow& row : page.items) byId.emplace(row.id, row);
    std::vector<TraceRow> out;
    for (const DocId& id : ids) {
        const auto hit = byId.find(id);
        if (hit != byId.end()) out.push_back(hit->second);
    }
    return out;
}

struct ProjectionSpec {
    std::map<std::string, std::vector<std::string>> types;
    std::vector<std::string> relations;
    std::optional<std::string> since;
};

inline Projection projection(Library& library, const ProjectionSpec& spec, bool refresh) {
    Query query;
    query.fields = Fields::Map;
    query.fieldsByType = spec.types;
    for (const std::string& relation : spec.relations) {
        Expand expand;
        expand.relation = relation;
        query.expand.push_back(std::move(expand));
    }
    query.since = spec.since;
    return runAs<Projection>(library, query, refresh);
}

// 谁的正文链到这一篇，跨集合也按编号先后列；文档不存在报 DOC_NOT_FOUND。
inline std::vector<std::shared_ptr<const DocSummary>> backlinks(Library& library, const DocId& id, bool refresh = false) {
    Query list;
    Expand expand;
    expand.relation = kLinksRelation;
    expand.direction = Expand::Direction::Reverse;
    expand.target = {id};
    list.expand.push_back(std::move(expand));
    list.sort.push_back(SortKey{"id", false});
    const Page<std::shared_ptr<const DocSummary>> page = runAs<Page<std::shared_ptr<const DocSummary>>>(library, list, refresh);
    if (page.total == 0) {
        // 没有人链到它和文档不存在都是空页：按旧接口的规矩分清楚，单独查一次这一篇在不在。
        Query probe;
        probe.ids = std::vector<DocId>{id};
        probe.fields = Fields::Compact;
        if (runAs<Page<TraceRow>>(library, probe, refresh).total == 0) {
            throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
        }
    }
    return std::vector<std::shared_ptr<const DocSummary>>(page.items.begin(), page.items.end());
}

}  // namespace tickink::test
