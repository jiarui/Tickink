#include "tickink/library/projection.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/library/convert.hpp"
#include "tickink/library/projection_log.hpp"
#include "tickink/library/document.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

Projection Library::projection(const ProjectionRequest& request, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);

    // 类型先都验一遍：有一个不存在就整个请求报错，不给一半的结果。
    for (const auto& [name, fields] : request.types) {
        const TypeDef* type = state->type(name);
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

    // 同一字段名写几遍都只取一遍：写进 JSON 的 fields 是一个对象，不该出现重复的键。一个字段都不要的类型也要立住
    // 这一项：它的文档照样列出（被指向的目标常常没有语义字段，到了没到和导出要数到它）。
    std::map<std::string, std::vector<std::string>> fieldsByType;
    for (const auto& [name, fields] : request.types) {
        std::set<std::string> seen;
        std::vector<std::string>& listed = fieldsByType[name];
        for (const std::string& field : fields) {
            if (seen.insert(field).second) listed.push_back(field);
        }
    }

    // 各类型取它的全部集合，合成一张清单再按集合名排：一个集合只属于一个类型，各类型取到的互不重叠，
    // 合起来排一遍，集合里就还是快照本来就有的顺序。字段定义按名字查一次就存下来，不必每篇都查。
    struct RequestedType {
        std::vector<const FieldDef*> fields;
    };
    std::vector<std::pair<std::string, RequestedType>> sources;
    for (const auto& [name, fields] : fieldsByType) {
        const TypeDef* type = state->type(name);
        RequestedType requested;
        requested.fields.reserve(fields.size());
        for (const std::string& field : fields) requested.fields.push_back(type->field(field));
        for (const std::string& collection : collectionsOfType(*state->skeleton, name)) {
            sources.emplace_back(collection, requested);
        }
    }
    std::stable_sort(sources.begin(), sources.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });

    Projection out;
    out.version = state->projectionVersion;
    // 增量：请求带着它手里那份的版本，从那之后的变化都还在日志里、其间没有整库重建，就只回变化了的文档和边。
    // 覆盖不到（落后太多、其间整库重建过、引擎重启过）时回整份，调用方整个换掉。
    std::vector<std::size_t> changedDocs;  // 变化了的文档在快照 docs 里的下标，排好序
    if (request.since) {
        if (!ProjectionLog::wellFormed(*request.since)) {
            throwError(errors::kBadRequest, "'since' must be a version token from an earlier projection",
                       {{"param", "since"}});
        }
        if (const std::optional<std::vector<std::string>> changed =
                projectionLog_.since(*request.since, state->projectionVersion)) {
            out.delta = true;
            // 按路径查下标，不遍历全库：增量本来就是为几百上千篇里只改了一篇的时候省事。
            for (const std::string& path : *changed) {
                const auto found = state->skeleton->byPath.find(path);
                if (found != state->skeleton->byPath.end()) changedDocs.push_back(found->second);
            }
            std::sort(changedDocs.begin(), changedDocs.end());
            // 同一篇在窗口里改了几次，日志会给出几次；文档清单按集合给，一篇只出现一次；边那边另有去重。
            changedDocs.erase(std::unique(changedDocs.begin(), changedDocs.end()), changedDocs.end());
        }
    }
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
        const auto [begin, end] = state->collectionRange(collectionName);
        if (!out.delta) {
            for (std::size_t i = begin; i < end; ++i) visit(i);
            return;
        }
        const auto lo = std::lower_bound(changedDocs.cbegin(), changedDocs.cend(), begin);
        const auto hi = std::lower_bound(changedDocs.cbegin(), changedDocs.cend(), end);
        for (auto it = lo; it != hi; ++it) visit(*it);
    };
    for (const auto& [collectionName, source] : sources) {
        eachDoc(collectionName, [&](std::size_t i) { out.docs.push_back(docOf(*state->docs[i], source)); });
    }

    // 同一关系重复请求也只回一条，前端按 relation 名建索引，重复项没有额外信息。
    std::set<std::string> seenRelations;
    for (const std::string& relation : request.relations) {
        if (!seenRelations.insert(relation).second) continue;
        const std::size_t dot = relation.find('.');
        if (dot == std::string::npos || dot == 0 || dot + 1 == relation.size()) {
            throwError(errors::kBadRequest, "a relation is written as <type>.<field>", {{"relation", relation}});
        }
        const std::string typeName = relation.substr(0, dot);
        const std::string fieldName = relation.substr(dot + 1);
        const TypeDef* holder = state->type(typeName);
        if (holder == nullptr) {
            throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
        }
        const FieldDef* field = holder->field(fieldName);
        if (field == nullptr || (field->type != FieldType::Ref && field->type != FieldType::Refs)) {
            throwError(errors::kBadRequest, "'" + fieldName + "' is not a reference field of type '" + typeName + "'",
                       {{"type", typeName}, {"field", fieldName}});
        }
        const std::vector<std::string> expected = expectedTypesOf(*holder, *field);
        // 同一对只留一条。顺序照扫描：持有方按集合名、快照顺序，目标照它文件里写的先后。
        std::set<std::pair<std::string, std::string>> seen;
        ProjectionRelation item;
        item.relation = relation;
        for (const std::string& collectionName : collectionsOfType(*state->skeleton, typeName)) {
            eachDoc(collectionName, [&](std::size_t i) {
                const DocumentData& doc = *state->docs[i];
                forEachId(doc.find(fieldName), [&](std::string_view wanted) {
                    const RefResolution resolved = resolveRef(*state->skeleton, wanted, expected);
                    // 只有解析成功的算边：断链、撞号、类型不符都不进。作废的持有方照收，排除它是调用方的事。
                    if (resolved.state != RefState::Valid || resolved.doc >= state->docs.size()) return true;
                    if (seen.emplace(doc.id, state->docs[resolved.doc]->id).second) {
                        item.edges.emplace_back(doc.id, state->docs[resolved.doc]->id);
                    }
                    return true;
                });
            });
        }
        out.relations.push_back(std::move(item));
    }
    return out;
}

}  // namespace tickink
