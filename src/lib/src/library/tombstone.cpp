#include "tickink/library/tombstone.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace tickink {

namespace {

std::string significantDigitsForTombstone(std::string_view digits) {
    const std::size_t first = digits.find_first_not_of('0');
    return first == std::string_view::npos ? std::string("0") : std::string(digits.substr(first));
}

bool isHex16(std::string_view text) {
    if (text.size() != 16) return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

}  // namespace

std::string tombstoneFileName(std::string_view identityKey) {
    const std::size_t hash = identityKey.rfind('#');
    if (hash == std::string_view::npos) return std::string();
    std::string out(identityKey.substr(0, hash));
    out.push_back('_');
    out.append(identityKey.substr(hash + 1));
    out += ".tomb";
    return out;
}

std::string tombstoneKeyOfFile(std::string_view fileName) {
    if (fileName.size() <= 5 || fileName.substr(fileName.size() - 5) != ".tomb") return std::string();
    const std::string_view stem = fileName.substr(0, fileName.size() - 5);
    const std::size_t underscore = stem.rfind('_');
    if (underscore == std::string_view::npos || underscore == 0 || underscore + 1 >= stem.size()) return std::string();
    const std::string_view prefix = stem.substr(0, underscore);
    const std::string_view digits = stem.substr(underscore + 1);
    if (!isPrefixPart(prefix) || digits.empty()) return std::string();
    for (const char c : digits) {
        if (c < '0' || c > '9') return std::string();
    }
    return std::string(prefix) + "#" + significantDigitsForTombstone(digits);
}

std::string tombstoneContent(std::string_view rev) {
    return "rev=" + std::string(rev) + "\n";
}

std::optional<std::string> parseTombstoneContent(std::string_view text) {
    // 允许末尾有一个换行；只认 rev=<16 位十六进制> 这一种写法。
    if (!text.empty() && text.back() == '\n') text.remove_suffix(1);
    if (!text.starts_with("rev=")) return std::nullopt;
    const std::string_view rev = text.substr(4);
    if (!isHex16(rev)) return std::nullopt;
    return std::string(rev);
}

std::string prefixMarkerFile(std::string_view prefix) {
    return std::string(kTombstonePrefixesDir) + "/" + std::string(prefix) + ".tomb";
}

std::string prefixMarkerContent(bool fromFolder) {
    return fromFolder ? "folder\n" : "plain\n";
}

std::optional<bool> parsePrefixMarkerContent(std::string_view text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);
    if (text == "folder") return true;
    if (text == "plain") return false;
    return std::nullopt;
}

}  // namespace tickink
