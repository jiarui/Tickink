#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tickink {

// 一条判断的量词：all 是查到的每一篇都满足才算满足；any 是至少一篇满足就算。
enum class Quantifier : std::uint8_t { All, Any };

std::string_view quantifierName(Quantifier quantifier);

// 一条判断里“这一篇算不算满足”的三种形状。
enum class JudgmentShape : std::uint8_t {
    Field,     // <字段> in <取值>
    Link,      // has <字段> [where <字段> in <取值>]
    Incoming,  // has <类型>.<字段> [where <字段> in <取值>]
};

// 判断句和类型声明对不上的原因。求值和文档警告共用这一个枚举，新增原因时编译期逼着补齐文案。
enum class JudgmentProblem : std::uint8_t { Target, Values, Relation, Scope };

std::string_view judgmentProblemName(JudgmentProblem problem);

// 一条判断句：all <类型> [of <锚点>] [if] <P>。
struct JudgmentTarget {
    Quantifier quantifier = Quantifier::All;
    std::string type;       // 查谁
    std::string scope;      // of 后面的锚点：持有方类型上的一个字段名；空是全库
    JudgmentShape shape = JudgmentShape::Field;
    std::string field;      // Field 是那个枚举字段；Link 是那个引用字段；Incoming 不用
    std::string fromType;   // 只在 Incoming：对面的类型
    std::string fromField;  // 只在 Incoming：对面的引用字段
    std::string whereField; // where 的字段；空是没有 where
    std::vector<std::string> values;  // in 的取值，至少一个
    bool ifAny = false;     // 写了 if：一篇都没有算满足
};

// 切一段文字。只认单个空格分开的这几个词：两头的空格、连续的空格、制表符都会切出空的一段，不合法。
// 关键字都是小写的原样（all、any、of、if、has、where、in），类型、字段和取值都是标识符，
// 取值用逗号隔开、不留空、没有空项。形状不对时是空：不规范化、不替人改写。
std::optional<JudgmentTarget> parseJudgmentTarget(std::string_view text);

// 一篇的判断求值。met 是 true 满足、false 不满足、空是判不了。
struct JudgmentResult {
    std::optional<bool> met;
    std::size_t total = 0;  // 查了多少篇：不作废、在范围内的
    std::size_t hit = 0;    // 其中满足的篇数
    // 判不了是因为句子对不上类型声明时的那一类原因；其余判不了（没写值、切不出、锚点解析不出来）为空。
    std::optional<JudgmentProblem> problem;
};

}  // namespace tickink
