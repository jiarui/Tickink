#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/library/collection.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/loader.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/value.hpp"

using namespace tickink;

namespace {

// 追溯里会出现的几种关系都摆上：落实（任务 → 需求）、依赖（任务 → 任务）、自指的相关（任务的冲突）、
// 两头都写了的相关（任务 ↔ 需求）、只在对面写了的相关（备注阻塞任务），和一个不写 trace 的普通引用。
const char* const kTaskType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, role: lifecycle, values: [todo, doing, done], done: [done] }
  requirement: { type: ref, of: requirement, trace: derive }
  depends: { type: refs, of: task, trace: depends }
  conflict: { type: refs, of: task, trace: related }
  linked: { type: ref, of: requirement, trace: related }
)yaml";
const char* const kRequirementType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, role: lifecycle, values: [draft, released], done: [released] }
  tasks: { type: refs, of: task, trace: related }
)yaml";
const char* const kNoteType = R"yaml(fields:
  title: { type: string, required: true }
  task: { type: ref, of: task }
  blocking: { type: refs, of: task, trace: related }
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

// 一行的求值写成 true、false、unjudged；类型里没有（或有多个）judgment 字段时是 none。
std::string verdictText(const TraceRow& row) {
    if (!row.judgment) return "none";
    return row.judgment->met ? (*row.judgment->met ? "true" : "false") : "unjudged";
}

// 一组的求值写成“满足,不满足,未判”；没有时是 none。
std::string judgedText(const TraceGroup& group) {
    if (!group.judged) return "none";
    return std::to_string(group.judged->met) + "," + std::to_string(group.judged->unmet) + "," +
           std::to_string(group.judged->unjudged);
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

std::vector<std::string> pathsOf(const std::vector<TraceCycle>& cycles) {
    std::vector<std::string> out;
    for (const TraceCycle& cycle : cycles) {
        std::string path;
        for (const std::string& id : cycle.path) path += path.empty() ? id : " -> " + id;
        out.push_back(path);
    }
    return out;
}

std::vector<std::string> membersOf(const std::vector<TraceCycle>& cycles) {
    std::vector<std::string> out;
    for (const TraceCycle& cycle : cycles) {
        std::string joined;
        for (const std::string& id : cycle.members) joined += joined.empty() ? id : "," + id;
        out.push_back(joined);
    }
    return out;
}

// 两组是不是一样：组头、篇数、行、分布、找不到的编号、环、重合的篇数和条件的求值。行比编号、子文件夹、状态、
// 能不能展开和求值。
bool sameGroup(const TraceGroup& a, const TraceGroup& b) {
    const auto rows = [](const std::vector<TraceRow>& items) {
        std::vector<std::string> out;
        for (const TraceRow& row : items) {
            out.push_back(row.id + "|" + row.folder + "|" + row.lifecycle + "|" + row.verdict + "|" +
                          (row.dropped ? "d" : "-") + (row.expandable ? "+" : "-") + "|" + verdictText(row));
        }
        return out;
    };
    const auto spread = [](const TraceGroup& group) {
        return group.lifecycleDistribution ? tally(*group.lifecycleDistribution) : std::vector<std::string>{"none"};
    };
    const auto sameCycle = [](const std::optional<TraceCycle>& one, const std::optional<TraceCycle>& other) {
        if (!one || !other) return one.has_value() == other.has_value();
        return one->members == other->members && one->path == other->path;
    };
    return a.key == b.key && a.side == b.side && a.kind == b.kind && a.holderType == b.holderType &&
           a.field == b.field && a.targetTypes == b.targetTypes && a.collections == b.collections &&
           inboundOf(a) == inboundOf(b) && a.ids == b.ids && a.total == b.total && a.nonDropped == b.nonDropped &&
           rows(a.items) == rows(b.items) &&
           spread(a) == spread(b) && a.missing == b.missing && sameCycle(a.cycle, b.cycle) && a.overlap == b.overlap &&
           judgedText(a) == judgedText(b);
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

    const DocumentTrace trace = library.trace("T-0001", 50, false);
    // 上游（字段的顺序）、下游（类型的名字顺序）、子项、相关（自己的在前，对面的在后）。
    // 任务类型有两个集合：下游和相关（对面那一头）每个集合各一组，按集合的名字排。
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
    // 行是紧凑的：编号、标题、类型、集合、子文件夹、状态和有没有错误，没有字段和问题。
    CHECK(requirement.items[0].id == "REQ-0001");
    CHECK(requirement.items[0].title == "REQ-0001");
    CHECK(requirement.items[0].type == "requirement");
    CHECK(requirement.items[0].collection == "requirements");
    CHECK(requirement.items[0].folder.empty());
    CHECK(requirement.items[0].lifecycle == "draft");
    CHECK(requirement.items[0].hasErrors == false);
    // 需求自己有相关字段：能展开。
    CHECK(requirement.items[0].expandable == true);
    REQUIRE(requirement.lifecycleDistribution.has_value());
    CHECK(requirement.lifecycleDistribution->field == "state");
    // 取值按声明顺序，没出现的也在，计数是 0。
    CHECK(tally(*requirement.lifecycleDistribution) == list("draft=1", "released=0", "unset=0"));
    CHECK(requirement.missing.empty());

    const TraceGroup& depends = *groupOf(trace, "up:depends");
    CHECK(depends.holderType == "task");
    CHECK(depends.targetTypes == list("task"));
    CHECK(*depends.ids == list("T-0002", "T-0009"));
    // 找不到的编号不占篇数，单独报出来。
    CHECK(depends.missing == list("T-0009"));
    CHECK(depends.total == 1);
    CHECK(rowIds(depends.items) == list("T-0002"));
    CHECK(depends.items[0].lifecycle == "done");
    CHECK(tally(*depends.lifecycleDistribution) == list("todo=0", "doing=0", "done=1", "unset=0"));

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
    // 备注没有枚举字段：没有分布，行上也没有状态。
    CHECK(!notes.lifecycleDistribution.has_value());
    CHECK(notes.items[0].lifecycle.empty());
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

TEST_CASE("a relation marked affects groups like a plain reference: the holder lists what it points at, the target sees what points at it") {
    test::TempDir dir;
    dir.write("types/requirement.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [draft, released], done: [released] }\n");
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [open, closed], done: [closed] }\n"
              "  items: { type: refs, of: requirement, trace: affects }\n");
    dir.write("requirements/collection.yaml", std::string("type: requirement\nidPrefix: REQ\n") + kViews);
    dir.write("reports/collection.yaml", std::string("type: report\nidPrefix: PR\n") + kViews);
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("reports/PR-0001.md", document("report", "PR-0001", "state: open\nitems: [REQ-0001, REQ-0009]\n"));
    dir.write("reports/PR-0002.md", document("report", "PR-0002", "state: closed\nitems: [REQ-0001]\n"));
    Library library(dir.path);

    // 持有方那一头和不写 trace 的有向关系一样：上游组，按编号取。子项那一组和别的文档一样照常有。
    const DocumentTrace report = library.trace("PR-0001", 50, false);
    CHECK(keysOf(report) == list("up:items", "down:@children"));
    const TraceGroup& items = *groupOf(report, "up:items");
    CHECK(items.side == TraceGroup::Side::Upstream);
    CHECK(items.targetTypes == list("requirement"));
    CHECK(*items.ids == list("REQ-0001", "REQ-0009"));
    CHECK(items.missing == list("REQ-0009"));
    CHECK(rowIds(items.items) == list("REQ-0001"));

    // 被指向的那一头是下游组：列的是指向它的报告，分布按报告的第一个枚举字段。界面上据此判“还有没做完的”，
    // 引擎不另存这个判断。
    const DocumentTrace requirement = library.trace("REQ-0001", 50, false);
    CHECK(keysOf(requirement) == list("down:reports:items", "down:@children"));
    const TraceGroup& reports = *groupOf(requirement, "down:reports:items");
    CHECK(reports.side == TraceGroup::Side::Downstream);
    CHECK(reports.targetTypes == list("report"));
    CHECK(reports.total == 2);
    CHECK(tally(*reports.lifecycleDistribution) == list("open=1", "closed=1", "unset=0"));

    // 整条关系照常给出，标记跟着走；这种关系不找环。
    const RelationTrace relation = library.relation("report", "items", std::nullopt, true, false);
    CHECK(relation.trace == std::optional<Trace>(Trace::Affects));
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].holders == list("PR-0001", "PR-0002"));
    CHECK(relation.cycles.empty());
}

TEST_CASE("a dropped document is still listed but takes no part in the judgments") {
    test::TempDir dir;
    // 状态声明了作废：进行中的算作废。依赖字段带独立性声明，比的是两头的评审人。
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, doing, done], done: [done], dropped: [doing] }\n"
              "  reviewer: { type: strings }\n"
              "  depends: { type: refs, of: task, trace: depends, independent: { by: reviewer, from: reviewer } }\n");
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    // 作废，指向 T-0002：不算覆盖。
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: doing\nreviewer: [同一个人]\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: todo\nreviewer: [同一个人]\n"));
    // 作废，依赖没写：不算没设置。
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: doing\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\ndepends: []\n"));
    // 作废的在环上：它一走，环就散了。
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: doing\ndepends: [T-0006]\n"));
    dir.write("tasks/T-0006.md", document("task", "T-0006", "state: todo\ndepends: [T-0005]\n"));
    Library library(dir.path);

    // 整条关系：作废的目标不算未覆盖；作废的持有方不算没设置，但照实列在组里。
    const RelationTrace relation = library.relation("task", "depends", std::nullopt, false, false);
    // T-0002 和 T-0006 只被作废的指着，T-0004 谁也没指：三个都在未覆盖里；T-0003 自己作废，不在。
    CHECK(relation.uncovered == list("T-0002", "T-0004", "T-0006"));
    CHECK(relation.unset == list("T-0002", "T-0004"));
    REQUIRE(relation.groups.size() == 3);
    // T-0005 是作废的持有方：组里有它，只是它不作数。
    const RelationTrace::Group* toSix = nullptr;
    const RelationTrace::Group* toFive = nullptr;
    for (const RelationTrace::Group& group : relation.groups) {
        if (group.id == "T-0006") toSix = &group;
        if (group.id == "T-0005") toFive = &group;
    }
    REQUIRE(toSix != nullptr);
    CHECK(toSix->holders == list("T-0005"));
    REQUIRE(toFive != nullptr);
    CHECK(toFive->holders == list("T-0006"));

    // 作废的那篇在环上：环散了，谁都不在环上。
    CHECK(library.relation("task", "depends", std::nullopt, true, false).cycles.empty());

    // 单篇：T-0006 指着作废的 T-0005，列出来，但不作数（nonDropped 是 0），也没有环。
    const DocumentTrace fromSix = library.trace("T-0006", 50, false);
    const TraceGroup* up = groupOf(fromSix, "up:depends");
    REQUIRE(up != nullptr);
    CHECK(rowIds(up->items) == list("T-0005"));
    CHECK(up->total == 1);
    CHECK(up->nonDropped == 0);
    CHECK_FALSE(up->cycle.has_value());

    // T-0002 被作废的 T-0001 指着：组里列出来，进展的分母是 0，独立性也不拿作废的那篇比。
    const DocumentTrace fromTwo = library.trace("T-0002", 50, false);
    const TraceGroup* down = groupOf(fromTwo, "down:tasks:depends");
    REQUIRE(down != nullptr);
    CHECK(rowIds(down->items) == list("T-0001"));
    CHECK(down->total == 1);
    CHECK(down->nonDropped == 0);
    // 分布照实数：作废的也在。
    REQUIRE(down->lifecycleDistribution.has_value());
    CHECK(tally(*down->lifecycleDistribution) == list("todo=0", "doing=1", "done=0", "unset=0"));
    REQUIRE(down->overlap.has_value());
    CHECK(*down->overlap == 0);

    // 这一篇自己作废：独立性整个不下，overlap 连这一项都没有。
    const DocumentTrace fromOne = library.trace("T-0001", 50, false);
    const TraceGroup* own = groupOf(fromOne, "up:depends");
    REQUIRE(own != nullptr);
    CHECK_FALSE(own->overlap.has_value());
}

TEST_CASE("a reference whose of lists several types finds its targets in every one of them, and the mixed group is not judged") {
    test::TempDir dir;
    dir.write("types/item.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [new, old], done: [old] }\n");
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    // 指向两个类型：东西和备注。备注没有枚举字段。
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [open, closed], done: [closed] }\n"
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

    // 持有方那一头是一组：列的是两个类型的文档，按字段里的顺序；类型混杂，没有分布，行上也没有状态。
    const DocumentTrace report = library.trace("R-0001", 50, false);
    const TraceGroup& items = *groupOf(report, "up:items");
    CHECK(items.targetTypes == list("item", "note"));
    CHECK(items.collections == list("items", "notes"));
    CHECK(rowIds(items.items) == list("I-0001", "N-0001"));
    // 行上的生命周期按这一篇自己的类型给，不按组：东西有 state，备注没有。
    CHECK(items.items[0].lifecycle == "new");
    CHECK(items.items[1].lifecycle.empty());
    CHECK(items.missing == list("I-0009"));
    CHECK_FALSE(items.lifecycleDistribution.has_value());

    // 被指向的每一个类型都看得到指向它的报告：组里列的都是报告，只有一个类型，分布照常。
    const DocumentTrace item = library.trace("I-0001", 50, false);
    const TraceGroup& itemReports = *groupOf(item, "down:reports:items");
    CHECK(itemReports.targetTypes == list("report"));
    CHECK(itemReports.total == 2);
    CHECK(tally(*itemReports.lifecycleDistribution) == list("open=1", "closed=1", "unset=0"));
    CHECK(itemReports.items[0].lifecycle == "open");
    const DocumentTrace note = library.trace("N-0001", 50, false);
    CHECK(groupOf(note, "down:reports:items")->total == 1);

    // 整条关系：被指向的两个类型合在一起看，没被指向的按集合、编号排。
    const RelationTrace relation = library.relation("report", "items", std::nullopt, false, false);
    CHECK(relation.targetTypes == list("item", "note"));
    CHECK(relation.uncovered == list("I-0002", "N-0002"));
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "I-0001");
    CHECK(relation.groups[0].holders == list("R-0001", "R-0002"));
    CHECK(relation.groups[1].id == "N-0001");
    CHECK(relation.groups[1].holders == list("R-0001"));
    // 找不到的两个：一个编号不存在，一个类型对不上。
    CHECK(relation.missing.size() == 2);

    // 筛选“没被指向的”落在被指向的任何一个类型的集合里都行；别的类型的不行。
    const auto uncoveredIn = [&](const char* collection) {
        Query query;
        query.collection = collection;
        query.conditions.push_back(Condition{Condition::Op::Unreferenced, "report.items", {}, {}, {}});
        std::vector<std::string> ids;
        for (const auto& doc : library.query(query, true).items) ids.push_back(doc->id);
        return ids;
    };
    CHECK(uncoveredIn("items") == list("I-0002"));
    CHECK(uncoveredIn("notes") == list("N-0002"));
    CHECK(codeOf([&] { uncoveredIn("reports"); }) == errors::kBadRequest);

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

TEST_CASE("a field with an independent declaration counts the listed documents that share a value with this one") {
    test::TempDir dir;
    dir.write("types/item.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  author: { type: strings }\n"
              "  size: { type: number }\n");
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  reviewer: { type: strings }\n"
              "  reviewed: { type: refs, of: item, independent: { by: reviewer, from: author } }\n"
              "  mentioned: { type: refs, of: item }\n");
    dir.write("items/collection.yaml", std::string("type: item\nidPrefix: I\n") + kViews);
    dir.write("reviews/collection.yaml", std::string("type: review\nidPrefix: R\n") + kViews);
    dir.write("items/I-0001.md", document("item", "I-0001", "author: [alice]\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "author: bob\n"));
    dir.write("items/I-0003.md", document("item", "I-0003", "author: [carol, dave]\n"));
    dir.write("items/I-0004.md", document("item", "I-0004"));  // 没有作者
    dir.write("reviews/R-0001.md",
              document("review", "R-0001", "reviewer: [alice, erin]\nreviewed: [I-0001, I-0002, I-0009]\n"));
    dir.write("reviews/R-0002.md", document("review", "R-0002", "reviewer: [dave]\nreviewed: [I-0003]\n"));
    dir.write("reviews/R-0003.md", document("review", "R-0003", "reviewed: [I-0001]\n"));  // 没有评审人
    Library library(dir.path);

    // 持有方那一头：列出来的每一篇，拿它的作者和这一篇的评审人比。I-0001 的 alice 也是评审人；
    // I-0002 的 bob 不是；I-0009 找不到，不算。
    const DocumentTrace review1 = library.trace("R-0001", 50, false);
    const TraceGroup& reviewed = *groupOf(review1, "up:reviewed");
    REQUIRE(reviewed.overlap.has_value());
    CHECK(*reviewed.overlap == 1);
    // I-0003 的作者里有 dave。
    CHECK(library.trace("R-0002", 50, false).groups[0].overlap == std::optional<std::size_t>(1));
    // 没有评审人：什么都不重合。
    CHECK(library.trace("R-0003", 50, false).groups[0].overlap == std::optional<std::size_t>(0));

    // 被指向的那一头反过来：指向这一篇的每一篇，拿它的评审人和这一篇的作者比。
    const DocumentTrace item1 = library.trace("I-0001", 50, false);
    const TraceGroup& reviews = *groupOf(item1, "down:reviews:reviewed");
    REQUIRE(reviews.overlap.has_value());
    CHECK(*reviews.overlap == 1);  // R-0001 的评审人里有 alice；R-0003 没有评审人
    CHECK(*groupOf(library.trace("I-0003", 50, false), "down:reviews:reviewed")->overlap == 1);  // R-0002 的 dave
    CHECK(*groupOf(library.trace("I-0002", 50, false), "down:reviews:reviewed")->overlap == 0);
    CHECK(*groupOf(library.trace("I-0004", 50, false), "down:reviews:reviewed")->overlap == 0);  // 没有作者

    // 没有声明的字段不判：接口上就没有这一项。
    CHECK_FALSE(groupOf(library.trace("R-0001", 50, false), "up:mentioned")->overlap.has_value());
    CHECK_FALSE(groupOf(library.trace("I-0001", 50, false), "down:reviews:mentioned")->overlap.has_value());
    // 声明写错的当作没写：by 不是字段。
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  reviewer: { type: strings }\n"
              "  reviewed: { type: refs, of: item, independent: { by: nobody, from: author } }\n");
    CHECK_FALSE(groupOf(library.trace("R-0001", 50, true), "up:reviewed")->overlap.has_value());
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
    const DocumentTrace child = library.trace("T-0002", 50, false);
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
    const DocumentTrace orphan = library.trace("T-0003", 50, false);
    CHECK(keysOf(orphan) == keysOf(child));
    CHECK(groupOf(orphan, "up:@parent")->total == 0);
    CHECK(groupOf(orphan, "up:@parent")->items.empty());
    CHECK(groupOf(orphan, "up:@parent")->missing == list("T-0042"));

    // 普通的分组文件夹里没有上级。
    const DocumentTrace grouped = library.trace("T-0004", 50, false);
    CHECK(groupOf(grouped, "up:@parent") == nullptr);

    // 子项在同名文件夹里，只含这一层；文件名不是编号的也在里面，带着它的错误。
    const DocumentTrace root = library.trace("T-0001", 50, false);
    const TraceGroup& children = *groupOf(root, "down:@children");
    CHECK(children.total == 2);
    CHECK(rowIds(children.items) == list("T-0002", "~tasks/T-0001/misc.md"));
    CHECK(children.items[0].folder == "T-0001");
    CHECK(children.items[1].folder == "T-0001");
    CHECK(children.items[0].hasErrors == false);
    CHECK(children.items[1].hasErrors == true);
    CHECK(children.items[1].expandable == true);  // 任务类型有引用字段

    // 路径型 id 的文档有上级，没有子项那一组：它没有可以拿来命名文件夹的编号。
    const DocumentTrace misc = library.trace("~tasks/T-0001/misc.md", 50, false);
    CHECK(keysOf(misc) ==
          list("up:requirement", "up:depends", "up:@parent", "down:notes:task", "down:archive:depends",
               "down:tasks:depends", "rel:conflict", "rel:linked", "rel:notes:blocking"));
    CHECK(rowIds(groupOf(misc, "up:@parent")->items) == list("T-0001"));

    // 没有关系也没有人指向的类型：带编号的只有子项那一组，路径型的一组都没有，所以不能再展开。
    const DocumentTrace leaf = library.trace("L-0001", 50, false);
    CHECK(keysOf(leaf) == list("down:@children"));
    CHECK(rowIds(leaf.groups[0].items) == list("~leaves/L-0001/misc.md"));
    CHECK(leaf.groups[0].items[0].expandable == false);
    const DocumentTrace leafMisc = library.trace("~leaves/L-0001/misc.md", 50, false);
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
    const DocumentTrace first = library.trace("T-0001", 50, false);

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
    const DocumentTrace note = library.trace("N-0001", 50, false);
    const TraceGroup& sibling = *groupOf(note, "up:sibling");
    CHECK(sibling.targetTypes == list("note"));
    CHECK(sibling.collections == list("notes"));
    CHECK(rowIds(sibling.items) == list("N-0002"));
    const DocumentTrace stranger = library.trace("N-0003", 50, false);
    CHECK(groupOf(stranger, "up:sibling")->total == 0);
    CHECK(groupOf(stranger, "up:sibling")->missing == list("A-0001"));
}

TEST_CASE("a group carries the distribution of the first enum field over all of its documents and only the first page") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: todo\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: done\ndepends: [T-0001]\n"));
    // 没有状态。
    dir.write("tasks/T-0004.md", document("task", "T-0004", "depends: [T-0001]\n"));
    // 取值表之外的取值：算进分布，行上带着错误。
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: paused\ndepends: [T-0001]\n"));
    Library library(dir.path);

    const DocumentTrace paged = library.trace("T-0001", 2, false);
    const TraceGroup& page = *groupOf(paged, "down:tasks:depends");
    CHECK(page.total == 4);
    CHECK(rowIds(page.items) == list("T-0002", "T-0003"));
    CHECK(page.items[0].folder.empty());
    // 分布按整组算，不是按这一页。
    REQUIRE(page.lifecycleDistribution.has_value());
    CHECK(page.lifecycleDistribution->field == "state");
    CHECK(tally(*page.lifecycleDistribution) == list("todo=1", "doing=0", "done=1", "paused=1", "unset=1"));

    // 一页装得下时全在。
    const DocumentTrace five = library.trace("T-0001", 5, false);
    CHECK(rowIds(groupOf(five, "down:tasks:depends")->items) == list("T-0002", "T-0003", "T-0004", "T-0005"));
    // 行上的状态是取值本身，显示名由界面按类型排。
    const DocumentTrace whole = library.trace("T-0001", 50, false);
    const TraceGroup& full = *groupOf(whole, "down:tasks:depends");
    CHECK(full.items[2].lifecycle.empty());
    CHECK(full.items[3].lifecycle == "paused");
    CHECK(full.items[3].hasErrors == true);

    CHECK(codeOf([&] { library.trace("T-0001", 0, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { library.trace("T-0001", 501, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { library.trace("T-0099", 50, false); }) == errors::kDocNotFound);
    CHECK(codeOf([&] { library.trace("T-0001", kMaxPageSize, false); }).empty());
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

    const RelationTrace relation = library.relation("task", "depends", std::nullopt, false, false);
    CHECK(relation.type == "task");
    CHECK(relation.field == "depends");
    CHECK(relation.list == true);
    CHECK(relation.targetTypes == list("task"));
    REQUIRE(relation.trace.has_value());
    CHECK(*relation.trace == Trace::Depends);
    // 按被指向的文档排；持有方是那个类型的各个集合里的，归档的也在。
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].total == 2);
    CHECK(relation.groups[0].holders == list("A-0001", "T-0002"));
    CHECK(relation.groups[1].id == "T-0002");
    CHECK(relation.groups[1].holders == list("T-0001"));
    CHECK(!relation.groups[0].distribution.has_value());
    // 字段没设置的按编号排。
    CHECK(relation.unset == list("T-0003", "T-0004"));
    // 没有任何文档指向的：按集合、编号排，归档的也在。
    CHECK(relation.uncovered == list("A-0001", "T-0003", "T-0004"));
    // 指向不存在编号的引用：哪一篇、指向谁。
    REQUIRE(relation.missing.size() == 2);
    CHECK(relation.missing[0].id == "A-0001");
    CHECK(relation.missing[0].ref == "REQ-0001");
    CHECK(relation.missing[1].id == "T-0001");
    CHECK(relation.missing[1].ref == "T-0099");
    CHECK(relation.cycles.empty());

    // 带上 by：每组再带持有方按它的分布。
    const RelationTrace by = library.relation("task", "depends", std::string("state"), false, false);
    REQUIRE(by.groups.size() == 2);
    REQUIRE(by.groups[0].distribution.has_value());
    CHECK(by.groups[0].distribution->field == "state");
    CHECK(tally(*by.groups[0].distribution) == list("todo=1", "doing=0", "done=0", "unset=1"));
    CHECK(tally(*by.groups[1].distribution) == list("todo=0", "doing=0", "done=1", "unset=0"));

    // 单个引用，没写 trace，指向别的类型。
    const RelationTrace plain = library.relation("note", "task", std::nullopt, false, false);
    CHECK(plain.list == false);
    CHECK(plain.targetTypes == list("task"));
    CHECK(!plain.trace.has_value());
    REQUIRE(plain.groups.size() == 1);
    CHECK(plain.groups[0].id == "T-0001");
    CHECK(plain.groups[0].holders == list("N-0001"));
    // 备注只指向 T-0001：其余的任务都没有被指向。
    CHECK(plain.uncovered == list("A-0001", "T-0002", "T-0003", "T-0004"));

    // 不是 depends 的关系上要环不给，也不报错。
    CHECK(library.relation("note", "task", std::nullopt, true, false).cycles.empty());
    CHECK(library.relation("task", "requirement", std::nullopt, true, false).cycles.empty());

    CHECK(codeOf([&] { library.relation("nope", "depends", std::nullopt, false, false); }) == errors::kTypeNotFound);
    CHECK(codeOf([&] { library.relation("task", "title", std::nullopt, false, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { library.relation("task", "nope", std::nullopt, false, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { library.relation("task", "depends", std::string("title"), false, false); }) == errors::kBadRequest);
    CHECK(codeOf([&] { library.relation("task", "depends", std::string("nope"), false, false); }) == errors::kBadRequest);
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

    const RelationTrace relation = library.relation("task", kChildrenRelation, std::nullopt, false, false);
    CHECK(relation.type == "task");
    CHECK(relation.field == "@children");
    CHECK(relation.list == true);
    CHECK(relation.targetTypes == list("task"));
    CHECK(!relation.trace.has_value());
    // 按上级排；子项按编号排，路径型 id 的也在，和单篇追溯里子项那一组一样。
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "A-0001");
    CHECK(relation.groups[0].holders == list("A-0002"));
    CHECK(relation.groups[1].id == "T-0001");
    CHECK(relation.groups[1].total == 2);
    CHECK(relation.groups[1].holders == list("T-0002", "~tasks/T-0001/misc.md"));
    // 没有上级的文档不算没设置；层级不下判断，也没有未被指向的。
    CHECK(relation.unset.empty());
    CHECK(relation.uncovered.empty());
    // 缺上级：文件夹在，那一篇不在。ref 是文件夹的名字。
    REQUIRE(relation.missing.size() == 1);
    CHECK(relation.missing[0].id == "T-0003");
    CHECK(relation.missing[0].ref == "T-0042");
    // 没有环可找：要了也不给，不报错。
    CHECK(library.relation("task", kChildrenRelation, std::nullopt, true, false).cycles.empty());

    // by：子项按那个枚举字段的分布，口径同字段的关系。
    const RelationTrace by = library.relation("task", kChildrenRelation, std::string("state"), false, false);
    REQUIRE(by.groups.size() == 2);
    REQUIRE(by.groups[0].distribution.has_value());
    CHECK(tally(*by.groups[0].distribution) == list("todo=0", "doing=0", "done=0", "unset=1"));
    CHECK(tally(*by.groups[1].distribution) == list("todo=0", "doing=0", "done=1", "unset=1"));

    // 没有引用字段的类型照样有：上级是 L-0001，子项是路径型 id 的那一篇。
    const RelationTrace leaves = library.relation("leaf", kChildrenRelation, std::nullopt, false, false);
    REQUIRE(leaves.groups.size() == 1);
    CHECK(leaves.groups[0].id == "L-0001");
    CHECK(leaves.groups[0].holders == list("~leaves/L-0001/misc.md"));

    CHECK(codeOf([&] { library.relation("nope", kChildrenRelation, std::nullopt, false, false); }) == errors::kTypeNotFound);
    CHECK(codeOf([&] { library.relation("task", kChildrenRelation, std::string("title"), false, false); }) ==
          errors::kBadRequest);
    CHECK(codeOf([&] { library.relation("task", "@parent", std::nullopt, false, false); }) == errors::kBadRequest);
}

TEST_CASE("rows come by id, in the order asked, and ids that are not there are left out") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 任务多一个枚举字段：行上的状态要能换成取它。
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, doing, done], done: [done] }\n"
              "  priority: { type: enum, values: [low, high] }\n");
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: done\npriority: high\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    dir.write("tasks/T-0001/misc.md", document("task", "杂项"));
    dir.write("leaves/L-0001.md", document("leaf", "L-0001"));
    Library library(dir.path);

    const std::vector<TraceRow> rows = library.traceRows(
        list("~tasks/T-0001/misc.md", "T-0099", "REQ-0002", "L-0001", "T-0002", "T-0001"), std::nullopt, false);
    CHECK(rowIds(rows) == list("~tasks/T-0001/misc.md", "L-0001", "T-0002", "T-0001"));
    // 行的内容和单篇追溯里的行是同一个填法。
    CHECK(rows[0].type == "task");
    CHECK(rows[0].collection == "tasks");
    CHECK(rows[0].folder == "T-0001");
    CHECK(rows[0].title == "杂项");
    CHECK(rows[0].lifecycle == "");
    CHECK(rows[0].hasErrors == true);
    CHECK(rows[1].expandable == true);  // 带编号：有子项那一组
    CHECK(rows[2].lifecycle == "");
    CHECK(rows[2].folder == "");
    CHECK(rows[2].expandable == true);  // 任务类型有引用字段
    CHECK(rows[3].lifecycle == "done");
    CHECK(rows[3].title == "T-0001");
    CHECK(rows[3].hasErrors == false);

    // by 指定行上的状态取哪个枚举字段。类型里没有这个枚举字段、或者它不是枚举字段时那一行没有状态，不报错：
    // 行可以跨类型。
    const std::vector<TraceRow> byPriority =
        library.traceRows(list("T-0001", "L-0001"), std::string("priority"), false);
    CHECK(byPriority[0].value == std::optional<std::string>("high"));
    CHECK_FALSE(byPriority[1].value.has_value());
    CHECK_FALSE(library.traceRows(list("T-0001"), std::string("title"), false)[0].value.has_value());
    CHECK_FALSE(library.traceRows(list("T-0001"), std::string("nope"), false)[0].value.has_value());

    // 保存之后读到的是新的，不用等重扫。
    Library::DocEdit edit;
    edit.hasFields = true;
    edit.fields.emplace_back("state", text("doing"));
    library.patch("T-0002", edit, library.document("T-0002", false)->rev);
    CHECK(library.traceRows(list("T-0002"), std::nullopt, false)[0].lifecycle == "doing");

    CHECK(library.traceRows({}, std::nullopt, false).empty());
}

TEST_CASE("dependency cycles are reported per strongly connected component, in the order of the dependencies") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 两个互相依赖。
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: todo\ndepends: [T-0004]\n"));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "depends: [T-0001]\n"));
    // 自己依赖自己。
    dir.write("tasks/T-0007.md", document("task", "T-0007", "depends: [T-0007]\n"));
    // 三个围一圈。
    dir.write("tasks/T-0010.md", document("task", "T-0010", "depends: [T-0011]\n"));
    dir.write("tasks/T-0011.md", document("task", "T-0011", "depends: [T-0012]\n"));
    dir.write("tasks/T-0012.md", document("task", "T-0012", "depends: [T-0010]\n"));
    // 一个“8”字：三篇强连通，但没有一条不重复经过三篇的环。
    dir.write("tasks/T-0020.md", document("task", "T-0020", "depends: [T-0021]\n"));
    dir.write("tasks/T-0021.md", document("task", "T-0021", "depends: [T-0020, T-0022]\n"));
    dir.write("tasks/T-0022.md", document("task", "T-0022", "depends: [T-0021]\n"));
    // 指进环里、环回不到它：不在环上。
    dir.write("tasks/T-0030.md", document("task", "T-0030", "depends: [T-0001]\n"));
    // 指向不存在的编号、指向别的类型：成不了环。
    dir.write("tasks/T-0040.md", document("task", "T-0040", "depends: [T-0040, T-0099, REQ-0001]\n"));
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "tasks: [T-0040]\n"));
    Library library(dir.path);

    // 整条关系：一个分量一条，按入口排。
    const RelationTrace relation = library.relation("task", "depends", std::nullopt, true, false);
    CHECK(pathsOf(relation.cycles) == list("T-0001 -> T-0004 -> T-0001", "T-0007 -> T-0007", "T-0010 -> T-0011 -> T-0012 -> T-0010",
                                           "T-0020 -> T-0021 -> T-0022 -> T-0021 -> T-0020", "T-0040 -> T-0040"));
    CHECK(membersOf(relation.cycles) == list("T-0001,T-0004", "T-0007", "T-0010,T-0011,T-0012", "T-0020,T-0021,T-0022", "T-0040"));
    // 报问题时挂在入口那一篇写这个字段的地方。
    CHECK(relation.cycles[0].file == "tasks/T-0001.md");
    CHECK(relation.cycles[0].line == 5);  // type、title、state 之后
    CHECK(relation.cycles[2].file == "tasks/T-0010.md");
    CHECK(relation.cycles[2].line == 4);
    // 不要环就没有。
    CHECK(library.relation("task", "depends", std::nullopt, false, false).cycles.empty());

    // 单篇追溯只报这一篇所在的那个环，从这一篇起。返回值要先接住：组是它里面的，它没了组也就没了。
    const DocumentTrace fromFirst = library.trace("T-0001", 50, false);
    REQUIRE(groupOf(fromFirst, "up:depends")->cycle.has_value());
    CHECK(groupOf(fromFirst, "up:depends")->cycle->members == list("T-0001", "T-0004"));
    CHECK(groupOf(fromFirst, "up:depends")->cycle->path == list("T-0001", "T-0004", "T-0001"));
    const DocumentTrace fromFourth = library.trace("T-0004", 50, false);
    REQUIRE(groupOf(fromFourth, "up:depends")->cycle.has_value());
    CHECK(groupOf(fromFourth, "up:depends")->cycle->members == list("T-0004", "T-0001"));
    CHECK(groupOf(fromFourth, "up:depends")->cycle->path == list("T-0004", "T-0001", "T-0004"));
    const DocumentTrace fromTwelfth = library.trace("T-0012", 50, false);
    REQUIRE(groupOf(fromTwelfth, "up:depends")->cycle.has_value());
    CHECK(groupOf(fromTwelfth, "up:depends")->cycle->members == list("T-0012", "T-0010", "T-0011"));
    // 指进环里但不在环上：没有。
    const DocumentTrace outsider = library.trace("T-0030", 50, false);
    CHECK(!groupOf(outsider, "up:depends")->cycle.has_value());
    // 不是 depends 的上游、下游各组都不带。
    CHECK(!groupOf(fromFirst, "up:requirement")->cycle.has_value());
    CHECK(!groupOf(fromFirst, "down:tasks:depends")->cycle.has_value());
}

TEST_CASE("a ring of a thousand documents is one cycle, found without recursing") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // 找环写成迭代：分量有多深都不占栈。一万篇的库在性能测量里量，这里一千篇够说明走法。
    constexpr int kDocs = 1000;
    for (int at = 0; at < kDocs; ++at) {
        const std::string next = "T-" + std::to_string(10000 + (at + 1) % kDocs);
        dir.write("tasks/T-" + std::to_string(10000 + at) + ".md", document("task", "环", "depends: [" + next + "]\n"));
    }
    Library library(dir.path);

    const RelationTrace relation = library.relation("task", "depends", std::nullopt, true, false);
    REQUIRE(relation.cycles.size() == 1);
    CHECK(relation.cycles[0].members.size() == kDocs);
    CHECK(relation.cycles[0].members.front() == "T-10000");
    CHECK(relation.cycles[0].path.size() == kDocs + 1);
    CHECK(relation.cycles[0].path.back() == "T-10000");
}

TEST_CASE("what is read right after a save is the saved state, without waiting for a rescan") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "depends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    dir.write("tasks/T-0003.md", document("task", "T-0003"));
    Library library(dir.path);
    const auto traceOf = [&](const char* id) { return library.trace(id, 50, false); };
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
    const RelationTrace relation = library.relation("task", "depends", std::nullopt, false, false);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].id == "T-0003");
    CHECK(relation.groups[0].holders == list("T-0001"));
    // T-0002 和 T-0003 都没有依赖了。
    CHECK(relation.unset == list("T-0002", "T-0003"));

    // 存成环：读到的就是环。
    Library::DocEdit back;
    back.hasFields = true;
    back.fields.emplace_back("depends", strings({"T-0001"}));
    library.patch("T-0003", back, library.document("T-0003", false)->rev);
    const DocumentTrace loop = traceOf("T-0001");
    REQUIRE(groupOf(loop, "up:depends")->cycle.has_value());
    CHECK(groupOf(loop, "up:depends")->cycle->path == list("T-0001", "T-0003", "T-0001"));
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

    const DocumentTrace whole = library.trace("T-0001", 50, false, TraceGrouping::PerRelation);
    // 指向任务的依赖、任务的冲突各成一组，键里是持有方的类型；别的组和按集合分的一样。
    CHECK(keysOf(whole) ==
          list("up:requirement", "up:depends", "down:note:task", "down:task:depends", "down:@children", "rel:conflict",
               "rel:linked", "rel:note:blocking"));

    const TraceGroup& depends = *groupOf(whole, "down:task:depends");
    CHECK(inboundOf(depends) == list("archive:task:depends", "tasks:task:depends"));
    CHECK(depends.total == 2);
    // 行按集合再按编号排：归档的排在前面。分布是整组一起数的。
    CHECK(rowIds(depends.items) == list("A-0002", "T-0004"));
    CHECK(tally(*depends.lifecycleDistribution) == list("todo=1", "doing=0", "done=1", "unset=0"));

    const TraceGroup& conflict = *groupOf(whole, "rel:conflict");
    CHECK(inboundOf(conflict) == list("archive:task:conflict", "tasks:task:conflict"));
    CHECK(conflict.total == 1);
    CHECK(rowIds(conflict.items) == list("T-0003"));
    // 只在对面写了的相关：一条关系一组，和下游一样读。
    const TraceGroup& blocking = *groupOf(whole, "rel:note:blocking");
    CHECK(inboundOf(blocking) == list("notes:note:blocking"));
    CHECK(rowIds(blocking.items) == list("N-0002"));

    // 按集合分的照旧是两组，并起来就是按关系分的那一组。
    const DocumentTrace split = library.trace("T-0001", 50, false);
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
        TraceRequest request;
        // 顺序照请求；T-0002 和 T-0003 互相依赖，整批里有在环上的。
        request.ids = list("T-0002", "T-0099", "N-0002", "~tasks/T-0001/misc.md", "T-0001", "REQ-0002");
        request.grouping = grouping;
        request.pageSize = 50;
        const std::vector<NodeTrace> batch = library.traces(request, false);
        std::vector<std::string> ids;
        for (const NodeTrace& node : batch) ids.push_back(node.id);
        // 找不到的编号不在结果里。
        CHECK(ids == list("T-0002", "N-0002", "~tasks/T-0001/misc.md", "T-0001", "REQ-0002"));

        // 整批里共用一遍扫描，结果和一篇一篇单独问的相同。
        for (const NodeTrace& node : batch) {
            const DocumentTrace alone = library.trace(node.id, 50, false, grouping);
            REQUIRE(node.trace.groups.size() == alone.groups.size());
            for (std::size_t k = 0; k < node.trace.groups.size(); ++k) {
                CHECK(sameGroup(node.trace.groups[k], alone.groups[k]));
            }
        }

        // 只要组头的：除了行都一样，篇数、分布、找不到的编号和环照旧。
        request.pageSize = 0;
        const std::vector<NodeTrace> heads = library.traces(request, false);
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
    TraceRequest tooSmall;
    tooSmall.ids = list("T-0001");
    tooSmall.pageSize = -1;
    CHECK(codeOf([&] { library.traces(tooSmall, false); }) == errors::kBadRequest);
    TraceRequest tooLarge;
    tooLarge.ids = list("T-0001");
    tooLarge.pageSize = kMaxPageSize + 1;
    CHECK(codeOf([&] { library.traces(tooLarge, false); }) == errors::kBadRequest);
    TraceRequest none;
    CHECK(library.traces(none, false).empty());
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
    const RelationTrace relation = library.relation("note", "sibling", std::nullopt, false, false);
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "N-0001");
    CHECK(relation.groups[0].holders == list("N-0002"));
    CHECK(relation.groups[1].id == "M-0001");
    CHECK(relation.groups[1].holders == list("N-0001"));
    CHECK(relation.missing.empty());
    const DocumentTrace across = library.trace("N-0001", 50, false);
    CHECK(groupOf(across, "up:sibling")->total == 1);
    CHECK(groupOf(across, "up:sibling")->missing.empty());
    CHECK(rowIds(groupOf(across, "up:sibling")->items) == list("M-0001"));
    const DocumentTrace beside = library.trace("N-0002", 50, false);
    CHECK(rowIds(groupOf(beside, "up:sibling")->items) == list("N-0001"));

    // 依赖同理：没写 of 的依赖跨了集合也连得成环。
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

    const RelationTrace whole = items.relation("item", "next", std::nullopt, true, false);
    REQUIRE(whole.cycles.size() == 2);
    CHECK(whole.missing.empty());
    bool sawCross = false;
    bool sawLoop = false;
    for (const TraceCycle& cycle : whole.cycles) {
        if (cycle.members == list("A-0002", "A-0003")) {
            sawLoop = true;
            CHECK(cycle.path == list("A-0002", "A-0003", "A-0002"));
        }
        if (cycle.members == list("A-0001", "B-0001")) {
            sawCross = true;
            CHECK(cycle.path == list("A-0001", "B-0001", "A-0001"));
        }
    }
    CHECK(sawCross);
    CHECK(sawLoop);
    const DocumentTrace cross = items.trace("A-0001", 50, false);
    CHECK(groupOf(cross, "up:next")->missing.empty());
    REQUIRE(groupOf(cross, "up:next")->cycle.has_value());
    CHECK(groupOf(cross, "up:next")->cycle->members == list("A-0001", "B-0001"));
    const DocumentTrace loop = items.trace("A-0002", 50, false);
    REQUIRE(groupOf(loop, "up:next")->cycle.has_value());
    CHECK(groupOf(loop, "up:next")->cycle->path == list("A-0002", "A-0003", "A-0002"));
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

    const DocumentTrace parent = library.trace("T-0001", 50, false);
    CHECK(rowIds(groupOf(parent, "down:@children")->items) == list("T-0002", "T-0006"));
    CHECK(groupOf(parent, "down:@children")->items[1].folder == "backlog/T-0001");
    // 两头读得一样：子项的上级就是它。
    const DocumentTrace nested = library.trace("T-0006", 50, false);
    CHECK(rowIds(groupOf(nested, "up:@parent")->items) == list("T-0001"));
    const DocumentTrace orphan = library.trace("T-0007", 50, false);
    CHECK(groupOf(orphan, "up:@parent")->missing == list("T-0042"));

    const RelationTrace relation = library.relation("task", kChildrenRelation, std::nullopt, false, false);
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
  state: { type: enum, role: lifecycle, values: [todo, done], done: [done] }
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
    TraceService service(state);

    // 环、整条关系和单篇追溯都从这一份快照算出来。
    const RelationTrace relation = service.relation("task", "next", std::nullopt, true);
    REQUIRE(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].holders == list("T-0002"));
    REQUIRE(relation.cycles.size() == 1);
    CHECK(relation.cycles[0].members == list("T-0001", "T-0002"));

    const DocumentTrace trace = service.trace("T-0001", 50);
    const TraceGroup* next = groupOf(trace, "up:next");
    REQUIRE(next != nullptr);
    CHECK(rowIds(next->items) == list("T-0002"));
    REQUIRE(next->cycle.has_value());
    CHECK(next->cycle->path == list("T-0001", "T-0002", "T-0001"));

    CHECK(rowIds(service.traceRows(list("T-0002", "T-9999"), std::nullopt)) == list("T-0002"));
    CHECK(codeOf([&] { service.trace("T-9999", 50); }) == errors::kDocNotFound);
}

TEST_CASE("evidence separates the edge that exists from the qualified support, and unreferenced stays topological") {
    test::TempDir dir;
    dir.write("types/need.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/writer.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [draft, approved, withdrawn], done: [approved], dropped: [withdrawn] }\n"
              "  covers: { type: refs, of: need, trace: derive, evidence: settled }\n"
              "  mentions: { type: refs, of: need, trace: derive, evidence: any }\n");
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [active, superseded, withdrawn], dropped: [superseded, withdrawn] }\n"
              "  result: { type: enum, role: verdict, values: [pass, fail], passed: [pass] }\n"
              "  target: { type: refs, of: need, trace: derive, evidence: settled }\n"
              "  submitted: { type: refs, of: need, trace: derive, evidence: any }\n");
    dir.write("types/bad.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  item: { type: ref, of: need, trace: derive, evidence: { verdict: [pass] } }\n"
              "  link: { type: ref, of: need }\n");
    dir.write("types/criterion.yaml",
              "fields:\n  title: { type: string, required: true }\n  condition: { type: condition }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("needs/collection.yaml", collection("need", "N"));
    dir.write("writers/collection.yaml", collection("writer", "W"));
    dir.write("reviews/collection.yaml", collection("review", "RV"));
    dir.write("bads/collection.yaml", collection("bad", "B"));
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));

    dir.write("needs/N-0001.md", document("need", "N-0001"));
    dir.write("needs/N-0002.md", document("need", "N-0002"));
    dir.write("needs/N-0003.md", document("need", "N-0003"));
    // 草稿的 W-0001 和 W-0003 指向 N-0001、N-0003：边在，但不算合格支撑。
    dir.write("writers/W-0001.md",
              document("writer", "W-0001", "state: draft\ncovers: [N-0001]\nmentions: [N-0001]\n"));
    dir.write("writers/W-0002.md",
              document("writer", "W-0002", "state: approved\ncovers: [N-0002]\nmentions: [N-0002]\n"));
    dir.write("writers/W-0003.md",
              document("writer", "W-0003", "state: draft\ncovers: [N-0003]\nmentions: [N-0003]\n"));
    // 评审：fail 的 RV-0001 对任何“评审过”都算，对 settled 的目标证据不算；被取代的 RV-0003 不参与。
    dir.write("reviews/RV-0001.md",
              document("review", "RV-0001", "state: active\nresult: fail\ntarget: [N-0001]\nsubmitted: [N-0001]\n"));
    dir.write("reviews/RV-0002.md",
              document("review", "RV-0002", "state: active\nresult: pass\ntarget: [N-0002]\nsubmitted: [N-0002]\n"));
    dir.write("reviews/RV-0003.md",
              document("review", "RV-0003",
                       "state: superseded\nresult: pass\ntarget: [N-0001]\nsubmitted: [N-0001]\n"));
    dir.write("bads/B-0001.md", document("bad", "B-0001", "item: N-0003\nlink: N-0001\n"));

    const auto criterion = [&](const char* id, const char* condition) {
        dir.write(std::string("criteria/") + id + ".md", document("criterion", id, condition));
    };
    criterion("CRT-0001", "condition: uncovered writer.covers\n");
    criterion("CRT-0002", "condition: unreferenced writer.covers\n");
    criterion("CRT-0003", "condition: uncovered writer.mentions\n");
    criterion("CRT-0004", "condition: uncovered review.target\n");
    criterion("CRT-0005", "condition: uncovered review.submitted\n");
    criterion("CRT-0006", "condition: uncovered bad.item\n");

    Library library(dir.path);
    const auto verdict = [&](const char* id) {
        const auto rows = library.traceRows(list(id), std::nullopt, true);
        return rows[0].judgment ? rows[0].judgment->met : std::nullopt;
    };
    const auto met = [&](bool value) { return std::optional<bool>(value); };
    CHECK(verdict("CRT-0001") == met(false));  // N-0001、N-0003 只有草稿覆盖
    CHECK(verdict("CRT-0002") == met(true));   // 但两条边都存在，没有任何目标未被指向
    CHECK(verdict("CRT-0003") == met(true));   // evidence: any：草稿的 mentions 也算，三条都被指向
    CHECK(verdict("CRT-0004") == met(false));  // fail 不算 settled 证据：N-0001、N-0003 未覆盖
    CHECK(verdict("CRT-0005") == met(false));  // 但 fail 的 RV-0001 算“提交过”，只剩 N-0003 未覆盖
    CHECK(verdict("CRT-0006") == std::nullopt);  // evidence 声明写错，判不了，绝不当满足
    const std::shared_ptr<const DocSummary> badCriterion = library.document("CRT-0006", true);
    REQUIRE(badCriterion != nullptr);
    REQUIRE(badCriterion->issues.size() == 1);
    CHECK(badCriterion->issues[0].code == issue_code::kDocConditionInvalid);

    // 整条关系：settled 只算合格持有方；any 全算，且不列 qualified。
    const RelationTrace covers = library.relation("writer", "covers", std::nullopt, false, true);
    CHECK(covers.uncoveredValid);
    CHECK(covers.uncovered == list("N-0001", "N-0003"));
    const RelationTrace mentions = library.relation("writer", "mentions", std::nullopt, false, true);
    CHECK(mentions.uncovered.empty());
    REQUIRE(mentions.groups.size() == 3);
    CHECK_FALSE(mentions.groups[0].qualified.has_value());
    const RelationTrace reviewed = library.relation("review", "target", std::nullopt, false, true);
    CHECK(reviewed.uncovered == list("N-0001", "N-0003"));
    const RelationTrace submitted = library.relation("review", "submitted", std::nullopt, false, true);
    CHECK(submitted.uncovered == list("N-0003"));
    // N-0001 组里列着 fail 的 RV-0001，但合格的清单是空的；N-0002 组里 RV-0002 合格。
    const auto groupIn = [](const RelationTrace& relation, const char* id) -> const RelationTrace::Group* {
        for (const RelationTrace::Group& group : relation.groups) {
            if (group.id == id) return &group;
        }
        return nullptr;
    };
    const RelationTrace::Group* one = groupIn(reviewed, "N-0001");
    REQUIRE(one != nullptr);
    CHECK(one->holders == list("RV-0001", "RV-0003"));  // 原始关联里被取代的也在
    REQUIRE(one->qualified.has_value());
    CHECK(one->qualified->empty());
    const RelationTrace::Group* two = groupIn(reviewed, "N-0002");
    REQUIRE(two != nullptr);
    REQUIRE(two->qualified.has_value());
    CHECK(*two->qualified == list("RV-0002"));

    // 单篇组头：N-0001 的 writer.covers 下游列着草稿 W-0001，合格数为 0；N-0002 合格数为 1。
    const DocumentTrace oneTrace = library.trace("N-0001", 50, false);
    const TraceGroup* down = groupOf(oneTrace, "down:writers:covers");
    REQUIRE(down != nullptr);
    CHECK(rowIds(down->items) == list("W-0001"));
    CHECK(down->nonDropped == 1);
    REQUIRE(down->qualified.has_value());
    CHECK(*down->qualified == 0);
    const DocumentTrace twoTrace = library.trace("N-0002", 50, false);
    const TraceGroup* downTwo = groupOf(twoTrace, "down:writers:covers");
    REQUIRE(downTwo != nullptr);
    REQUIRE(downTwo->qualified.has_value());
    CHECK(*downTwo->qualified == 1);

    // 筛选：uncovered 只沿 derive 的合格持有方判；unreferenced 不看 evidence、任何引用字段都行。
    const auto run = [&](Condition::Op op, const char* relation) {
        Query query;
        query.collection = "needs";
        query.conditions.push_back(Condition{op, relation, {"1"}, {}, {}});
        std::vector<std::string> ids;
        for (const auto& doc : library.query(query, true).items) ids.push_back(doc->id);
        return ids;
    };
    CHECK(run(Condition::Op::Uncovered, "writer.covers") == list("N-0001", "N-0003"));
    CHECK(run(Condition::Op::Unreferenced, "writer.covers").empty());
    CHECK(run(Condition::Op::Unreferenced, "bad.item") == list("N-0001", "N-0002"));

    // 非法 evidence：关系仍然存在、不作废规则照旧，但覆盖判断无效，界面和导出不能把它当已覆盖。
    const RelationTrace bad = library.relation("bad", "item", std::nullopt, false, true);
    CHECK_FALSE(bad.uncoveredValid);
    REQUIRE(bad.groups.size() == 1);
    CHECK_FALSE(bad.groups[0].qualified.has_value());
    const DocumentTrace badTrace = library.trace("N-0003", 50, false);
    const TraceGroup* badDown = groupOf(badTrace, "down:bads:item");
    REQUIRE(badDown != nullptr);
    CHECK_FALSE(badDown->qualified.has_value());
    // 查询：uncovered 在无效 evidence 上直接拒绝；未声明 trace 的字段也不吃 uncovered，只用 unreferenced。
    Query broken;
    broken.collection = "needs";
    broken.conditions.push_back(Condition{Condition::Op::Uncovered, "bad.item", {"1"}, {}, {}});
    CHECK(codeOf([&] { library.query(broken, true); }) == errors::kBadRequest);
    Query nonDerive;
    nonDerive.collection = "needs";
    nonDerive.conditions.push_back(Condition{Condition::Op::Uncovered, "bad.link", {"1"}, {}, {}});
    CHECK(codeOf([&] { library.query(nonDerive, true); }) == errors::kBadRequest);
    CHECK(run(Condition::Op::Unreferenced, "bad.link") == list("N-0002", "N-0003"));
}

TEST_CASE("a condition is met only when the list of its judgment is empty and there was something to judge") {
    test::TempDir dir;
    // condition2 是普通的字符串字段：只有 judgment 字段参与判断。
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: judgment }\n"
              "  condition2: { type: string }\n");
    dir.write("types/item.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  author: { type: strings }\n");
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [open, closed, voided], dropped: [voided] }\n"
              "  items: { type: refs, of: [item, note], trace: derive }\n");
    // reviewed 带 independent，waits 是一条不指向自己类型的依赖：cycle 写在它上头走不回来，这个判断不适用。
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [open, closed, voided], dropped: [voided] }\n"
              "  reviewer: { type: strings }\n"
              "  reviewed: { type: ref, of: item, independent: { by: reviewer, from: author } }\n"
              "  waits: { type: ref, of: note, trace: depends }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, done, voided], done: [done], dropped: [voided] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("items/collection.yaml", collection("item", "I"));
    dir.write("notes/collection.yaml", collection("note", "N"));
    dir.write("reports/collection.yaml", collection("report", "R"));
    dir.write("reviews/collection.yaml", collection("review", "RV"));
    dir.write("tasks/collection.yaml", collection("task", "T"));

    // 每篇带一个条件，怎样算看条件自己。
    dir.write("criteria/CRT-0001.md", document("criterion", "没做完", "condition: undone item\n"));
    dir.write("criteria/CRT-0002.md", document("criterion", "未覆盖", "condition: uncovered report.items\n"));
    dir.write("criteria/CRT-0003.md", document("criterion", "无来源", "condition: unset report.items\n"));
    dir.write("criteria/CRT-0004.md", document("criterion", "重合", "condition: overlap review.reviewed\n"));
    dir.write("criteria/CRT-0005.md", document("criterion", "依赖成环", "condition: cycle task.depends\n"));
    dir.write("criteria/CRT-0006.md", document("criterion", "走不回来的依赖", "condition: cycle review.waits\n"));
    // 判不了的几种：没设条件、形状不对、对象对不上（两种）、只写了第二个 condition 字段。
    dir.write("criteria/CRT-0010.md", document("criterion", "没写条件"));
    dir.write("criteria/CRT-0011.md", document("criterion", "形状不对", "condition: foo bar\n"));
    dir.write("criteria/CRT-0012.md", document("criterion", "类型不存在", "condition: undone nosuchtype\n"));
    dir.write("criteria/CRT-0013.md", document("criterion", "不是引用字段", "condition: cycle task.title\n"));
    dir.write("criteria/CRT-0014.md", document("criterion", "第二个字段", "condition2: undone item\n"));
    Library library(dir.path);
    // 每次都强制重扫：下面要一遍改文件一边看。
    const auto verdict = [&](const char* id) {
        const auto rows = library.traceRows(list(id), std::nullopt, true);
        return rows[0].judgment ? rows[0].judgment->met : std::nullopt;
    };

    // 一个都还没有：五份清单都空，可是范围里一篇都没有，是判不了，不是说满足。
    for (const char* id : {"CRT-0001", "CRT-0002", "CRT-0003", "CRT-0004", "CRT-0005", "CRT-0006"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }

    // 各有一处没对上：都不满足。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: new\nauthor: [alice]\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\n"));
    dir.write("notes/N-0001.md", document("note", "N-0001"));
    dir.write("reports/R-0001.md", document("report", "R-0001", "items: [I-0001]\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002"));
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "reviewer: [alice]\nreviewed: I-0001\n"));
    dir.write("reviews/RV-0002.md", document("review", "RV-0002", "reviewer: [carol]\nreviewed: I-0001\n"));
    dir.write("tasks/T-0001.md", document("task", "T-0001", "depends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "depends: [T-0001]\n"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(false));  // I-0001 还是 new
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));  // I-0002 和 N-0001 没被指向
    CHECK(verdict("CRT-0003") == std::optional<bool>(false));  // R-0002 没设置
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));  // RV-0001 的评审人也是 I-0001 的作者
    CHECK(verdict("CRT-0005") == std::optional<bool>(false));  // T-0001 和 T-0002 互相等
    // 不指向自己类型的依赖走不回来：对象对不上，判不了，绝不说成满足。
    CHECK(verdict("CRT-0006") == std::nullopt);
    const auto selfType = library.document("CRT-0006", true);
    CHECK_FALSE(selfType->hasErrors());
    REQUIRE(selfType->issues.size() == 1);
    CHECK(selfType->issues[0].code == issue_code::kDocConditionInvalid);
    REQUIRE(selfType->issues[0].params.size() == 4);
    CHECK(selfType->issues[0].params[2] == Issue::Param("reason", "selfType"));

    // 解释信息：候选范围、违规数和样本句柄与清单一致。
    const auto explained = library.traceRows(list("CRT-0001"), std::nullopt, true)[0];
    REQUIRE(explained.judgment.has_value());
    CHECK(explained.judgment->active == 2);
    CHECK(explained.judgment->violations == 1);
    CHECK(explained.judgment->sample == std::vector<DocId>{"I-0001"});

    // 判不了的几种。
    for (const char* id : {"CRT-0010", "CRT-0011", "CRT-0012", "CRT-0013", "CRT-0014"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }
    // 形状不对是错误，对象对不上是警告，都报在那一篇上。
    const auto shaped = library.document("CRT-0011", true);
    REQUIRE(shaped->hasErrors());
    REQUIRE(shaped->issues.size() == 1);
    CHECK(shaped->issues[0].code == issue_code::kDocFieldInvalid);
    const auto pointed = library.document("CRT-0012", true);
    CHECK_FALSE(pointed->hasErrors());
    REQUIRE(pointed->issues.size() == 1);
    CHECK(pointed->issues[0].code == issue_code::kDocConditionInvalid);

    // 都对上了：都满足。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\nauthor: [alice]\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002", "items: [I-0002, N-0001]\n"));
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "reviewer: [bob]\nreviewed: I-0001\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(true));
    // 范围是被指向的各个类型的并集：东西两篇加备注一篇。
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    CHECK(verdict("CRT-0003") == std::optional<bool>(true));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));
    CHECK(verdict("CRT-0005") == std::optional<bool>(true));

    // 作废的不在任何清单里，哪怕它的取值不在 done 里；范围里只剩作废的是判不了。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: voided\n"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(true));  // 只剩 I-0002，它是 old
    dir.write("items/I-0002.md", document("item", "I-0002", "state: voided\n"));
    CHECK(verdict("CRT-0001") == std::nullopt);

    // 未覆盖：作废的持有方不替别人补上覆盖；范围是并集，东西全作废了还有备注在，就不是判不了。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\nauthor: [alice]\n"));
    dir.write("reports/R-0001.md", document("report", "R-0001", "state: voided\nitems: [I-0001]\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002", "items: []\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));  // 指着 I-0001 的只有作废的 R-0001；N-0001 也没人指
    dir.write("items/I-0001.md", document("item", "I-0001", "state: voided\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));  // 东西全作废了，范围里还有 N-0001，它没被指向
    dir.remove("notes/N-0001.md");
    CHECK(verdict("CRT-0002") == std::nullopt);  // 并集里一篇不作废的都没有

    // 无来源：作废的持有方不算没设置；范围里只剩作废的是判不了。
    dir.write("reports/R-0001.md", document("report", "R-0001", "state: voided\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002", "items: [I-0002]\n"));
    CHECK(verdict("CRT-0003") == std::optional<bool>(true));
    dir.write("reports/R-0002.md", document("report", "R-0002", "state: voided\nitems: [I-0002]\n"));
    CHECK(verdict("CRT-0003") == std::nullopt);

    // 重合：两头有一头作废就不比。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\nauthor: [alice]\n"));
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "reviewer: [alice]\nreviewed: I-0001\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));
    dir.write("reviews/RV-0001.md",
              document("review", "RV-0001", "state: voided\nreviewer: [alice]\nreviewed: I-0001\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));  // 只剩 RV-0002，它不重合
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "reviewer: [alice]\nreviewed: I-0001\n"));
    dir.write("items/I-0001.md", document("item", "I-0001", "state: voided\nauthor: [alice]\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));  // 被指向的那一头作废，不比
    dir.write("reviews/RV-0001.md",
              document("review", "RV-0001", "state: voided\nreviewer: [alice]\nreviewed: I-0001\n"));
    dir.write("reviews/RV-0002.md", document("review", "RV-0002", "state: voided\nreviewer: [carol]\nreviewed: I-0001\n"));
    CHECK(verdict("CRT-0004") == std::nullopt);  // 范围里只剩作废的

    // 依赖成环：作废的一走环就散了；全作废是判不了。
    dir.write("tasks/T-0002.md", document("task", "T-0002", "depends: [T-0001]\n"));
    CHECK(verdict("CRT-0005") == std::optional<bool>(false));
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: voided\ndepends: [T-0002]\n"));
    CHECK(verdict("CRT-0005") == std::optional<bool>(true));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: voided\ndepends: [T-0001]\n"));
    CHECK(verdict("CRT-0005") == std::nullopt);
}

TEST_CASE("the verdict of a condition rides on the group, the rows and the relation") {
    test::TempDir dir;
    // 种子那三个类型的样子。准则这里多一个带 dropped 的枚举字段：种子的准则没有状态，加上它只为试作废的持有方。
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [planned, reached, cancelled], done: [reached], dropped: [cancelled] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  state: { type: enum, role: lifecycle, values: [active, voided], dropped: [voided] }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, done], done: [done] }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("tasks/collection.yaml", collection("task", "TSK"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001", "state: planned\n"));
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002", "state: planned\n"));
    dir.write("tasks/TSK-0001.md", document("task", "TSK-0001", "state: todo\nmilestone: MS-0001\n"));
    dir.write("tasks/TSK-0002.md", document("task", "TSK-0002", "state: done\nmilestone: MS-0001\n"));
    // 不满足、满足、未判各一篇；CRT-0006 和 CRT-0001 是同一段条件文字。
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "condition: undone task\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              document("criterion", "CRT-0002", "condition: cycle task.depends\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0003.md", document("criterion", "CRT-0003", "milestone: MS-0001\n"));
    // 没设里程碑的、作废的各一篇。
    dir.write("criteria/CRT-0004.md", document("criterion", "CRT-0004", "condition: undone task\n"));
    dir.write("criteria/CRT-0005.md",
              document("criterion", "CRT-0005", "condition: undone task\nmilestone: MS-0002\nstate: voided\n"));
    dir.write("criteria/CRT-0006.md",
              document("criterion", "CRT-0006", "condition: undone task\nmilestone: MS-0001\n"));
    Library library(dir.path);

    // 里程碑那一篇的追溯：只有准则那一组带求值，三个数只数不作废的，加起来是 active。
    const DocumentTrace trace = library.trace("MS-0001", 50, false);
    CHECK(keysOf(trace) == list("down:criteria:milestone", "down:tasks:milestone", "down:@children"));
    for (const TraceGroup& group : trace.groups) {
        INFO(group.key);
        CHECK(judgedText(group) == (group.key == "down:criteria:milestone" ? "1,2,1" : "none"));
    }
    const TraceGroup* criteria = groupOf(trace, "down:criteria:milestone");
    REQUIRE(criteria != nullptr);
    CHECK(criteria->total == 4);
    CHECK(criteria->nonDropped == 4);
    // 行上的求值：false、true、空。
    REQUIRE(criteria->items.size() == 4);
    CHECK(rowIds(criteria->items) == list("CRT-0001", "CRT-0002", "CRT-0003", "CRT-0006"));
    CHECK(verdictText(criteria->items[0]) == "false");
    CHECK(verdictText(criteria->items[1]) == "true");
    CHECK(verdictText(criteria->items[2]) == "unjudged");
    CHECK(verdictText(criteria->items[3]) == "false");  // 同一段条件文字，同一个结果
    // 任务的类型里没有 condition 字段：组上没有，行上也没有。
    const TraceGroup* tasks = groupOf(trace, "down:tasks:milestone");
    REQUIRE(tasks != nullptr);
    CHECK_FALSE(tasks->judged.has_value());
    CHECK(verdictText(tasks->items[0]) == "none");
    // 准则自己那一篇：上游的组没有求值，里程碑那一行也没有。
    const DocumentTrace own = library.trace("CRT-0001", 50, false);
    const TraceGroup* up = groupOf(own, "up:milestone");
    REQUIRE(up != nullptr);
    CHECK_FALSE(up->judged.has_value());
    CHECK(verdictText(up->items[0]) == "none");

    // 只要组头（pageSize 为 0）时求值还在。
    TraceRequest request;
    request.ids = list("MS-0001");
    const std::vector<NodeTrace> heads = library.traces(request, false);
    REQUIRE(heads.size() == 1);
    const TraceGroup* head = groupOf(heads[0].trace, "down:criteria:milestone");
    REQUIRE(head != nullptr);
    CHECK(judgedText(*head) == "1,2,1");
    CHECK(head->items.empty());
    // 一批里取到的和单篇的一样。sameGroup 连行一起比，而上面那份 criteria 是带 50 行取的，所以这里也要带行：
    // TraceRequest 的 pageSize 默认是 0，那是只要组头的请求。
    TraceRequest batch;
    batch.ids = list("MS-0001", "MS-0002");
    batch.pageSize = 50;
    const std::vector<NodeTrace> both = library.traces(batch, false);
    REQUIRE(both.size() == 2);
    CHECK(sameGroup(*groupOf(both[0].trace, "down:criteria:milestone"), *criteria));

    // 作废的持有方照实列在组里，不计进求值；它自己的行照样带求值。追溯先接住再找组：指进临时对象的话，语句一完就悬空。
    const DocumentTrace second = library.trace("MS-0002", 50, false);
    const TraceGroup* dropped = groupOf(second, "down:criteria:milestone");
    REQUIRE(dropped != nullptr);
    CHECK(dropped->total == 1);
    CHECK(dropped->nonDropped == 0);
    CHECK(judgedText(*dropped) == "0,0,0");
    CHECK(verdictText(dropped->items[0]) == "false");

    // 整条关系：持有方里条件不满足的那些。没设字段的也在，作废的不在，按编号排。
    const RelationTrace relation = library.relation("criterion", "milestone", std::nullopt, false, false);
    REQUIRE(relation.unmet.has_value());
    CHECK(*relation.unmet == list("CRT-0001", "CRT-0004", "CRT-0006"));
    // 没带条件的类型上、文件夹里的层级上没有这一项。
    CHECK_FALSE(library.relation("task", "milestone", std::nullopt, false, false).unmet.has_value());
    CHECK_FALSE(library.relation("criterion", kChildrenRelation, std::nullopt, false, false).unmet.has_value());

    // 按编号取的行也带。
    const std::vector<TraceRow> rows =
        library.traceRows(list("CRT-0002", "TSK-0001", "CRT-0003"), std::nullopt, false);
    REQUIRE(rows.size() == 3);
    CHECK(verdictText(rows[0]) == "true");
    CHECK(verdictText(rows[1]) == "none");
    CHECK(verdictText(rows[2]) == "unjudged");
}

TEST_CASE("a record has its own lifecycle and a verdict, and unpassed needs both") {
    test::TempDir dir;
    dir.write("types/procedure.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/test_result.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [active, superseded, withdrawn], dropped: [superseded, withdrawn] }\n"
              "  verdict: { type: enum, role: verdict, values: [pass, fail], passed: [pass] }\n"
              "  procedure: { type: ref, of: procedure, trace: derive }\n");
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [planned, reached, cancelled], done: [reached], dropped: [cancelled] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [active, retired], dropped: [retired] }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n");
    dir.write("types/bad_verdict.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [active, voided], dropped: [voided] }\n"
              "  result: { type: enum, role: verdict, values: [pass, fail] }\n");
    dir.write("types/bad_drop.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [active, voided] }\n"
              "  result: { type: enum, role: verdict, values: [pass, fail], passed: [pass] }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("procedures/collection.yaml", collection("procedure", "P"));
    dir.write("test_results/collection.yaml", collection("test_result", "TR"));
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("bad_verdicts/collection.yaml", collection("bad_verdict", "BV"));
    dir.write("bad_drops/collection.yaml", collection("bad_drop", "BD"));
    dir.write("procedures/P-0001.md", document("procedure", "P-0001"));
    dir.write("test_results/TR-0001.md",
              document("test_result", "TR-0001", "state: active\nverdict: fail\nprocedure: P-0001\n"));
    dir.write("test_results/TR-0002.md",
              document("test_result", "TR-0002", "state: active\nverdict: pass\nprocedure: P-0001\n"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001", "state: planned\n"));
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "condition: unpassed test_result\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              document("criterion", "CRT-0002", "state: retired\ncondition: unpassed test_result\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0003.md", document("criterion", "CRT-0003", "condition: unpassed bad_verdict\n"));
    dir.write("criteria/CRT-0004.md", document("criterion", "CRT-0004", "condition: unpassed bad_drop\n"));
    dir.write("criteria/CRT-0005.md", document("criterion", "CRT-0005", "condition: undone test_result\n"));
    Library library(dir.path);

    const auto met = [&](const char* id) {
        const auto rows = library.traceRows(list(id), std::nullopt, true);
        return rows[0].judgment ? rows[0].judgment->met : std::nullopt;
    };
    // 一条失败还挂着：有失败结论的有效记录还在清单里，不满足。重测加了通过记录也不掩盖旧失败。
    CHECK(met("CRT-0001") == std::optional<bool>(false));
    dir.write("test_results/TR-0001.md",
              document("test_result", "TR-0001", "state: superseded\nverdict: fail\nprocedure: P-0001\n"));
    // 旧失败标成已被取代：退出有效集合，只剩通过的有效结果，满足。它的失败结论仍然留着。
    CHECK(met("CRT-0001") == std::optional<bool>(true));
    CHECK(library.traceRows(list("TR-0001"), std::nullopt, true)[0].verdict == "fail");
    CHECK(library.traceRows(list("TR-0001"), std::nullopt, true)[0].dropped == true);

    // 有效记录写了状态但没有结论：算进未通过清单，不能因为“没填结论”就放过。
    dir.write("test_results/TR-0003.md", document("test_result", "TR-0003", "state: active\nprocedure: P-0001\n"));
    CHECK(met("CRT-0001") == std::optional<bool>(false));
    // 组里两套分布分开：生命周期分布含作废的，结论分布只数不作废的。
    const DocumentTrace procedure = library.trace("P-0001", 50, true);
    const TraceGroup* results = groupOf(procedure, "down:test_results:procedure");
    REQUIRE(results != nullptr);
    CHECK(results->total == 3);
    CHECK(results->nonDropped == 2);
    REQUIRE(results->lifecycleDistribution.has_value());
    CHECK(tally(*results->lifecycleDistribution) == list("active=2", "superseded=1", "withdrawn=0", "unset=0"));
    REQUIRE(results->verdictDistribution.has_value());
    CHECK(tally(*results->verdictDistribution) == list("pass=1", "fail=0", "unset=1"));
    CHECK(results->items[0].lifecycle == "superseded");
    CHECK(results->items[0].verdict == "fail");
    CHECK(results->items[0].dropped == true);
    CHECK(results->items[1].lifecycle == "active");
    CHECK(results->items[1].verdict == "pass");
    CHECK(results->items[1].dropped == false);

    // 全被取代：范围里一篇有效的都没有，未判，不是满足。
    dir.write("test_results/TR-0002.md",
              document("test_result", "TR-0002", "state: superseded\nverdict: pass\nprocedure: P-0001\n"));
    dir.write("test_results/TR-0003.md",
              document("test_result", "TR-0003", "state: withdrawn\nprocedure: P-0001\n"));
    CHECK(met("CRT-0001") == std::nullopt);
    CHECK(library.relation("test_result", "procedure", std::nullopt, false, true).uncovered == list("P-0001"));

    // 准则自己的生命周期也生效：退役的准则留档，不进 judged 的计数，也不进 unmet 清单。
    const DocumentTrace milestone = library.trace("MS-0001", 50, true);
    const TraceGroup* criteria = groupOf(milestone, "down:criteria:milestone");
    REQUIRE(criteria != nullptr);
    CHECK(criteria->total == 2);
    CHECK(criteria->nonDropped == 1);
    CHECK(judgedText(*criteria) == "0,0,1");
    CHECK(criteria->items[1].dropped == true);
    dir.write("test_results/TR-0002.md",
              document("test_result", "TR-0002", "state: active\nverdict: pass\nprocedure: P-0001\n"));
    CHECK(met("CRT-0001") == std::optional<bool>(true));
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "state: retired\ncondition: unpassed test_result\nmilestone: MS-0001\n"));
    const DocumentTrace retired = library.trace("MS-0001", 50, true);
    const TraceGroup* allRetired = groupOf(retired, "down:criteria:milestone");
    REQUIRE(allRetired != nullptr);
    CHECK(allRetired->total == 2);
    CHECK(allRetired->nonDropped == 0);
    CHECK(judgedText(*allRetired) == "0,0,0");
    CHECK(library.relation("criterion", "milestone", std::nullopt, false, false).unmet == std::vector<std::string>{});

    // 条件对象对不上时的原因：缺 passed、缺 dropped、缺 done，各自分开。
    const auto reasonOf = [&](const char* id) {
        const auto doc = library.document(id, true);
        for (const Issue& issue : doc->issues) {
            if (issue.code == issue_code::kDocConditionInvalid) {
                for (const auto& [key, value] : issue.params) {
                    if (key == "reason") return value;
                }
            }
        }
        return std::string();
    };
    CHECK(reasonOf("CRT-0003") == "verdict");
    CHECK(reasonOf("CRT-0004") == "dropped");
    CHECK(reasonOf("CRT-0005") == "done");
}

TEST_CASE("judgment options come from the engine and multiple judgment fields fail closed") {
    test::TempDir dir;
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: judgment }\n"
              "  condition2: { type: condition }\n");
    dir.write("types/item.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  owner: { type: ref, of: person }\n");
    dir.write("types/person.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/team.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, done, voided], done: [done], dropped: [voided] }\n"
              "  needs: { type: ref, of: team, trace: depends }\n"
              "  waits: { type: ref, of: person, trace: depends }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("items/collection.yaml", collection("item", "I"));
    dir.write("persons/collection.yaml", collection("person", "P"));
    dir.write("teams/collection.yaml", collection("team", "TM"));
    dir.write("criteria/CRT-0001.md", document("criterion", "条件", "condition: undone item\n"));
    dir.write("criteria/CRT-0002.md", document("criterion", "第二个", "condition2: undone item\n"));
    dir.write("teams/TM-0001.md", document("team", "TM-0001", "needs: TM-0002\n"));
    dir.write("teams/TM-0002.md", document("team", "TM-0002", "needs: TM-0001\n"));
    Library library(dir.path);

    // 类型文件告警：多个判断字段时整类不下判断，不取第一个。
    const auto types = library.types(true);
    const TypeDef* criterion = nullptr;
    for (const TypeDef& type : types) {
        if (type.name == "criterion") criterion = &type;
    }
    REQUIRE(criterion != nullptr);
    bool multiple = false;
    for (const Issue& issue : criterion->issues) {
        if (issue.code == issue_code::kTypeFieldJudgmentMultiple) multiple = true;
    }
    CHECK(multiple);
    CHECK(library.traceRows(list("CRT-0001"), std::nullopt, true)[0].judgment == std::nullopt);
    CHECK(library.traceRows(list("CRT-0002"), std::nullopt, true)[0].judgment == std::nullopt);

    // 候选表只给能判的对象：非自指的 depends 不进 cycle，缺 done 的类型不进 undone。
    const auto options = library.judgmentOptions(true, "zh-CN");
    const auto has = [&](Judgment kind, const std::string& value) {
        return std::any_of(options.begin(), options.end(), [&](const JudgmentOption& option) {
            return option.kind == kind && option.value == value;
        });
    };
    CHECK(has(Judgment::Undone, "item"));
    CHECK(has(Judgment::Undone, "team"));
    CHECK_FALSE(has(Judgment::Undone, "person"));
    CHECK_FALSE(has(Judgment::Undone, "criterion"));
    CHECK(has(Judgment::Cycle, "team.needs"));
    CHECK_FALSE(has(Judgment::Cycle, "team.waits"));
    CHECK_FALSE(has(Judgment::Cycle, "item.owner"));
}

TEST_CASE("a judgment can be limited to the documents that share this one's anchor") {
    test::TempDir dir;
    // 准则有两个能当锚点的字段：指向里程碑的引用和等级枚举。任务的 milestone 是引用列表：一个任务可以同时属于几个里程碑。
    // 任务的 project 指向任务自己，和准则的 project 指向的类型对不上；任务的 level 虽然同名，取值和准则的等级对不上。
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: judgment }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  level: { type: enum, values: [a, b] }\n"
              "  project: { type: ref, of: project }\n");
    dir.write("types/milestone.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/project.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, done, voided], done: [done], dropped: [voided] }\n"
              "  milestone: { type: refs, of: milestone }\n"
              "  project: { type: ref, of: task }\n"
              "  level: { type: enum, values: [u, v] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("types/component.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  level: { type: enum, values: [a, b] }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("projects/collection.yaml", collection("project", "PRJ"));
    dir.write("tasks/collection.yaml", collection("task", "T"));
    dir.write("components/collection.yaml", collection("component", "C"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001"));
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002"));
    dir.write("milestones/MS-0003.md", document("milestone", "MS-0003"));
    dir.write("projects/PRJ-0001.md", document("project", "PRJ-0001"));
    const auto criterion = [&](const char* id, std::string_view condition, std::string_view fields = {}) {
        dir.write("criteria/" + std::string(id) + ".md",
                  document("criterion", id, "condition: " + std::string(condition) + "\n" + std::string(fields)));
    };
    // 同一段文字挂在两个里程碑下，结果各算各的。
    criterion("CRT-0001", "undone task in milestone", "milestone: MS-0001\n");
    criterion("CRT-0002", "undone task in milestone", "milestone: MS-0002\n");
    // 不限范围的是全库。
    criterion("CRT-0003", "undone task", "milestone: MS-0001\n");
    // 范围里一篇任务都没有。
    criterion("CRT-0004", "undone task in milestone", "milestone: MS-0003\n");
    // 锚点没有值；锚点指向找不到的文档。
    criterion("CRT-0005", "undone task in milestone");
    criterion("CRT-0006", "undone task in milestone", "milestone: MS-9999\n");
    // 枚举的锚点按取值比。
    criterion("CRT-0007", "undone component in level", "level: a\n");
    criterion("CRT-0008", "undone component in level", "level: b\n");
    // 类型这一层对不上：锚点不是引用或枚举字段；被判的类型上没有同名的归属字段；归属字段指向的类型和锚点对不上。
    criterion("CRT-0009", "undone task in title");
    criterion("CRT-0010", "undone component in milestone", "milestone: MS-0001\n");
    criterion("CRT-0011", "undone task in project", "project: PRJ-0001\n");
    // 同名的枚举字段取值对不上：范围永远是空的。
    criterion("CRT-0014", "undone task in level", "level: a\n");
    // 依赖成环也能限定范围。
    criterion("CRT-0012", "cycle task.depends in milestone", "milestone: MS-0001\n");
    criterion("CRT-0013", "cycle task.depends in milestone", "milestone: MS-0002\n");
    Library library(dir.path);
    const auto result = [&](const char* id) { return library.traceRows(list(id), std::nullopt, true)[0].judgment; };
    const auto verdict = [&](const char* id) {
        const auto judgment = result(id);
        return judgment ? judgment->met : std::nullopt;
    };

    // 东西还没有：判不了，不说满足。
    for (const char* id : {"CRT-0001", "CRT-0002", "CRT-0003", "CRT-0004", "CRT-0007", "CRT-0008"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }

    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: todo\nmilestone: [MS-0001]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: done\nmilestone: [MS-0001]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: done\nmilestone: [MS-0002]\n"));
    // 同一段文字：挂在 MS-0001 下的不满足，挂在 MS-0002 下的满足。求值按锚点分开缓存，不拿第一个的结果给第二个。
    CHECK(verdict("CRT-0001") == std::optional<bool>(false));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    // 解释只数范围里的：MS-0001 下两篇任务，一篇没做完。
    const auto first = result("CRT-0001");
    REQUIRE(first.has_value());
    CHECK(first->active == 2);
    CHECK(first->violations == 1);
    CHECK(first->sample == list("T-0001"));
    // 不限范围的看全库：别的里程碑下的任务没做完，也算数。
    CHECK(verdict("CRT-0003") == std::optional<bool>(false));

    // 锚点没有值、解析不到有效的文档：判不了，不退回全库。后者是这一篇自己的引用问题，不是判断对不上。
    for (const char* id : {"CRT-0005", "CRT-0006", "CRT-0009", "CRT-0010", "CRT-0011", "CRT-0014"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }
    CHECK(library.document("CRT-0005", true)->issues.empty());
    const auto unresolved = library.document("CRT-0006", true);
    REQUIRE(unresolved->issues.size() == 1);
    CHECK(unresolved->issues[0].code == issue_code::kDocRefNotFound);
    // 类型这一层对不上是警告，带着原因和锚点的名字。
    const auto scopeProblem = [&](const char* id, const char* reason, const char* scope) {
        INFO(id);
        const auto doc = library.document(id, true);
        REQUIRE(doc->issues.size() == 1);
        CHECK(doc->issues[0].code == issue_code::kDocConditionInvalid);
        // 参数依次是 field、value、reason、object，带作用域的再加 scope。
        REQUIRE(doc->issues[0].params.size() == 5);
        CHECK(doc->issues[0].params[2] == Issue::Param("reason", reason));
        CHECK(doc->issues[0].params[4] == Issue::Param("scope", scope));
    };
    scopeProblem("CRT-0009", "scopeAnchor", "title");
    scopeProblem("CRT-0010", "scopeField", "milestone");
    scopeProblem("CRT-0011", "scopeField", "project");
    scopeProblem("CRT-0014", "scopeField", "level");

    // 范围里有了东西才算。作废的不在范围里：只剩作废的是判不了。
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: done\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: voided\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::nullopt);

    // 归属是引用列表：任一项和锚点相等就在范围里。
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: todo\nmilestone: [MS-0002, MS-0003]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: done\nmilestone: [MS-0002, MS-0003]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    CHECK(result("CRT-0002")->active == 2);
    // 归属引用断链的任务不属于任何范围：不影响别的准则，它是那一篇自己的问题。
    dir.write("tasks/T-0006.md", document("task", "T-0006", "state: todo\nmilestone: [MS-9999]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    const auto stray = library.document("T-0006", true);
    REQUIRE(stray->issues.size() == 1);
    CHECK(stray->issues[0].code == issue_code::kDocRefNotFound);

    // 枚举的锚点按取值比；没写等级的不在任何一个范围里。
    dir.write("components/C-0001.md", document("component", "C-0001", "state: old\nlevel: a\n"));
    dir.write("components/C-0002.md", document("component", "C-0002", "state: new\nlevel: b\n"));
    dir.write("components/C-0003.md", document("component", "C-0003", "state: new\n"));
    CHECK(verdict("CRT-0007") == std::optional<bool>(true));
    CHECK(verdict("CRT-0008") == std::optional<bool>(false));
    CHECK(result("CRT-0008")->active == 1);

    // 依赖成环：图照旧在全库建，只数范围里的。T-0001 和没有里程碑的 T-0007 互相等，环穿过范围之外也照样算。
    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: todo\nmilestone: [MS-0001]\ndepends: [T-0007]\n"));
    dir.write("tasks/T-0007.md", document("task", "T-0007", "state: todo\ndepends: [T-0001]\n"));
    CHECK(verdict("CRT-0012") == std::optional<bool>(false));
    CHECK(verdict("CRT-0013") == std::optional<bool>(true));

    // 组头和整条关系读的是同一份求值。MS-0001 下不满足的是 CRT-0001、CRT-0003、CRT-0012，CRT-0010 判不了。
    const auto judgedOf = [&](const std::string& id) {
        for (const TraceGroup& group : library.trace(id, 5, true).groups) {
            if (group.key == "down:criteria:milestone") return group.judged;
        }
        return std::optional<TraceGroup::Judged>();
    };
    const auto underFirst = judgedOf("MS-0001");
    REQUIRE(underFirst.has_value());
    CHECK(underFirst->met == 0);
    CHECK(underFirst->unmet == 3);
    CHECK(underFirst->unjudged == 1);
    const auto underSecond = judgedOf("MS-0002");
    REQUIRE(underSecond.has_value());
    CHECK(underSecond->met == 2);
    CHECK(underSecond->unmet == 0);
    CHECK(underSecond->unjudged == 0);
    const RelationTrace relation = library.relation("criterion", "milestone", std::nullopt, false, true);
    CHECK(relation.unmet == list("CRT-0001", "CRT-0003", "CRT-0008", "CRT-0012"));

    // 下拉的候选：按持有方的类型取时，每个对象带着它能配的锚点；不按类型取时没有这一项。
    const auto scopesOf = [](const std::vector<JudgmentOption>& options, Judgment kind, const char* value) {
        for (const JudgmentOption& option : options) {
            if (option.kind != kind || option.value != value) continue;
            std::vector<std::string> out;
            for (const JudgmentOption::Scope& scope : option.scopes) out.push_back(scope.value);
            return out;
        }
        return std::vector<std::string>();
    };
    const auto scoped = library.judgmentOptions(true, "zh-CN", "criterion");
    // 任务的 project 指向任务自己，和准则的 project 对不上；任务的 level 取值和准则的等级对不上。都不在候选里。
    CHECK(scopesOf(scoped, Judgment::Undone, "task") == list("milestone"));
    // 同一条关系的两头：无来源看持有方（准则），准则的三个引用和枚举字段都能当锚点（拿准则自己的同名字段比）；
    // 未覆盖看被指向的那一头（里程碑），它上面没有同名的字段。
    CHECK(scopesOf(scoped, Judgment::Unset, "criterion.milestone") == list("milestone", "level", "project"));
    CHECK(scopesOf(scoped, Judgment::Uncovered, "criterion.milestone").empty());
    CHECK(scopesOf(scoped, Judgment::Unset, "task.milestone") == list("milestone"));
    CHECK(scopesOf(scoped, Judgment::Undone, "component") == list("level"));
    CHECK(scopesOf(library.judgmentOptions(true, "zh-CN"), Judgment::Undone, "task").empty());
    try {
        (void)library.judgmentOptions(true, "zh-CN", "nosuchtype");
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == errors::kTypeNotFound);
    }
}
