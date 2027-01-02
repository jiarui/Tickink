#include "internal.hpp"

#include <algorithm>

#include "tickink/model/error.hpp"

namespace tickink {

TraceGrouping groupingOf(const std::vector<std::string>& keys) {
    const bool byCollection = std::find(keys.begin(), keys.end(), "collection") != keys.end();
    return byCollection ? TraceGrouping::PerCollection : TraceGrouping::PerRelation;
}

QueryResult runTrace(const LibraryState& state, const Query& query, const LinkGraph& links) {
    const Expand& expand = query.expand.front();
    const ResolvedScope scope = resolveScope(state, query.scope);
    const Reach reach = reachOf(*state.skeleton);
    const int pageSize = pageSizeOf(query);

    std::vector<NodeTrace> out;
    std::vector<NodeGroups> core = traceCore(state, expand.target, expand.direction, groupingOf(*query.groupBy), links);
    out.reserve(core.size());
    for (NodeGroups& node : core) {
        std::vector<TraceGroup> groups;
        groups.reserve(node.groups.size());
        for (std::size_t k = 0; k < node.groups.size(); ++k) {
            TraceGroup& group = node.groups[k];
            std::vector<std::size_t>& found = node.found[k];
            // 范围管的是出来的那一侧：列出来的文档不在范围内就不列。
            std::vector<std::size_t> kept;
            kept.reserve(found.size());
            for (const std::size_t i : found) {
                if (scope.contains(i)) kept.push_back(i);
            }
            // 正文链接只是提及和跳转：列的文档涉及哪些类型只作参考，去重后给界面标一下。
            if (group.kind == TraceGroup::Kind::Links) {
                for (const std::size_t i : kept) {
                    if (std::find(group.targetTypes.begin(), group.targetTypes.end(), state.docs[i]->typeName) ==
                        group.targetTypes.end()) {
                        group.targetTypes.push_back(state.docs[i]->typeName);
                    }
                }
            }
            group.total = kept.size();
            // 只要组头的不带行。
            const std::size_t shown = pageSize > 0 ? (std::min)(kept.size(), static_cast<std::size_t>(pageSize)) : 0;
            group.items.reserve(shown);
            for (std::size_t i = 0; i < shown; ++i) group.items.push_back(rowOf(*state.docs[kept[i]], nullptr, reach));
            groups.push_back(std::move(group));
        }
        // 正文链接的两组空了就不画：既没有连上的，也没有断的。
        std::erase_if(groups, [](const TraceGroup& group) {
            return group.kind == TraceGroup::Kind::Links && group.total == 0 && group.missing.empty();
        });
        out.push_back(NodeTrace{state.docs[node.node]->id, DocumentTrace{std::move(groups)}});
    }
    return out;
}

QueryResult runRelation(const LibraryState& state, const Query& query, const LinkGraph* links) {
    const Expand& expand = query.expand.front();
    const LibrarySkeleton& skeleton = *state.skeleton;
    const NamedRelation relation = parseRelation(skeleton, expand.relation);
    // 持有方类型写在关系里。范围是全库时就按它来；写了类型得和关系一致，别的范围说不清是哪一段关系。
    if (query.scope.kind != Scope::Kind::All &&
        !(query.scope.kind == Scope::Kind::Type && query.scope.name == relation.holder->name)) {
        throwError(errors::kBadRequest, "a whole relation is read over the holder type's collections",
                   {{"param", "scope"}});
    }
    const TypeDef& type = *relation.holder;

    const FieldDef* byField = nullptr;
    if (expand.by) {
        byField = type.field(*expand.by);
        if (byField == nullptr || byField->type != FieldType::Enum) {
            throwError(errors::kBadRequest, "'" + *expand.by + "' is not an enum field of type '" + type.name + "'",
                       {{"type", type.name}, {"by", *expand.by}});
        }
    }

    RelationTrace out;
    out.type = type.name;
    out.field = relation.children ? std::string(kChildrenRelation)
                                  : relation.links ? std::string(kLinksRelation) : relation.field->name;
    out.list = relation.children || relation.links || relation.field->type == FieldType::Refs;
    // 正文链接不限目标的类型，targetTypes 是空的；文件夹里的层级是自己类型；没写 of 的字段默认同类型。
    out.targetTypes = relation.children ? std::vector<std::string>{type.name}
                                        : relation.links ? std::vector<std::string>() : targetsOf(*relation.field, type);

    // 正文链接：这个类型的文档正文里链到谁，目标不限类型和集合，按被链接的文档分组；解析不到的按写它的文档记。
    // 它只是提及和跳转，不参与任何判断。图是全库一份（按快照缓存的），这里只看来源是这个类型的那些边。
    if (relation.links) {
        const LinkGraph& graph = *links;
        const auto ofThisType = [&](std::size_t source) { return state.docs[source]->typeName == type.name; };
        for (std::size_t source = 0; source < graph.missing.size(); ++source) {
            if (!ofThisType(source)) continue;
            for (const LinkGraph::Missing& entry : graph.missing[source]) {
                out.missing.push_back(RelationTrace::Missing{state.docs[source]->id, entry.target, entry.reason, std::string()});
            }
        }
        if (!expand.missingOnly) {
            for (std::size_t target = 0; target < graph.incoming.size(); ++target) {
                const std::vector<std::size_t>& sources = graph.incoming[target];
                if (sources.empty()) continue;
                RelationTrace::Group group;
                group.id = state.docs[target]->id;
                group.holders.reserve(sources.size());
                for (const std::size_t i : sources) {
                    if (ofThisType(i)) group.holders.push_back(state.docs[i]->id);
                }
                if (group.holders.empty()) continue;
                group.total = group.holders.size();
                if (byField != nullptr) {
                    EnumCount counter(*byField);
                    for (const std::size_t i : sources) {
                        if (ofThisType(i)) counter.add(*state.docs[i]);
                    }
                    group.distribution = counter.finish();
                }
                out.groups.push_back(std::move(group));
            }
        }
        return out;
    }

    // 被指向的文档 → 持有方，连同指向了找不到的编号的：一条关系在持有方的每个集合里各扫一遍。
    const RelationScan all = allPointings(state, type, relation.field);
    out.missing = all.missing;
    // 只要断链的（设置页查正文和引用里打不开的）：分布不算，这里扫出的 holders 直接丢掉。
    if (expand.missingOnly) return out;
    for (const auto& [target, list] : all.holders) {
        RelationTrace::Group group;
        group.id = state.docs[target]->id;
        group.total = list.size();
        group.holders.reserve(list.size());
        for (const std::size_t i : list) group.holders.push_back(state.docs[i]->id);
        if (byField != nullptr) {
            EnumCount counter(*byField);
            for (const std::size_t i : list) counter.add(*state.docs[i]);
            group.distribution = counter.finish();
        }
        out.groups.push_back(std::move(group));
    }
    return out;
}

}  // namespace tickink
