#include "tickink/frontmatter/value.hpp"

namespace tickink {

bool ConfigValue::isQuoted() const {
    return kind == Kind::Scalar && style != ScalarStyle::Plain;
}

bool ConfigValue::isNullish() const {
    if (kind == Kind::Null) return true;
    if (kind != Kind::Scalar || style != ScalarStyle::Plain) return false;
    // YAML 1.2 核心 schema 里的空值写法。
    return text.empty() || text == "~" || text == "null" || text == "Null" || text == "NULL";
}

std::optional<std::string_view> ConfigValue::scalar() const {
    if (kind != Kind::Scalar) return std::nullopt;
    return std::string_view(text);
}

std::optional<std::vector<std::string>> ConfigValue::stringList() const {
    if (kind != Kind::Sequence) return std::nullopt;
    std::vector<std::string> out;
    out.reserve(sequence.size());
    for (const ConfigValue& item : sequence) {
        if (item.kind != Kind::Scalar) return std::nullopt;
        out.push_back(item.text);
    }
    return out;
}

std::optional<std::vector<std::string>> ConfigValue::stringItems() const {
    std::vector<std::string> out;
    if (!forEachStringItem([&](std::string_view item) {
            out.emplace_back(item);
            return true;
        })) {
        return std::nullopt;
    }
    return out;
}

const ConfigValue* ConfigValue::find(std::string_view key) const {
    if (kind != Kind::Mapping) return nullptr;
    for (const auto& entry : mapping) {
        if (entry.first == key) return &entry.second;
    }
    return nullptr;
}

ConfigValue ConfigValue::makeScalar(std::string text, ScalarStyle style, int line) {
    ConfigValue value;
    value.kind = Kind::Scalar;
    value.text = std::move(text);
    value.style = style;
    value.line = line;
    return value;
}

}  // namespace tickink
