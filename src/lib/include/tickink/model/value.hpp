#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tickink {

// 标量在文件里的写法。改写一个键时沿用原来的引号风格，免得每改一次值就产生一次风格 diff。
enum class ScalarStyle : std::uint8_t { Plain, SingleQuoted, DoubleQuoted, Literal, Folded };

// 一段 YAML 解析出来的值。类型定义、集合配置和文档的 frontmatter 都先解析成它。
// 标量保留去掉引号之后的原文和它的写法，类型怎么判由读它的地方决定。
struct ConfigValue {
    using Sequence = std::vector<ConfigValue>;
    using Mapping = std::vector<std::pair<std::string, ConfigValue>>;

    enum class Kind : std::uint8_t { Null, Scalar, Sequence, Mapping };

    Kind kind = Kind::Null;
    std::string text;      // Scalar：去掉引号和转义之后的值
    ScalarStyle style = ScalarStyle::Plain;  // Scalar
    int line = -1;         // 所在的行，从 0 数；不知道时是 -1
    Sequence sequence;     // Sequence
    Mapping mapping;       // Mapping，保持文件里的顺序

    bool isScalar() const { return kind == Kind::Scalar; }
    bool isNull() const { return kind == Kind::Null; }
    bool isSequence() const { return kind == Kind::Sequence; }
    bool isMapping() const { return kind == Kind::Mapping; }
    bool isQuoted() const;

    // 没写值（key:）、~、null：读出来都等于“没有值”。
    bool isNullish() const;

    // 取标量原文；不是标量时返回空。
    std::optional<std::string_view> scalar() const;

    // 取“每一项都是标量”的序列的原文；其余情况返回空。
    std::optional<std::vector<std::string>> stringList() const;

    // 在映射里按键找第一个匹配的值。
    const ConfigValue* find(std::string_view key) const;

    static ConfigValue makeScalar(std::string text, ScalarStyle style, int line);
};

}  // namespace tickink
