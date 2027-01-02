#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "support/queries.hpp"
#include "support/temp_dir.hpp"
#include "tickink/library/collection.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/loader.hpp"
#include "tickink/library/query.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/value.hpp"

// 追溯接口只出原始的邻接和成员：组头、第一页、篇数、找不到的编号及其原因、按枚举字段的分布。
// 进展、覆盖、作废、成环、判断这些结论不在引擎里算，由界面拿投影自己算（前端有黄金差分测试）；这里不测它们。
using namespace tickink;

namespace {

// 追溯里会出现的几种关系都摆上：落实（任务 → 需求）、依赖（任务 → 任务）、自指的相关（任务的冲突）、
// 两头都写了的相关（任务 ↔ 需求）、只在对面写了的相关（备注阻塞任务），和一个普通引用。
// trace 是透传给界面的声明，分组不看它；分组只看 symmetric。
const char* const kTaskType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [todo, doing, done], done: [done] }
  requirement: { type: ref, of: requirement, trace: derive }
  depends: { type: refs, of: task, trace: depends }
  conflict: { type: refs, of: task, symmetric: true }
  linked: { type: ref, of: requirement, symmetric: true }
)yaml";
const char* const kRequirementType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [draft, released], done: [released] }
  tasks: { type: refs, of: task, symmetric: true }
)yaml";
const char* const kNoteType = R"yaml(fields:
  title: { type: string, required: true }
  task: { type: ref, of: task }
  blocking: { type: refs, of: task, symmetric: true }
  sibling: { type: ref }
)yaml";
const char* const kLeafType = "fields:\n  title: { type: string, required: true }\n";

const char* const kViews = "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n";

// 建好四个类型和五个集合：任务有两个集合（在用的和归档的），没写 of 的引用只认文档自己所在的集合。
void makeTraceLibrary(const test::TempDir& dir) {
    dir.write("types/task.yaml", kTaskType);
    dir.write("types/requirement.yaml", kRequirementType);
    dir.write("types/note.yaml", kNoteType);
    dir.write("types/leaf.yaml", kLeafType);
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("archive/collection.yaml", std::string("type: task\nidPrefix: A\n") + kViews);
    dir.write("requirements/collection.yaml", std::string("type: requirement\nidPrefix: REQ\n") + kViews);
    dir.write("notes/collection.yaml", std::string("type: note\nidPrefix: N\n") + kViews);
    dir.write("leaves/collection.yaml", std::string("type: leaf\nidPrefix: L\n") + kViews);
}

// 一篇文档：frontmatter 里是 type、title 和调用方给的字段。
std::string document(std::string_view type, std::string_view title, std::string_view fields = {}) {
    std::string out = "---\ntype: ";
    out += type;
    out += "\ntitle: ";
    out += title;
    out += '\n';
    out += fields;
    if (!fields.empty() && fields.back() != '\n') out += '\n';
    out += "---\n正文\n";
    return out;
}

// 断言里要比的列表都写成 list(...)：断言的宏认不得花括号里的逗号。
template <typename... Items>
std::vector<std::string> list(Items&&... items) {
    return {std::string(std::forward<Items>(items))...};
}

// 分布写成“取值=篇数”。
std::vector<std::string> tally(const FieldFacet& facet) {
    std::vector<std::string> out;
    for (const FacetValue& value : facet.values) out.push_back(value.value + "=" + std::to_string(value.count));
    out.push_back("unset=" + std::to_string(facet.unset));
    return out;
}

std::vector<std::string> rowIds(const std::vector<TraceRow>& rows) {
    std::vector<std::string> out;
    for (const TraceRow& row : rows) out.push_back(row.id);
    return out;
}

// 入向的各项写成“集合:类型:字段”。
std::vector<std::string> inboundOf(const TraceGroup& group) {
    std::vector<std::string> out;
    for (const TraceGroup::Inbound& entry : group.inbound) {
        out.push_back(entry.collection + ':' + entry.holderType + ':' + entry.field);
    }
    return out;
}

const TraceGroup* groupOf(const DocumentTrace& trace, const std::string& key) {
    for (const TraceGroup& group : trace.groups) {
        if (group.key == key) return &group;
    }
    return nullptr;
}

std::vector<std::string> keysOf(const DocumentTrace& trace) {
    std::vector<std::string> out;
    for (const TraceGroup& group : trace.groups) out.push_back(group.key);
    return out;
}

// 两组是不是一样：组头、篇数、行、找不到的编号。行比编号、子文件夹和能不能展开。
bool sameGroup(const TraceGroup& a, const TraceGroup& b) {
    const auto rows = [](const std::vector<TraceRow>& items) {
        std::vector<std::string> out;
        for (const TraceRow& row : items) {
            out.push_back(row.id + "|" + row.folder + "|" + (row.expandable ? "+" : "-"));
        }
        return out;
    };
    return a.key == b.key && a.side == b.side && a.kind == b.kind && a.holderType == b.holderType &&
           a.field == b.field && a.targetTypes == b.targetTypes && a.collections == b.collections &&
           inboundOf(a) == inboundOf(b) && a.ids == b.ids && a.total == b.total && rows(a.items) == rows(b.items) &&
           a.missing == b.missing && a.missingInfo.size() == b.missingInfo.size();
}

// 让一句话抛出的错误码，没抛时是空。
template <typename Fn>
std::string codeOf(Fn&& fn) {
    try {
        fn();
    } catch (const Error& error) {
        return error.code;
    }
    return std::string();
}

FieldValue text(std::string value) { return FieldValue::makeString(std::move(value)); }

FieldValue strings(std::vector<std::string> items) {
    FieldValue::Sequence sequence;
    for (std::string& item : items) sequence.push_back(text(std::move(item)));
    return FieldValue::makeSequence(std::move(sequence));
}

}  // namespace

TEST_CASE("the trace of a document lists its upstream, downstream and related groups in order") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("requirements/REQ-0002.md", document("requirement", "REQ-0002", "state: released\ntasks: [T-0001]\n"));
    dir.write("tasks/T-0001.md", document("task", "登录功能",
                                          "state: todo\nrequirement: REQ-0001\ndepends: [T-0002, T-0009]\n"
                                          "conflict: [T-0003]\nlinked: REQ-0001\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: done\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "conflict: [T-0001]\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0001/T-0005.md", document("task", "T-0005"));
    dir.write("notes/N-0001.md", document("note", "N-0001", "task: T-0001\n"));
    dir.write("notes/N-0002.md", document("note", "N-0002", "blocking: [T-0001]\n"));
    Library library(dir.path);

    const DocumentTrace trace = test::trace(library, "T-0001", 50, false);
    // 上游（字段的顺序）、下游（类型的名字顺序）、子项、相关（自己的在前，对面的在后）。
    // 任务类型有两个集合：下游和相关（对面那一头）每个集合各一组，按集合的名字排。
    // 这一篇的正文里没有链接：正文链接的两组空着就不出。
    CHECK(keysOf(trace) ==
          list("up:requirement", "up:depends", "down:notes:task", "down:archive:depends", "down:tasks:depends",
               "down:@children", "rel:conflict", "rel:linked", "rel:notes:blocking"));

    const TraceGroup& requirement = *groupOf(trace, "up:requirement");
    CHECK(requirement.side == TraceGroup::Side::Upstream);
    CHECK(requirement.kind == TraceGroup::Kind::Field);
    CHECK(requirement.holderType == "task");
    CHECK(requirement.field == "requirement");
    CHECK(requirement.targetTypes == list("requirement"));
    CHECK(*requirement.ids == list("REQ-0001"));
    CHECK(requirement.collections == list("requirements"));
    CHECK(requirement.inbound.empty());
    CHECK(requirement.total == 1);
    REQUIRE(requirement.items.size() == 1);
    // 行是紧凑的：编号、标题、类型、集合、子文件夹和有没有错误，没有字段、问题，也没有任何判断。
    CHECK(requirement.items[0].id == "REQ-0001");
    CHECK(requirement.items[0].title == "REQ-0001");
    CHECK(requirement.items[0].type == "requirement");
    CHECK(requirement.items[0].collection == "requirements");
    CHECK(requirement.items[0].folder.empty());
    CHECK(requirement.items[0].hasErrors == false);
    CHECK_FALSE(requirement.items[0].value.has_value());
    // 需求自己有相关字段：能展开。
    CHECK(requirement.items[0].expandable == true);
    CHECK(requirement.missing.empty());

    const TraceGroup& depends = *groupOf(trace, "up:depends");
    CHECK(depends.holderType == "task");
    CHECK(depends.targetTypes == list("task"));
    CHECK(*depends.ids == list("T-0002", "T-0009"));
    // 找不到的编号不占篇数，单独报出来。
    CHECK(depends.missing == list("T-0009"));
    CHECK(depends.total == 1);
    CHECK(rowIds(depends.items) == list("T-0002"));

    const TraceGroup& notes = *groupOf(trace, "down:notes:task");
    CHECK(notes.side == TraceGroup::Side::Downstream);
    CHECK(notes.kind == TraceGroup::Kind::Field);
    CHECK(!notes.ids.has_value());
    CHECK(notes.holderType == "note");
    CHECK(notes.field == "task");
    CHECK(notes.targetTypes == list("note"));
    CHECK(inboundOf(notes) == list("notes:note:task"));
    CHECK(notes.total == 1);
    CHECK(rowIds(notes.items) == list("N-0001"));
    CHECK(notes.items[0].expandable == true);

    const TraceGroup& children = *groupOf(trace, "down:@children");
    CHECK(children.kind == TraceGroup::Kind::Children);
    CHECK(children.field.empty());
    CHECK(children.targetTypes == list("task"));
    CHECK(inboundOf(children) == list("tasks:task:"));
    CHECK(rowIds(children.items) == list("T-0005"));
    CHECK(children.items[0].folder == "T-0001");

    // 自指的相关两头读的是同一个字段：T-0003 和 T-0001 互相冲突，只列一次。
    const TraceGroup& conflict = *groupOf(trace, "rel:conflict");
    CHECK(conflict.side == TraceGroup::Side::Related);
    CHECK(conflict.kind == TraceGroup::Kind::Field);
    CHECK(*conflict.ids == list("T-0003"));
    CHECK(inboundOf(conflict) == list("archive:task:conflict", "tasks:task:conflict"));
    CHECK(conflict.total == 1);
    CHECK(rowIds(conflict.items) == list("T-0003"));

    // 两头都写了的相关并成一组：自己指向的需求在前，指向自己的在后。
    const TraceGroup& linked = *groupOf(trace, "rel:linked");
    CHECK(linked.holderType == "task");
    CHECK(linked.targetTypes == list("requirement"));
    CHECK(*linked.ids == list("REQ-0001"));
    CHECK(linked.collections == list("requirements"));
    CHECK(inboundOf(linked) == list("requirements:requirement:tasks"));
    CHECK(linked.total == 2);
    CHECK(rowIds(linked.items) == list("REQ-0001", "REQ-0002"));

    // 没并进去的对面那一头各成一组，和下游一样读。
    const TraceGroup& blocking = *groupOf(trace, "rel:notes:blocking");
    CHECK(blocking.side == TraceGroup::Side::Related);
    CHECK(blocking.holderType == "note");
    CHECK(blocking.targetTypes == list("note"));
    CHECK(!blocking.ids.has_value());
    CHECK(rowIds(blocking.items) == list("N-0002"));
}

TEST_CASE("body links add two groups after the field groups and take no part in anything") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // T-0001 的正文链到 REQ-0001 两次（算一条）和一个打不开的地址；N-0001 从正文链到 T-0001。
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("tasks/T-0001.md",
              "---\ntype: task\ntitle: T-0001\nstate: todo\n---\n见 [需求](REQ-0001.md)、[又是它](REQ-0001.md) 和 [没有的](REQ-0099.md)。\n");
    dir.write("notes/N-0001.md", "---\ntype: note\ntitle: N-0001\n---\n提到 [任务](T-0001.md)。\n");
    Library library(dir.path);

    const DocumentTrace trace = test::trace(library, "T-0001", 50, false);
    // 上游字段之后是正文链接到谁；字段下游和子项之后是谁从正文链过来。正文写的是路径，所以没有 ids。
    const std::vector<std::string> keys = keysOf(trace);
    const auto at = [&](const char* key) { return std::find(keys.begin(), keys.end(), std::string(key)); };
    REQUIRE(at("up:depends") < keys.end());
    REQUIRE(at("up:@links") < keys.end());
    REQUIRE(at("down:notes:task") < keys.end());
    CHECK(at("up:depends") < at("up:@links"));
    CHECK(at("up:@links") < at("down:notes:task"));
    CHECK(at("down:@children") < at("down:@links"));
    CHECK(at("down:@links") < at("rel:conflict"));

    const TraceGroup& up = *groupOf(trace, "up:@links");
    CHECK(up.kind == TraceGroup::Kind::Links);
    CHECK(up.side == TraceGroup::Side::Upstream);
    CHECK(up.holderType == "task");
    CHECK(up.field.empty());
    CHECK(!up.ids.has_value());
    CHECK(up.collections.empty());
    CHECK(up.inbound.empty());
    CHECK(up.targetTypes == list("requirement"));
    CHECK(up.total == 1);
    CHECK(rowIds(up.items) == list("REQ-0001"));
    CHECK(up.missing == list("REQ-0099.md"));
    REQUIRE(up.missingInfo.size() == 1);
    CHECK(up.missingInfo[0].ref == "REQ-0099.md");
    CHECK(up.missingInfo[0].reason == "notFound");
    CHECK(up.missingInfo[0].target.empty());

    const TraceGroup& down = *groupOf(trace, "down:@links");
    CHECK(down.kind == TraceGroup::Kind::Links);
    CHECK(down.side == TraceGroup::Side::Downstream);
    CHECK(down.holderType.empty());
    CHECK(down.field.empty());
    CHECK(!down.ids.has_value());
    CHECK(down.inbound.empty());
    CHECK(down.targetTypes == list("note"));
    CHECK(down.total == 1);
    CHECK(rowIds(down.items) == list("N-0001"));
    CHECK(down.missing.empty());

    // 整条关系：按被链接的文档分组，目标不限类型；missing 按写它的文档记。
    const RelationTrace links = test::relation(library, "task", kLinksRelation, std::nullopt, false);
    CHECK(links.type == "task");
    CHECK(std::string(kLinksRelation) == links.field);
    CHECK(links.list);
    CHECK(links.targetTypes.empty());
    REQUIRE(links.groups.size() == 1);
    CHECK(links.groups[0].id == "REQ-0001");
    CHECK(links.groups[0].holders == list("T-0001"));
    REQUIRE(links.missing.size() == 1);
    CHECK(links.missing[0].id == "T-0001");
    CHECK(links.missing[0].ref == "REQ-0099.md");
    CHECK(links.missing[0].reason == "notFound");

    // 一批节点一起读和各读各的一样：邻接一次建好，整批共用。pageSize 为 0 是只要组头，这里要行。
    test::TraceSpec request;
    request.ids = list("T-0001", "N-0001");
    request.pageSize = 50;
    const std::vector<NodeTrace> batch = test::traces(library, request, false);
    REQUIRE(batch.size() == 2);
    CHECK(keysOf(batch[0].trace) == keys);
    CHECK(keysOf(batch[1].trace) ==
          list("up:task", "up:sibling", "up:@links", "down:notes:sibling", "down:@children", "rel:blocking"));
    const TraceGroup* fromNote = groupOf(batch[1].trace, "up:@links");
    REQUIRE(fromNote != nullptr);
    CHECK(rowIds(fromNote->items) == list("T-0001"));
}

TEST_CASE("a reference the interface calls affects groups like a plain one: the holder lists what it points at, the target sees what points at it") {
    test::TempDir dir;
    dir.write("types/requirement.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [draft, released], done: [released] }\n");
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [open, closed], done: [closed] }\n"
              "  items: { type: refs, of: requirement, trace: affects }\n");
    dir.write("requirements/collection.yaml", std::string("type: requirement\nidPrefix: REQ\n") + kViews);
    dir.write("reports/collection.yaml", std::string("type: report\nidPrefix: PR\n") + kViews);
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("reports/PR-0001.md", document("report", "PR-0001", "state: open\nitems: [REQ-0001, REQ-0009]\n"));
    dir.write("reports/PR-0002.md", document("report", "PR-0002", "state: closed\nitems: [REQ-0001]\n"));
    Library library(dir.path);

    // 持有方那一头和不写 trace 的有向关系一样：上游组，按编号取。子项那一组和别的文档一样照常有。
    const DocumentTrace report = test::trace(library, "PR-0001", 50, false);
    CHECK(keysOf(report) == list("up:items", "down:@children"));
    const TraceGroup& items = *groupOf(report, "up:items");
    CHECK(items.side == TraceGroup::Side::Upstream);
    CHECK(items.targetTypes == list("requirement"));
    CHECK(*items.ids == list("REQ-0001", "REQ-0009"));
    CHECK(items.missing == list("REQ-0009"));
    CHECK(rowIds(items.items) == list("REQ-0001"));

    // 被指向的那一头是下游组：列的是指向它的报告。“还有几篇没做完”由界面在投影上算。
    const DocumentTrace requirement = test::trace(library, "REQ-0001", 50, false);
    CHECK(keysOf(requirement) == list("down:reports:items", "down:@children"));
    const TraceGroup& reports = *groupOf(requirement, "down:reports:items");
    CHECK(reports.side == TraceGroup::Side::Downstream);
    CHECK(reports.targetTypes == list("report"));
    CHECK(reports.total == 2);
    CHECK(rowIds(reports.items) == list("PR-0001", "PR-0002"));

    // 整条关系照常给出；带上 by 就有持有方的分布。
    const RelationTrace relation = test::relation(library, "report", "items", std::string("state"), false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].holders == list("PR-0001", "PR-0002"));
    CHECK(tally(*relation.groups[0].distribution) == list("open=1", "closed=1", "unset=0"));
}

TEST_CASE("a reference marked symmetric is a related group on both ends") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  conflict: { type: ref, of: task, symmetric: true }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "conflict: T-0002\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "depends: [T-0001]\n"));
    Library library(dir.path);

    // 自指的相关字段两头读的是同一个字段，并成一组；depends 照旧是有向的。
    const std::vector<std::string> expected = list("up:depends", "down:tasks:depends", "down:@children", "rel:conflict");
    const DocumentTrace first = test::trace(library, "T-0001", 50, false);
    CHECK(keysOf(first) == expected);
    const TraceGroup& conflict = *groupOf(first, "rel:conflict");
    CHECK(conflict.side == TraceGroup::Side::Related);
    CHECK(conflict.holderType == "task");
    CHECK(conflict.field == "conflict");
    REQUIRE(conflict.ids.has_value());
    CHECK(*conflict.ids == list("T-0002"));
    CHECK(rowIds(conflict.items) == list("T-0002"));
    REQUIRE(conflict.inbound.size() == 1);
    CHECK(conflict.inbound[0].collection == "tasks");
    CHECK(conflict.inbound[0].field == "conflict");

    // 对面那一头自己没写这个字段，也从同一个组读到指过来的那一篇。
    const DocumentTrace second = test::trace(library, "T-0002", 50, false);
    CHECK(keysOf(second) == expected);
    const TraceGroup& theirs = *groupOf(second, "rel:conflict");
    CHECK(theirs.ids->empty());
    CHECK(rowIds(theirs.items) == list("T-0001"));

    // 整条关系照常给出。
    const RelationTrace relation = test::relation(library, "task", "conflict", std::nullopt, false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].holders == list("T-0001"));
}

TEST_CASE("a document is listed whatever its state: the engine has no notion of dropped, the interface decides on the projection") {
    test::TempDir dir;
    // 状态上声明了作废取值、依赖字段带独立性声明：都只是透传给界面的声明，引擎照实列出每一篇、每一条边。
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, doing, done], done: [done], dropped: [doing] }\n"
              "  reviewer: { type: strings }\n"
              "  depends: { type: refs, of: task, trace: depends, independent: { by: reviewer, from: reviewer } }\n");
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: doing\nreviewer: [同一个人]\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: todo\nreviewer: [同一个人]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: doing\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: []\n"));
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: doing\ndepends: [T-0006]\n"));
    dir.write("tasks/T-0006.md", document("task", "T-0006", "state: todo\ndepends: [T-0005]\n"));
    Library library(dir.path);
    CHECK(library.type("task", true)->issues.empty());

    // 整条关系：三篇被指着，各是一个组；没有“没设置”和“没被指向”的清单。
    const RelationTrace relation = test::relation(library, "task", "depends", std::nullopt, false);
    REQUIRE(relation.groups.size() == 3);
    CHECK(relation.groups[0].id == "T-0002");
    CHECK(relation.groups[0].holders == list("T-0001"));
    CHECK(relation.groups[1].id == "T-0005");
    CHECK(relation.groups[1].holders == list("T-0006"));
    CHECK(relation.groups[2].id == "T-0006");
    CHECK(relation.groups[2].holders == list("T-0005"));
    CHECK(relation.missing.empty());

    // 单篇：T-0006 指着 T-0005，列出来；T-0002 被 T-0001 指着，列出来。行上不带作废不作废。
    const DocumentTrace fromSix = test::trace(library, "T-0006", 50, false);
    const TraceGroup* up = groupOf(fromSix, "up:depends");
    REQUIRE(up != nullptr);
    CHECK(rowIds(up->items) == list("T-0005"));
    CHECK(up->total == 1);
    const DocumentTrace fromTwo = test::trace(library, "T-0002", 50, false);
    const TraceGroup* down = groupOf(fromTwo, "down:tasks:depends");
    REQUIRE(down != nullptr);
    CHECK(rowIds(down->items) == list("T-0001"));
    CHECK(down->total == 1);
}

TEST_CASE("a reference whose of lists several types finds its targets in every one of them") {
    test::TempDir dir;
    dir.write("types/item.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [new, old], done: [old] }\n");
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    // 指向两个类型：东西和备注。备注没有枚举字段。
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [open, closed], done: [closed] }\n"
              "  items: { type: refs, of: [item, note], trace: affects }\n");
    dir.write("items/collection.yaml", std::string("type: item\nidPrefix: I\n") + kViews);
    dir.write("notes/collection.yaml", std::string("type: note\nidPrefix: N\n") + kViews);
    dir.write("reports/collection.yaml", std::string("type: report\nidPrefix: R\n") + kViews);
    dir.write("items/I-0001.md", document("item", "I-0001", "state: new\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\n"));
    dir.write("notes/N-0001.md", document("note", "N-0001"));
    dir.write("notes/N-0002.md", document("note", "N-0002"));
    dir.write("reports/R-0001.md",
              document("report", "R-0001", "state: open\nitems: [I-0001, N-0001, I-0009]\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002", "state: closed\nitems: [I-0001]\n"));
    // 指向了列表之外的类型（另一篇报告）：类型对不上。
    dir.write("reports/R-0003.md", document("report", "R-0003", "items: [R-0001]\n"));
    Library library(dir.path);

    // 持有方那一头是一组：列的是两个类型的文档，按字段里的顺序。
    const DocumentTrace report = test::trace(library, "R-0001", 50, false);
    const TraceGroup& items = *groupOf(report, "up:items");
    CHECK(items.targetTypes == list("item", "note"));
    CHECK(items.collections == list("items", "notes"));
    CHECK(rowIds(items.items) == list("I-0001", "N-0001"));
    CHECK(items.missing == list("I-0009"));

    // 被指向的每一个类型都看得到指向它的报告。
    const DocumentTrace item = test::trace(library, "I-0001", 50, false);
    const TraceGroup& itemReports = *groupOf(item, "down:reports:items");
    CHECK(itemReports.targetTypes == list("report"));
    CHECK(itemReports.total == 2);
    CHECK(rowIds(itemReports.items) == list("R-0001", "R-0002"));
    const DocumentTrace note = test::trace(library, "N-0001", 50, false);
    CHECK(groupOf(note, "down:reports:items")->total == 1);

    // 整条关系：被指向的两个类型合在一起看，按被指向的文档排。
    const RelationTrace relation = test::relation(library, "report", "items", std::nullopt, false);
    CHECK(relation.targetTypes == list("item", "note"));
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "I-0001");
    CHECK(relation.groups[0].holders == list("R-0001", "R-0002"));
    CHECK(relation.groups[1].id == "N-0001");
    CHECK(relation.groups[1].holders == list("R-0001"));
    // 找不到的两个：一个编号不存在，一个类型对不上。
    CHECK(relation.missing.size() == 2);

    // 类型对不上：问题上说清 of 写的是哪几个类型。
    const auto wrong = library.document("R-0003", true);
    REQUIRE(wrong != nullptr);
    const Issue* mismatch = nullptr;
    for (const Issue& issue : wrong->issues) {
        if (issue.code == issue_code::kDocRefTypeMismatch) mismatch = &issue;
    }
    REQUIRE(mismatch != nullptr);
    CHECK(mismatch->detail == "referenced document is of type report, not one of: item, note");
    REQUIRE(mismatch->params.size() == 4);
    CHECK(mismatch->params[2] == Issue::Param("of", "item, note"));
}

// 引用解析只有六种结果：有效、类型不符、已删除、找不到、撞号、连编号的形状都不是。除有效外都进 missing，带着原因；
// 类型不符时另带那篇的句柄，界面好点开。
TEST_CASE("a reference resolves into one of six states, and every state but valid reaches missing with its reason") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  next: { type: ref, of: task }\n"
              "  many: { type: refs, of: task }\n");
    dir.write("types/note.yaml", kLeafType);
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("notes/collection.yaml", std::string("type: note\nidPrefix: N\n") + kViews);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    // 撞号：同一个编号两篇。
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    dir.write("tasks/sub/T-0002.md", document("task", "T-0002"));
    // 别的类型的文档：编号在，类型不对。
    dir.write("notes/N-0001.md", document("note", "N-0001"));
    dir.write("tasks/T-0003.md",
              document("task", "T-0003", "next: T-0003\nmany: [T-0001, N-0001, T-0099, T-0002, not-a-number, T-0004]\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004"));
    Library library(dir.path);
    library.remove("T-0004", library.document("T-0004", true)->rev);

    const DocumentTrace trace = test::trace(library, "T-0003", 50, true);
    const TraceGroup* many = groupOf(trace, "up:many");
    REQUIRE(many != nullptr);
    CHECK(rowIds(many->items) == list("T-0001"));
    CHECK(many->total == 1);
    CHECK(many->missing == list("N-0001", "T-0099", "T-0002", "not-a-number", "T-0004"));
    REQUIRE(many->missingInfo.size() == 5);
    CHECK(many->missingInfo[0].ref == "N-0001");
    CHECK(many->missingInfo[0].reason == "typeMismatch");
    CHECK(many->missingInfo[0].target == "N-0001");
    CHECK(many->missingInfo[1].ref == "T-0099");
    CHECK(many->missingInfo[1].reason == "notFound");
    CHECK(many->missingInfo[1].target.empty());
    CHECK(many->missingInfo[2].ref == "T-0002");
    CHECK(many->missingInfo[2].reason == "ambiguous");
    CHECK(many->missingInfo[3].ref == "not-a-number");
    CHECK(many->missingInfo[3].reason == "malformed");
    CHECK(many->missingInfo[4].ref == "T-0004");
    CHECK(many->missingInfo[4].reason == "deleted");
    // 指向自己的也是有效边：展开之后那一篇就是它自己。
    const TraceGroup* self = groupOf(trace, "up:next");
    REQUIRE(self != nullptr);
    CHECK(rowIds(self->items) == list("T-0003"));
    CHECK(self->missing.empty());

    // 整条关系的 missing 同样带原因；只要 missing 时一模一样。
    const RelationTrace relation = test::relation(library, "task", "many", std::nullopt, false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].holders == list("T-0003"));
    REQUIRE(relation.missing.size() == 5);
    CHECK(relation.missing[0].reason == "typeMismatch");
    CHECK(relation.missing[0].target == "N-0001");
    CHECK(relation.missing[1].reason == "notFound");
    CHECK(relation.missing[2].reason == "ambiguous");
    CHECK(relation.missing[3].reason == "malformed");
    CHECK(relation.missing[4].reason == "deleted");
    const RelationTrace only = test::relation(library, "task", "many", std::nullopt, false, true);
    CHECK(only.groups.empty());
    CHECK(only.missing.size() == 5);
}

TEST_CASE("the parent in a numbered folder, missing parents and documents without a number") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    dir.write("tasks/T-0001/T-0002.md", document("task", "T-0002", "depends: [T-0001]\n"));
    // 以一个不存在的编号命名的文件夹：里面的文档缺上级。
    dir.write("tasks/T-0042/T-0003.md", document("task", "T-0003"));
    // 普通的分组文件夹：没有上级。
    dir.write("tasks/backlog/T-0004.md", document("task", "T-0004"));
    // 文件名不是编号：路径型 id。
    dir.write("tasks/T-0001/misc.md", document("task", "杂项"));
    dir.write("leaves/L-0001.md", document("leaf", "L-0001"));
    dir.write("leaves/L-0001/misc.md", document("leaf", "杂项"));
    Library library(dir.path);

    // 上级：所在的文件夹以那一篇的编号命名。排在字段的各组后面，在下游之前。
    const DocumentTrace child = test::trace(library, "T-0002", 50, false);
    CHECK(keysOf(child) ==
          list("up:requirement", "up:depends", "up:@parent", "down:notes:task", "down:archive:depends",
               "down:tasks:depends", "down:@children", "rel:conflict", "rel:linked", "rel:notes:blocking"));
    const TraceGroup& parent = *groupOf(child, "up:@parent");
    CHECK(parent.side == TraceGroup::Side::Upstream);
    CHECK(parent.kind == TraceGroup::Kind::Parent);
    CHECK(parent.field.empty());
    CHECK(parent.holderType == "task");
    CHECK(parent.targetTypes == list("task"));
    CHECK(*parent.ids == list("T-0001"));
    CHECK(parent.collections == list("tasks"));
    CHECK(parent.total == 1);
    CHECK(rowIds(parent.items) == list("T-0001"));

    // 缺上级：文件夹在，那一篇不在。别的组照常。
    const DocumentTrace orphan = test::trace(library, "T-0003", 50, false);
    CHECK(keysOf(orphan) == keysOf(child));
    CHECK(groupOf(orphan, "up:@parent")->total == 0);
    CHECK(groupOf(orphan, "up:@parent")->items.empty());
    CHECK(groupOf(orphan, "up:@parent")->missing == list("T-0042"));

    // 普通的分组文件夹里没有上级。
    const DocumentTrace grouped = test::trace(library, "T-0004", 50, false);
    CHECK(groupOf(grouped, "up:@parent") == nullptr);

    // 子项在同名文件夹里，只含这一层；文件名不是编号的也在里面，带着它的错误。
    const DocumentTrace root = test::trace(library, "T-0001", 50, false);
    const TraceGroup& children = *groupOf(root, "down:@children");
    CHECK(children.total == 2);
    CHECK(rowIds(children.items) == list("T-0002", "~tasks/T-0001/misc.md"));
    CHECK(children.items[0].folder == "T-0001");
    CHECK(children.items[1].folder == "T-0001");
    CHECK(children.items[0].hasErrors == false);
    CHECK(children.items[1].hasErrors == true);
    CHECK(children.items[1].expandable == true);  // 任务类型有引用字段

    // 路径型 id 的文档有上级，没有子项那一组：它没有可以拿来命名文件夹的编号。
    const DocumentTrace misc = test::trace(library, "~tasks/T-0001/misc.md", 50, false);
    CHECK(keysOf(misc) ==
          list("up:requirement", "up:depends", "up:@parent", "down:notes:task", "down:archive:depends",
               "down:tasks:depends", "rel:conflict", "rel:linked", "rel:notes:blocking"));
    CHECK(rowIds(groupOf(misc, "up:@parent")->items) == list("T-0001"));

    // 没有关系也没有人指向的类型：带编号的只有子项那一组，路径型的一组都没有，所以不能再展开。
    const DocumentTrace leaf = test::trace(library, "L-0001", 50, false);
    CHECK(keysOf(leaf) == list("down:@children"));
    CHECK(rowIds(leaf.groups[0].items) == list("~leaves/L-0001/misc.md"));
    CHECK(leaf.groups[0].items[0].expandable == false);
    const DocumentTrace leafMisc = test::trace(library, "~leaves/L-0001/misc.md", 50, false);
    CHECK(keysOf(leafMisc) == list("up:@parent"));
    CHECK(leafMisc.groups[0].items[0].id == "L-0001");
    CHECK(leafMisc.groups[0].items[0].expandable == true);
}

TEST_CASE("a reference without of only looks in the document's own collection, one with of in every collection of that type") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 归档里也是任务：任务类型的第二个集合。
    dir.write("archive/A-0001.md", document("task", "A-0001", "state: done\n"));
    dir.write("archive/A-0002.md", document("task", "A-0002", "depends: [T-0001]\n"));
    dir.write("tasks/T-0001.md", document("task", "T-0001", "depends: [A-0001]\n"));
    // 没写 of 的引用只在文档自己所在的集合里找。
    dir.write("notes/N-0001.md", document("note", "N-0001", "sibling: N-0002\n"));
    dir.write("notes/N-0002.md", document("note", "N-0002"));
    dir.write("notes/N-0003.md", document("note", "N-0003", "sibling: A-0001\n"));
    Library library(dir.path);
    // 返回的追溯要先接住：组是它里面的，它没了组也就没了。
    const DocumentTrace first = test::trace(library, "T-0001", 50, false);

    // 写了 of 的到那个类型的各个集合里找。
    const TraceGroup& depends = *groupOf(first, "up:depends");
    CHECK(depends.collections == list("archive", "tasks"));
    CHECK(rowIds(depends.items) == list("A-0001"));
    CHECK(depends.missing.empty());
    // 下游：持有它的类型的每个集合各一组，按集合的名字排。
    CHECK(keysOf(first) ==
          list("up:requirement", "up:depends", "down:notes:task", "down:archive:depends", "down:tasks:depends",
               "down:@children", "rel:conflict", "rel:linked", "rel:notes:blocking"));
    CHECK(rowIds(groupOf(first, "down:archive:depends")->items) == list("A-0002"));
    CHECK(groupOf(first, "down:tasks:depends")->total == 0);

    // 没写 of 的只认文档自己所在的集合。
    const DocumentTrace note = test::trace(library, "N-0001", 50, false);
    const TraceGroup& sibling = *groupOf(note, "up:sibling");
    CHECK(sibling.targetTypes == list("note"));
    CHECK(sibling.collections == list("notes"));
    CHECK(rowIds(sibling.items) == list("N-0002"));
    const DocumentTrace stranger = test::trace(library, "N-0003", 50, false);
    CHECK(groupOf(stranger, "up:sibling")->total == 0);
    CHECK(groupOf(stranger, "up:sibling")->missing == list("A-0001"));
}

TEST_CASE("a group lists only its first page while total counts the whole group; a distribution comes with by on the whole relation") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: todo\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: done\ndepends: [T-0001]\n"));
    // 没有状态。
    dir.write("tasks/T-0004.md", document("task", "T-0004", "depends: [T-0001]\n"));
    // 取值表之外的取值：行上带着错误。
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: paused\ndepends: [T-0001]\n"));
    Library library(dir.path);

    const DocumentTrace paged = test::trace(library, "T-0001", 2, false);
    const TraceGroup& page = *groupOf(paged, "down:tasks:depends");
    CHECK(page.total == 4);
    CHECK(rowIds(page.items) == list("T-0002", "T-0003"));
    CHECK(page.items[0].folder.empty());

    // 一页装得下时全在。
    const DocumentTrace five = test::trace(library, "T-0001", 5, false);
    CHECK(rowIds(groupOf(five, "down:tasks:depends")->items) == list("T-0002", "T-0003", "T-0004", "T-0005"));

    // 行上的状态由调用方用 by 挑一个枚举字段：没值的给空串，类型里没有这个字段的不带。取值是取值本身，显示名由界面排。
    const std::vector<TraceRow> rows = test::rows(library, list("T-0003", "T-0004", "T-0005"), std::string("state"), false);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].value == std::optional<std::string>("done"));
    CHECK(rows[1].value == std::optional<std::string>(""));
    CHECK(rows[2].value == std::optional<std::string>("paused"));
    CHECK(rows[2].hasErrors == true);

    // 整条关系带上 by：每组再带持有方按它的分布，按整组数，不是按哪一页。
    const RelationTrace by = test::relation(library, "task", "depends", std::string("state"), false);
    REQUIRE(by.groups.size() == 1);
    REQUIRE(by.groups[0].distribution.has_value());
    CHECK(by.groups[0].distribution->field == "state");
    CHECK(tally(*by.groups[0].distribution) == list("todo=1", "doing=0", "done=1", "paused=1", "unset=1"));
    const RelationTrace plain = test::relation(library, "task", "depends", std::nullopt, false);
    CHECK_FALSE(plain.groups[0].distribution.has_value());

    CHECK(codeOf([&] { test::trace(library, "T-0001", 0, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { test::trace(library, "T-0001", 501, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { test::trace(library, "T-0099", 50, false); }) == errors::kDocNotFound);
    CHECK(codeOf([&] { test::trace(library, "T-0001", kMaxPageSize, false); }).empty());
}

TEST_CASE("the relation of a reference field groups the holders by the document they point at") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: done\ndepends: [T-0002, T-0099]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: todo\ndepends: [T-0001]\n"));
    // 字段没设置。
    dir.write("tasks/T-0003.md", document("task", "T-0003"));
    // 空列表也是没设置。
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: []\n"));
    // 编号对、类型不对：找不到。
    dir.write("archive/A-0001.md", document("task", "A-0001", "depends: [REQ-0001, T-0001]\n"));
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001"));
    dir.write("notes/N-0001.md", document("note", "N-0001", "task: T-0001\n"));
    Library library(dir.path);

    const RelationTrace relation = test::relation(library, "task", "depends", std::nullopt, false);
    CHECK(relation.type == "task");
    CHECK(relation.field == "depends");
    CHECK(relation.list == true);
    CHECK(relation.targetTypes == list("task"));
    // 按被指向的文档排；持有方是那个类型的各个集合里的，归档的也在。
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].total == 2);
    CHECK(relation.groups[0].holders == list("A-0001", "T-0002"));
    CHECK(relation.groups[1].id == "T-0002");
    CHECK(relation.groups[1].holders == list("T-0001"));
    CHECK(!relation.groups[0].distribution.has_value());
    // 没设置字段的文档不在关系里：没有清单，界面拿投影自己算“无来源”。
    // 指向不存在编号的引用：哪一篇、指向谁。
    REQUIRE(relation.missing.size() == 2);
    CHECK(relation.missing[0].id == "A-0001");
    CHECK(relation.missing[0].ref == "REQ-0001");
    CHECK(relation.missing[0].reason == "typeMismatch");
    CHECK(relation.missing[1].id == "T-0001");
    CHECK(relation.missing[1].ref == "T-0099");
    CHECK(relation.missing[1].reason == "notFound");

    // 带上 by：每组再带持有方按它的分布。
    const RelationTrace by = test::relation(library, "task", "depends", std::string("state"), false);
    REQUIRE(by.groups.size() == 2);
    REQUIRE(by.groups[0].distribution.has_value());
    CHECK(by.groups[0].distribution->field == "state");
    CHECK(tally(*by.groups[0].distribution) == list("todo=1", "doing=0", "done=0", "unset=1"));
    CHECK(tally(*by.groups[1].distribution) == list("todo=0", "doing=0", "done=1", "unset=0"));

    // 单个引用，指向别的类型。
    const RelationTrace plain = test::relation(library, "note", "task", std::nullopt, false);
    CHECK(plain.list == false);
    CHECK(plain.targetTypes == list("task"));
    REQUIRE(plain.groups.size() == 1);
    CHECK(plain.groups[0].id == "T-0001");
    CHECK(plain.groups[0].holders == list("N-0001"));

    CHECK(codeOf([&] { test::relation(library, "nope", "depends", std::nullopt, false); }) == errors::kTypeNotFound);
    CHECK(codeOf([&] { test::relation(library, "task", "title", std::nullopt, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { test::relation(library, "task", "nope", std::nullopt, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { test::relation(library, "task", "depends", std::string("title"), false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { test::relation(library, "task", "depends", std::string("nope"), false); }) == errors::kBadRequest);
}

TEST_CASE("the folder hierarchy is one relation too: parents with their children, and missing parents") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    dir.write("tasks/T-0001/T-0002.md", document("task", "T-0002", "state: done\n"));
    // 以一个不存在的编号命名的文件夹：里面的文档缺上级。
    dir.write("tasks/T-0042/T-0003.md", document("task", "T-0003", "state: todo\n"));
    // 普通的分组文件夹：没有上级。
    dir.write("tasks/backlog/T-0004.md", document("task", "T-0004"));
    // 文件名不是编号：路径型 id，也有它的上级。
    dir.write("tasks/T-0001/misc.md", document("task", "杂项"));
    // 同一个类型的另一个集合里各算各的：归档的编号是 A。
    dir.write("archive/A-0001.md", document("task", "A-0001"));
    dir.write("archive/A-0001/A-0002.md", document("task", "A-0002"));
    // 没有任何引用字段的类型也有这一条关系。
    dir.write("leaves/L-0001.md", document("leaf", "L-0001"));
    dir.write("leaves/L-0001/misc.md", document("leaf", "杂项"));
    Library library(dir.path);

    const RelationTrace relation = test::relation(library, "task", kChildrenRelation, std::nullopt, false);
    CHECK(relation.type == "task");
    CHECK(relation.field == "@children");
    CHECK(relation.list == true);
    CHECK(relation.targetTypes == list("task"));
    // 按上级排；子项按编号排，路径型 id 的也在，和单篇追溯里子项那一组一样。
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "A-0001");
    CHECK(relation.groups[0].holders == list("A-0002"));
    CHECK(relation.groups[1].id == "T-0001");
    CHECK(relation.groups[1].total == 2);
    CHECK(relation.groups[1].holders == list("T-0002", "~tasks/T-0001/misc.md"));
    // 没有上级的文档不在关系里。缺上级：文件夹在，那一篇不在，ref 是文件夹的名字。
    REQUIRE(relation.missing.size() == 1);
    CHECK(relation.missing[0].id == "T-0003");
    CHECK(relation.missing[0].ref == "T-0042");

    // by：子项按那个枚举字段的分布，口径同字段的关系。
    const RelationTrace by = test::relation(library, "task", kChildrenRelation, std::string("state"), false);
    REQUIRE(by.groups.size() == 2);
    REQUIRE(by.groups[0].distribution.has_value());
    CHECK(tally(*by.groups[0].distribution) == list("todo=0", "doing=0", "done=0", "unset=1"));
    CHECK(tally(*by.groups[1].distribution) == list("todo=0", "doing=0", "done=1", "unset=1"));

    // 没有引用字段的类型照样有：上级是 L-0001，子项是路径型 id 的那一篇。
    const RelationTrace leaves = test::relation(library, "leaf", kChildrenRelation, std::nullopt, false);
    REQUIRE(leaves.groups.size() == 1);
    CHECK(leaves.groups[0].id == "L-0001");
    CHECK(leaves.groups[0].holders == list("~leaves/L-0001/misc.md"));

    CHECK(codeOf([&] { test::relation(library, "nope", kChildrenRelation, std::nullopt, false); }) == errors::kTypeNotFound);
    CHECK(codeOf([&] { test::relation(library, "task", kChildrenRelation, std::string("title"), false); }) ==
          errors::kBadRequest);
    CHECK(codeOf([&] { test::relation(library, "task", "@parent", std::nullopt, false); }) == errors::kBadRequest);
}

TEST_CASE("rows come by id, in the order asked, and ids that are not there are left out") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 任务多一个枚举字段：行上的状态要能换成取它。
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, doing, done], done: [done] }\n"
              "  priority: { type: enum, values: [low, high] }\n");
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: done\npriority: high\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    dir.write("tasks/T-0001/misc.md", document("task", "杂项"));
    dir.write("leaves/L-0001.md", document("leaf", "L-0001"));
    Library library(dir.path);

    const std::vector<TraceRow> rows = test::rows(library, 
        list("~tasks/T-0001/misc.md", "T-0099", "REQ-0002", "L-0001", "T-0002", "T-0001"), std::nullopt, false);
    CHECK(rowIds(rows) == list("~tasks/T-0001/misc.md", "L-0001", "T-0002", "T-0001"));
    // 行的内容和单篇追溯里的行是同一个填法。没给 by 就没有 value。
    CHECK(rows[0].type == "task");
    CHECK(rows[0].collection == "tasks");
    CHECK(rows[0].folder == "T-0001");
    CHECK(rows[0].title == "杂项");
    CHECK(rows[0].hasErrors == true);
    CHECK_FALSE(rows[0].value.has_value());
    CHECK(rows[1].expandable == true);  // 带编号：有子项那一组
    CHECK(rows[2].folder == "");
    CHECK(rows[2].expandable == true);  // 任务类型有引用字段
    CHECK(rows[3].title == "T-0001");
    CHECK(rows[3].hasErrors == false);

    // by 指定行上的状态取哪个枚举字段。类型里没有这个枚举字段、或者它不是枚举字段时那一行没有 value，不报错：
    // 行可以跨类型。
    const std::vector<TraceRow> byPriority =
        test::rows(library, list("T-0001", "L-0001"), std::string("priority"), false);
    CHECK(byPriority[0].value == std::optional<std::string>("high"));
    CHECK_FALSE(byPriority[1].value.has_value());
    CHECK_FALSE(test::rows(library, list("T-0001"), std::string("title"), false)[0].value.has_value());
    CHECK_FALSE(test::rows(library, list("T-0001"), std::string("nope"), false)[0].value.has_value());

    // 保存之后读到的是新的，不用等重扫。
    Library::DocEdit edit;
    edit.hasFields = true;
    edit.fields.emplace_back("state", text("doing"));
    library.patch("T-0002", edit, library.document("T-0002", false)->rev);
    CHECK(test::rows(library, list("T-0002"), std::string("state"), false)[0].value == std::optional<std::string>("doing"));

    CHECK(test::rows(library, {}, std::nullopt, false).empty());
}

TEST_CASE("what is read right after a save is the saved state, without waiting for a rescan") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "depends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    dir.write("tasks/T-0003.md", document("task", "T-0003"));
    Library library(dir.path);
    const auto traceOf = [&](const char* id) { return test::trace(library, id, 50, false); };
    // 读完就比，不留到下一句。
    const auto upstream = [&](const char* id) { return rowIds(groupOf(traceOf(id), "up:depends")->items); };
    const auto downstream = [&](const char* id) { return rowIds(groupOf(traceOf(id), "down:tasks:depends")->items); };

    CHECK(upstream("T-0001") == list("T-0002"));
    CHECK(downstream("T-0002") == list("T-0001"));

    Library::DocEdit edit;
    edit.hasFields = true;
    edit.fields.emplace_back("depends", strings({"T-0003"}));
    library.patch("T-0001", edit, library.document("T-0001", false)->rev);

    // 不带重扫的参数：改的那一篇、指向谁、谁指向它，读到的都是新的。
    CHECK(upstream("T-0001") == list("T-0003"));
    CHECK(downstream("T-0002").empty());
    CHECK(downstream("T-0003") == list("T-0001"));
    const RelationTrace relation = test::relation(library, "task", "depends", std::nullopt, false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].id == "T-0003");
    CHECK(relation.groups[0].holders == list("T-0001"));
    CHECK(relation.missing.empty());

    // 存成环：读到的只是邻接。环由界面在投影上找。
    Library::DocEdit back;
    back.hasFields = true;
    back.fields.emplace_back("depends", strings({"T-0001"}));
    library.patch("T-0003", back, library.document("T-0003", false)->rev);
    const DocumentTrace loop = traceOf("T-0001");
    CHECK(rowIds(groupOf(loop, "up:depends")->items) == list("T-0003"));
    const DocumentTrace backToo = traceOf("T-0003");
    CHECK(rowIds(groupOf(backToo, "up:depends")->items) == list("T-0001"));
}

TEST_CASE("the groups of a document can be read one per relation instead of one per collection of the holder type") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("requirements/REQ-0002.md", document("requirement", "REQ-0002", "state: released\ntasks: [T-0001]\n"));
    dir.write("tasks/T-0001.md", document("task", "T-0001",
                                          "state: todo\nrequirement: REQ-0001\ndepends: [T-0002, T-0009]\n"
                                          "conflict: [T-0003]\nlinked: REQ-0001\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: done\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "conflict: [T-0001]\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: [T-0001]\n"));
    dir.write("archive/A-0002.md", document("task", "A-0002", "state: done\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0001/T-0005.md", document("task", "T-0005"));
    dir.write("notes/N-0001.md", document("note", "N-0001", "task: T-0001\n"));
    dir.write("notes/N-0002.md", document("note", "N-0002", "blocking: [T-0001]\n"));
    Library library(dir.path);

    const DocumentTrace whole = test::trace(library, "T-0001", 50, false, TraceGrouping::PerRelation);
    // 指向任务的依赖、任务的冲突各成一组，键里是持有方的类型；别的组和按集合分的一样。
    CHECK(keysOf(whole) ==
          list("up:requirement", "up:depends", "down:note:task", "down:task:depends", "down:@children", "rel:conflict",
               "rel:linked", "rel:note:blocking"));

    const TraceGroup& depends = *groupOf(whole, "down:task:depends");
    CHECK(inboundOf(depends) == list("archive:task:depends", "tasks:task:depends"));
    CHECK(depends.total == 2);
    // 行按集合再按编号排：归档的排在前面。
    CHECK(rowIds(depends.items) == list("A-0002", "T-0004"));

    const TraceGroup& conflict = *groupOf(whole, "rel:conflict");
    CHECK(inboundOf(conflict) == list("archive:task:conflict", "tasks:task:conflict"));
    CHECK(conflict.total == 1);
    CHECK(rowIds(conflict.items) == list("T-0003"));
    // 只在对面写了的相关：一条关系一组，和下游一样读。
    const TraceGroup& blocking = *groupOf(whole, "rel:note:blocking");
    CHECK(inboundOf(blocking) == list("notes:note:blocking"));
    CHECK(rowIds(blocking.items) == list("N-0002"));

    // 按集合分的照旧是两组，并起来就是按关系分的那一组。
    const DocumentTrace split = test::trace(library, "T-0001", 50, false);
    CHECK(keysOf(split) ==
          list("up:requirement", "up:depends", "down:notes:task", "down:archive:depends", "down:tasks:depends",
               "down:@children", "rel:conflict", "rel:linked", "rel:notes:blocking"));
    CHECK(rowIds(groupOf(split, "down:archive:depends")->items) == list("A-0002"));
    CHECK(rowIds(groupOf(split, "down:tasks:depends")->items) == list("T-0004"));

    // 上游照字段里的顺序，两种分法一样；找不到的编号照旧列出来。
    CHECK(*groupOf(whole, "up:depends")->ids == list("T-0002", "T-0009"));
    CHECK(groupOf(whole, "up:depends")->missing == list("T-0009"));
}

TEST_CASE("a batch of documents reads in one snapshot, each the same as asked for alone") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("requirements/REQ-0002.md", document("requirement", "REQ-0002", "state: released\ntasks: [T-0001]\n"));
    dir.write("tasks/T-0001.md", document("task", "T-0001",
                                          "state: todo\nrequirement: REQ-0001\ndepends: [T-0002, T-0009]\n"
                                          "conflict: [T-0003]\nlinked: REQ-0001\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: done\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "conflict: [T-0001]\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: [T-0001]\n"));
    dir.write("archive/A-0002.md", document("task", "A-0002", "state: done\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0001/T-0005.md", document("task", "T-0005"));
    dir.write("tasks/T-0001/misc.md", document("task", "杂项"));
    dir.write("notes/N-0001.md", document("note", "N-0001", "task: T-0001\n"));
    dir.write("notes/N-0002.md", document("note", "N-0002", "blocking: [T-0001]\n"));
    Library library(dir.path);

    for (const TraceGrouping grouping : {TraceGrouping::PerCollection, TraceGrouping::PerRelation}) {
        test::TraceSpec request;
        // 顺序照请求。
        request.ids = list("T-0002", "T-0099", "N-0002", "~tasks/T-0001/misc.md", "T-0001", "REQ-0002");
        request.grouping = grouping;
        request.pageSize = 50;
        const std::vector<NodeTrace> batch = test::traces(library, request, false);
        std::vector<std::string> ids;
        for (const NodeTrace& node : batch) ids.push_back(node.id);
        // 找不到的编号不在结果里。
        CHECK(ids == list("T-0002", "N-0002", "~tasks/T-0001/misc.md", "T-0001", "REQ-0002"));

        // 整批里共用一遍扫描，结果和一篇一篇单独问的相同。
        for (const NodeTrace& node : batch) {
            const DocumentTrace alone = test::trace(library, node.id, 50, false, grouping);
            REQUIRE(node.trace.groups.size() == alone.groups.size());
            for (std::size_t k = 0; k < node.trace.groups.size(); ++k) {
                CHECK(sameGroup(node.trace.groups[k], alone.groups[k]));
            }
        }

        // 只要组头的：除了行都一样，篇数和找不到的编号照旧。
        request.pageSize = 0;
        const std::vector<NodeTrace> heads = test::traces(library, request, false);
        REQUIRE(heads.size() == batch.size());
        for (std::size_t n = 0; n < heads.size(); ++n) {
            REQUIRE(heads[n].trace.groups.size() == batch[n].trace.groups.size());
            for (std::size_t k = 0; k < heads[n].trace.groups.size(); ++k) {
                TraceGroup bare = batch[n].trace.groups[k];
                bare.items.clear();
                CHECK(sameGroup(heads[n].trace.groups[k], bare));
            }
        }
    }

    // 页的大小越界是请求不对；一个编号都不要，回空的。
    test::TraceSpec tooSmall;
    tooSmall.ids = list("T-0001");
    tooSmall.pageSize = -1;
    CHECK(codeOf([&] { test::traces(library, tooSmall, false); }) == errors::kBadRequest);
    test::TraceSpec tooLarge;
    tooLarge.ids = list("T-0001");
    tooLarge.pageSize = kMaxPageSize + 1;
    CHECK(codeOf([&] { test::traces(library, tooLarge, false); }) == errors::kBadRequest);
    test::TraceSpec none;
    CHECK(test::traces(library, none, false).empty());
}

TEST_CASE("a reference without of still resolves across collections: of is only the expected type") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 备注类型的第二个集合。
    dir.write("others/collection.yaml", std::string("type: note\nidPrefix: M\n") + kViews);
    dir.write("notes/N-0001.md", document("note", "N-0001", "sibling: M-0001\n"));
    dir.write("notes/N-0002.md", document("note", "N-0002", "sibling: N-0001\n"));
    dir.write("others/M-0001.md", document("note", "M-0001"));
    Library library(dir.path);

    // 编号全库唯一，没写 of 的引用跨集合照样按身份键找到；of 省略时期望类型是持有方自己的类型。
    const RelationTrace relation = test::relation(library, "note", "sibling", std::nullopt, false);
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "N-0001");
    CHECK(relation.groups[0].holders == list("N-0002"));
    CHECK(relation.groups[1].id == "M-0001");
    CHECK(relation.groups[1].holders == list("N-0001"));
    CHECK(relation.missing.empty());
    const DocumentTrace across = test::trace(library, "N-0001", 50, false);
    CHECK(groupOf(across, "up:sibling")->total == 1);
    CHECK(groupOf(across, "up:sibling")->missing.empty());
    CHECK(rowIds(groupOf(across, "up:sibling")->items) == list("M-0001"));
    const DocumentTrace beside = test::trace(library, "N-0002", 50, false);
    CHECK(rowIds(groupOf(beside, "up:sibling")->items) == list("N-0001"));

    // 依赖同理：没写 of 的依赖跨了集合也连得上边。
    test::TempDir ring;
    ring.write("types/item.yaml",
               "fields:\n  title: { type: string, required: true }\n  next: { type: ref, trace: depends }\n");
    ring.write("a/collection.yaml", std::string("type: item\nidPrefix: A\n") + kViews);
    ring.write("b/collection.yaml", std::string("type: item\nidPrefix: B\n") + kViews);
    ring.write("a/A-0001.md", document("item", "A-0001", "next: B-0001\n"));
    ring.write("b/B-0001.md", document("item", "B-0001", "next: A-0001\n"));
    ring.write("a/A-0002.md", document("item", "A-0002", "next: A-0003\n"));
    ring.write("a/A-0003.md", document("item", "A-0003", "next: A-0002\n"));
    Library items(ring.path);

    const RelationTrace whole = test::relation(items, "item", "next", std::nullopt, false);
    REQUIRE(whole.groups.size() == 4);
    CHECK(whole.groups[0].id == "A-0001");
    CHECK(whole.groups[0].holders == list("B-0001"));
    CHECK(whole.groups[3].id == "B-0001");
    CHECK(whole.groups[3].holders == list("A-0001"));
    CHECK(whole.missing.empty());
    const DocumentTrace cross = test::trace(items, "A-0001", 50, false);
    CHECK(rowIds(groupOf(cross, "up:next")->items) == list("B-0001"));
    const DocumentTrace loop = test::trace(items, "A-0002", 50, false);
    CHECK(rowIds(groupOf(loop, "up:next")->items) == list("A-0003"));
}

TEST_CASE("children are the documents in a folder named after the document, wherever the folder sits") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    dir.write("tasks/T-0001/T-0002.md", document("task", "T-0002"));
    // 分组文件夹里以 T-0001 命名的文件夹：里面的也是它的子项，和整条关系、和“缺上级”的校验判得一样。
    dir.write("tasks/backlog/T-0001/T-0006.md", document("task", "T-0006"));
    // 以一个不存在的编号命名的文件夹：里面的文档缺上级。
    dir.write("tasks/backlog/T-0042/T-0007.md", document("task", "T-0007"));
    Library library(dir.path);

    const DocumentTrace parent = test::trace(library, "T-0001", 50, false);
    CHECK(rowIds(groupOf(parent, "down:@children")->items) == list("T-0002", "T-0006"));
    CHECK(groupOf(parent, "down:@children")->items[1].folder == "backlog/T-0001");
    // 两头读得一样：子项的上级就是它。
    const DocumentTrace nested = test::trace(library, "T-0006", 50, false);
    CHECK(rowIds(groupOf(nested, "up:@parent")->items) == list("T-0001"));
    const DocumentTrace orphan = test::trace(library, "T-0007", 50, false);
    CHECK(groupOf(orphan, "up:@parent")->missing == list("T-0042"));

    const RelationTrace relation = test::relation(library, "task", kChildrenRelation, std::nullopt, false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].holders == list("T-0002", "T-0006"));
    REQUIRE(relation.missing.size() == 1);
    CHECK(relation.missing[0].id == "T-0007");
    CHECK(relation.missing[0].ref == "T-0042");
}

TEST_CASE("the trace service reads a snapshot directly, without a library on disk") {
    // 直接给视图一份快照：不走文件系统，也不建 Library。追溯是快照上的只读视图，测试不必为它建整库。
    Collected collected;
    collected.types.emplace("task", loadType("task", R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [todo, done], done: [done] }
  next: { type: ref, trace: depends }
)yaml",
                                            "types/task.yaml"));
    collected.configs.emplace("tasks", loadCollection("type: task\nidPrefix: T\n", "tasks/collection.yaml"));

    std::vector<PendingDoc> pending;
    const auto add = [&](std::string path, std::string title, std::string fields) {
        const std::string text = document("task", title, fields);
        PendingDoc doc;
        doc.path = std::move(path);
        doc.collection = "tasks";
        doc.rev = hashContent(text);
        doc.parsed = std::make_shared<frontmatter::Parsed>(frontmatter::parseFrontmatter(text, doc.path));
        pending.push_back(std::move(doc));
    };
    add("tasks/T-0001.md", "一", "state: todo\nnext: T-0002\n");
    add("tasks/T-0002.md", "二", "state: done\nnext: T-0001\n");

    auto state = std::make_shared<LibraryState>();
    finalizeState(*state, std::move(collected), std::move(pending));
    QueryService service(state);

    // 整条关系、单篇追溯和按编号取行都从这一份快照算出来。
    Query whole;
    Expand nextRelation;
    nextRelation.relation = "task.next";
    whole.expand.push_back(nextRelation);
    whole.groupBy = std::vector<std::string>{"target"};
    whole.fields = Fields::Ids;
    const RelationTrace relation = std::get<RelationTrace>(service.run(whole));
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].holders == list("T-0002"));
    CHECK(relation.missing.empty());

    Query neighbourhood;
    Expand around;
    around.relation = "*";
    around.direction = Expand::Direction::Both;
    around.target = list("T-0001");
    neighbourhood.expand.push_back(around);
    neighbourhood.groupBy = std::vector<std::string>{"relation"};
    neighbourhood.fields = Fields::Compact;
    neighbourhood.pageSize = 50;
    const std::vector<NodeTrace> traces = std::get<std::vector<NodeTrace>>(service.run(neighbourhood));
    REQUIRE(traces.size() == 1);
    const TraceGroup* next = groupOf(traces.front().trace, "up:next");
    REQUIRE(next != nullptr);
    CHECK(rowIds(next->items) == list("T-0002"));

    // 按编号取行是编号集加紧凑行的列表；找不到的编号只是不在结果里。
    Query rows;
    rows.ids = list("T-0002", "T-9999");
    rows.fields = Fields::Compact;
    rows.pageSize = kMaxPageSize;
    CHECK(rowIds(std::get<Page<TraceRow>>(service.run(rows)).items) == list("T-0002"));
    neighbourhood.expand.front().target = list("T-9999");
    CHECK(std::get<std::vector<NodeTrace>>(service.run(neighbourhood)).empty());
}
