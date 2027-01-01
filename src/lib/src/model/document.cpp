#include "tickink/model/document.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace tickink {

namespace {

int compareNumeric(std::string_view a, std::string_view b) {
    // 去掉前导零之后先比位数，再逐位比较，避免转成整数时溢出。
    const std::size_t za = a.find_first_not_of('0');
    const std::size_t zb = b.find_first_not_of('0');
    const std::string_view va = za == std::string_view::npos ? std::string_view() : a.substr(za);
    const std::string_view vb = zb == std::string_view::npos ? std::string_view() : b.substr(zb);
    if (va.size() != vb.size()) return va.size() < vb.size() ? -1 : 1;
    if (va == vb) return 0;
    return va < vb ? -1 : 1;
}

int compareStrings(std::string_view a, std::string_view b) {
    // 合法的 UTF-8 按字节比较就是按码位比较。
    return a == b ? 0 : (a < b ? -1 : 1);
}

bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isUpperOrDigit(char c) { return isUpper(c) || isDigit(c); }

}  // namespace

bool isPrefixPart(std::string_view text) {
    if (text.empty() || !isUpper(text.front())) return false;
    bool afterHyphen = false;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '-') {
            // 连字符不连续。结尾的连字符在这里也挡住了：循环走完它还挂着就不合法。
            if (afterHyphen) return false;
            afterHyphen = true;
            continue;
        }
        if (!isUpperOrDigit(c)) return false;
        afterHyphen = false;
    }
    return !afterHyphen;
}

std::optional<DocNumber> parseDocNumber(std::string_view text) {
    // 最后一个连字符是前缀部分和序号的分界。前缀自己带连字符也没有歧义：它不许以连字符结尾。
    const std::size_t dash = text.rfind('-');
    if (dash == std::string_view::npos) return std::nullopt;

    const std::string_view prefix = text.substr(0, dash);
    const std::string_view digits = text.substr(dash + 1);
    if (digits.empty() || !std::all_of(digits.begin(), digits.end(), isDigit)) return std::nullopt;
    if (!isPrefixPart(prefix)) return std::nullopt;

    return DocNumber{std::string(prefix), std::string(digits)};
}

std::string significantDigits(const DocNumber& number) {
    const std::size_t first = number.digits.find_first_not_of('0');
    return first == std::string::npos ? std::string("0") : number.digits.substr(first);
}

std::string numberKey(const DocNumber& number) {
    // 前缀里不会有 #，拿它当分界。
    return number.prefix + '#' + significantDigits(number);
}

bool isPathDocId(std::string_view id) {
    return !id.empty() && id.front() == '~';
}

std::string pathDocId(std::string_view relPath) {
    std::string id;
    id.reserve(relPath.size() + 1);
    id.push_back('~');
    id.append(relPath);
    return id;
}

int compareDocIds(std::string_view a, std::string_view b) {
    const std::optional<DocNumber> na = parseDocNumber(a);
    const std::optional<DocNumber> nb = parseDocNumber(b);

    if (na && nb) {
        if (int c = compareStrings(na->prefix, nb->prefix)) return c;
        return compareNumeric(na->digits, nb->digits);
    }
    if (na) return -1;
    if (nb) return 1;
    return compareStrings(a, b);
}

std::string docIdOrderKey(std::string_view id) {
    std::string out;
    const std::optional<DocNumber> number = parseDocNumber(id);
    if (!number) {
        // 不是编号的排在所有编号之后，彼此按码位：\x02 比下面编号用的 \x01 大。
        out.push_back('\x02');
        out.append(id);
        return out;
    }
    // 前缀后面跟一个 \0：前缀只由大写字母、数字和连字符组成，\0 比它们都小，短前缀排在长前缀前面，
    // 和直接比较前缀的结果一样。序号去掉前导零之后先比位数再逐位比：位数写成八字节大端放在前面，
    // 任意长度的序号都不会把长度截断。
    const std::string digits = significantDigits(*number);
    const std::uint64_t length = digits.size();
    out.push_back('\x01');
    out.append(number->prefix);
    out.push_back('\0');
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<char>((length >> shift) & 0xff));
    }
    out.append(digits);
    return out;
}

}  // namespace tickink
