#include "tickink/model/document.hpp"

#include <algorithm>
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

}  // namespace

std::optional<DocNumber> parseDocNumber(std::string_view text) {
    const std::size_t dash = text.find('-');
    if (dash == std::string_view::npos) return std::nullopt;

    const std::string_view prefix = text.substr(0, dash);
    const std::string_view digits = text.substr(dash + 1);
    if (prefix.empty() || prefix.size() > 4) return std::nullopt;
    if (digits.size() < 4) return std::nullopt;

    const auto isUpper = [](char c) { return c >= 'A' && c <= 'Z'; };
    const auto isUpperOrDigit = [isUpper](char c) { return isUpper(c) || (c >= '0' && c <= '9'); };
    const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };

    if (!isUpper(prefix.front())) return std::nullopt;
    if (!std::all_of(prefix.begin(), prefix.end(), isUpperOrDigit)) return std::nullopt;
    if (!std::all_of(digits.begin(), digits.end(), isDigit)) return std::nullopt;

    return DocNumber{std::string(prefix), std::string(digits)};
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

}  // namespace tickink
