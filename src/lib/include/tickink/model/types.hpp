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
// 第十种是 judgment：值是一段文字“<判断> <对象>”，比如 undone task、uncovered hlr.source。
// 追溯里按这个判断的清单空不空算这篇文档的条件满不满足。对象指向什么只看形状，对不对要到全库的类型读齐才知道。
// 对象后面可以再跟一段作用域“in <锚点>”：清单只看和这一篇的锚点字段同值的文档，不写就是全库。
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

// judgment 字段的值说的是哪一种判断。对象是一个类型名（没做完、没通过）或一条关系“类型.字段”（其余五种）。
// 种类是封闭的七个：每种的清单由追溯里的一份算法给，界面上按种类出下拉框，所以不做解析器、不放开写法。
// unreferenced 只看有没有未作废的引用指过来；uncovered 只沿 trace: derive 看合格的持有方，两者不共用准入。
enum class Judgment : std::uint8_t { Undone, Unpassed, Uncovered, Unset, Unreferenced, Overlap, Cycle };

std::string_view judgmentName(Judgment kind);
std::optional<Judgment> parseJudgment(std::string_view name);

// 判断的对象对不上时的原因。求值和文档警告共用这一个枚举，reason 文案各有一项，新增原因时编译期逼着补齐。
enum class JudgmentProblem : std::uint8_t {
    Type,
    Field,
    Done,
    Verdict,
    Dropped,
    Derive,
    Evidence,
    Depends,
    SelfType,
    Independent,
    ScopeAnchor,
    ScopeField,
};

std::string_view judgmentProblemName(JudgmentProblem problem);

// 判断的对象在字段值里的形状：类型名，或者“类型.字段”的关系。
enum class JudgmentShape : std::uint8_t { Type, Relation };

JudgmentShape judgmentShape(Judgment kind);

// 判断的一个合法对象候选。value 是写进字段的值，label 是按界面语言排好的名字。
// scopes 是这个对象配某个持有方类型时合法的锚点字段，按字段的顺序；只在按持有方类型取候选、并且确有合法的锚点时才有。
struct JudgmentOption {
    Judgment kind = Judgment::Undone;
    std::string value;
    std::string label;
    struct Scope {
        std::string value;
        std::string label;
    };
    std::vector<Scope> scopes;
};

// 一条判断的对象：判断的种类，和它落在哪个类型（没做完、没通过）或哪条关系（其余五种）上。没做完时 field 是空的。
// scope 是作用域的锚点：持有方类型上的一个字段名，候选只留归属字段和这一篇的锚点同值的；空的是全库。
struct JudgmentTarget {
    Judgment kind = Judgment::Undone;
    std::string type;
    std::string field;
    std::string scope;
};

// 按第一个空格把一段文字切成种类和对象。形状不对时是空：没有空格、空格在两头、种类不是那七个（大小写敏感）、
// 对象不是类型名，或者不是“类型.字段”（恰好一个点，两边都是标识符）。只切一刀，不规范化、不替人改写。
// 对象后面可以再跟“ in <锚点>”一段：锚点是一个字段名，这一段至多一个。
std::optional<JudgmentTarget> parseJudgmentTarget(std::string_view text);

// 枚举字段在追溯里的角色。生命周期的取值里可以声明哪些算做完、哪些算作废；结论的取值里可以声明哪些算通过。
// 一个类型至多各有一个，位置不说明任何事。
enum class Role : std::uint8_t { None, Lifecycle, Verdict };

std::string_view roleName(Role role);
std::optional<Role> parseRole(std::string_view name);

// 一条入边能不能充当支撑（evidence 写在 ref / refs 且 trace: derive 的字段上）。
// 省略就是 any：不作废的持有方都算。settled 看持有方类型的生命周期 done 和结论 passed 角色；
// 显式写法自己列出 lifecycle / verdict 的取值。写错时 valid 是假：判断整体无效，不回落到 any。
enum class EvidenceMode : std::uint8_t { Any, Settled, Explicit };

struct Evidence {
    EvidenceMode mode = EvidenceMode::Any;
    bool valid = true;
    // 只在显式写法里：写了哪个键就约束哪个角色的字段取值；没写那个键就是不约束。
    std::optional<std::vector<std::string>> lifecycle;
    std::optional<std::vector<std::string>> verdict;
};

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
    // 阻塞这些判断是显示时由界面算的，所以写错了只是警告，不让类型失效。
    // 写在 ref / refs 上：这条关系是哪一种。不写就是有向的关系。
    std::optional<Trace> trace;
    // 显式声明的角色。没写就是 None；旧类型的隐式生命周期在加载时补上，同样写在这里。
    Role role = Role::None;
    // 写在 enum 上：哪些取值算做完。空列表也是声明（没有取值算做完），所以用 optional 区分没写。
    // 只在生命周期字段上有效。
    std::optional<std::vector<std::string>> done;
    // 写在 enum 上：哪些取值算作废。作废的文档不参与任何判断：不在进展的分母里，不算没做完，
    // 也不替谁补上覆盖。和 done 是同一种形状的声明，检查共用一份；两边列了同一个取值时整份当作没写。
    std::optional<std::vector<std::string>> dropped;
    // 写在结论字段上：哪些取值算通过。空列表也是声明（没有取值算通过）。
    std::optional<std::vector<std::string>> passed;
    // 写在 ref / refs 上：持有方的哪个字段和被指向方的哪个字段不该有一样的值。同 trace 和 done，引擎只校验
    // 它的形状、按原样送到接口上；重合的篇数是追溯读的时候现算的。
    std::optional<Independence> independent;
    int independentLine = 0;  // 'independent' 所在的行，从 1 数；报问题用
    // 写在 ref / refs 且 trace: derive 上：持有方要满足什么才算这条边能充当支撑。
    // 没写就是 any；写错时 valid 是假，判断无效，不退回 any，也不从字段上去掉（否则会悄悄放宽）。
    std::optional<Evidence> evidence;
    int evidenceLine = 0;  // 'evidence' 所在的行，从 1 数；报问题用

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
    // 显式声明的生命周期字段和结论字段。角色重复或写错时加载阶段已经把它们清掉，这里最多一个。
    const FieldDef* lifecycleField() const;
    const FieldDef* verdictField() const;
    std::string labelFor(std::string_view lang) const;
};

}  // namespace tickink
