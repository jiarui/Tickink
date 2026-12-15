#pragma once

#include <string>
#include <utility>
#include <vector>

#include "tickink/library/library.hpp"

namespace tickink::test {

// 索引里一篇文档的全部字段压成一段文字。同一个 id 在两份快照里压出来的一样，索引就一样。
// 只换入改动过的文档时，结果要和全量重建逐字段相同，靠它来比。
inline std::string describe(const DocumentData& doc) {
    std::string out;
    const auto add = [&out](std::string_view text) {
        out.append(text);
        out.push_back('\x1f');
    };
    add(doc.id);
    add(doc.number);
    add(doc.path);
    add(doc.collection);
    add(doc.folder);
    add(doc.typeName);
    add(doc.rev);
    add(doc.sortKey);
    add(doc.title);
    add(doc.configError ? "configError" : "");
    add(doc.editable ? "editable" : "readonly");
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
    // frontmatter 里每个键和它在文件里的行号。
    for (const frontmatter::KeyBlock& block : doc.frontmatter->blocks) {
        add(block.key);
        add(std::to_string(block.keyLine));
        add(block.value.isScalar() ? std::string_view(block.value.text) : std::string_view("<not a scalar>"));
    }
    return out;
}

// 一个集合里的每一篇：id 和它的描述，按集合里的顺序。每次都强制重扫。
inline std::vector<std::pair<std::string, std::string>> describeAll(Library& library, const std::string& collection) {
    Query query;
    query.collection = collection;
    query.pageSize = 500;
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& doc : library.query(query, true).items) out.emplace_back(doc->id, describe(*doc));
    return out;
}

}  // namespace tickink::test
