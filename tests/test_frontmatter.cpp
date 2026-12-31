#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/frontmatter/yaml.hpp"
#include "tickink/model/issue.hpp"

using namespace tickink;

namespace {

bool hasCode(const std::vector<Issue>& issues, std::string_view code) {
    for (const Issue& issue : issues) {
        if (issue.code == code) return true;
    }
    return false;
}

const Issue* find(const std::vector<Issue>& issues, std::string_view code) {
    for (const Issue& issue : issues) {
        if (issue.code == code) return &issue;
    }
    return nullptr;
}

std::string param(const Issue& issue, std::string_view key) {
    for (const Issue::Param& entry : issue.params) {
        if (entry.first == key) return entry.second;
    }
    return std::string("<missing>");
}

// 一串层层引用的锚点：a0 是 10 个元素，之后每一层都是 10 个指向上一点的别名。每嵌套一层，展开的节点数乘 10。
std::string aliasChain(int levels) {
    std::string text = "a0: &a0 [x,x,x,x,x,x,x,x,x,x]\n";
    std::string previous = "a0";
    for (int level = 1; level <= levels; ++level) {
        const std::string name = "a" + std::to_string(level);
        text += name + ": &" + name + " [";
        for (int i = 0; i < 10; ++i) text += i == 0 ? "*" + previous : ", *" + previous;
        text += "]\n";
        previous = name;
    }
    return text;
}

}  // namespace

TEST_CASE("splitFile cuts a file into frontmatter and body") {
    const std::string text = "---\ntype: task\n---\n\n## 描述\n";
    const frontmatter::Split split = frontmatter::splitFile(text, "a.md");
    REQUIRE(split.ok);
    CHECK(split.contentStart == 4);
    CHECK(split.contentEnd == 15);
    CHECK(text.substr(split.contentStart, split.contentEnd - split.contentStart) == "type: task\n");
    CHECK(text.substr(split.bodyStart) == "\n## 描述\n");
}

TEST_CASE("splitFile keeps the BOM out of the frontmatter and notices CRLF") {
    const std::string text = "\xEF\xBB\xBF---\r\ntype: task\r\n---\r\nbody\r\n";
    const frontmatter::Split split = frontmatter::splitFile(text, "a.md");
    REQUIRE(split.ok);
    CHECK(split.bom);
    CHECK(split.crlf);
    CHECK(text.substr(split.contentStart, split.contentEnd - split.contentStart) == "type: task\r\n");
    CHECK(text.substr(split.bodyStart) == "body\r\n");

    CHECK_FALSE(frontmatter::splitFile("---\na: 1\nb: 2\n---\n", "a.md").crlf);
}

TEST_CASE("splitFile accepts ... as the closing line") {
    const std::string text = "---\ntype: task\n...\nbody\n";
    const frontmatter::Split split = frontmatter::splitFile(text, "a.md");
    REQUIRE(split.ok);
    CHECK(text.substr(split.bodyStart) == "body\n");
}

TEST_CASE("frontmatter that is missing or unterminated is a structural problem") {
    const frontmatter::Parsed missing = frontmatter::parseFrontmatter("# just a readme\n", "README.md");
    REQUIRE_FALSE(missing.split.ok);
    REQUIRE(hasCode(missing.issues, issue_code::kDocFrontmatterMissing));
    REQUIRE(missing.broken());

    const frontmatter::Parsed unterminated = frontmatter::parseFrontmatter("---\ntype: task\n", "a.md");
    REQUIRE(hasCode(unterminated.issues, issue_code::kDocFrontmatterUnterminated));
    REQUIRE(unterminated.broken());

    const frontmatter::Parsed onlyLine = frontmatter::parseFrontmatter("---", "a.md");
    REQUIRE(hasCode(onlyLine.issues, issue_code::kDocFrontmatterUnterminated));

    // 结束线上多写几个短横就不算结束线。
    const frontmatter::Parsed dashes = frontmatter::parseFrontmatter("---\ntype: task\n----\n", "a.md");
    REQUIRE(hasCode(dashes.issues, issue_code::kDocFrontmatterUnterminated));

    const frontmatter::Parsed empty = frontmatter::parseFrontmatter("---\n---\nbody\n", "a.md");
    REQUIRE(hasCode(empty.issues, issue_code::kDocFrontmatterEmpty));
    REQUIRE(empty.broken());
}

TEST_CASE("a file that is not UTF-8 is reported and nothing is parsed") {
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\ntitle: \xFF\xFE\n---\n", "a.md");
    REQUIRE(hasCode(parsed.issues, issue_code::kDocEncoding));
    REQUIRE(parsed.broken());
    CHECK(parsed.blocks.empty());
}

TEST_CASE("the frontmatter is cut into key blocks by the positions the parser reports") {
    const std::string text =
        "---\n"
        "tags:\n"
        "  - frontend        # 块序列\n"
        "  - auth\n"
        "description: >\n"
        "  折叠标量\n"
        "state: doing  # 行内注释\n"
        "# 这行注释归下一个键\n"
        "\n"
        "depends: [\n"
        "  T-0001,\n"
        "  T-0002\n"
        "]\n"
        "next: 1\n"
        "---\n"
        "正文\n";

    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter(text, "tasks/T-0001.md");
    REQUIRE_FALSE(parsed.broken());
    REQUIRE(parsed.lineCount == 13);
    REQUIRE(parsed.blocks.size() == 5);

    // 每个块从键所在的行到下一个顶层键之前；紧贴在下一个键上方的空行和注释行归下一个键。
    // lastLine 不含。
    struct Range {
        const char* key;
        int keyLine;
        int first;
        int last;
    };
    const Range ranges[] = {
        {"tags", 0, 0, 3},         // 键和两项，整个块
        {"description", 3, 3, 5},  // 折叠标量
        {"state", 5, 5, 6},        // 下面的注释行和空行不让给它
        {"depends", 8, 6, 12},     // 从上面那两行开始：它们归这个键
        {"next", 12, 12, 13},
    };
    for (const Range& range : ranges) {
        const frontmatter::KeyBlock* block = parsed.find(range.key);
        REQUIRE(block != nullptr);
        CHECK(block->keyLine == range.keyLine);
        CHECK(block->firstLine == range.first);
        CHECK(block->lastLine == range.last);
    }
    // 第一个键的块从键本身开始，它上面的行不属于任何键。
    CHECK(parsed.blocks.front().firstLine == parsed.blocks.front().keyLine);

    CHECK((parsed.find("tags")->value.stringList().value() == std::vector<std::string>{"frontend", "auth"}));
    CHECK(parsed.find("description")->value.text == "折叠标量\n");
    CHECK(parsed.find("state")->value.text == "doing");
    CHECK((parsed.find("depends")->value.stringList().value() == std::vector<std::string>{"T-0001", "T-0002"}));
    CHECK(parsed.find("next")->value.text == "1");

    // 行号换算到文件里：frontmatter 的第 8 行（从 0 数）是文件的第 10 行。报行号报到键，不报到块顶。
    CHECK(parsed.split.contentFirstLine + parsed.find("depends")->keyLine + 1 == 10);
}

TEST_CASE("blank lines that may be content of a block scalar stay with it") {
    // 块标量结尾的空行分不清是内容还是分隔，退到它那儿就停：宁可多留一行，也不改了它的值。
    const frontmatter::Parsed parsed =
        frontmatter::parseFrontmatter("---\ndesc: |\n  line\n\n# 下一个键的说明\nnext: 1\n---\n", "a.md");
    REQUIRE_FALSE(parsed.broken());
    CHECK(parsed.find("desc")->keyLine == 0);
    CHECK(parsed.find("desc")->firstLine == 0);
    CHECK(parsed.find("desc")->lastLine == 3);   // 含结尾的空行，不含注释行
    CHECK(parsed.find("next")->firstLine == 3);  // 注释行归下一个键
    CHECK(parsed.find("next")->keyLine == 4);
    CHECK(parsed.find("next")->lastLine == 5);

    // 普通的值不留结尾的空行。
    const frontmatter::Parsed plain =
        frontmatter::parseFrontmatter("---\na: 1\n\nb: 2\n\n\n---\n", "a.md");
    CHECK(plain.find("a")->lastLine == 1);
    CHECK(plain.find("b")->firstLine == 1);
    CHECK(plain.find("b")->lastLine == 3);  // frontmatter 末尾的空行不属于任何键
}

TEST_CASE("duplicate keys are reported with both lines") {
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\na: 1\nb: 2\na: 3\n---\n", "a.md");
    REQUIRE(hasCode(parsed.issues, issue_code::kDocKeyDuplicate));
    REQUIRE(parsed.broken());
    // 两块都留着，读值时取第一个。
    REQUIRE(parsed.blocks.size() == 3);
    CHECK(parsed.find("a")->value.text == "1");

    const Issue* issue = find(parsed.issues, issue_code::kDocKeyDuplicate);
    REQUIRE(issue != nullptr);
    CHECK(issue->file == "a.md");
    CHECK(issue->line == 4);  // 重复的那个在第 4 行（文件的第 1 行是 ---）
    CHECK(param(*issue, "key") == "a");
    CHECK(param(*issue, "firstLine") == "2");
}

TEST_CASE("empty values, null and an empty quoted string are told apart") {
    const frontmatter::Parsed parsed =
        frontmatter::parseFrontmatter("---\nempty:\nnext: 1\nnul: ~\nq: \"\"\nlast:\n---\n", "a.md");
    REQUIRE_FALSE(parsed.broken());

    CHECK(parsed.find("empty")->value.kind == ConfigValue::Kind::Null);
    CHECK(parsed.find("empty")->value.isNullish());
    // 空值的位置落在下一个记号上，报行号时要用键自己的行。
    CHECK(parsed.find("empty")->value.line == 0);
    CHECK(parsed.find("nul")->value.isNullish());
    CHECK(parsed.find("last")->value.isNullish());
    CHECK(parsed.find("last")->value.line == 4);

    CHECK(parsed.find("q")->value.isScalar());
    CHECK(parsed.find("q")->value.text.empty());
    CHECK_FALSE(parsed.find("q")->value.isNullish());
}

TEST_CASE("the quote style of each scalar is remembered") {
    const frontmatter::Parsed parsed =
        frontmatter::parseFrontmatter("---\na: 'one'\nb: \"two\"\nc: three\nd: |\n  block\n---\n", "a.md");
    CHECK(parsed.find("a")->value.style == ScalarStyle::SingleQuoted);
    CHECK(parsed.find("b")->value.style == ScalarStyle::DoubleQuoted);
    CHECK(parsed.find("c")->value.style == ScalarStyle::Plain);
    CHECK(parsed.find("d")->value.style == ScalarStyle::Literal);
}

TEST_CASE("anchors and aliases resolve to the anchored value") {
    const frontmatter::Parsed parsed =
        frontmatter::parseFrontmatter("---\na: &x value\nb: *x\nc: &y [1, 2]\nd: *y\n---\n", "a.md");
    REQUIRE_FALSE(parsed.broken());
    CHECK(parsed.find("b")->value.text == "value");
    CHECK((parsed.find("d")->value.stringList().value() == std::vector<std::string>{"1", "2"}));
}

TEST_CASE("aliases that expand too much are cut off and make the document read-only") {
    // 12 层就是不封顶时的一万亿个节点：这个用例跑得完，全靠别名拷贝出来的节点数有上限。
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\n" + aliasChain(12) + "---\nbody\n", "a.md");
    CHECK(parsed.broken());

    // 只报一条，报在第一个超限的别名上：a3 的第 8 个别名，在文件的第 5 行。
    std::vector<const Issue*> reported;
    for (const Issue& issue : parsed.issues) {
        if (issue.code == issue_code::kDocFrontmatterBroken) reported.push_back(&issue);
    }
    REQUIRE(reported.size() == 1);
    CHECK(reported[0]->line == 5);
    CHECK(reported[0]->detail.find("aliases") != std::string::npos);
}

TEST_CASE("a configuration file whose aliases expand too much is reported like a syntax error") {
    std::vector<Issue> issues;
    frontmatter::parseConfig(aliasChain(12), "types/x.yaml", issue_code::kTypeYamlSyntax, issue_code::kTypeEncoding, issues);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].code == issue_code::kTypeYamlSyntax);
    CHECK(issues[0].detail.find("nodes") != std::string::npos);

    // 上限以内的照常解析。
    std::vector<Issue> none;
    const ConfigValue root = frontmatter::parseConfig("a: &a [1, 2]\nb: *a\n", "c.yaml", "x", "enc", none);
    CHECK(none.empty());
    REQUIRE(root.find("b") != nullptr);
    CHECK((root.find("b")->stringList().value() == std::vector<std::string>{"1", "2"}));
}

TEST_CASE("a configuration file that is not UTF-8 is reported on the offending line") {
    // yaml-cpp 不检查编码：“任务”存成 GBK，非法字节会原样留在显示名里，一路带到接口的 JSON 里。
    std::vector<Issue> issues;
    frontmatter::parseConfig("# \xC8\xCE\xCE\xF1\nlabel: \xC8\xCE\xCE\xF1\nfields: {}\n", "types/x.yaml", "syntax",
                             "encoding", issues);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].code == "encoding");
    CHECK(issues[0].line == 2);  // 注释里的不算，报的是标量所在的那一行
    CHECK(issues[0].detail == "file is not valid UTF-8");

    // 键里的也一样。
    std::vector<Issue> keyIssues;
    frontmatter::parseConfig("\xC8\xCE\xCE\xF1: 1\n", "types/x.yaml", "syntax", "encoding", keyIssues);
    REQUIRE(keyIssues.size() == 1);
    CHECK(keyIssues[0].code == "encoding");
    CHECK(keyIssues[0].line == 1);

    // 带 BOM 的 UTF-16 由 yaml-cpp 自己转码，一直读得出来：不算编码错误。
    static const char wide[] = "\xFF\xFE"
                               "l\0a\0b\0e\0l\0:\0 \0\x0D\x54\x57\x5B\n\0";
    std::vector<Issue> none;
    const ConfigValue utf16 = frontmatter::parseConfig(std::string(wide, sizeof(wide) - 1), "types/x.yaml", "syntax",
                                                        "encoding", none);
    CHECK(none.empty());
    REQUIRE(utf16.find("label") != nullptr);
    CHECK(utf16.find("label")->text == "\xE5\x90\x8D\xE5\xAD\x97");
}

TEST_CASE("structure problems make a document read-only") {
    struct Case {
        const char* name;
        const char* frontmatter;
        std::string_view code;
    };
    const Case cases[] = {
        {"broken yaml", "a: 1\n b: 2\n", issue_code::kDocFrontmatterBroken},
        {"sequence at the top", "- a\n- b\n", issue_code::kDocFrontmatterNotMapping},
        {"scalar at the top", "hello\n", issue_code::kDocFrontmatterNotMapping},
        {"written on one line", "{a: 1, b: 2}\n", issue_code::kDocFrontmatterNotBlock},
        {"collection as a key", "? [a, b]\n: v\n", issue_code::kDocKeyNotScalar},
        {"custom yaml tag", "a: !!foo 1\n", issue_code::kDocYamlTag},
        {"custom tag shorthand", "a: !bar 1\n", issue_code::kDocYamlTag},
    };
    for (const Case& item : cases) {
        const frontmatter::Parsed parsed =
            frontmatter::parseFrontmatter("---\n" + std::string(item.frontmatter) + "---\n", "a.md");
        INFO(item.name);
        CHECK(hasCode(parsed.issues, item.code));
        CHECK(parsed.broken());
    }
}

TEST_CASE("a broken document reports the line the parser pointed at") {
    // 第 3 行多缩进了一格，解析器在这里报错。
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\na: 1\n b: 2\n---\n", "a.md");
    const Issue* issue = find(parsed.issues, issue_code::kDocFrontmatterBroken);
    REQUIRE(issue != nullptr);
    CHECK(issue->line == 3);
    CHECK_FALSE(issue->detail.empty());
}

TEST_CASE("a value indented with a tab is a continuation, not a structural error") {
    // yaml-cpp 把行首的 tab 当缩进空白吃掉，和空格一样：值成了下一行的文字，frontmatter 读得回来。
    // 今天不报结构问题；将来要把它当成坏结构，得先改这里的预期。
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\ntitle:\n\tvalue\n---\n正文\n", "a.md");
    CHECK(parsed.split.ok);
    CHECK(parsed.issues.empty());
    CHECK_FALSE(parsed.broken());
    REQUIRE(parsed.blocks.size() == 1);
    CHECK(parsed.blocks[0].key == "title");
    CHECK(parsed.blocks[0].value.text == "value");
}

TEST_CASE("standard yaml tags on plain data are allowed") {
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter("---\na: !!str 1\nb: !!int 2\n---\n", "a.md");
    CHECK_FALSE(hasCode(parsed.issues, issue_code::kDocYamlTag));
    CHECK(parsed.find("a")->value.text == "1");
}

TEST_CASE("CRLF and Chinese text keep line numbers right") {
    const std::string text = "---\r\n标题: 中文值\r\ntags:\r\n  - 前端\r\n坏键: [\r\n---\r\n";
    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter(text, "tasks/会议记录.md");
    const Issue* issue = find(parsed.issues, issue_code::kDocFrontmatterBroken);
    REQUIRE(issue != nullptr);
    CHECK(issue->file == "tasks/会议记录.md");
    // 报在出问题的那一行或者之后，不会错到前两行去。
    CHECK(issue->line >= 3);
}

TEST_CASE("configuration files parse with line numbers and quote information") {
    std::vector<Issue> issues;
    const ConfigValue root =
        frontmatter::parseConfig("type: task\nviews:\n  - view: table\n    order: [todo, done, null]\n", "c.yaml",
                                 issue_code::kCollectionYamlSyntax, "encoding", issues);
    REQUIRE(issues.empty());
    REQUIRE(root.isMapping());
    CHECK(root.find("type")->line == 0);
    CHECK(root.find("views")->line == 1);
    // null 要能和字符串 "null" 分开。
    const ConfigValue* order = root.find("views")->sequence[0].find("order");
    REQUIRE(order != nullptr);
    CHECK(order->isSequence());
    CHECK(order->sequence[0].text == "todo");
    CHECK(order->sequence[2].kind == ConfigValue::Kind::Null);
    // 引号里的值和没加引号的值，原文的写法不一样。
    const ConfigValue quoted = frontmatter::parseConfig("a: 0012\nb: \"0012\"\n", "c.yaml", "x", "encoding", issues);
    CHECK(quoted.find("a")->style == ScalarStyle::Plain);
    CHECK(quoted.find("b")->style == ScalarStyle::DoubleQuoted);

    std::vector<Issue> broken;
    frontmatter::parseConfig("a: 1\n b: 2\n", "c.yaml", issue_code::kCollectionYamlSyntax, "encoding", broken);
    REQUIRE(broken.size() == 1);
    CHECK(broken[0].code == issue_code::kCollectionYamlSyntax);
    CHECK(broken[0].line == 2);
}

namespace {

// 把解析结果摊平成一段文字，两条路径的这段文字相同，结果就相同。
std::string describe(const ConfigValue& value) {
    std::string out = "<";
    switch (value.kind) {
        case ConfigValue::Kind::Null: out += "null"; break;
        case ConfigValue::Kind::Scalar: out += "scalar"; break;
        case ConfigValue::Kind::Sequence: out += "seq"; break;
        case ConfigValue::Kind::Mapping: out += "map"; break;
    }
    out += ":style" + std::to_string(static_cast<int>(value.style));
    out += ":line" + std::to_string(value.line);
    out += ":" + value.text;
    for (const ConfigValue& item : value.sequence) out += "[" + describe(item) + "]";
    for (const auto& entry : value.mapping) out += "{" + entry.first + describe(entry.second) + "}";
    return out + ">";
}

std::string describe(const std::vector<Issue>& issues) {
    std::string out;
    for (const Issue& issue : issues) {
        out += "|" + std::string(issue.isError() ? "E" : "W") + issue.code + "@" + std::to_string(issue.line) + ":" + issue.detail;
        for (const Issue::Param& param : issue.params) out += "(" + param.first + "=" + param.second + ")";
    }
    return out;
}

std::string describe(const frontmatter::Parsed& parsed) {
    std::string out = "ok=" + std::string(parsed.split.ok ? "1" : "0") + " lines=" + std::to_string(parsed.lineCount);
    for (const frontmatter::KeyBlock& block : parsed.blocks) {
        out += "\n  " + block.key + "@" + std::to_string(block.keyLine) + "[" + std::to_string(block.firstLine) + ".." +
               std::to_string(block.lastLine) + "]" + describe(block.value);
    }
    return out + "\n  issues:" + describe(parsed.issues);
}

// 只有 frontmatter 的内容，两头补上分隔线。
std::string wrapped(const char* frontmatter) { return std::string("---\n") + frontmatter + "---\nbody\n"; }

}  // namespace

TEST_CASE("the fast path gives exactly what yaml-cpp gives") {
    // 通用解析器解析一篇常见的 frontmatter 要几十微秒，快速路径只要一两微秒。它只认最简单的形状，
    // 其余原样交给 yaml-cpp；认了的，结果必须和 yaml-cpp 逐字段相同。下面每一段两条路都要走一遍来比。
    const char* samples[] = {
        // 最普通的形状：每行一个键，值是不加引号的文字。
        "type: task\ntitle: 任务 T-0001\nstate: doing\n",
        "a: 1\nb: 2\nc: 3\n",
        "k_1: v\nK-2: w\n_under: t\n9lives: n\n",
        "标题: 中文值\n负责人: 张三\n",
        "a: 0012\nb: true\nc: yes\nd: on\ne: no\nf: 1.5\ng: 1e3\nh: nUll\n",
        "a: it's fine\nb: say \"hi\"\nc: a-b_c.d/e\nd: <x>y\ne: a>b\n",
        "a: http://example.com/x#frag\n",
        "b: C# 教程\nc: C # 教程\n",
        // 没有值的键，和空值的几种写法。
        "a:\nb: 1\n",
        "a:\nb:\nc: ~\nd: null\ne: Null\nf: NULL\nlast:\n",
        "a: \nb: 1\n",
        "a: #x\n",
        // 行内注释、键上方的注释、空行。
        "state: doing  # 行内注释\n# 归下一个键\n\nnext: 1\n",
        "a: x  \nb:    spaced   out   \n",
        "a: b\n\n\n",
        "# 说明\n\na: b\n\n# 另一段说明\nc: d\n",
        // 列表。
        "type: task\ntitle: 任务\ntags:\n  - frontend\n  - auth\n",
        "tags:   \n  - x\n",
        "tags: # 说明\n  - x\n  - y # 注释\n",
        "tags:\n  - a\n\n",
        "a:\n  - 1\n  - 2\n  - 3\nb: 2\n",
        "a:\n    - x\n",
        "a:\n  - 中文 项\n  - it's\n",
        // 重复的键两条路都要报出来。
        "a: 1\nb: 2\na: 3\n",
        // 快速路径不认的形状，原样交给 yaml-cpp。
        "type: task\ntitle: 实现登录页\ntags: [frontend, auth]\n",
        "a: 'one'\nb: \"two\"\nc: three\nd: |\n  block\ne: >\n  folded\n  text\n",
        "depends: [\n  T-0001,\n  T-0002\n]",
        "a: [1, 2]\nb: {c: 3}\n",
        "a: &x value\nb: *x\nc: &y [1, 2]\nd: *y\n",
        "a: !!str 1\nb: !!int 2\n",
        "empty:\nnext: 1\nnul: ~\nq: \"\"\nlast:\n",
        "a:\n\n  - x",
        "a:\n# c\n  - x\n",
        "a:\n  - x\n\n  - y\n",
        "a:\n  - x: 1\n",
        "a:\n  - ~\n",
        "a : value\n",
        "null: 1\n~: 2\n",
        "a: -b\nb: @c\nc: `d\nd: %e\n",
        "a: b, c\nb: d{e}\n",
        "a: b:c\n",
        // 写坏的，也必须报得一样。
        "a: 1\n b: 2\n",
        "a: b: c\n",
        "a: b:\n",
        "a:value\n",
        "a:\tb\n",
        "a: b\tc\n",
        "\ta: 1\n",
        "- a\n- b\n",
        "hello\n",
        "{a: 1, b: 2}\n",
        "? [a, b]\n: v\n",
        "a: !!foo 1\n",
        "a: !bar 1\n",
        "a: 1\rb: 2\n",
        "# 只有一段注释\n",
        "a: 1\n",
        "",
    };

    for (const char* sample : samples) {
        INFO(sample);
        const frontmatter::Parsed fast = frontmatter::parseFrontmatter(wrapped(sample), "a.md");
        const frontmatter::Parsed slow = frontmatter::parseFrontmatterSlow(wrapped(sample), "a.md");
        CHECK(describe(fast) == describe(slow));
    }
}

TEST_CASE("the fast path is taken for ordinary frontmatter and refused for anything else") {
    const auto fast = [](const char* frontmatter) { return frontmatter::parseFrontmatter(wrapped(frontmatter), "a.md").fastPath; };

    CHECK(fast("type: task\ntitle: 任务 T-0001\nstate: doing\n"));
    CHECK(fast("a:\nb:\nc: ~\n"));
    CHECK(fast("state: doing  # 行内注释\n# 归下一个键\n\nnext: 1\n"));
    CHECK(fast("type: task\ntitle: 任务\ntags:\n  - frontend\n  - auth\n"));
    CHECK(fast("a: it's fine\nb: http://example.com/x#frag\n"));
    CHECK_FALSE(fast("tags: [frontend, auth]\n"));
    CHECK_FALSE(fast("title: \"0012\"\n"));
    CHECK_FALSE(fast("a: 1\n b: 2\n"));
    CHECK_FALSE(fast(""));
    CHECK_FALSE(frontmatter::parseFrontmatterSlow(wrapped("a: 1\n"), "a.md").fastPath);
}
