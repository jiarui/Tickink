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

// Strings 是字符串列表（比如负责人），和 Refs 之于 Ref 的关系一样。
// 第十种是 judgment：值是一句判断，比如 all task state in done。这一篇满不满足看追溯里按这句话算出来的结果。
// 句子的形状在 model/judgment.hpp；它指的类型和字段在不在，要到全库的类型读齐才知道。
// condition 是旧类型文件里的兼容别名，读进来也是 judgment，对外一律规范成 judgment。
enum class FieldType : std::uint8_t { String, Strings, Number, Boolean, Date, Datetime, Enum, Ref, Refs, Judgment };

std::string_view fieldName(FieldType type);
std::optional<FieldType> parseFieldType(std::string_view name);

// 由引擎维护的字段：界面上只读，写入时由引擎接管。
enum class Managed : std::uint8_t { None, Created, Updated };

// 引用字段在追溯里算哪一种关系。不写就是有向的关系：引用指向上游。
// 持有方落实被指向方（任务实现需求）、持有方等被指向方（任务依赖任务）、双向不分上下游（需求互相冲突）、
// 持有方作用于被指向方（问题报告指出需求的缺陷）。最后这种的分组和不写 trace 的有向关系一样，差别只在下判断：
// 被指向的那一篇要看得到“指向它的里面还有没做完的”。
enum class Trace : std::uint8_t { Derive, Depends, Related, Affects };

std::string_view traceName(Trace trace);
std::optional<Trace> parseTrace(std::string_view name);

// 生命周期字段不用声明，加载时推出来，不看字段的位置：写了 dropped 的那个枚举字段就是；没人写 dropped 时是
// 唯一写了 done 的那个；done 也没人写时是类型里仅有的那个枚举字段；好几个枚举字段又都没写时没有。
// 它只用来认“这一篇的状态”：行上带它、首页按它分布、矩阵默认按它着色。一个类型至多一个。
enum class Role : std::uint8_t { None, Lifecycle };

std::string_view roleName(Role role);

// 引用字段上的独立性声明：持有方的 by 字段不该和被指向方的 from 字段有一样的值，比如评审人不该是作者。
// 引擎分不出两个人是不是同一个人，只在追溯里数重合的篇数，提醒人来看。
struct Independence {
    std::string by;
    std::string from;
};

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
    // 新建时的三个提示。引擎自己不读它们，只校验、按界面语言送到接口上；怎么用由界面决定，
    // 所以写错了只是警告，不让类型失效。
    bool ask = false;                          // 新建的表单里问这个字段
    std::optional<LocalizedText> placeholder;  // 还缺值时先填上的占位值，string 字段才有
    bool focus = false;                        // 直接新建之后焦点落在这一栏；一个类型里最多一个字段写它

    // 追溯的两个声明。和上面三个提示一样，引擎自己不读它们，只校验、按原样送到接口上；进展、未覆盖、
    // 阻塞这些判断是读的时候现算的，所以写错了只是警告，不让类型失效。
    // 写在 ref / refs 上：这条关系是哪一种。不写就是有向的关系。
    std::optional<Trace> trace;
    // 写在 ref / refs 上：这条关系不分上下游，两边互相看得见，和 trace: related 说的是同一件事。
    // 同样只校验形状、按原样送到接口上，写错了只是警告、当作 false；往哪一组放是追溯读的时候现算的。
    bool symmetric = false;
    // 推导出来的生命周期字段，不是声明。没推出来就是 None。
    Role role = Role::None;
    // 写在 enum 上：哪些取值算做完。空列表也是声明（没有取值算做完），所以用 optional 区分没写。
    // 任何枚举字段都能写：各管各的进展，比如测试结果的“判定”里 pass 算做完。
    std::optional<std::vector<std::string>> done;
    // 写在 enum 上：哪些取值算作废。作废的文档不参与任何判断：不在进展的分母里，不算没做完，
    // 也不替谁补上覆盖。一个类型只能有一个枚举字段写它，写它的那个就是生命周期字段。
    // 和 done 是同一种形状的声明，检查共用一份；两边列了同一个取值时整份当作没写。
    std::optional<std::vector<std::string>> dropped;
    // 写在 ref / refs 上：持有方的哪个字段和被指向方的哪个字段不该有一样的值。同 trace 和 done，引擎只校验
    // 它的形状、按原样送到接口上；重合的篇数是追溯读的时候现算的。
    std::optional<Independence> independent;
    int independentLine = 0;  // 'independent' 所在的行，从 1 数；报问题用

    // 类型文件里引擎不解释的键，按 YAML 原值透传给界面：界面上的提示和语义声明（trace、done 这些也在内，
    // 过渡期两处都有）怎么用由界面定。值不带引号风格和行号；键后没写值的读成 null；没有扩展键时是空映射。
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
    // 推导出来的生命周期字段。加载阶段已经定下，这里最多一个。
    const FieldDef* lifecycleField() const;
    // 写了 done 的枚举字段，按声明的顺序。每个各给一份进展。
    std::vector<const FieldDef*> progressFields() const;
    std::string labelFor(std::string_view lang) const;
};

}  // namespace tickink
