#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tickink {

// 按 YAML 1.2 核心 schema 给不加引号的标量分类。
enum class ScalarType : std::uint8_t { Null, Boolean, Integer, Float, String };
ScalarType classifyScalar(std::string_view text);

// 只有 true/false 的几种大小写写法算布尔。yes、no、on、off 是 YAML 1.1 的写法，这里不算。
std::optional<bool> parseBoolean(std::string_view text);

struct Number {
    bool integer = true;
    std::int64_t asInteger = 0;
    double asReal = 0.0;
};
// 十进制整数或小数（可带指数），另接受 0x 十六进制和 0o 八进制。不是数字时返回空。
std::optional<Number> parseNumber(std::string_view text);

// YYYY-MM-DD，而且是一个真实存在的日期。
bool isDate(std::string_view text);
// YYYY-MM-DDTHH:MM:SSZ，UTC。
bool isDatetime(std::string_view text);

// 文件标识符：小写字母开头，其余是小写字母、数字、下划线。
bool isIdentifier(std::string_view text);

}  // namespace tickink
