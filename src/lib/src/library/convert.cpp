#include "tickink/library/convert.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "tickink/model/scalar.hpp"

namespace tickink {

namespace {

FieldValue fromConfig(const ConfigValue& value) {
    switch (value.kind) {
        case ConfigValue::Kind::Null: return FieldValue();
        case ConfigValue::Kind::Sequence: {
            FieldValue::Sequence items;
            items.reserve(value.sequence.size());
            for (const ConfigValue& item : value.sequence) items.push_back(fromConfig(item));
            return FieldValue::makeSequence(std::move(items));
        }
        case ConfigValue::Kind::Mapping: {
            FieldValue::Mapping entries;
            entries.reserve(value.mapping.size());
            for (const auto& entry : value.mapping) entries.emplace_back(entry.first, fromConfig(entry.second));
            return FieldValue::makeMapping(std::move(entries));
        }
        case ConfigValue::Kind::Scalar: break;
    }

    // 带引号的值在 YAML 里就是字符串，不看它像不像数字或布尔。
    if (value.style != ScalarStyle::Plain) return FieldValue::makeString(value.text);
    switch (classifyScalar(value.text)) {
        case ScalarType::Null: return FieldValue();
        case ScalarType::Boolean: return FieldValue::makeBoolean(*parseBoolean(value.text));
        case ScalarType::Integer:
        case ScalarType::Float: return FieldValue::makeNumber(value.text);
        case ScalarType::String: break;
    }
    return FieldValue::makeString(value.text);
}

FieldValue stringsOf(const std::vector<std::string>& items) {
    FieldValue::Sequence sequence;
    sequence.reserve(items.size());
    for (const std::string& item : items) sequence.push_back(FieldValue::makeString(item));
    return FieldValue::makeSequence(std::move(sequence));
}

}  // namespace

FieldValue fieldValueOf(const ConfigValue& value) {
    return fromConfig(value);
}

FieldValue fieldValueOf(const ConfigValue& value, const FieldDef& field) {
    std::optional<std::vector<std::string>> list;
    // strings 在文件里写成单个值时也归成数组：前端只认一种形状。
    if (field.type == FieldType::Refs) list = value.stringList();
    if (field.type == FieldType::Strings) list = value.stringItems();
    if (list) return stringsOf(*list);

    // 数字和布尔按数值给，其余都是字符串：日期、时间、枚举取值、编号在文件里本来就是文本。
    if (value.isScalar() && !value.isNullish()) {
        if (field.type == FieldType::Number) {
            if (parseNumber(value.text)) return FieldValue::makeNumber(value.text);
        } else if (field.type == FieldType::Boolean) {
            if (const std::optional<bool> flag = parseBoolean(value.text)) return FieldValue::makeBoolean(*flag);
        }
        return FieldValue::makeString(value.text);
    }
    return fromConfig(value);
}

ConfigValue configValueOf(const FieldValue& value) {
    switch (value.kind) {
        case FieldValue::Kind::Null: return ConfigValue();
        case FieldValue::Kind::String:
        case FieldValue::Kind::Number:
        case FieldValue::Kind::Boolean:
            return ConfigValue::makeScalar(value.text, ScalarStyle::Plain, -1);
        case FieldValue::Kind::Sequence: {
            ConfigValue out;
            out.kind = ConfigValue::Kind::Sequence;
            out.sequence.reserve(value.sequence.size());
            for (const FieldValue& item : value.sequence) out.sequence.push_back(configValueOf(item));
            return out;
        }
        case FieldValue::Kind::Mapping: {
            ConfigValue out;
            out.kind = ConfigValue::Kind::Mapping;
            out.mapping.reserve(value.mapping.size());
            for (const auto& entry : value.mapping) out.mapping.emplace_back(entry.first, configValueOf(entry.second));
            return out;
        }
    }
    return ConfigValue();
}

}  // namespace tickink
