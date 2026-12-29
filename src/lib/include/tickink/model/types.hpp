#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/lang.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

// 九种字段类型。Strings 是字符串列表（比如负责人），和 Refs 之于 Ref 的关系一样。
// 引擎只认结构：哪种类型、值合不合形状、引用解析到哪一篇。一个字段在业务上算什么（状态、来源、做完没做完）
// 由类型文件里的声明交给界面解释，引擎原样透传，见下面的 extensions。
enum class FieldType : std::uint8_t { String, Strings, Number, Boolean, Date, Datetime, Enum, Ref, Refs };

std::string_view fieldName(FieldType type);
std::optional<FieldType> parseFieldType(std::string_view name);

// 由引擎维护的字段：界面上只读，写入时由引擎接管。
enum class Managed : std::uint8_t { None, Created, Updated };

struct FieldDef {
    std::string name;
    FieldType type = FieldType::String;
    bool required = false;
    std::optional<FieldValue> default_;  // 新建时的初值，原样保存
    std::vector<std::string> values;      // enum 的取值
    std::vector<std::pair<std::string, LocalizedText>> labels;  // enum 取值 → 显示名
    std::optional<LocalizedText> label;
    Managed managed = Managed::None;
    // ref / refs 指向的类型，可以有好几个（空的是没写）。没写时，界面上的补全只在文档自己所在的集合里找，
    // 追溯也只认它。只写一个类型时文件里可以不写成列表。
    std::vector<std::string> of;
    int ofLine = 0;  // 'of' 所在的行，从 1 数；报问题用
    // 写在 ref / refs 上：这条关系不分上下游，两边互相看得见。引擎只校验形状，按原样送到接口上；
    // 写错了只是警告、当作 false。往哪一组放是追溯读的时候按它现算的。
    bool symmetric = false;

    // 类型文件里引擎不解释的键，按 YAML 原值透传给界面：界面上的提示和语义声明（semantics、trace、done 这些）
    // 怎么用由界面定，写错了引擎也不知道。值不带引号风格和行号；键后没写值的读成 null；没有扩展键时是空映射。
    FieldValue extensions;
    std::map<std::string, int> extensionLines;  // extensions 里每个键所在的行，从 1 数；语义报问题要落到那一行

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
    // 类型声明的小节，每个是一个二级标题。编辑器给它们各留一栏，写了内容才写进正文；引擎自己不用它。
    std::vector<std::string> sections;
    std::optional<std::string> attachments;  // 规范化后的相对路径，不带尾斜杠
    // 一级键里引擎不解释的（semantics 这类声明），和字段上的 extensions 同一个待遇：原样透传并带着行号。
    FieldValue extensions;
    std::map<std::string, int> extensionLines;
    std::vector<FieldDef> fields;
    std::vector<Issue> issues;

    // 有错误级问题的类型不能用来校验文档，引用它的集合标成“配置错误”。
    bool valid() const;
    const FieldDef* field(std::string_view name) const;
    std::string labelFor(std::string_view lang) const;
};

}  // namespace tickink
