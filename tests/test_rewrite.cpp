#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/frontmatter/rewrite.hpp"
#include "tickink/frontmatter/value.hpp"
#include "tickink/frontmatter/yaml.hpp"
#include "tickink/model/issue.hpp"

using namespace tickink;
using namespace tickink::frontmatter;

namespace {

ConfigValue scalar(std::string text) { return ConfigValue::makeScalar(std::move(text), ScalarStyle::Plain, -1); }

ConfigValue list(std::vector<std::string> items) {
    ConfigValue value;
    value.kind = ConfigValue::Kind::Sequence;
    for (std::string& item : items) value.sequence.push_back(scalar(std::move(item)));
    return value;
}

Edited apply(const std::string& text, const std::vector<Change>& changes) {
    const Parsed parsed = parseFrontmatter(text, "a.md");
    REQUIRE(parsed.split.ok);
    REQUIRE_FALSE(parsed.broken());
    return rewrite(text, parsed, changes);
}

std::string valueOf(const std::string& text, const std::string& key) {
    const Parsed parsed = parseFrontmatter(text, "a.md");
    const KeyBlock* block = parsed.find(key);
    REQUIRE(block != nullptr);
    return block->value.text;
}

}  // namespace

TEST_CASE("rewrite touches only the block it was asked for") {
    const std::string text =
        "---\ntype: task\ntitle: 实现登录页\nstate: doing\npriority: high\n---\n\n## 描述\n\n正文。\n";
    const Edited edited = apply(text, {{"state", scalar("done")}});
    CHECK(edited.changed);
    CHECK(edited.text ==
          "---\ntype: task\ntitle: 实现登录页\nstate: done\npriority: high\n---\n\n## 描述\n\n正文。\n");
}

TEST_CASE("rewrite keeps CRLF, BOM and the closing delimiter") {
    const std::string crlf = "---\r\ntype: task\r\nstate: doing\r\n---\r\nbody\r\n";
    const Edited edited = apply(crlf, {{"state", scalar("done")}});
    CHECK(edited.text == "---\r\ntype: task\r\nstate: done\r\n---\r\nbody\r\n");

    const std::string bom = "\xEF\xBB\xBF---\ntype: task\nstate: doing\n---\nb\n";
    CHECK(apply(bom, {{"state", scalar("done")}}).text ==
          "\xEF\xBB\xBF---\ntype: task\nstate: done\n---\nb\n");

    const std::string dots = "---\ntype: task\nstate: doing\n...\nb\n";
    CHECK(apply(dots, {{"state", scalar("done")}}).text == "---\ntype: task\nstate: done\n...\nb\n");
}

TEST_CASE("rewrite replaces block sequences and multi-line flow lists with one line") {
    const std::string block = "---\ntype: task\ntags:\n  - a\n  - b\nstate: todo\n---\n";
    const Edited edited = apply(block, {{"tags", list({"a", "c"})}});
    CHECK(edited.text == "---\ntype: task\ntags: [a, c]\nstate: todo\n---\n");

    const std::string flow = "---\ntype: task\ntags: [\n  a,\n  b\n]\nstate: todo\n---\n";
    CHECK(apply(flow, {{"tags", list({"a"})}}).text == "---\ntype: task\ntags: [a]\nstate: todo\n---\n");
}

TEST_CASE("rewrite replaces a folded scalar as one block") {
    const std::string text = "---\ndescription: >\n  一行\n  两行\nstate: todo\n---\n";
    const Edited edited = apply(text, {{"description", scalar("一行 两行")}});
    CHECK(edited.text == "---\ndescription: 一行 两行\nstate: todo\n---\n");
}

TEST_CASE("rewrite drops the inline comment together with the old value") {
    const std::string text = "---\nstate: doing  # 当前状态\n---\n";
    CHECK(apply(text, {{"state", scalar("done")}}).text == "---\nstate: done\n---\n");
}

TEST_CASE("rewrite keeps the comment and blank lines above a key") {
    // 改值从键所在的行开始。想保住的注释要写在键的上一行，就是因为写在那里不跟着旧值走。
    const std::string text = "---\ntype: task\n# 状态\nstate: doing\n\n# 优先级\npriority: high\n---\nbody\n";
    const Edited edited = apply(text, {{"state", scalar("done")}, {"priority", scalar("low")}});
    CHECK(edited.text == "---\ntype: task\n# 状态\nstate: done\n\n# 优先级\npriority: low\n---\nbody\n");

    // 块标量也一样，它上方紧贴的注释不丢。
    const std::string block = "---\na: 1\n# 说明\ndescription: |\n  两行\n  文字\n---\n";
    CHECK(apply(block, {{"description", scalar("一行")}}).text == "---\na: 1\n# 说明\ndescription: 一行\n---\n");

    // 删键时才连它们一起删，免得留下双份空行。紧贴在下一个键上方的空行和注释归下一个键，原样留着。
    CHECK(apply(text, {{"state", std::nullopt}}).text == "---\ntype: task\n\n# 优先级\npriority: high\n---\nbody\n");
}

TEST_CASE("rewrite keeps the quote style of the old value") {
    CHECK(apply("---\nstate: 'doing'\n---\n", {{"state", scalar("done")}}).text == "---\nstate: 'done'\n---\n");
    CHECK(apply("---\nstate: \"doing\"\n---\n", {{"state", scalar("done")}}).text == "---\nstate: \"done\"\n---\n");
    CHECK(apply("---\nstate: doing\n---\n", {{"state", scalar("done")}}).text == "---\nstate: done\n---\n");
    // 单引号里出现单引号，按 YAML 的写法翻倍。
    CHECK(encodeScalar("it's", ScalarStyle::SingleQuoted) == "'it''s'");
}

TEST_CASE("scalars that would be read as something else get quotes") {
    CHECK(encodeScalar("") == "\"\"");
    CHECK(encodeScalar("hello") == "hello");
    CHECK(encodeScalar("0012") == "\"0012\"");
    CHECK(encodeScalar("3.5") == "\"3.5\"");
    CHECK(encodeScalar("true") == "\"true\"");
    CHECK(encodeScalar("no") == "\"no\"");
    CHECK(encodeScalar("~") == "\"~\"");
    CHECK(encodeScalar("a: b") == "\"a: b\"");
    CHECK(encodeScalar("a #b") == "\"a #b\"");
    CHECK(encodeScalar(" x") == "\" x\"");
    CHECK(encodeScalar("x ") == "\"x \"");
    CHECK(encodeScalar("C# 教程") == "C# 教程");
    CHECK(encodeScalar("-foo") == "-foo");
    CHECK(encodeScalar("- foo") == "\"- foo\"");
    CHECK(encodeScalar("it's") == "it's");
    CHECK(encodeScalar("#tag") == "\"#tag\"");
    CHECK(encodeScalar("a\tb") == "\"a\\tb\"");
}

TEST_CASE("writing the same value twice changes nothing") {
    const std::string text = "---\nstate: doing\n---\n";
    const Edited first = apply(text, {{"state", scalar("done")}});
    const Edited second = apply(first.text, {{"state", scalar("done")}});
    CHECK_FALSE(second.changed);
    CHECK(second.text == first.text);

    // 值没变时连引号风格都不碰。
    const Edited same = apply("---\nstate: \"doing\"\n---\n", {{"state", scalar("doing")}});
    CHECK_FALSE(same.changed);
    CHECK(same.text == "---\nstate: \"doing\"\n---\n");
}

TEST_CASE("rewrite deletes a key without leaving a double blank line") {
    CHECK(apply("---\ntype: task\nstate: doing\npriority: low\n---\n", {{"state", std::nullopt}}).text ==
          "---\ntype: task\npriority: low\n---\n");

    // 空行归它下面的键：删掉上一个键时，空行留给下一个键。
    CHECK(apply("---\na: 1\n\nb: 2\n---\n", {{"a", std::nullopt}}).text == "---\n\nb: 2\n---\n");
    // 反过来，空行是上面那个键的块的起点，跟着它一起删掉。
    CHECK(apply("---\na: 1\n\nb: 2\n---\n", {{"b", std::nullopt}}).text == "---\na: 1\n---\n");

    // 删一个不存在的键什么也不做。
    const Edited missing = apply("---\na: 1\n---\n", {{"b", std::nullopt}});
    CHECK_FALSE(missing.changed);
}

TEST_CASE("new keys are appended at the end of the frontmatter") {
    const Edited edited = apply("---\ntype: task\n---\n", {{"updated", scalar("2026-12-12T08:03:44Z")}});
    CHECK(edited.text == "---\ntype: task\nupdated: 2026-12-12T08:03:44Z\n---\n");

    // 按 changes 的顺序追加，不按字段顺序插进中间。
    const Edited two = apply("---\ntype: task\n---\n", {{"b", scalar("second")}, {"a", scalar("first")}});
    CHECK(two.text == "---\ntype: task\nb: second\na: first\n---\n");

    // CRLF 的文件里，新增的行也用 CRLF。
    CHECK(apply("---\r\ntype: task\r\n---\r\n", {{"state", scalar("todo")}}).text ==
          "---\r\ntype: task\r\nstate: todo\r\n---\r\n");
}

TEST_CASE("a multi-line value becomes a literal block") {
    const Edited edited = apply("---\ndescription: x\n---\n", {{"description", scalar("第一行\n第二行")}});
    CHECK(edited.text == "---\ndescription: |-\n  第一行\n  第二行\n---\n");

    // 写出来的东西必须能原样读回来。
    CHECK(valueOf(edited.text, "description") == "第一行\n第二行");

    // 值里的空行不缩进。
    const Edited blank = apply("---\ndescription: x\n---\n", {{"description", scalar("a\n\nb")}});
    CHECK(blank.text == "---\ndescription: |-\n  a\n\n  b\n---\n");
    CHECK(valueOf(blank.text, "description") == "a\n\nb");
}

TEST_CASE("control characters are escaped instead of written as they are") {
    // 单行的值：控制字符写成转义。
    const Edited single = apply("---\nnote: x\n---\n", {{"note", scalar("a\x01" "b\nc")}});
    CHECK(single.text == "---\nnote: \"a\\x01b\\nc\"\n---\n");
    CHECK(valueOf(single.text, "note") == "a\x01" "b\nc");

    // 带控制字符的多行值不写字面块：原样写进去，严格的解析器会拒绝整个文件。换行也一起转义，写成一行。
    const Edited tab = apply("---\nnote: x\n---\n", {{"note", scalar("a\tb\nc")}});
    CHECK(tab.text.find("|") == std::string::npos);
    CHECK(tab.text == "---\nnote: \"a\\tb\\nc\"\n---\n");
    CHECK(valueOf(tab.text, "note") == "a\tb\nc");
}

TEST_CASE("unknown keys are preserved byte for byte") {
    const std::string text = "---\ntype: task\nx-custom: keep me\nstate: doing\ntags:\n  - a\n---\n";
    const Edited edited = apply(text, {{"state", scalar("done")}});
    CHECK(edited.text == "---\ntype: task\nx-custom: keep me\nstate: done\ntags:\n  - a\n---\n");
}

TEST_CASE("flow syntax in a value is quoted so it stays one item") {
    const Edited edited = apply("---\nrefs: [T-0001]\n---\n", {{"refs", list({"T-0002,T-0003"})}});
    CHECK(edited.text == "---\nrefs: [\"T-0002,T-0003\"]\n---\n");

    const Parsed parsed = parseFrontmatter(edited.text, "a.md");
    REQUIRE(parsed.find("refs") != nullptr);
    REQUIRE(parsed.find("refs")->value.sequence.size() == 1);
    CHECK(parsed.find("refs")->value.sequence[0].text == "T-0002,T-0003");
}

TEST_CASE("a value that would break a flow collection round-trips") {
    for (const char* text : {"a]b", "a}b", "[x]", "{k: v}", "a, b", "a,b"}) {
        const Edited edited = apply("---\nnote: x\n---\n", {{"note", scalar(text)}});
        CHECK_FALSE(edited.text.empty());
        const Parsed parsed = parseFrontmatter(edited.text, "a.md");
        CHECK_FALSE(parsed.broken());
        REQUIRE(parsed.find("note") != nullptr);
        CHECK(parsed.find("note")->value.text == text);
    }
}

TEST_CASE("trailing newlines in a multi-line value survive the round trip") {
    for (const char* text : {"a\n", "a\n\n", "a\n\n\n", "a\nb\n\n"}) {
        const Edited edited = apply("---\ndescription: x\n---\n", {{"description", scalar(text)}});
        CHECK(edited.changed);
        CHECK(valueOf(edited.text, "description") == text);

        // 同一个值再写一遍既不产生字节变化，也不判成“变了”。
        const Edited again = apply(edited.text, {{"description", scalar(text)}});
        CHECK_FALSE(again.changed);
        CHECK(again.text == edited.text);
    }
}

TEST_CASE("a literal block whose first line starts with a space can be read back") {
    const std::string text = " 首行缩进\n第二行";
    const Edited edited = apply("---\nnote: x\n---\n", {{"note", scalar(text)}});
    // 缩进由指示符明确写出，不再靠首个非空行猜。
    CHECK(edited.text.find("|-2\n") != std::string::npos);
    CHECK(valueOf(edited.text, "note") == text);
}

TEST_CASE("a configuration value is written in block style and reads back as the same value") {
    // 一份集合配置的样子：顶层逐行，views 是映射列表，行上的列表和映射写在行内。
    const auto mapping = [](std::vector<std::pair<std::string, ConfigValue>> entries) {
        ConfigValue value;
        value.kind = ConfigValue::Kind::Mapping;
        value.mapping = std::move(entries);
        return value;
    };
    ConfigValue order = list({"todo", "done"});
    order.sequence.emplace_back();  // 空值：兜底条目“其他”
    const ConfigValue config = mapping({
        {"type", scalar("task")},
        {"idPrefix", scalar("T")},
        {"views",
         [&] {
             ConfigValue views;
             views.kind = ConfigValue::Kind::Sequence;
             views.sequence.push_back(mapping({
                 {"view", scalar("table")},
                 {"id", scalar("list")},
                 {"name", mapping({{"zh-CN", scalar("列表")}, {"en", scalar("List")}})},
                 {"columns", list({"id", "title", "tags"})},
                 {"sort", mapping({{"by", scalar("id")}, {"dir", scalar("desc")}})},
             }));
             views.sequence.push_back(mapping({{"view", scalar("kanban")}, {"order", std::move(order)}}));
             return views;
         }()},
    });

    const std::string text = encodeBlock(config, 0);
    CHECK(text ==
          "type: task\n"
          "idPrefix: T\n"
          "views:\n"
          "  - view: table\n"
          "    id: list\n"
          "    name: {zh-CN: 列表, en: List}\n"
          "    columns: [id, title, tags]\n"
          "    sort: {by: id, dir: desc}\n"
          "  - view: kanban\n"
          "    order: [todo, done, null]\n");

    std::vector<Issue> issues;
    const ConfigValue back = parseConfig(text, "c.yaml", "SYNTAX", "ENCODING", issues);
    CHECK(issues.empty());
    CHECK(sameValue(back, config));

    // 多行文字写字面块，缩进跟着所在的层数走。
    const ConfigValue notes = mapping({
        {"views",
         [&] {
             ConfigValue views;
             views.kind = ConfigValue::Kind::Sequence;
             views.sequence.push_back(mapping({{"view", scalar("table")}, {"text", scalar("第一行\n第二行")}}));
             return views;
         }()},
        {"note", scalar("说明\n两行")},
    });
    const std::string indented = encodeBlock(notes, 0);
    CHECK(indented ==
          "views:\n"
          "  - view: table\n"
          "    text: |-\n"
          "      第一行\n"
          "      第二行\n"
          "note: |-\n"
          "  说明\n"
          "  两行\n");
    issues.clear();
    CHECK(sameValue(parseConfig(indented, "c.yaml", "SYNTAX", "ENCODING", issues), notes));
    CHECK(issues.empty());
}
