#include "tickink/library/paths.hpp"

#include <cctype>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink {

namespace {

bool isReservedDeviceName(std::string_view name) {
    // Windows 对设备名不分大小写。
    const std::string lower = [&] {
        std::string out(name);
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }();
    if (lower == "conin$" || lower == "conout$") return true;
    if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul") return true;
    // COM1 到 COM9、LPT1 到 LPT9，后面还可以跟别的内容（COM1.txt 也是设备名）。
    const bool com = lower.size() >= 4 && lower.compare(0, 3, "com") == 0;
    const bool lpt = lower.size() >= 4 && lower.compare(0, 3, "lpt") == 0;
    if (!com && !lpt) return false;
    const char digit = lower[3];
    return digit >= '1' && digit <= '9';
}

bool isForbiddenInName(char c) {
    const auto x = static_cast<unsigned char>(c);
    return x < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '\\' || c == '|' || c == '?' || c == '*';
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

}  // namespace

bool isPortableName(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    // Windows 会悄悄去掉结尾的点和空格，带这种结尾的名字挪过去就变了。
    if (name.back() == '.' || name.back() == ' ') return false;
    for (const char c : name) {
        if (isForbiddenInName(c)) return false;
    }
    std::string_view base = name;
    const std::size_t dot = base.find('.');
    if (dot != std::string_view::npos) base = base.substr(0, dot);
    const std::string lower(base);
    return !isReservedDeviceName(lower);
}

std::optional<std::string_view> documentStem(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    // 只折 ASCII 的大小写，和判名字重名一样：非 ASCII 字母在各平台上等不等价没有定论。
    if (name.size() <= 3 || !asciiEqualIgnoreCase(name.substr(name.size() - 3), ".md")) return std::nullopt;
    return name.substr(0, name.size() - 3);
}

std::optional<std::string> normalizeConfigPath(std::string_view text) {
    if (text.empty() || text != trimmed(text)) return std::nullopt;
    if (text.front() == '/') return std::nullopt;

    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t slash = text.find('/', start);
        const std::string_view part =
            text.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (part.empty()) {
            // 结尾的一个斜杠可以接受，其余的空段不行。
            if (slash == std::string_view::npos || slash + 1 != text.size()) return std::nullopt;
            break;
        }
        if (part == ".") {
            // 去掉
        } else if (part == ".." || !isPortableName(part)) {
            return std::nullopt;
        } else {
            parts.push_back(part);
        }
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    if (parts.empty()) return std::nullopt;

    std::string out;
    for (const std::string_view part : parts) {
        if (!out.empty()) out.push_back('/');
        out.append(part);
    }
    return out;
}

bool resolveRelative(std::string_view baseDir, std::string_view target, std::string& out) {
    std::vector<std::string> parts;

    const auto push = [&](std::string_view part) {
        if (part.empty() || part == ".") return true;
        if (part == "..") {
            if (parts.empty()) return false;  // 走出了知识库根
            parts.pop_back();
            return true;
        }
        parts.emplace_back(part);
        return true;
    };

    if (target.empty()) return false;
    // 以 / 开头的相对知识库根，其余相对当前目录。
    const bool fromRoot = target.front() == '/';
    std::string_view base = fromRoot ? std::string_view() : baseDir;
    std::size_t start = 0;
    while (start <= base.size()) {
        const std::size_t slash = base.find('/', start);
        const std::string_view part =
            base.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (!part.empty() && !push(part)) return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }

    start = 0;
    while (start <= target.size()) {
        const std::size_t slash = target.find('/', start);
        const std::string_view part =
            target.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (!push(part)) return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    if (parts.empty()) return false;

    out.clear();
    for (const std::string& part : parts) {
        if (!out.empty()) out.push_back('/');
        out.append(part);
    }
    return true;
}

bool isUnderDirectory(std::string_view path, std::string_view dir) {
    if (dir.empty()) return true;
    return path == dir || (path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == '/');
}

std::vector<std::string> documentNumberLinks(std::string_view markdown) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while ((at = markdown.find("](", at)) != std::string_view::npos) {
        std::size_t begin = at + 2;
        while (begin < markdown.size() && (markdown[begin] == ' ' || markdown[begin] == '\t')) ++begin;
        std::size_t end = begin;
        if (begin < markdown.size() && markdown[begin] == '<') {
            ++begin;
            end = markdown.find('>', begin);
            if (end == std::string_view::npos) break;
        } else {
            while (end < markdown.size() && markdown[end] != ')' && markdown[end] != ' ' && markdown[end] != '\t' &&
                   markdown[end] != '\n' && markdown[end] != '\r') {
                ++end;
            }
        }
        const std::string_view target = markdown.substr(begin, end - begin);
        at = end;
        const std::size_t cut = target.find_first_of("#?");
        const std::string_view written = cut == std::string_view::npos ? target : target.substr(0, cut);
        if (written.find('/') != std::string_view::npos) continue;
        const std::optional<std::string> decoded = percentDecode(written);
        if (!decoded) continue;
        if (const std::optional<std::string_view> stem = documentStem(*decoded)) {
            if (parseDocNumber(*stem)) out.emplace_back(*stem);
        }
    }
    return out;
}

std::optional<std::string> percentDecode(std::string_view text) {
    const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            const int high = hex(text[i + 1]);
            const int low = hex(text[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>(high * 16 + low));
                i += 2;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    if (!isValidUtf8(out)) return std::nullopt;
    return out;
}

}  // namespace tickink
