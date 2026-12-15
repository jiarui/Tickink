#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace tickink {

// 严格的 UTF-8 校验：拒绝过长编码、代理区、超出 U+10FFFF 的码点和截断的序列。
bool isValidUtf8(std::string_view text);

// 文字里有没有 YAML 写不出来的字符：制表符和换行以外的 ASCII 控制字符、DEL、C1 控制字符（U+0080 到
// U+009F，U+0085 除外），以及 U+FFFE 和 U+FFFF。YAML 不让它们原样出现在文字里，也没有合规的转义写法，
// 严格的解析器读不回来，所以引擎不把它们写进文件。换行也在其中，所以它同时是“单行”的判据。
// text 要先过 isValidUtf8。
bool hasUnprintableChar(std::string_view text);

inline bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

// 只折叠 ASCII 字母的大小写。中文没有大小写，其余文字的大小写折叠要 ICU，第一版不做。
inline bool asciiEqualIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto x = static_cast<unsigned char>(a[i]);
        const auto y = static_cast<unsigned char>(b[i]);
        if (x == y) continue;
        if (std::tolower(x) != std::tolower(y)) return false;
    }
    return true;
}

// 关键字匹配：ASCII 不分大小写的子串匹配。
bool asciiContainsIgnoreCase(std::string_view text, std::string_view part);

}  // namespace tickink
