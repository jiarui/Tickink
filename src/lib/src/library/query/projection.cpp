#include "internal.hpp"

#include <algorithm>
#include <set>

#include "tickink/library/convert.hpp"
#include "tickink/model/error.hpp"

namespace tickink {

QueryResult runProjection(const LibraryState& state, const Query& query, const ProjectionLog* log) {
    const LibrarySkeleton& skeleton = *state.skeleton;

    // 类型先都验一遍：有一个不存在就整个请求报错，不给一半的结果。
    for (const auto& [name, fields] : query.fieldsByType) {
        const TypeDef* type = skeleton.type(name);
        if (type == nullptr) {
            throwError(errors::kTypeNotFound, "type does not exist: " + name, {{"type", name}});
        }
        for (const std::string& field : fields) {
            if (type->field(field) == nullptr) {
                throwError(errors::kBadRequest, "unknown field '" + field + "' on type '" + name + "'",
                           {{"type", name}, {"field", field}});
            }
        }
    }

    // 范围：全库时就是清单里的这几个类型；写了类型集得和清单一致，不然有的文档不知道要不要带字段。
    std::set<std::string> listed;
    for (const auto& entry : query.fieldsByType) listed.insert(entry.first);
    if (query.scope.kind == Scope::Kind::Types) {
        const std::set<std::string> scoped(query.scope.names.begin(), query.scope.names.end());
        if (scoped != listed) throwError(errors::kBadRequest, "the scope must list the same types as the field map", {{"param", "scope"}});
    } else if (query.scope.kind != Scope::Kind::All) {
        throwError(errors::kBadRequest, "a field map takes a set of types", {{"param", "scope"}});
    }

    // 同一字段名写几遍都只取一遍：写进 JSON 的 fields 是一个对象，不该出现重复的键。一个字段都不要的类型也要立住
    // 这一项：它的文档照样列出（被指向的目标常常没有语义字段，到了没到和导出要数到它）。
    struct RequestedType {
        std::vector<const FieldDef*> fields;
    };
    std::vector<std::pair<std::string, RequestedType>> sources;
    for (const auto& [name, fields] : query.fieldsByType) {
        const TypeDef* type = skeleton.type(name);
        RequestedType requested;
        requested.fields.reserve(fields.size());
        std::set<std::string> seen;
        for (const std::string& field : fields) {
            if (seen.insert(field).second) requested.fields.push_back(type->field(field));
        }
        // 各类型取它的全部集合，合成一张清单再按集合名排：一个集合只属于一个类型，各类型取到的互不重叠，
        // 合起来排一遍，集合里就还是快照本来就有的顺序。字段定义按名字查一次就存下来，不必每篇都查。
        for (const std::string& collection : collectionsOfType(skeleton, name)) {
            sources.emplace_back(collection, requested);
        }
    }
    std::stable_sort(sources.begin(), sources.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });

    // 关系先校验：每条的持有方类型得在清单里，边从它的字段里读；文件夹里的层级和正文链接不是投影要的关系。
    std::vector<std::pair<std::string, NamedRelation>> relations;
    std::set<std::string> seenRelations;
    for (const Expand& expand : query.expand) {
        // 同一关系重复请求也只回一条，前端按 relation 名建索引，重复项没有额外信息。
        if (!seenRelations.insert(expand.relation).second) continue;
        const NamedRelation relation = parseRelation(skeleton, expand.relation);
        if (relation.children || relation.links) {
            throwError(errors::kBadRequest, "a projection relation is written as <type>.<reference field>",
                       {{"relation", expand.relation}});
        }
        if (listed.count(relation.holder->name) == 0) {
            throwError(errors::kBadRequest, "the holder type of relation '" + expand.relation + "' is not in the field map",
                       {{"relation", expand.relation}});
        }
        relations.emplace_back(expand.relation, relation);
    }

    Projection out;
    out.version = state.projectionVersion;
    // 增量：请求带着它手里那份的版本，从那之后的变化都还在日志里、其间没有整库重建，就只回变化了的文档和边。
    // 覆盖不到（落后太多、其间整库重建过、引擎重启过）时回整份，调用方整个换掉。
    const std::optional<std::vector<std::size_t>> changed = changedSince(state, log, query.since);
    if (changed) out.delta = true;
    const std::vector<std::size_t>* const only = changed ? &*changed : nullptr;

    const auto docOf = [&](const DocumentData& doc, const RequestedType& source) {
        ProjectionDoc item;
        item.id = doc.id;
        item.path = doc.path;
        item.number = doc.number;
        item.type = doc.typeName;
        item.collection = doc.collection;
        for (const FieldDef* field : source.fields) {
            const frontmatter::KeyBlock* block = doc.find(field->name);
            // 和文档摘要同一个值：文件里有这个键就按类型规范化，没写或者是空值给空值，键不省略。
            item.fields.emplace_back(field->name,
                                     block != nullptr && !block->value.isNullish() ? fieldValueOf(block->value, *field)
                                                                                                 : FieldValue());
            // 行号只在文件里有这个键时才有：没写的键没有行可报。
            if (block != nullptr) item.fieldLines.emplace_back(field->name, lineOf(*doc.frontmatter, *block));
        }
        return item;
    };
    // 整份走集合里的每一篇；增量只走落在这一段里的变化了的文档。两边同一个顺序（集合按 sources、文档按快照），
    // 调用方合并不必再排。
    const auto eachDoc = [&](const std::string& collectionName, const auto& visit) {
        const auto [begin, end] = state.collectionRange(collectionName);
        if (only == nullptr) {
            for (std::size_t i = begin; i < end; ++i) visit(i);
            return;
        }
        const auto lo = std::lower_bound(only->cbegin(), only->cend(), begin);
        const auto hi = std::lower_bound(only->cbegin(), only->cend(), end);
        for (auto it = lo; it != hi; ++it) visit(*it);
    };
    for (const auto& [collectionName, source] : sources) {
        eachDoc(collectionName, [&](std::size_t i) { out.docs.push_back(docOf(*state.docs[i], source)); });
    }

    // 边从同一份扫描来：只有解析成功的算边（断链、撞号、类型不符都不进），顺序照扫描——持有方按集合名、快照顺序，
    // 目标照它文件里写的先后。增量只扫换入的持有方。作废的持有方照收，排除它是调用方的事。
    for (const auto& [name, relation] : relations) {
        const RelationScan scan = allPointings(state, *relation.holder, relation.field, only);
        ProjectionRelation item;
        item.relation = name;
        item.edges.reserve(scan.edges.size());
        for (const auto& [holder, target] : scan.edges) {
            item.edges.emplace_back(state.docs[holder]->id, state.docs[target]->id);
        }
        out.relations.push_back(std::move(item));
    }
    return out;
}

}  // namespace tickink
