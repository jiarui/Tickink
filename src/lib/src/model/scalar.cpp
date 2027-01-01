#include "tickink/model/scalar.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace tickink {

namespace {

bool isDigits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool equalsAny(std::string_view text, std::string_view a, std::string_view b, std::string_view c) {
    return text == a || text == b || text == c;
}

bool isLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

bool isValidYmd(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') return false;
    if (!isDigits(text.substr(0, 4)) || !isDigits(text.substr(5, 2)) || !isDigits(text.substr(8, 2))) return false;
    const int month = (text[5] - '0') * 10 + (text[6] - '0');
    const int day = (text[8] - '0') * 10 + (text[9] - '0');
    if (month < 1 || month > 12 || day < 1) return false;
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int limit = kDays[month - 1];
    if (month == 2 && isLeapYear((text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[2] - '0') * 10 + (text[3] - '0'))) {
        limit = 29;
    }
    return day <= limit;
}

}  // namespace

ScalarType classifyScalar(std::string_view text) {
    if (parseBoolean(text)) return ScalarType::Boolean;
    if (text.empty() || equalsAny(text, "~", "null", "Null") || text == "NULL") return ScalarType::Null;
    if (const std::optional<Number> number = parseNumber(text)) {
        return number->integer ? ScalarType::Integer : ScalarType::Float;
    }
    return ScalarType::String;
}

std::optional<bool> parseBoolean(std::string_view text) {
    if (equalsAny(text, "true", "True", "TRUE")) return true;
    if (equalsAny(text, "false", "False", "FALSE")) return false;
    return std::nullopt;
}

std::optional<Number> parseNumber(std::string_view text) {
    if (text.empty()) return std::nullopt;

    bool negative = false;
    if (text.front() == '+' || text.front() == '-') {
        negative = text.front() == '-';
        text.remove_prefix(1);
    }
    if (text.empty()) return std::nullopt;

    Number out;
    const std::uint64_t kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    auto applySign = [&](std::uint64_t magnitude) -> bool {
        // -2^63 能表示，其余按绝对值比较，免得取负时溢出。
        if (magnitude > kMax + (negative ? 1u : 0u)) return false;
        if (negative) {
            out.asInteger = magnitude == kMax + 1 ? std::numeric_limits<std::int64_t>::min()
                                                  : -static_cast<std::int64_t>(magnitude);
        } else {
            out.asInteger = static_cast<std::int64_t>(magnitude);
        }
        out.asReal = static_cast<double>(out.asInteger);
        return true;
    };

    // 整段都得是数字：溢出，或者后面拖了别的字符，都不算。
    const auto parseAll = [](std::string_view digits, auto& value, auto... options) {
        const auto* first = digits.data();
        const auto* last = first + digits.size();
        const auto result = std::from_chars(first, last, value, options...);
        return result.ec == std::errc{} && result.ptr == last;
    };

    // 八进制和十六进制只有整数写法。
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        std::uint64_t magnitude = 0;
        if (!parseAll(text.substr(2), magnitude, 16) || !applySign(magnitude)) return std::nullopt;
        return out;
    }
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'o' || text[1] == 'O')) {
        std::uint64_t magnitude = 0;
        if (!parseAll(text.substr(2), magnitude, 8) || !applySign(magnitude)) return std::nullopt;
        return out;
    }

    if (text.find_first_of(".eE") == std::string_view::npos) {
        std::uint64_t magnitude = 0;
        if (!parseAll(text, magnitude) || !applySign(magnitude)) return std::nullopt;
        return out;
    }

    double real = 0.0;
    if (!parseAll(text, real, std::chars_format::general)) return std::nullopt;
    if (std::isinf(real) || std::isnan(real)) return std::nullopt;
    out.integer = false;
    out.asReal = negative ? -real : real;
    return out;
}

bool isDate(std::string_view text) {
    return isValidYmd(text);
}

bool isDatetime(std::string_view text) {
    // 2026-12-09T05:00:00Z
    if (text.size() != 20 || text[10] != 'T' || text.back() != 'Z') return false;
    if (!isValidYmd(text.substr(0, 10))) return false;
    const std::string_view time = text.substr(11);
    if (time[2] != ':' || time[5] != ':') return false;
    if (!isDigits(time.substr(0, 2)) || !isDigits(time.substr(3, 2)) || !isDigits(time.substr(6, 2))) return false;
    const int hour = (time[0] - '0') * 10 + (time[1] - '0');
    const int minute = (time[3] - '0') * 10 + (time[4] - '0');
    const int second = (time[6] - '0') * 10 + (time[7] - '0');
    return hour <= 23 && minute <= 59 && second <= 59;
}

bool isIdentifier(std::string_view text) {
    if (text.empty()) return false;
    const auto isLower = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; };
    const char first = text.front();
    if (!(first >= 'a' && first <= 'z')) return false;
    return std::all_of(text.begin(), text.end(), isLower);
}

}  // namespace tickink
