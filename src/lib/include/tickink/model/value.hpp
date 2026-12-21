#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tickink {

// 库边界上的值：文档字段、类型默认值和视图配置用它。不带文件里的引号风格和行号，
// 标量的语义种类直接写出来，调用方不用再按 YAML 规则猜。
struct FieldValue {
    using Sequence = std::vector<FieldValue>;
    using Mapping = std::vector<std::pair<std::string, FieldValue>>;

    enum class Kind : std::uint8_t { Null, String, Number, Boolean, Sequence, Mapping };

    Kind kind = Kind::Null;
    std::string text;          // String 的原文；Number 和 Boolean 的文本形式
    Sequence sequence;         // Sequence
    Mapping mapping;           // Mapping，保持顺序

    bool isNull() const { return kind == Kind::Null; }
    bool isScalar() const { return kind == Kind::String || kind == Kind::Number || kind == Kind::Boolean; }
    bool isSequence() const { return kind == Kind::Sequence; }
    bool isMapping() const { return kind == Kind::Mapping; }

    // 在映射里按键找第一个匹配的值。
    const FieldValue* find(std::string_view key) const;

    static FieldValue makeString(std::string text);
    static FieldValue makeNumber(std::string text);
    static FieldValue makeBoolean(bool value);
    static FieldValue makeSequence(Sequence items);
    static FieldValue makeMapping(Mapping entries);
};

}  // namespace tickink
