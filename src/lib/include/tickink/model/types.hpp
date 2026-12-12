#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/lang.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

enum class FieldType : std::uint8_t { String, Number, Boolean, Date, Datetime, Enum, Ref, Refs };

std::string_view fieldName(FieldType type);
std::optional<FieldType> parseFieldType(std::string_view name);

// 这种字段的值在文件里是一段文本：字符串、日期、时间、枚举取值、单个编号。
bool isTextField(FieldType type);

// 由引擎维护的字段：界面上只读，写入时由引擎接管。
enum class Managed : std::uint8_t { None, Created, Updated };

struct FieldDef {
    std::string name;
    FieldType type = FieldType::String;
    bool required = false;
    std::optional<ConfigValue> default_;  // 新建时的初值，原样保存
    std::vector<std::string> values;      // enum 的取值
    std::vector<std::pair<std::string, LocalizedText>> labels;  // enum 取值 → 显示名
    std::optional<LocalizedText> label;
    Managed managed = Managed::None;

    // 显示名。回退顺序：当前语言、英文、字段名。
    std::string labelFor(std::string_view lang) const;
    // 枚举取值的显示名。回退到取值本身。
    std::string valueLabel(std::string_view value, std::string_view lang) const;
    int valueIndex(std::string_view value) const;
};

struct TypeDef {
    std::string name;
    std::string file;  // 相对知识库根
    std::optional<LocalizedText> label;
    std::optional<std::string> bodyTemplate;
    std::optional<std::string> attachments;  // 规范化后的相对路径，不带尾斜杠
    std::vector<FieldDef> fields;
    std::vector<Issue> issues;

    // 有错误级问题的类型不能用来校验文档，引用它的集合标成“配置错误”。
    bool valid() const;
    const FieldDef* field(std::string_view name) const;
    std::string labelFor(std::string_view lang) const;
};

}  // namespace tickink
