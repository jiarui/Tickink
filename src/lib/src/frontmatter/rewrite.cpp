#include "tickink/frontmatter/rewrite.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstddef>
#include <string>
#include <vector>

#include "tickink/model/scalar.hpp"

namespace tickink::frontmatter {

namespace {

bool isControlChar(char c) {
    const auto value = static_cast<unsigned char>(c);
    return value < 0x20 || value == 0x7F;
}

bool hasControlChar(std::string_view text) {
    return std::any_of(text.begin(), text.end(), isControlChar);
}

// 字面块里放不下的字符：换行以外的控制字符。YAML 不让它们原样出现在文字里，行首的制表符还会被当成缩进。
bool hasControlCharExceptNewline(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return c != '\n' && isControlChar(c); });
}

bool equalsIgnoreCase(std::string_view text, std::string_view word) {
    if (text.size() != word.size()) return false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[i]);
        const auto b = static_cast<unsigned char>(word[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

// YAML 1.1 的布尔写法。yaml-cpp 用 1.1 的一套读，不引起来就会被读成布尔。
bool looksLikeLegacyBoolean(std::string_view text) {
    return equalsIgnoreCase(text, "yes") || equalsIgnoreCase(text, "no") || equalsIgnoreCase(text, "on") ||
           equalsIgnoreCase(text, "off") || equalsIgnoreCase(text, "y") || equalsIgnoreCase(text, "n");
}

// 不加引号会被读成别的东西，或者根本不合语法。
bool needsQuote(std::string_view text) {
    if (text.empty()) return true;
    if (classifyScalar(text) != ScalarType::String) return true;
    if (looksLikeLegacyBoolean(text)) return true;
    if (text.front() == ' ' || text.front() == '\t' || text.back() == ' ' || text.back() == '\t') return true;
    if (hasControlChar(text)) return true;

    // 这些字符在裸标量的第一个位置上是 YAML 的指示符。
    constexpr std::string_view kIndicators = "#&*!|>'\"%@`,[]{}";
    if (kIndicators.find(text.front()) != std::string_view::npos) return true;
    // - ? : 只有单独出现或者后面跟空格时才是指示符：-foo 是合法裸值。
    if ((text.front() == '-' || text.front() == '?' || text.front() == ':') &&
        (text.size() == 1 || text[1] == ' ' || text[1] == '\t')) {
        return true;
    }
    // 流式集合（[a, b]、{k: v}）里，逗号和括号在任何位置都是结构：
    // "T-0002,T-0003" 不加引号会被读成两项，读到 ] 或 } 时还会直接把文件写坏。
    if (text.find_first_of(",[]{}") != std::string_view::npos) return true;
    if (text.back() == ':') return true;
    if (text.find(": ") != std::string_view::npos) return true;
    if (text.find(" #") != std::string_view::npos) return true;
    return false;
}

void appendHexByte(std::string& out, unsigned char value) {
    static const char* kHex = "0123456789ABCDEF";
    out += "\\x";
    out.push_back(kHex[value >> 4]);
    out.push_back(kHex[value & 0x0F]);
}

std::string quoteDouble(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (isControlChar(c)) {
                    appendHexByte(out, static_cast<unsigned char>(c));
                } else {
                    out.push_back(c);
                }
        }
    }
    out.push_back('"');
    return out;
}

std::string quoteSingle(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('\'');
    for (const char c : text) {
        if (c == '\'') {
            out += "''";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}

bool isQuotedStyle(ScalarStyle style) {
    return style == ScalarStyle::SingleQuoted || style == ScalarStyle::DoubleQuoted;
}

// 原值用的是哪种引号，改写就用哪种。原值没有引号（或者原来是块标量）时不强加引号。
ScalarStyle preferredStyle(const ConfigValue& value) {
    if (value.kind == ConfigValue::Kind::Scalar && isQuotedStyle(value.style)) return value.style;
    return ScalarStyle::Plain;
}

// 列表项和映射值必须写在一行里，多行内容只能转义。
std::string encodeInline(const ConfigValue& value) {
    switch (value.kind) {
        case ConfigValue::Kind::Null: return "null";
        case ConfigValue::Kind::Sequence: {
            std::string out = "[";
            for (std::size_t i = 0; i < value.sequence.size(); ++i) {
                if (i > 0) out += ", ";
                out += encodeInline(value.sequence[i]);
            }
            out += "]";
            return out;
        }
        case ConfigValue::Kind::Mapping: {
            std::string out = "{";
            for (std::size_t i = 0; i < value.mapping.size(); ++i) {
                if (i > 0) out += ", ";
                out += encodeScalar(value.mapping[i].first, ScalarStyle::Plain);
                out += ": ";
                out += encodeInline(value.mapping[i].second);
            }
            out += "}";
            return out;
        }
        case ConfigValue::Kind::Scalar: break;
    }
    return encodeScalar(value.text, ScalarStyle::Plain);
}

// 第一个非空行是不是以空白开头。是的话，YAML 自动判定缩进会把它前面的空格也算进去，
// 后面缩进更浅的行就成了“缩进不足”，必须显式写出缩进指示符。
bool firstLineStartsBlank(std::string_view text) {
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t newline = text.find('\n', start);
        const std::size_t end = newline == std::string_view::npos ? text.size() : newline;
        const std::string_view line = text.substr(start, end - start);
        if (line.find_first_not_of(" \t") != std::string_view::npos) {
            return line.front() == ' ' || line.front() == '\t';
        }
        if (newline == std::string_view::npos) break;
        start = newline + 1;
    }
    return false;
}

// 多行字符串写成字面块。结尾没有换行用 |-，恰好一个换行用 |（clip），更多就用 |+：
// 三种写法都能精确还原原值，结尾的空行不会被 chomping 吃掉。
// 每行前面两个空格；首行自己以空白开头时补一个缩进指示符 2。
std::string literalBlock(std::string_view text) {
    std::string out = "|";
    if (text.ends_with("\n\n")) {
        out.push_back('+');
    } else if (!text.ends_with('\n')) {
        out.push_back('-');
    }
    if (firstLineStartsBlank(text)) out.push_back('2');
    std::size_t start = 0;
    while (true) {
        out.push_back('\n');
        const std::size_t newline = text.find('\n', start);
        if (newline == std::string_view::npos) {
            if (start < text.size()) {
                out += "  ";
                out.append(text.substr(start));
            } else if (!out.empty() && out.back() == '\n') {
                // 值本身以换行结尾：最后一行的行尾由调用处补，不在这里重复。
                out.pop_back();
            }
            return out;
        }
        if (newline > start) {
            out += "  ";
            out.append(text.substr(start, newline - start));
        }
        start = newline + 1;
    }
}

std::string inlineValue(const ConfigValue& value, const std::string& eol, ScalarStyle preferred) {
    std::string encoded = encodeValue(value, preferred);
    if (eol == "\n") return encoded;
    // 单行的编码结果里没有换行符；只有多行块需要换成文件的行尾。
    std::string out;
    out.reserve(encoded.size() + 8);
    for (const char c : encoded) {
        if (c == '\n') {
            out += eol;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

std::string encodeScalar(std::string_view text, ScalarStyle preferred) {
    // 原值带引号就继续带引号：值变了，风格不变，diff 只有一个词。
    if (!isQuotedStyle(preferred) && !needsQuote(text)) return std::string(text);
    if (preferred == ScalarStyle::SingleQuoted && !hasControlChar(text)) return quoteSingle(text);
    return quoteDouble(text);
}

std::string encodeValue(const ConfigValue& value, ScalarStyle preferred) {
    switch (value.kind) {
        case ConfigValue::Kind::Null: return "null";
        case ConfigValue::Kind::Sequence:
        case ConfigValue::Kind::Mapping: return encodeInline(value);
        case ConfigValue::Kind::Scalar: break;
    }

    // 多行写成字面块；结尾的换行有多少就留多少，写出来再读回来是同一个值。
    // 带控制字符的值不行：原样写进字面块，引擎自己读得回来，严格的解析器会拒绝整个文件。这时退回单行的写法，
    // 控制字符写成转义。
    const std::string_view text = value.text;
    if (text.find('\n') == std::string_view::npos || hasControlCharExceptNewline(text)) {
        return encodeScalar(text, preferred);
    }
    return literalBlock(text);
}

namespace {

// 这一层值要不要展开成块：不空的映射，或者每一项都是映射的列表。
bool spreads(const ConfigValue& value) {
    if (value.kind == ConfigValue::Kind::Mapping) return !value.mapping.empty();
    if (value.kind != ConfigValue::Kind::Sequence || value.sequence.empty()) return false;
    return std::all_of(value.sequence.begin(), value.sequence.end(),
                       [](const ConfigValue& item) { return item.kind == ConfigValue::Kind::Mapping; });
}

// 字面块在块式写法里的缩进跟着所在的层数走：literalBlock 的两格只对顶层成立。
std::string blockScalar(std::string_view text, std::size_t indent) {
    std::string out = "|";
    if (text.ends_with("\n\n")) out.push_back('+');
    else if (!text.ends_with('\n')) out.push_back('-');
    if (firstLineStartsBlank(text)) out.push_back('2');
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        const std::string_view line = text.substr(start, newline == std::string_view::npos ? std::string_view::npos : newline - start);
        out.push_back('\n');
        out.append(indent, ' ');
        out += line;
        if (newline == std::string_view::npos) break;
        start = newline + 1;
    }
    return out;
}

// 块里一个不展开的值：多行文字写字面块，别的写在行内。
std::string inlineValue(const ConfigValue& value, std::size_t indent) {
    if (value.kind == ConfigValue::Kind::Scalar && value.text.find('\n') != std::string::npos &&
        !hasControlCharExceptNewline(value.text)) {
        return blockScalar(value.text, indent);
    }
    return encodeValue(value, ScalarStyle::Plain);
}

}  // namespace

std::string encodeBlock(const ConfigValue& value, std::size_t indent) {
    // 只展开两层：顶层和它里面要展开的那一层。再往里的写在行内，和种子文件的写法一致。
    if (value.kind == ConfigValue::Kind::Sequence) {
        // 映射列表：第一项写在“- ”后面，其余的缩进两格接着写。
        std::string out;
        for (const ConfigValue& item : value.sequence) {
            for (std::size_t i = 0; i < item.mapping.size(); ++i) {
                out.append(indent, ' ');
                out += i == 0 ? "- " : "  ";
                out += encodeScalar(item.mapping[i].first, ScalarStyle::Plain);
                out += ": ";
                out += inlineValue(item.mapping[i].second, indent + 4);
                out.push_back('\n');
            }
        }
        return out;
    }
    if (value.kind != ConfigValue::Kind::Mapping) return encodeValue(value, ScalarStyle::Plain);

    std::string out;
    for (const auto& [key, item] : value.mapping) {
        out.append(indent, ' ');
        out += encodeScalar(key, ScalarStyle::Plain);
        if (spreads(item)) {
            out += ":\n";
            out += encodeBlock(item, indent + 2);
            continue;
        }
        out += ": ";
        out += inlineValue(item, indent + 2);
        out.push_back('\n');
    }
    return out;
}

bool sameValue(const ConfigValue& a, const ConfigValue& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case ConfigValue::Kind::Null: return true;
        case ConfigValue::Kind::Scalar: return a.text == b.text;
        case ConfigValue::Kind::Sequence: {
            if (a.sequence.size() != b.sequence.size()) return false;
            for (std::size_t i = 0; i < a.sequence.size(); ++i) {
                if (!sameValue(a.sequence[i], b.sequence[i])) return false;
            }
            return true;
        }
        case ConfigValue::Kind::Mapping: {
            if (a.mapping.size() != b.mapping.size()) return false;
            for (std::size_t i = 0; i < a.mapping.size(); ++i) {
                if (a.mapping[i].first != b.mapping[i].first) return false;
                if (!sameValue(a.mapping[i].second, b.mapping[i].second)) return false;
            }
            return true;
        }
    }
    return false;
}

Edited rewrite(std::string_view text, const Parsed& parsed, const std::vector<Change>& changes) {
    const Split& split = parsed.split;
    assert(split.ok);
    assert(!parsed.broken());

    Edited out;
    out.text.assign(text);
    if (!split.ok || parsed.broken()) return out;

    const std::size_t begin = split.contentStart;
    const std::size_t end = split.contentEnd;
    const std::string eol = split.crlf ? "\r\n" : "\n";

    // 行索引：每一行在全文里的起点。和解析器用的行号一致（按 \n 切，\r 归到行尾）。
    std::vector<std::size_t> starts{begin};
    for (std::size_t i = begin; i < end; ++i) {
        if (text[i] == '\n') starts.push_back(i + 1);
    }
    std::size_t lineCount = begin == end ? 0 : starts.size();
    if (lineCount > 0 && text[end - 1] == '\n') --lineCount;
    const auto offsetOf = [&](int line) { return static_cast<std::size_t>(line) >= lineCount ? end : starts[static_cast<std::size_t>(line)]; };

    struct Edit {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };

    std::vector<Edit> edits;
    std::vector<std::string> insertions;
    std::vector<std::string_view> seen;

    for (const Change& change : changes) {
        if (change.key.empty() || change.key.find(':') != std::string::npos) {
            assert(false && "a key must be non-empty and must not contain a colon");
            continue;
        }
        assert(std::find(seen.begin(), seen.end(), change.key) == seen.end() && "duplicate key in changes");
        seen.push_back(change.key);

        const KeyBlock* block = parsed.find(change.key);
        if (block == nullptr) {
            if (change.value) insertions.push_back(change.key + ": " + inlineValue(*change.value, eol, ScalarStyle::Plain) + eol);
            continue;
        }
        // 值没变就不碰这个块：引号风格、行内注释、块标量都原样留着。
        if (change.value && sameValue(block->value, *change.value)) continue;

        Edit edit;
        // 改值从键所在的行开始：紧贴在键上方的空行和注释行原样留着，想保住注释就写在键的上一行，
        // 就是因为写在那里能保住。删键才连它们一起删，免得留下双份空行。
        edit.begin = offsetOf(change.value ? block->keyLine : block->firstLine);
        edit.end = offsetOf(block->lastLine);
        if (change.value) {
            edit.text = change.key + ": " + inlineValue(*change.value, eol, preferredStyle(block->value)) + eol;
        }
        edits.push_back(std::move(edit));
    }

    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.begin < b.begin; });
    for (std::size_t i = 1; i < edits.size(); ++i) assert(edits[i].begin >= edits[i - 1].end);

    std::string result;
    result.reserve(text.size() + 64);
    result.append(text.substr(0, begin));
    std::size_t cursor = begin;
    for (const Edit& edit : edits) {
        if (edit.begin > cursor) result.append(text.substr(cursor, edit.begin - cursor));
        result.append(edit.text);
        cursor = edit.end;
    }
    if (end > cursor) result.append(text.substr(cursor, end - cursor));
    for (const std::string& line : insertions) result.append(line);
    result.append(text.substr(end));

    out.changed = !edits.empty() || !insertions.empty();
    out.text = std::move(result);
    return out;
}

}  // namespace tickink::frontmatter
