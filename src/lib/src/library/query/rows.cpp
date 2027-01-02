#include "internal.hpp"

namespace tickink {

// 读一个字段的标量取值，没有或者不是标量时为空。
std::string scalarValueOf(const DocumentData& doc, const FieldDef* field) {
    if (field == nullptr) return {};
    if (const frontmatter::KeyBlock* block = doc.find(field->name); block != nullptr && block->value.isScalar()) {
        return block->value.text;
    }
    return {};
}

TraceRow rowOf(const DocumentData& doc, const FieldDef* byField, const Reach& reach) {
    TraceRow row;
    row.id = doc.id;
    row.number = doc.number;
    row.canHaveChildren = !doc.number.empty();
    row.childFolder = doc.number.empty() ? std::string() : (doc.folder.empty() ? doc.number : doc.folder + "/" + doc.number);
    row.title = doc.title;
    row.type = doc.typeName;
    row.collection = doc.collection;
    row.folder = doc.folder;
    row.hasErrors = doc.hasErrors();
    if (byField != nullptr) row.value = scalarValueOf(doc, byField);
    // 这一篇自己还有没有组可展开：有引用字段、有谁指向它的类型、带编号（有子项那一组），或者正文里有链接。
    // 后一样只读它自己的字段，不必为了知道能不能展开先扫一遍全库的正文链接。
    row.expandable = !doc.number.empty() || !doc.bodyLinks->empty() || reach.withRefs.count(doc.typeName) != 0 ||
                     reach.pointed.count(doc.typeName) != 0;
    return row;
}

}  // namespace tickink
