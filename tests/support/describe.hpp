#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tickink/library/library.hpp"
#include "support/queries.hpp"

namespace tickink::test {

// 一篇文档摘要的全部内容压成一段文字。同一个 id 在两份快照里压出来的一样，对外看到的索引就一样。
// 只换入改动过的文档时，结果要和全量重建逐字段相同，靠它来比。
inline void appendFieldValue(const FieldValue& value, auto& add) {
    switch (value.kind) {
        case FieldValue::Kind::Null: add("null"); break;
        case FieldValue::Kind::String: add("string"); add(value.text); break;
        case FieldValue::Kind::Number: add("number"); add(value.text); break;
        case FieldValue::Kind::Boolean: add("boolean"); add(value.text); break;
        case FieldValue::Kind::Sequence:
            add("sequence");
            for (const FieldValue& item : value.sequence) appendFieldValue(item, add);
            break;
        case FieldValue::Kind::Mapping:
            add("mapping");
            for (const auto& entry : value.mapping) {
                add(entry.first);
                appendFieldValue(entry.second, add);
            }
            break;
    }
}

inline std::string describe(const DocSummary& doc) {
    std::string out;
    const auto add = [&out](std::string_view text) {
        out.append(text);
        out.push_back('\x1f');
    };
    add(doc.id);
    add(doc.rev);
    add(doc.collection);
    add(doc.folder);
    add(doc.path);
    add(doc.typeName);
    add(doc.title);
    switch (doc.editability) {
        case DocEditability::Editable: add("editable"); break;
        case DocEditability::ReadOnly: add("readonly"); break;
        case DocEditability::ConfigError: add("configError"); break;
    }
    for (const std::string& tag : doc.tags) add(tag);
    for (const Issue& issue : doc.issues) {
        add(issue.isError() ? "error" : "warning");
        add(issue.file);
        add(std::to_string(issue.line));
        add(issue.code);
        add(issue.detail);
        for (const Issue::Param& param : issue.params) {
            add(param.first);
            add(param.second);
        }
    }
    for (const auto& entry : doc.fields) {
        add(entry.first);
        appendFieldValue(entry.second, add);
    }
    return out;
}

// 一个集合里的每一篇：id 和它的描述，按集合里的顺序。每次都强制重扫。
inline std::vector<std::pair<std::string, std::string>> describeAll(Library& library, const std::string& collection) {
    Query query;
    query.scope = Scope::collection(collection);
    query.pageSize = 500;
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& doc : test::query(library, query, true).items) out.emplace_back(doc->id, describe(*doc));
    return out;
}

}  // namespace tickink::test
