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

// Strings 是字符串列表（比如负责人），和 Refs 之于 Ref 的关系一样。
enum class FieldType : std::uint8_t { String, Strings, Number, Boolean, Date, Datetime, Enum, Ref, Refs };

std::string_view fieldName(FieldType type);
std::optional<FieldType> parseFieldType(std::string_view name);

// 由引擎维护的字段：界面上只读，写入时由引擎接管。
enum class Managed : std::uint8_t { None, Created, Updated };

// 引用字段在追溯里算哪一种关系。不写就是有向的关系：引用指向上游。
// 持有方落实被指向方（任务实现需求）、持有方等被指向方（任务依赖任务）、双向不分上下游（需求互相冲突）。
enum class Trace : std::uint8_t { Derive, Depends, Related };

std::string_view traceName(Trace trace);
std::optional<Trace> parseTrace(std::string_view name);

struct FieldDef {
    std::string name;
    FieldType type = FieldType::String;
    bool required = false;
    std::optional<ConfigValue> default_;  // 新建时的初值，原样保存
    std::vector<std::string> values;      // enum 的取值
    std::vector<std::pair<std::string, LocalizedText>> labels;  // enum 取值 → 显示名
    std::optional<LocalizedText> label;
    Managed managed = Managed::None;
    // ref / refs 指向的类型。不写时，界面上的补全只在文档自己所在的集合里找。
    std::optional<std::string> of;
    int ofLine = 0;  // 'of' 所在的行，从 1 数；报问题用
    // 新建时的三个提示。引擎自己不读它们，只校验、按界面语言送到接口上；怎么用由界面决定，
    // 所以写错了只是警告，不让类型失效。
    bool ask = false;                          // 新建的表单里问这个字段
    std::optional<LocalizedText> placeholder;  // 还缺值时先填上的占位值，string 字段才有
    bool focus = false;                        // 直接新建之后焦点落在这一栏；一个类型里最多一个字段写它

    // 追溯的两个声明。和上面三个提示一样，引擎自己不读它们，只校验、按原样送到接口上；进展、未覆盖、
    // 阻塞这些判断是显示时由界面算的，所以写错了只是警告，不让类型失效。
    // 写在 ref / refs 上：这条关系是哪一种。不写就是有向的关系。
    std::optional<Trace> trace;
    // 写在 enum 上：哪些取值算做完。空列表也是声明（没有取值算做完），所以用 optional 区分没写。
    std::optional<std::vector<std::string>> done;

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
    std::vector<FieldDef> fields;
    std::vector<Issue> issues;

    // 有错误级问题的类型不能用来校验文档，引用它的集合标成“配置错误”。
    bool valid() const;
    const FieldDef* field(std::string_view name) const;
    std::string labelFor(std::string_view lang) const;
};

}  // namespace tickink
