#include "tickink/model/value.hpp"

namespace tickink {

const FieldValue* FieldValue::find(std::string_view key) const {
    if (kind != Kind::Mapping) return nullptr;
    for (const auto& entry : mapping) {
        if (entry.first == key) return &entry.second;
    }
    return nullptr;
}

FieldValue FieldValue::makeString(std::string text) {
    FieldValue value;
    value.kind = Kind::String;
    value.text = std::move(text);
    return value;
}

FieldValue FieldValue::makeNumber(std::string text) {
    FieldValue value;
    value.kind = Kind::Number;
    value.text = std::move(text);
    return value;
}

FieldValue FieldValue::makeBoolean(bool flag) {
    FieldValue value;
    value.kind = Kind::Boolean;
    value.text = flag ? "true" : "false";
    return value;
}

FieldValue FieldValue::makeSequence(Sequence items) {
    FieldValue value;
    value.kind = Kind::Sequence;
    value.sequence = std::move(items);
    return value;
}

FieldValue FieldValue::makeMapping(Mapping entries) {
    FieldValue value;
    value.kind = Kind::Mapping;
    value.mapping = std::move(entries);
    return value;
}

}  // namespace tickink
