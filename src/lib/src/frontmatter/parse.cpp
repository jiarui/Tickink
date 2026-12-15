#include "tickink/frontmatter/document.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"

#include <yaml-cpp/eventhandler.h>
#include <yaml-cpp/exceptions.h>
#include <yaml-cpp/mark.h>
#include <yaml-cpp/parser.h>

namespace tickink::frontmatter {

namespace {

constexpr std::string_view kBom = "\xEF\xBB\xBF";

// 别名拷贝出来的节点总数上限。别名是被引用节点的一份拷贝，别名每嵌套一层，拷贝出来的节点数乘一次，
// 不封顶的话一个十几行的文件就能让一次解析占满内存。正常的 frontmatter 里别名至多引用一两次，离这个数很远。
constexpr std::size_t kMaxAliasNodes = 10000;

bool isOnlySpaces(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) { return c == ' ' || c == '\t'; });
}

// 去掉三个分隔符之后只剩空白，才算一行分隔线。
bool isOpenDelimiter(std::string_view line) {
    if (line.substr(0, 3) != "---") return false;
    return isOnlySpaces(line.substr(3));
}

bool isCloseDelimiter(std::string_view line) {
    // 读取时也接受 ... 结尾。
    const std::string_view mark = line.substr(0, 3);
    if (mark != "---" && mark != "...") return false;
    return isOnlySpaces(line.substr(3));
}

// 一个顶层键和它的值。两条解析路径产出的都是它，键块的切分在后面统一做。
struct Entry {
    std::string key;
    int keyLine = 0;  // 键所在的行，相对 frontmatter 的第一行，从 0 数
    ConfigValue value;
};

// 盯着 YAML 的事件流把值装成 ConfigValue，同时记下顶层键所在的行。
// 用事件流而不是 Load()，是因为 Load() 查找重复键时返回第一个值，只有事件流会把重复的键逐个报出来。
class Builder final : public YAML::EventHandler {
public:
    Builder(const std::string& text, const std::string& file, int firstLine, std::vector<Issue>& issues)
        : text_(text), file_(file), firstLine_(firstLine), issues_(issues) {}

    void OnDocumentStart(const YAML::Mark&) override { sawDocument_ = true; }
    void OnDocumentEnd() override {}

    void OnNull(const YAML::Mark& mark, YAML::anchor_t) override {
        ConfigValue value;
        value.kind = ConfigValue::Kind::Null;
        value.line = mark.line;
        attach(std::move(value), 1);
    }

    void OnAlias(const YAML::Mark& mark, YAML::anchor_t anchor) override {
        const auto anchored = anchors_.find(anchor);
        const std::size_t count = anchored != anchors_.end() ? anchored->second.nodes : 1;
        const bool over = aliasNodes_ + count > kMaxAliasNodes;
        if (over && !aliasOverflow_) {
            issues_.push_back(Issue::error(issue_code::kDocFrontmatterBroken, file_,
                                           Issue::toLine(mark.line + firstLine_),
                                           "aliases expand to more than " + std::to_string(kMaxAliasNodes) + " nodes"));
            aliasOverflow_ = true;
        }

        // 认不出的锚点（比如指向自己所在的节点）和超限的一样当没有值。
        const bool copy = anchored != anchors_.end() && !over;
        ConfigValue value;
        if (copy) {
            aliasNodes_ += count;
            value = anchored->second.value;
        }
        value.line = mark.line;
        attach(std::move(value), copy ? count : 1);
    }

    void OnScalar(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                  const std::string& value) override {
        checkTag(tag, mark.line);
        ConfigValue node = ConfigValue::makeScalar(value, styleAt(mark.pos, tag), mark.line);
        if (anchor != 0) anchors_[anchor] = Anchored{node, 1};
        attach(std::move(node), 1);
    }

    void OnSequenceStart(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                         YAML::EmitterStyle::value style) override {
        checkTag(tag, mark.line);
        open(mark, anchor, style, ConfigValue::Kind::Sequence);
    }
    void OnSequenceEnd() override { close(); }

    void OnMapStart(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                    YAML::EmitterStyle::value style) override {
        checkTag(tag, mark.line);
        open(mark, anchor, style, ConfigValue::Kind::Mapping);
    }
    void OnMapEnd() override { close(); }

    bool sawDocument() const { return sawDocument_; }

    // 根节点必须是块写法的映射：每个顶层键各占一行，键块才切得开。
    bool hasMapRoot() const { return rootIsMap_; }
    bool rootIsBlockMap() const { return rootIsMap_ && rootIsBlock_; }
    bool hasNonStringKey() const { return hasNonStringKey_; }

    std::vector<Entry> takeEntries() { return std::move(entries_); }

private:
    struct Frame {
        ConfigValue node;
        bool isMap = false;
        YAML::anchor_t anchor = 0;
        // 这个节点连它的子节点一共多少个，别名拷贝出来的也算。带锚点的节点被别名引用时，要拷贝的就是这么多。
        std::size_t nodes = 1;
        std::string pendingKey;
        int pendingKeyLine = 0;
        bool hasPendingKey = false;
    };

    // 一个带锚点的节点，和它连子节点一共多少个。
    struct Anchored {
        ConfigValue value;
        std::size_t nodes = 1;
    };

    void open(const YAML::Mark& mark, YAML::anchor_t anchor, YAML::EmitterStyle::value style,
              ConfigValue::Kind kind) {
        if (stack_.empty()) {
            rootIsMap_ = kind == ConfigValue::Kind::Mapping;
            rootIsBlock_ = style != YAML::EmitterStyle::Flow;
        }
        Frame frame;
        frame.node.kind = kind;
        frame.node.line = mark.line;
        frame.isMap = kind == ConfigValue::Kind::Mapping;
        frame.anchor = anchor;
        stack_.push_back(std::move(frame));
    }

    void close() {
        if (stack_.empty()) return;
        Frame frame = std::move(stack_.back());
        stack_.pop_back();
        if (frame.anchor != 0) anchors_[frame.anchor] = Anchored{frame.node, frame.nodes};
        attach(std::move(frame.node), frame.nodes);
    }

    // 一个完整的节点装到它的父节点里；在映射里，键和值一前一后成对到来。nodes 是它连子节点的个数。
    void attach(ConfigValue&& node, std::size_t nodes) {
        if (stack_.empty()) return;
        Frame& top = stack_.back();
        top.nodes += nodes;
        if (!top.isMap) {
            top.node.sequence.push_back(std::move(node));
            return;
        }
        if (!top.hasPendingKey) {
            // 这是键。键只能是标量。
            if (node.kind != ConfigValue::Kind::Scalar) hasNonStringKey_ = true;
            top.pendingKey = node.kind == ConfigValue::Kind::Scalar ? node.text : std::string();
            top.pendingKeyLine = node.line;
            top.hasPendingKey = true;
            return;
        }
        // 这是值。空值的位置落在下一个记号上，块序列和块映射从下一行才开始：
        // 行号一律报到键所在的行，用户是看着键找问题的。
        if (node.line != top.pendingKeyLine) node.line = top.pendingKeyLine;
        if (stack_.size() == 1) {
            entries_.push_back(Entry{top.pendingKey, top.pendingKeyLine, std::move(node)});
        } else {
            top.node.mapping.emplace_back(std::move(top.pendingKey), std::move(node));
        }
        top.hasPendingKey = false;
        top.pendingKey.clear();
    }

    void checkTag(const std::string& tag, int line) const {
        if (tag.empty() || tag == "?" || tag == "!") return;
        // 标准的 YAML tag 里只放行不改变节点形状的几种，其余都算自定义 tag。
        static const std::string_view kPrefix = "tag:yaml.org,2002:";
        static const std::string_view kAllowed[] = {"str", "int", "float", "bool", "null", "timestamp", "binary"};
        const std::string_view view(tag);
        if (view.substr(0, kPrefix.size()) == kPrefix) {
            const std::string_view name = view.substr(kPrefix.size());
            if (std::find(std::begin(kAllowed), std::end(kAllowed), name) != std::end(kAllowed)) return;
        }
        issues_.push_back(Issue::error(issue_code::kDocYamlTag, file_, Issue::toLine(line + firstLine_),
                                       "custom YAML tags are not allowed: " + tag));
    }

    // 解析器给不带引号的值标 "?"，其余标 "!"。单引号还是双引号要看原文的第一个字符。
    ScalarStyle styleAt(std::size_t pos, const std::string& tag) const {
        if (tag == "?") return ScalarStyle::Plain;
        // 带锚点或显式 tag 的值，标量本身写在属性之后。
        while (pos < text_.size() && (text_[pos] == '&' || text_[pos] == '!')) {
            while (pos < text_.size() && text_[pos] != ' ' && text_[pos] != '\t' && text_[pos] != '\n') ++pos;
            while (pos < text_.size() && (text_[pos] == ' ' || text_[pos] == '\t')) ++pos;
        }
        if (pos >= text_.size()) return ScalarStyle::DoubleQuoted;
        switch (text_[pos]) {
            case '\'': return ScalarStyle::SingleQuoted;
            case '"': return ScalarStyle::DoubleQuoted;
            case '|': return ScalarStyle::Literal;
            case '>': return ScalarStyle::Folded;
            // 读不出来时按双引号算：写回去时用双引号，一定合法。
            default: return ScalarStyle::DoubleQuoted;
        }
    }

    const std::string& text_;
    std::string file_;
    int firstLine_;
    std::vector<Issue>& issues_;

    std::vector<Frame> stack_;
    std::vector<Entry> entries_;
    std::unordered_map<YAML::anchor_t, Anchored> anchors_;
    std::size_t aliasNodes_ = 0;   // 到目前为止别名一共拷贝了多少个节点
    bool aliasOverflow_ = false;   // 超限已经报过一次，后面的别名不再各报一条
    bool sawDocument_ = false;
    bool rootIsMap_ = false;
    bool rootIsBlock_ = true;
    bool hasNonStringKey_ = false;
};

// 行尾统一成 LF 的 frontmatter 文本，加上每一行的起点。
struct Lines {
    std::string_view text;
    std::vector<std::size_t> starts{0};  // 第 i 行从 starts[i] 开始
    int count = 0;                       // 行数；末尾的换行符后面不算一行

    // 这一行的文字，不含换行符。
    std::string_view at(int line) const {
        const auto index = static_cast<std::size_t>(line);
        const std::size_t to = index + 1 < starts.size() ? starts[index + 1] : text.size();
        std::string_view out = text.substr(starts[index], to - starts[index]);
        if (!out.empty() && out.back() == '\n') out.remove_suffix(1);
        return out;
    }
};

Lines makeLines(std::string_view text) {
    Lines lines;
    lines.text = text;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text[at] == '\n') lines.starts.push_back(at + 1);
    }
    lines.count = static_cast<int>(lines.starts.size()) - (text.ends_with('\n') ? 1 : 0);
    return lines;
}

bool isBlank(const Lines& lines, int line) {
    const std::string_view text = lines.at(line);
    return text.find_first_not_of(" \t\r") == std::string_view::npos;
}

bool isCommentAtMargin(const Lines& lines, int line) {
    const std::string_view text = lines.at(line);
    return !text.empty() && text.front() == '#';
}

std::string_view skipSpaces(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    return text;
}

// 能认的 plain 文字：不以 YAML 的指示符开头，中间没有“冒号加空格”和流式集合的符号，也不以冒号结尾。
// 这些写法 yaml-cpp 另有处理，快速路径不碰，原样交给它。
bool isPlainScalarText(std::string_view text) {
    if (text.empty()) return false;
    if (std::string_view("-?:,[]{}#&*!|>'\"%@`").find(text.front()) != std::string_view::npos) return false;
    if (text.back() == ':') return false;
    if (text.find(": ") != std::string_view::npos) return false;
    return text.find_first_of("[]{},") == std::string_view::npos;
}

// yaml-cpp 把这几种写法读成空节点。
bool isNullLiteral(std::string_view text) {
    return text == "~" || text == "null" || text == "Null" || text == "NULL";
}

// 一行里“键: ”或者“- ”后面的文字：去掉行内注释和结尾的空白。认不出时返回空。
std::optional<std::string> plainText(std::string_view rest) {
    if (rest.find('\t') != std::string_view::npos) return std::nullopt;
    // 空格后面的 # 开始一段注释。
    const std::size_t comment = rest.find(" #");
    if (comment != std::string_view::npos) rest = rest.substr(0, comment);
    while (!rest.empty() && rest.back() == ' ') rest.remove_suffix(1);
    if (!isPlainScalarText(rest)) return std::nullopt;
    return std::string(rest);
}

// 快速路径认的 frontmatter 长这样：每个顶层键独占一行，是“键: 值”；值是不加引号的一段文字，或者空着。
// 值空着的键下面可以跟几行缩进的“- 项”，是这个键的列表。别的形状一律交还给 yaml-cpp。
// 认得出的形状，结果必须和 yaml-cpp 那条路逐字段相同，测试盯着这一点。
std::optional<std::vector<Entry>> fastParse(const Lines& lines) {
    constexpr std::size_t kNoList = std::string::npos;
    const auto isKeyStart = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    };
    const auto isKeyChar = [&](char c) { return isKeyStart(c) || c == '-'; };

    std::vector<Entry> entries;
    // 正在接收列表项的键在 entries 里的下标。列表项必须紧跟在键的下面，中间隔着空行或注释的不认。
    std::size_t listOwner = kNoList;

    for (int index = 0; index < lines.count; ++index) {
        const std::string_view line = lines.at(index);
        if (line.empty() || isOnlySpaces(line) || line.front() == '#') {
            listOwner = kNoList;
            continue;
        }
        // 孤立的回车，yaml-cpp 当换行处理，行号会对不上。
        if (line.find('\r') != std::string_view::npos) return std::nullopt;

        if (line.front() == ' ') {
            // 缩进行只能是列表项。
            if (listOwner == kNoList) return std::nullopt;
            std::size_t indent = 1;
            while (indent < line.size() && line[indent] == ' ') ++indent;
            if (line.size() - indent < 2 || line[indent] != '-' || line[indent + 1] != ' ') return std::nullopt;
            std::optional<std::string> item = plainText(skipSpaces(line.substr(indent + 2)));
            // 列表里出现空值的写法不常见，交给 yaml-cpp。
            if (!item || isNullLiteral(*item)) return std::nullopt;

            ConfigValue& list = entries[listOwner].value;
            list.kind = ConfigValue::Kind::Sequence;
            list.sequence.push_back(ConfigValue::makeScalar(std::move(*item), ScalarStyle::Plain, index));
            continue;
        }

        // 顶格的键行。
        if (!isKeyStart(line.front())) return std::nullopt;
        std::size_t key = 1;
        while (key < line.size() && isKeyChar(line[key])) ++key;
        // 紧跟在键后面的必须是冒号；冒号后面要么没有东西，要么先来一个空格。
        // “键:值”里的冒号是文字的一部分，整行是一个标量。
        if (key >= line.size() || line[key] != ':') return std::nullopt;
        std::string_view rest = line.substr(key + 1);
        if (!rest.empty() && rest.front() != ' ') return std::nullopt;
        rest = skipSpaces(rest);

        Entry entry;
        entry.key = std::string(line.substr(0, key));
        entry.keyLine = index;
        entry.value.line = index;
        listOwner = kNoList;
        if (rest.empty() || rest.front() == '#') {
            // 没有值，或者只有一段注释。后面可以跟列表项。
            entry.value.kind = ConfigValue::Kind::Null;
            listOwner = entries.size();
        } else {
            std::optional<std::string> value = plainText(rest);
            if (!value) return std::nullopt;
            if (isNullLiteral(*value)) {
                entry.value.kind = ConfigValue::Kind::Null;
            } else {
                entry.value = ConfigValue::makeScalar(std::move(*value), ScalarStyle::Plain, index);
            }
        }
        entries.push_back(std::move(entry));
    }

    // 一个键都没有：交给 yaml-cpp 那条路去报“frontmatter 为空”。
    if (entries.empty()) return std::nullopt;
    return entries;
}

// 两条路径共用的收尾：按顶层键切出键块，报重复的键。
void cutBlocks(Parsed& out, std::vector<Entry> entries, const Lines& lines, const std::string& file) {
    std::unordered_map<std::string, int> keyLines;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Entry& entry = entries[i];
        KeyBlock block;
        block.key = std::move(entry.key);
        block.value = std::move(entry.value);
        block.keyLine = entry.keyLine;
        block.firstLine = entry.keyLine;

        // 块先划到下一个键的键所在行之前，再把紧贴着下一个键的空行和顶格注释行让给下一个键：
        // 它们归下一个键，改写这个键时不能波及。块标量（| 和 >）里的空行可能是内容，退到它那儿就停。
        int end = i + 1 < entries.size() ? entries[i + 1].keyLine : out.lineCount;
        const bool blockScalar = block.value.kind == ConfigValue::Kind::Scalar &&
                                 (block.value.style == ScalarStyle::Literal || block.value.style == ScalarStyle::Folded);
        while (end - 1 > block.keyLine && (isCommentAtMargin(lines, end - 1) || (!blockScalar && isBlank(lines, end - 1)))) {
            --end;
        }
        block.lastLine = end;

        const int fileLine = Issue::toLine(entry.keyLine + out.split.contentFirstLine);
        if (i > 0 && entries[i - 1].keyLine == entry.keyLine) {
            // 两个键在同一行。
            out.issues.push_back(Issue::error(issue_code::kDocFrontmatterNotBlock, file, fileLine,
                                              "frontmatter must have one key per line"));
        }
        const auto inserted = keyLines.emplace(block.key, fileLine);
        if (!inserted.second) {
            Issue issue = Issue::error(issue_code::kDocKeyDuplicate, file, fileLine,
                                       "duplicate key in frontmatter: " + block.key);
            issue.with("key", block.key).with("firstLine", std::to_string(inserted.first->second));
            out.issues.push_back(std::move(issue));
        }
        out.blocks.push_back(std::move(block));
    }
    // 块从上一个块的终点开始：紧贴在键上方的空行和注释行就这样归了这个键。
    for (std::size_t i = 1; i < out.blocks.size(); ++i) {
        out.blocks[i].firstLine = out.blocks[i - 1].lastLine;
        if (out.blocks[i].firstLine > out.blocks[i].keyLine) out.blocks[i].firstLine = out.blocks[i].keyLine;
    }
}

}  // namespace

Split splitFile(std::string_view text, const std::string& file) {
    Split out;

    std::string_view rest = text;
    if (rest.substr(0, kBom.size()) == kBom) {
        out.bom = true;
        rest.remove_prefix(kBom.size());
    }
    const std::size_t offset = out.bom ? kBom.size() : 0;

    if (!isValidUtf8(rest)) {
        out.issues.push_back(Issue::error(issue_code::kDocEncoding, file, 1, "file is not valid UTF-8"));
        return out;
    }

    // 主导行尾。
    std::size_t withCr = 0;
    std::size_t newlines = 0;
    for (std::size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] != '\n') continue;
        ++newlines;
        if (i > 0 && rest[i - 1] == '\r') ++withCr;
    }
    out.crlf = withCr > newlines - withCr;

    const std::size_t firstEol = rest.find('\n');
    std::string_view first = rest.substr(0, firstEol);
    if (!first.empty() && first.back() == '\r') first.remove_suffix(1);
    if (!isOpenDelimiter(first)) {
        out.issues.push_back(
            Issue::error(issue_code::kDocFrontmatterMissing, file, 1, "file does not start with a '---' line"));
        return out;
    }

    // 只有开头一行，没有结束线。
    if (firstEol == std::string_view::npos) {
        out.contentStart = offset + rest.size();
        out.issues.push_back(Issue::error(issue_code::kDocFrontmatterUnterminated, file, 1,
                                          "frontmatter is not closed by a '---' line"));
        return out;
    }
    out.contentStart = offset + firstEol + 1;
    out.contentFirstLine = 1;

    // 找结束线。
    std::size_t pos = out.contentStart - offset;
    while (pos <= rest.size()) {
        const std::size_t eol = rest.find('\n', pos);
        std::string_view line = rest.substr(pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (isCloseDelimiter(line)) {
            out.contentEnd = offset + pos;
            out.bodyStart = eol == std::string_view::npos ? offset + rest.size() : offset + eol + 1;
            out.ok = true;
            return out;
        }
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }

    out.issues.push_back(Issue::error(issue_code::kDocFrontmatterUnterminated, file, 1,
                                      "frontmatter is not closed by a '---' line"));
    return out;
}

const KeyBlock* Parsed::find(std::string_view key) const {
    for (const KeyBlock& block : blocks) {
        if (block.key == key) return &block;
    }
    return nullptr;
}

bool Parsed::broken() const {
    for (const Issue& issue : issues) {
        if (isStructuralIssue(issue.code)) return true;
    }
    return false;
}

namespace {

Parsed parse(std::string_view text, const std::string& file, bool allowFastPath) {
    Parsed out;
    out.split = splitFile(text, file);
    const Split& split = out.split;
    if (!split.issues.empty()) {
        out.issues = split.issues;
        return out;
    }

    // 解析器看到的行尾一律是 LF，它给的位置才好换算回文件的行。
    std::string normalized;
    normalized.reserve(split.contentEnd - split.contentStart);
    for (std::size_t i = split.contentStart; i < split.contentEnd; ++i) {
        if (text[i] == '\r' && i + 1 < split.contentEnd && text[i + 1] == '\n') continue;
        normalized.push_back(text[i]);
    }

    if (normalized.find_first_not_of(" \t\r\n") == std::string::npos) {
        out.issues.push_back(
            Issue::error(issue_code::kDocFrontmatterEmpty, file, split.contentFirstLine + 1, "frontmatter is empty"));
        return out;
    }
    const Lines lines = makeLines(normalized);
    out.lineCount = lines.count;

    std::optional<std::vector<Entry>> entries;
    if (allowFastPath) {
        // yaml-cpp 是通用的 YAML 解析器，解析一篇常见的 frontmatter 要几十微秒；快速路径只要一两微秒。
        entries = fastParse(lines);
        out.fastPath = entries.has_value();
    }
    if (!entries) {
        Builder builder(normalized, file, split.contentFirstLine, out.issues);
        std::istringstream in(normalized);
        YAML::Parser parser(in);
        try {
            parser.HandleNextDocument(builder);
        } catch (const YAML::Exception& e) {
            out.issues.push_back(Issue::error(issue_code::kDocFrontmatterBroken, file,
                                              Issue::toLine(e.mark.line + split.contentFirstLine), e.msg));
            return out;
        } catch (const std::exception& e) {
            out.issues.push_back(Issue::error(issue_code::kDocFrontmatterBroken, file,
                                              split.contentFirstLine + 1, e.what()));
            return out;
        }

        if (!builder.sawDocument()) {
            out.issues.push_back(Issue::error(issue_code::kDocFrontmatterEmpty, file, split.contentFirstLine + 1,
                                              "frontmatter is empty"));
            return out;
        }
        if (!builder.rootIsBlockMap()) {
            // 根节点不是映射，或者写在一行里（{a: 1, b: 2}），都切不出一个键一块。
            const bool isMap = builder.hasMapRoot();
            out.issues.push_back(Issue::error(
                isMap ? issue_code::kDocFrontmatterNotBlock : issue_code::kDocFrontmatterNotMapping, file,
                split.contentFirstLine + 1,
                isMap ? "frontmatter must be a block mapping with one key per line"
                      : "frontmatter is not a mapping"));
            return out;
        }
        if (builder.hasNonStringKey()) {
            out.issues.push_back(Issue::error(issue_code::kDocKeyNotScalar, file, split.contentFirstLine + 1,
                                              "keys in frontmatter must be scalars"));
        }
        entries = builder.takeEntries();
    }

    cutBlocks(out, std::move(*entries), lines, file);
    return out;
}

}  // namespace

Parsed parseFrontmatter(std::string_view text, const std::string& file) { return parse(text, file, true); }

Parsed parseFrontmatterSlow(std::string_view text, const std::string& file) { return parse(text, file, false); }

}  // namespace tickink::frontmatter
