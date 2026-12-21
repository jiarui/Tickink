#include "tickink/library/document.hpp"

#include <algorithm>
#include <utility>

#include "tickink/library/convert.hpp"

namespace tickink {

const frontmatter::KeyBlock* DocumentData::find(std::string_view key) const {
    return frontmatter != nullptr ? frontmatter->find(key) : nullptr;
}

bool DocumentData::hasErrors() const {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.isError(); });
}

const FieldValue* DocSummary::field(std::string_view name) const {
    for (const auto& entry : fields) {
        if (entry.first == name) return &entry.second;
    }
    return nullptr;
}

bool DocSummary::hasErrors() const {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.isError(); });
}

std::shared_ptr<const DocSummary> summarizeDocument(const DocumentData& doc, const TypeDef* type) {
    auto out = std::make_shared<DocSummary>();
    out->id = doc.id;
    out->rev = doc.rev;
    out->collection = doc.collection;
    out->folder = doc.folder;
    out->path = doc.path;
    out->typeName = doc.typeName;
    out->title = doc.title;
    out->tags = doc.tags;
    out->editable = doc.editable;
    out->configError = doc.configError;
    out->issues = doc.issues;

    if (doc.frontmatter != nullptr) {
        for (const frontmatter::KeyBlock& block : doc.frontmatter->blocks) {
            if (block.key == "tags" || block.key == "type") continue;
            // 重复的键只给第一个。
            if (out->field(block.key) != nullptr) continue;
            const FieldDef* field = type != nullptr ? type->field(block.key) : nullptr;
            out->fields.emplace_back(block.key, field != nullptr ? fieldValueOf(block.value, *field)
                                                                 : fieldValueOf(block.value));
        }
    }
    return out;
}

}  // namespace tickink
