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
#include "tickink/library/judgment.hpp"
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
  state: { type: enum, values: [todo, doing, done], done: [done] }
  requirement: { type: ref, of: requirement, trace: derive }
  depends: { type: refs, of: task, trace: depends }
  conflict: { type: refs, of: task, trace: related }
  linked: { type: ref, of: requirement, trace: related }
)yaml";
const char* const kRequirementType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [draft, released], done: [released] }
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

// 组上的进展写成“字段:做完/总数”，按字段的顺序；没有进展的组是空的。
std::vector<std::string> progressText(const TraceGroup& group) {
    std::vector<std::string> out;
    for (const TraceGroup::Progress& entry : group.progress) {
        out.push_back(entry.field + ":" + std::to_string(entry.done) + "/" + std::to_string(entry.total));
    }
    return out;
}

// 到了没到写成“到了,准则数,满足,判不了”；没有时是 none。
std::string reachedText(const std::optional<ReachedResult>& reached) {
    if (!reached) return "none";
    return std::string(reached->reached ? "true" : "false") + "," + std::to_string(reached->total) + "," +
           std::to_string(reached->met) + "," + std::to_string(reached->unjudged);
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

// 两组是不是一样：组头、篇数、行、分布、找不到的编号、环、重合的篇数、条件的求值和到了没到。行比编号、子文件夹、
// 状态、能不能展开和求值。
bool sameGroup(const TraceGroup& a, const TraceGroup& b) {
    const auto rows = [](const std::vector<TraceRow>& items) {
        std::vector<std::string> out;
        for (const TraceRow& row : items) {
            out.push_back(row.id + "|" + row.folder + "|" + row.lifecycle + "|" +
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
           judgedText(a) == judgedText(b) && reachedText(a.reached) == reachedText(b.reached);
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

TEST_CASE("body links add two groups after the field groups and take no part in the judgments") {
    test::TempDir dir;
    makeTraceLibrary(dir);
    // T-0001 的正文链到 REQ-0001 两次（算一条）和一个打不开的地址；N-0001 从正文链到 T-0001。
    dir.write("requirements/REQ-0001.md", document("requirement", "REQ-0001", "state: draft\n"));
    dir.write("tasks/T-0001.md",
              "---\ntype: task\ntitle: T-0001\nstate: todo\n---\n见 [需求](REQ-0001.md)、[又是它](REQ-0001.md) 和 [没有的](REQ-0099.md)。\n");
    dir.write("notes/N-0001.md", "---\ntype: note\ntitle: N-0001\n---\n提到 [任务](T-0001.md)。\n");
    Library library(dir.path);

    const DocumentTrace trace = library.trace("T-0001", 50, false);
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
    // 只是提及和跳转：没有分布、进展、重合和求值，也不算无来源。
    CHECK(!up.lifecycleDistribution.has_value());
    CHECK(up.progress.empty());
    CHECK(!up.overlap.has_value());
    CHECK(!up.judged.has_value());
    CHECK_FALSE(up.unsourced);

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

    // 整条关系：按被链接的文档分组，目标不限类型；missing 按写它的文档记。没有名单、环和求值。
    const RelationTrace links = library.relation("task", kLinksRelation, std::nullopt, false, false);
    CHECK(links.type == "task");
    CHECK(std::string(kLinksRelation) == links.field);
    CHECK(links.list);
    CHECK(links.targetTypes.empty());
    CHECK(!links.trace.has_value());
    REQUIRE(links.groups.size() == 1);
    CHECK(links.groups[0].id == "REQ-0001");
    CHECK(links.groups[0].holders == list("T-0001"));
    REQUIRE(links.missing.size() == 1);
    CHECK(links.missing[0].id == "T-0001");
    CHECK(links.missing[0].ref == "REQ-0099.md");
    CHECK(links.missing[0].reason == "notFound");
    CHECK(links.unreferenced.empty());
    CHECK(links.unset.empty());
    CHECK(links.cycles.empty());
    CHECK(!links.unmet.has_value());
    CHECK(!links.unreached.has_value());

    // 一批节点一起读和各读各的一样：邻接一次建好，整批共用。pageSize 为 0 是只要组头，这里要行。
    TraceRequest request;
    request.ids = list("T-0001", "N-0001");
    request.pageSize = 50;
    const std::vector<NodeTrace> batch = library.traces(request, false);
    REQUIRE(batch.size() == 2);
    CHECK(keysOf(batch[0].trace) == keys);
    CHECK(keysOf(batch[1].trace) ==
          list("up:task", "up:sibling", "up:@links", "down:notes:sibling", "down:@children", "rel:blocking"));
    const TraceGroup* fromNote = groupOf(batch[1].trace, "up:@links");
    REQUIRE(fromNote != nullptr);
    CHECK(rowIds(fromNote->items) == list("T-0001"));
}

TEST_CASE("a relation marked affects groups like a plain reference: the holder lists what it points at, the target sees what points at it") {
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

TEST_CASE("a reference marked symmetric is a related group on both ends, with or without trace: related") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  conflict: { type: ref, of: task, symmetric: true }\n"
              "  linked: { type: ref, of: task, symmetric: true, trace: related }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("tasks/T-0001.md", document("task", "T-0001", "conflict: T-0002\nlinked: T-0002\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "depends: [T-0001]\n"));
    Library library(dir.path);

    // 自指的相关字段两头读的是同一个字段，并成一组；depends 照旧是有向的。没写 trace: related 的 conflict 和写了的一样。
    const std::vector<std::string> expected = list("up:depends", "down:tasks:depends", "down:@children", "rel:conflict", "rel:linked");
    const DocumentTrace first = library.trace("T-0001", 50, false);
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
    // 相关不判任何东西。
    CHECK(conflict.blocked == std::nullopt);
    CHECK_FALSE(conflict.uncovered);

    // 对面那一头自己没写这个字段，也从同一个组读到指过来的那一篇。
    const DocumentTrace second = library.trace("T-0002", 50, false);
    CHECK(keysOf(second) == expected);
    const TraceGroup& theirs = *groupOf(second, "rel:conflict");
    CHECK(theirs.ids->empty());
    CHECK(rowIds(theirs.items) == list("T-0001"));

    // 整条关系照常给出；只写 symmetric 的字段没有 trace。
    const RelationTrace relation = library.relation("task", "conflict", std::nullopt, true, false);
    CHECK(relation.trace == std::nullopt);
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].holders == list("T-0001"));
}

TEST_CASE("a dropped document is still listed but takes no part in the judgments") {
    test::TempDir dir;
    // 状态声明了作废：进行中的算作废。依赖字段带独立性声明，比的是两头的评审人。
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, doing, done], done: [done], dropped: [doing] }\n"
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
    CHECK(relation.unreferenced == list("T-0002", "T-0004", "T-0006"));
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
    CHECK(relation.unreferenced == list("I-0002", "N-0002"));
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
    CHECK(relation.unreferenced == list("A-0001", "T-0003", "T-0004"));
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
    CHECK(plain.unreferenced == list("A-0001", "T-0002", "T-0003", "T-0004"));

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
    CHECK(relation.unreferenced.empty());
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
              "  state: { type: enum, values: [todo, doing, done], done: [done] }\n"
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

TEST_CASE("coverage has one meaning, and the judgments on a group head come from the engine") {
    test::TempDir dir;
    dir.write("types/plan.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/need.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [draft, approved, withdrawn], done: [approved], dropped: [withdrawn] }\n"
              "  source: { type: ref, of: plan, trace: derive }\n"
              "  waits: { type: refs, of: need, trace: depends }\n");
    dir.write("types/writer.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [draft, approved, withdrawn], done: [approved], dropped: [withdrawn] }\n"
              "  level: { type: enum, values: [low, high] }\n"
              "  covers: { type: refs, of: need, trace: derive }\n");
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [open, closed, rejected], done: [closed], dropped: [rejected] }\n"
              "  affects: { type: refs, of: need, trace: affects }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("plans/collection.yaml", collection("plan", "PL"));
    dir.write("needs/collection.yaml", collection("need", "N"));
    dir.write("writers/collection.yaml", collection("writer", "W"));
    dir.write("reports/collection.yaml", collection("report", "R"));

    dir.write("plans/PL-0001.md", document("plan", "PL-0001"));
    // N-0001：两篇落实，其中一篇做完；等 N-0002（还没批准）；指来两份问题报告，一份还开着。
    dir.write("needs/N-0001.md",
              document("need", "N-0001", "state: approved\nsource: PL-0001\nwaits: [N-0002]\n"));
    // N-0002：没有人落实，也没写来处；它等的 N-0001 已经批准。
    dir.write("needs/N-0002.md", document("need", "N-0002", "state: draft\nwaits: [N-0001]\n"));
    // N-0003：自己作废了，只有一篇作废的落实指着它，来处是个断链。
    dir.write("needs/N-0003.md", document("need", "N-0003", "state: withdrawn\nsource: PL-0099\n"));
    dir.write("needs/N-0004.md", document("need", "N-0004"));
    dir.write("writers/W-0001.md", document("writer", "W-0001", "state: draft\ncovers: [N-0001]\n"));
    dir.write("writers/W-0002.md",
              document("writer", "W-0002", "state: approved\ncovers: [N-0001]\nlevel: high\n"));
    dir.write("writers/W-0003.md", document("writer", "W-0003", "state: withdrawn\ncovers: [N-0003]\n"));
    dir.write("reports/R-0001.md", document("report", "R-0001", "state: open\naffects: [N-0001]\n"));
    dir.write("reports/R-0002.md", document("report", "R-0002", "state: rejected\naffects: [N-0001]\n"));
    Library library(dir.path);

    // N-0001 的各组：判断都由引擎算好挂在组上，界面只读。
    const DocumentTrace first = library.trace("N-0001", 50, false);
    const TraceGroup* covers = groupOf(first, "down:writers:covers");
    REQUIRE(covers != nullptr);
    CHECK(rowIds(covers->items) == list("W-0001", "W-0002"));
    CHECK(covers->nonDropped == 2);
    // 草稿的落实也算指着它：覆盖只有“有没有未作废的文档指过来”一个意思，不看它做完没有。
    CHECK_FALSE(covers->uncovered);
    // 进展按写了 done 的枚举字段各一份：落实的状态两篇里做完一篇；等级没写 done，不给。
    CHECK(progressText(*covers) == list("state:1/2"));
    const TraceGroup* reports = groupOf(first, "down:reports:affects");
    REQUIRE(reports != nullptr);
    CHECK(reports->total == 2);
    CHECK(reports->nonDropped == 1);
    // 还没做完：不作废的里有一篇还开着。affects 不是 derive，不判未覆盖。
    REQUIRE(reports->pending.has_value());
    CHECK(*reports->pending == 1);
    CHECK_FALSE(reports->uncovered);
    CHECK(progressText(*reports) == list("state:0/1"));
    const TraceGroup* waits = groupOf(first, "up:waits");
    REQUIRE(waits != nullptr);
    CHECK(rowIds(waits->items) == list("N-0002"));
    // 阻塞：等的那一篇还没批准。
    REQUIRE(waits->blocked.has_value());
    CHECK(*waits->blocked == 1);
    CHECK(progressText(*waits) == list("state:0/1"));
    const TraceGroup* source = groupOf(first, "up:source");
    REQUIRE(source != nullptr);
    CHECK(rowIds(source->items) == list("PL-0001"));
    CHECK_FALSE(source->unsourced);
    // 这三样只在各自那种关系上判。
    CHECK_FALSE(covers->blocked.has_value());
    CHECK_FALSE(waits->pending.has_value());

    // N-0002：没有人落实，是未覆盖；等的那一篇批准了，不阻塞；没写来处，是无来源。
    const DocumentTrace second = library.trace("N-0002", 50, false);
    const TraceGroup* none = groupOf(second, "down:writers:covers");
    REQUIRE(none != nullptr);
    CHECK(none->total == 0);
    CHECK(none->uncovered);
    CHECK(none->progress.empty());  // 空的组没有进展可说
    const TraceGroup* waitsDone = groupOf(second, "up:waits");
    REQUIRE(waitsDone != nullptr);
    REQUIRE(waitsDone->blocked.has_value());
    CHECK(*waitsDone->blocked == 0);
    const TraceGroup* noSource = groupOf(second, "up:source");
    REQUIRE(noSource != nullptr);
    REQUIRE(noSource->ids.has_value());
    CHECK(noSource->ids->empty());
    CHECK(noSource->unsourced);

    // N-0003 作废：只有一篇作废的落实指着它，自己也不参与任何判断。
    const DocumentTrace withdrawn = library.trace("N-0003", 50, false);
    const TraceGroup* droppedCovers = groupOf(withdrawn, "down:writers:covers");
    REQUIRE(droppedCovers != nullptr);
    CHECK(droppedCovers->total == 1);
    CHECK(droppedCovers->nonDropped == 0);
    CHECK_FALSE(droppedCovers->uncovered);
    CHECK(droppedCovers->progress.empty());
    const TraceGroup* broken = groupOf(withdrawn, "up:source");
    REQUIRE(broken != nullptr);
    REQUIRE(broken->ids.has_value());
    CHECK(broken->ids->size() == 1);
    CHECK(broken->missing.size() == 1);
    // 写了编号但找不到是断链，是那一篇自己的文档问题，不算无来源。
    CHECK_FALSE(broken->unsourced);

    // 整条关系和筛选是同一份：作废的落实不替谁补上被指向，作废的需求自己也不进清单。
    const RelationTrace relation = library.relation("writer", "covers", std::nullopt, false, false);
    CHECK(relation.unreferenced == list("N-0002", "N-0004"));
    Query query;
    query.collection = "needs";
    query.conditions.push_back(Condition{Condition::Op::Unreferenced, "writer.covers", {}, {}, {}});
    std::vector<std::string> listed;
    for (const auto& doc : library.query(query, true).items) listed.push_back(doc->id);
    CHECK(listed == list("N-0002", "N-0004"));
}

TEST_CASE("a judgment is one sentence: all or any of a type, in one of three shapes") {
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
              "  state: { type: enum, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  owner: { type: ref, of: person }\n");
    dir.write("types/person.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  role: { type: enum, values: [admin, member] }\n"
              "  state: { type: enum, values: [active, left], dropped: [left] }\n");
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [open, closed, voided], dropped: [voided] }\n"
              "  reviewed: { type: ref, of: item }\n");
    dir.write("types/report.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [open, closed, voided], dropped: [voided] }\n"
              "  items: { type: refs, of: [item, note], trace: derive }\n");
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("items/collection.yaml", collection("item", "I"));
    dir.write("persons/collection.yaml", collection("person", "P"));
    dir.write("reviews/collection.yaml", collection("review", "RV"));
    dir.write("reports/collection.yaml", collection("report", "R"));
    dir.write("notes/collection.yaml", collection("note", "N"));

    // 每篇一句判断，怎样算看这句话自己。
    const auto criterion = [&](const char* id, std::string_view sentence) {
        dir.write("criteria/" + std::string(id) + ".md", document("criterion", id, "condition: " + std::string(sentence) + "\n"));
    };
    criterion("CRT-0001", "all item state in old");
    criterion("CRT-0002", "any item state in old");
    criterion("CRT-0003", "all item if state in old");
    criterion("CRT-0004", "all item has owner");
    criterion("CRT-0005", "all item has owner where role in admin");
    criterion("CRT-0006", "all item has review.reviewed");
    criterion("CRT-0007", "all item has review.reviewed where state in closed");
    criterion("CRT-0008", "all item has report.items");
    criterion("CRT-0009", "any item has owner");
    criterion("CRT-0010", "any item if has owner");
    // 对不上的四类原因：对面的引用不指向查的那个类型、取值不在取值表里、类型或字段不存在、字段的种类不对。
    criterion("CRT-0011", "all note has review.reviewed");
    criterion("CRT-0012", "all item state in nosuch");
    criterion("CRT-0013", "all item title in old");
    criterion("CRT-0014", "all nosuchtype state in old");
    criterion("CRT-0015", "all item has owner where role in nosuch");
    criterion("CRT-0016", "all item has owner where title in old");
    criterion("CRT-0017", "all item has nosuch.field");
    criterion("CRT-0018", "all item has report.items where state in nosuch");
    // 判不了而不是对不上的几种：没写值、形状不对（旧写法也是形状不对）、只写了第二个字段。
    dir.write("criteria/CRT-0021.md", document("criterion", "CRT-0021"));
    dir.write("criteria/CRT-0022.md", document("criterion", "CRT-0022", "condition: foo bar\n"));
    dir.write("criteria/CRT-0023.md", document("criterion", "CRT-0023", "condition: undone item\n"));
    dir.write("criteria/CRT-0024.md", document("criterion", "CRT-0024", "condition2: all item state in old\n"));
    Library library(dir.path);
    // 每次都强制重扫：下面要一遍改文件一边看。
    const auto result = [&](const char* id) { return library.traceRows(list(id), std::nullopt, true)[0].judgment; };
    const auto verdict = [&](const char* id) {
        const auto judged = result(id);
        return judged ? judged->met : std::nullopt;
    };
    const auto problem = [&](const char* id) {
        const auto judged = result(id);
        return judged ? judged->problem : std::nullopt;
    };
    const auto reasonOf = [&](const char* id) {
        // 先接住再找：指进临时对象的话，语句一完就悬空。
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

    // 一篇都没有：all 判不了，any 不满足（说了“至少一篇”却一篇都没有），写了 if 的算满足。
    for (const char* id : {"CRT-0001", "CRT-0004", "CRT-0005", "CRT-0006", "CRT-0007", "CRT-0008"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }
    for (const char* id : {"CRT-0002", "CRT-0009"}) {
        INFO(id);
        CHECK(verdict(id) == std::optional<bool>(false));
    }
    for (const char* id : {"CRT-0003", "CRT-0010"}) {
        INFO(id);
        CHECK(verdict(id) == std::optional<bool>(true));
    }
    // 解释信息：查了多少篇、满足了几篇。
    const auto empty = result("CRT-0001");
    REQUIRE(empty.has_value());
    CHECK(empty->total == 0);
    CHECK(empty->hit == 0);
    CHECK_FALSE(empty->problem.has_value());

    // 对不上类型声明：判不了，带着原因；文档上是一条警告，参数里是同一条原因和那个名字。
    const auto explained = [&](const char* id, JudgmentProblem reason, const char* name) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
        CHECK(problem(id) == std::optional<JudgmentProblem>(reason));
        CHECK(reasonOf(id) == judgmentProblemName(reason));
        const auto doc = library.document(id, true);
        REQUIRE(doc->issues.size() == 1);
        // 参数依次是 field、value、reason、name。
        REQUIRE(doc->issues[0].params.size() == 4);
        CHECK(doc->issues[0].params[3] == Issue::Param("name", name));
    };
    explained("CRT-0011", JudgmentProblem::Relation, "review.reviewed");
    explained("CRT-0012", JudgmentProblem::Values, "nosuch");
    explained("CRT-0013", JudgmentProblem::Target, "title");
    explained("CRT-0014", JudgmentProblem::Target, "nosuchtype");
    explained("CRT-0015", JudgmentProblem::Values, "nosuch");
    explained("CRT-0016", JudgmentProblem::Target, "title");
    explained("CRT-0017", JudgmentProblem::Target, "nosuch.field");
    explained("CRT-0018", JudgmentProblem::Values, "nosuch");
    // 求值和警告说的是同一回事：这四篇除此之外没有别的问题。
    CHECK(library.document("CRT-0001", true)->issues.empty());

    // 判不了的几种。形状不对是错误，不是警告。
    for (const char* id : {"CRT-0021", "CRT-0022", "CRT-0023", "CRT-0024"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
        CHECK_FALSE(problem(id).has_value());
    }
    for (const char* id : {"CRT-0022", "CRT-0023"}) {
        const auto shaped = library.document(id, true);
        REQUIRE(shaped->hasErrors());
        REQUIRE(shaped->issues.size() == 1);
        CHECK(shaped->issues[0].code == issue_code::kDocFieldInvalid);
    }

    // 形状一：<字段> in <取值>。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: new\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\n"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(false));  // I-0001 还是 new
    const auto partly = result("CRT-0001");
    REQUIRE(partly.has_value());
    CHECK(partly->total == 2);
    CHECK(partly->hit == 1);
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));  // 有一篇是 old 就够
    CHECK(verdict("CRT-0003") == std::optional<bool>(false));  // 范围里有东西，if 不起作用
    // 没值的也不满足，不能因为“没填”就放过。
    dir.write("items/I-0003.md", document("item", "I-0003"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(false));
    CHECK(result("CRT-0001")->total == 3);
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\n"));
    dir.write("items/I-0003.md", document("item", "I-0003", "state: old\n"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(true));
    // 作废的不用满足，也不进分母；范围里只剩作废的，all 判不了、any 不满足、if 满足。
    dir.write("items/I-0001.md", document("item", "I-0001", "state: voided\n"));
    CHECK(verdict("CRT-0001") == std::optional<bool>(true));
    CHECK(result("CRT-0001")->total == 2);
    dir.write("items/I-0002.md", document("item", "I-0002", "state: voided\n"));
    dir.write("items/I-0003.md", document("item", "I-0003", "state: voided\n"));
    CHECK(verdict("CRT-0001") == std::nullopt);
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));
    CHECK(verdict("CRT-0003") == std::optional<bool>(true));
    dir.remove("items/I-0003.md");
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\n"));

    // 形状二：has <字段>，至少一条有效链接。断链不算：有编号不等于连得上。
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));
    dir.write("persons/P-0001.md", document("person", "P-0001", "role: admin\n"));
    dir.write("items/I-0001.md", document("item", "I-0001", "state: old\nowner: P-0001\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\nowner: P-9999\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));  // I-0002 的引用找不到
    CHECK(result("CRT-0004")->hit == 1);
    CHECK(verdict("CRT-0009") == std::optional<bool>(true));   // 有一篇连上就够
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\nowner: P-0001\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));
    // where 看对面那一篇。
    CHECK(verdict("CRT-0005") == std::optional<bool>(true));
    dir.write("persons/P-0002.md", document("person", "P-0002", "role: member\n"));
    dir.write("items/I-0002.md", document("item", "I-0002", "state: old\nowner: P-0002\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));
    CHECK(verdict("CRT-0005") == std::optional<bool>(false));  // I-0002 的负责人不是 admin
    dir.write("persons/P-0001.md", document("person", "P-0001", "role: member\n"));
    dir.write("persons/P-0002.md", document("person", "P-0002", "role: admin\n"));
    CHECK(verdict("CRT-0005") == std::optional<bool>(false));  // 各有一半，any 才满足
    criterion("CRT-0019", "any item has owner where role in admin");
    CHECK(verdict("CRT-0019") == std::optional<bool>(true));
    // 有效链接还要求对面不作废。
    dir.write("persons/P-0002.md", document("person", "P-0002", "state: left\nrole: admin\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));  // I-0002 的负责人作废了
    CHECK(result("CRT-0004")->hit == 1);

    // 形状三：has <类型>.<字段>，至少有一篇对面的文档有效地指过来。作废的、断链的、类型不符的都不算。
    CHECK(verdict("CRT-0006") == std::optional<bool>(false));
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "reviewed: I-0001\n"));
    CHECK(verdict("CRT-0006") == std::optional<bool>(false));  // I-0002 还没人评审
    dir.write("reviews/RV-0002.md", document("review", "RV-0002", "reviewed: I-0002\n"));
    CHECK(verdict("CRT-0006") == std::optional<bool>(true));
    CHECK(verdict("CRT-0007") == std::optional<bool>(false));  // 两篇评审都还没关闭
    dir.write("reviews/RV-0001.md", document("review", "RV-0001", "state: closed\nreviewed: I-0001\n"));
    CHECK(verdict("CRT-0007") == std::optional<bool>(false));
    dir.write("reviews/RV-0002.md", document("review", "RV-0002", "state: closed\nreviewed: I-0002\n"));
    CHECK(verdict("CRT-0007") == std::optional<bool>(true));
    // where 只要有一篇满足就够：I-0002 另有一篇没关闭的评审，不影响。
    dir.write("reviews/RV-0003.md", document("review", "RV-0003", "reviewed: I-0002\n"));
    CHECK(verdict("CRT-0007") == std::optional<bool>(true));
    // 作废的持有方不算指过来。
    dir.write("reviews/RV-0002.md", document("review", "RV-0002", "state: voided\nreviewed: I-0002\n"));
    dir.write("reviews/RV-0003.md", document("review", "RV-0003", "state: voided\nreviewed: I-0002\n"));
    CHECK(verdict("CRT-0006") == std::optional<bool>(false));  // I-0002 只剩作废的评审
    CHECK(verdict("CRT-0007") == std::optional<bool>(false));
    dir.write("reviews/RV-0003.md", document("review", "RV-0003", "state: voided\nreviewed: I-0002\n"));
    dir.write("reviews/RV-0004.md", document("review", "RV-0004", "reviewed: I-9999\n"));
    CHECK(verdict("CRT-0006") == std::optional<bool>(false));  // 断链的评审不替谁补上
    dir.write("reviews/RV-0003.md", document("review", "RV-0003", "reviewed: I-0002\n"));
    CHECK(verdict("CRT-0006") == std::optional<bool>(true));
    // 指向好几个类型的引用：指向别的类型的不算在这一个上头。
    dir.write("notes/N-0001.md", document("note", "N-0001"));
    dir.write("reports/R-0001.md", document("report", "R-0001", "items: [I-0001, N-0001]\n"));
    CHECK(verdict("CRT-0008") == std::optional<bool>(false));  // I-0002 没被报告落实
    dir.write("reports/R-0002.md", document("report", "R-0002", "items: [I-0002]\n"));
    CHECK(verdict("CRT-0008") == std::optional<bool>(true));
    dir.write("reports/R-0002.md", document("report", "R-0002", "state: voided\nitems: [I-0002]\n"));
    CHECK(verdict("CRT-0008") == std::optional<bool>(false));
}

TEST_CASE("the verdict of a judgment rides on the group, the rows and the relation") {
    test::TempDir dir;
    // 种子那三个类型的样子。准则这里多一个带 dropped 的枚举字段：种子的准则没有状态，加上它只为试作废的持有方。
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [planned, reached, cancelled], done: [reached], dropped: [cancelled] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  state: { type: enum, values: [active, voided], dropped: [voided] }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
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
    // 不满足、满足、未判各一篇；CRT-0006 和 CRT-0001 是同一句话。
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "condition: all task state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              document("criterion", "CRT-0002", "condition: any task state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0003.md", document("criterion", "CRT-0003", "milestone: MS-0001\n"));
    // 没设里程碑的、作废的各一篇。
    dir.write("criteria/CRT-0004.md", document("criterion", "CRT-0004", "condition: all task state in done\n"));
    dir.write("criteria/CRT-0005.md",
              document("criterion", "CRT-0005", "condition: all task state in done\nmilestone: MS-0002\nstate: voided\n"));
    dir.write("criteria/CRT-0006.md",
              document("criterion", "CRT-0006", "condition: all task state in done\nmilestone: MS-0001\n"));
    Library library(dir.path);

    // 里程碑那一篇的追溯：只有准则那一组带求值，三个数只数不作废的。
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
    CHECK(verdictText(criteria->items[3]) == "false");  // 同一句话，同一个结果
    CHECK(criteria->items[0].judgment->total == 2);
    CHECK(criteria->items[0].judgment->hit == 1);
    CHECK(criteria->items[1].judgment->hit == 1);
    // 任务的类型里没有 judgment 字段：组上没有，行上也没有。
    const TraceGroup* tasks = groupOf(trace, "down:tasks:milestone");
    REQUIRE(tasks != nullptr);
    CHECK_FALSE(tasks->judged.has_value());
    CHECK(verdictText(tasks->items[0]) == "none");
    // 到了没到挂在准则那一组上：四篇里满足一篇、不满足两篇、判不了一篇，没到。任务那一组没有。
    CHECK(reachedText(criteria->reached) == "false,4,1,1");
    CHECK(reachedText(tasks->reached) == "none");
    // 准则自己那一篇：上游的组没有求值；里程碑那一行没有判断，但带到了没到。
    const DocumentTrace own = library.trace("CRT-0001", 50, false);
    const TraceGroup* up = groupOf(own, "up:milestone");
    REQUIRE(up != nullptr);
    CHECK_FALSE(up->judged.has_value());
    CHECK(verdictText(up->items[0]) == "none");
    CHECK(reachedText(up->items[0].reached) == "false,4,1,1");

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
    // 唯一指着它的准则作废了，等于一条都没有：没到。
    CHECK(reachedText(dropped->reached) == "false,0,0,0");

    // 整条关系：持有方里判断不满足的那些。没设字段的也在，作废的不在，按编号排。
    const RelationTrace relation = library.relation("criterion", "milestone", std::nullopt, false, false);
    REQUIRE(relation.unmet.has_value());
    CHECK(*relation.unmet == list("CRT-0001", "CRT-0004", "CRT-0006"));
    // 被指向的那一头里没到的：两个里程碑都没到，按编号排。
    REQUIRE(relation.unreached.has_value());
    CHECK(*relation.unreached == list("MS-0001", "MS-0002"));
    // 没带判断的类型上、文件夹里的层级上没有这两项。
    CHECK_FALSE(library.relation("task", "milestone", std::nullopt, false, false).unmet.has_value());
    CHECK_FALSE(library.relation("task", "milestone", std::nullopt, false, false).unreached.has_value());
    CHECK_FALSE(library.relation("criterion", kChildrenRelation, std::nullopt, false, false).unmet.has_value());
    CHECK_FALSE(library.relation("criterion", kChildrenRelation, std::nullopt, false, false).unreached.has_value());

    // 按编号取的行也带。准则是被谁指的那一头，不带到了没到；里程碑带。
    const std::vector<TraceRow> rows =
        library.traceRows(list("CRT-0002", "TSK-0001", "CRT-0003", "MS-0001"), std::nullopt, false);
    REQUIRE(rows.size() == 4);
    CHECK(verdictText(rows[0]) == "true");
    CHECK(verdictText(rows[1]) == "none");
    CHECK(verdictText(rows[2]) == "unjudged");
    CHECK(reachedText(rows[0].reached) == "none");
    CHECK(reachedText(rows[1].reached) == "none");
    CHECK(reachedText(rows[3].reached) == "false,4,1,1");
}

TEST_CASE("a target is reached only when at least one criterion points at it and all of them are met") {
    test::TempDir dir;
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [planned, reached, cancelled], done: [reached], dropped: [cancelled] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: judgment }\n"
              "  milestone: { type: ref, of: milestone }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  milestone: { type: ref, of: milestone }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("tasks/collection.yaml", collection("task", "TSK"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001", "state: planned\n"));
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002", "state: reached\n"));
    dir.write("milestones/MS-0003.md", document("milestone", "MS-0003", "state: cancelled\n"));
    dir.write("milestones/MS-0004.md", document("milestone", "MS-0004", "state: planned\n"));
    dir.write("milestones/MS-0005.md", document("milestone", "MS-0005", "state: planned\n"));
    dir.write("tasks/TSK-0001.md", document("task", "TSK-0001", "state: todo\nmilestone: MS-0001\n"));
    dir.write("tasks/TSK-0002.md", document("task", "TSK-0002", "state: done\nmilestone: MS-0001\n"));
    dir.write("tasks/TSK-0003.md", document("task", "TSK-0003", "state: done\nmilestone: MS-0003\n"));
    dir.write("tasks/TSK-0004.md", document("task", "TSK-0004", "state: done\nmilestone: MS-0004\n"));
    // MS-0001：两篇任务只做完一篇，all 不满足、any 满足，没到。MS-0002：名下一篇任务都没有，判不了，没到——
    // 人写的状态是“已到达”，引擎不认。MS-0003：准则满足，但它作废了，不下判断。MS-0004：到了。MS-0005：没有准则。
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "condition: all task of milestone state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              document("criterion", "CRT-0002", "condition: any task of milestone state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0003.md",
              document("criterion", "CRT-0003", "condition: all task of milestone state in done\nmilestone: MS-0002\n"));
    dir.write("criteria/CRT-0004.md",
              document("criterion", "CRT-0004", "condition: all task of milestone state in done\nmilestone: MS-0003\n"));
    dir.write("criteria/CRT-0005.md",
              document("criterion", "CRT-0005", "condition: all task of milestone state in done\nmilestone: MS-0004\n"));
    Library library(dir.path);
    const auto reachedOf = [&](const char* id) {
        const DocumentTrace trace = library.trace(id, 50, false);
        const TraceGroup* group = groupOf(trace, "down:criteria:milestone");
        REQUIRE(group != nullptr);
        return reachedText(group->reached);
    };

    // 组上：到了是 true；没到的三种原因各一篇，从三个数里读得出来；作废的目标不带这一项。
    CHECK(reachedOf("MS-0004") == "true,1,1,0");
    CHECK(reachedOf("MS-0001") == "false,2,1,0");  // 一篇不满足
    CHECK(reachedOf("MS-0002") == "false,1,0,1");  // 一篇判不了
    CHECK(reachedOf("MS-0005") == "false,0,0,0");  // 一条都没有
    CHECK(reachedOf("MS-0003") == "none");
    // 作废的目标，组上的篇数照旧数着：准则那一篇是满足的，只是不下到了没到的判断。
    {
        const DocumentTrace trace = library.trace("MS-0003", 50, false);
        const TraceGroup* group = groupOf(trace, "down:criteria:milestone");
        REQUIRE(group != nullptr);
        CHECK(judgedText(*group) == "1,0,0");
    }

    // 行上：里程碑带，准则不带；作废的里程碑不带。
    const std::vector<TraceRow> rows = library.traceRows(
        list("MS-0001", "MS-0002", "MS-0004", "MS-0003", "MS-0005", "CRT-0005"), std::nullopt, false);
    REQUIRE(rows.size() == 6);
    CHECK(reachedText(rows[0].reached) == "false,2,1,0");
    CHECK(reachedText(rows[1].reached) == "false,1,0,1");
    CHECK(reachedText(rows[2].reached) == "true,1,1,0");
    CHECK(reachedText(rows[3].reached) == "none");
    CHECK(reachedText(rows[4].reached) == "false,0,0,0");
    CHECK(reachedText(rows[5].reached) == "none");
    CHECK(verdictText(rows[5]) == "true");

    // 整条关系：没到的是不作废、又没到的那些；到了的和作废的不在。
    const RelationTrace relation = library.relation("criterion", "milestone", std::nullopt, false, false);
    REQUIRE(relation.unreached.has_value());
    CHECK(*relation.unreached == list("MS-0001", "MS-0002", "MS-0005"));
    REQUIRE(relation.unmet.has_value());
    CHECK(*relation.unmet == list("CRT-0001"));

    // 列表的每一行：自己的判断和到了没到都由 query 给当前页填上，别的入口不带。
    const auto pageOf = [&](const char* name) {
        Query query;
        query.collection = name;
        query.pageSize = 50;
        return library.query(query, false);
    };
    const Page<std::shared_ptr<const DocSummary>> milestones = pageOf("milestones");
    REQUIRE(milestones.items.size() == 5);
    for (const auto& item : milestones.items) CHECK_FALSE(item->judgment.has_value());
    CHECK(reachedText(milestones.items[0]->reached) == "false,2,1,0");
    CHECK(reachedText(milestones.items[1]->reached) == "false,1,0,1");
    CHECK(reachedText(milestones.items[2]->reached) == "none");
    CHECK(reachedText(milestones.items[3]->reached) == "true,1,1,0");
    CHECK(reachedText(milestones.items[4]->reached) == "false,0,0,0");
    const Page<std::shared_ptr<const DocSummary>> criteria = pageOf("criteria");
    REQUIRE(criteria.items.size() == 5);
    CHECK(criteria.items[0]->judgment.has_value());
    CHECK(criteria.items[0]->judgment->met == std::optional<bool>(false));
    CHECK(criteria.items[1]->judgment->met == std::optional<bool>(true));
    CHECK(criteria.items[2]->judgment->met == std::nullopt);
    for (const auto& item : criteria.items) CHECK_FALSE(item->reached.has_value());
    // 任务两头都不是：既没有判断，也没有谁拿准则指着它。
    const Page<std::shared_ptr<const DocSummary>> tasks = pageOf("tasks");
    REQUIRE(tasks.items.size() == 4);
    CHECK_FALSE(tasks.items[0]->judgment.has_value());
    CHECK_FALSE(tasks.items[0]->reached.has_value());
    // 单篇的摘要不带这两样：追溯面板另取。
    CHECK_FALSE(library.readDocument("MS-0004", false).data->reached.has_value());
    CHECK_FALSE(library.readDocument("CRT-0005", false).data->judgment.has_value());

    // 两个筛选条件。unreached 写“类型.字段”，落在被指向的那一头；unmet 只写类型，落在准则自己的集合里。
    const auto listed = [&](const char* name, Condition::Op op, const char* field) {
        Query query;
        query.collection = name;
        query.pageSize = 50;
        query.conditions.push_back(Condition{op, field, {}, {}, {}});
        const Page<std::shared_ptr<const DocSummary>> page = library.query(query, false);
        std::vector<std::string> out;
        for (const auto& item : page.items) out.push_back(item->id);
        return out;
    };
    CHECK((listed("milestones", Condition::Op::Unreached, "criterion.milestone") ==
           list("MS-0001", "MS-0002", "MS-0005")));
    // 不满足的才在 unmet 里；判不了的（CRT-0003）不算。
    CHECK((listed("criteria", Condition::Op::Unmet, "criterion") == list("CRT-0001")));
    // 聚合也认它：总数只在这没到的三篇里算。
    {
        Query query;
        query.collection = "milestones";
        query.conditions.push_back(Condition{Condition::Op::Unreached, "criterion.milestone", {}, {}, {}});
        CHECK(library.facets(query, false).total == 3);
    }

    // 写法、类型、字段和集合的那一头不对都是 BAD_REQUEST。
    const auto rejects = [&](const char* name, Condition::Op op, const char* field) {
        try {
            listed(name, op, field);
            return false;
        } catch (const Error& error) {
            return error.code == errors::kBadRequest;
        }
    };
    CHECK(rejects("milestones", Condition::Op::Unreached, "criterion"));          // 没写字段
    CHECK(rejects("milestones", Condition::Op::Unreached, "nope.milestone"));     // 类型不存在
    CHECK(rejects("milestones", Condition::Op::Unreached, "criterion.nope"));     // 字段不存在
    CHECK(rejects("milestones", Condition::Op::Unreached, "task.milestone"));     // 类型里没有 judgment 字段
    CHECK(rejects("tasks", Condition::Op::Unreached, "criterion.milestone"));     // 不是被指向的那一头
    CHECK(rejects("criteria", Condition::Op::Unmet, "criterion.milestone"));      // 多写了字段
    CHECK(rejects("criteria", Condition::Op::Unmet, "task"));                     // 没有 judgment 字段
    CHECK(rejects("milestones", Condition::Op::Unmet, "criterion"));              // 不是这个类型自己的集合
    CHECK(rejects("criteria", Condition::Op::Unmet, "nope"));                     // 类型不存在
}

TEST_CASE("a record keeps both distributions, and its judgment reads the values it names") {
    test::TempDir dir;
    dir.write("types/procedure.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/test_result.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [active, superseded, withdrawn], dropped: [superseded, withdrawn] }\n"
              "  verdict: { type: enum, values: [pass, fail], done: [pass] }\n"
              "  procedure: { type: ref, of: procedure, trace: derive }\n");
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [planned, reached, cancelled], done: [reached], dropped: [cancelled] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [active, retired], dropped: [retired] }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("procedures/collection.yaml", collection("procedure", "P"));
    dir.write("test_results/collection.yaml", collection("test_result", "TR"));
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("procedures/P-0001.md", document("procedure", "P-0001"));
    dir.write("test_results/TR-0001.md",
              document("test_result", "TR-0001", "state: active\nverdict: fail\nprocedure: P-0001\n"));
    dir.write("test_results/TR-0002.md",
              document("test_result", "TR-0002", "state: active\nverdict: pass\nprocedure: P-0001\n"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001", "state: planned\n"));
    dir.write("criteria/CRT-0001.md",
              document("criterion", "CRT-0001", "condition: all test_result verdict in pass\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              document("criterion", "CRT-0002", "state: retired\ncondition: all test_result verdict in pass\nmilestone: MS-0001\n"));
    // 对不上的原因：字段不存在、取值不在取值表里。
    dir.write("criteria/CRT-0003.md",
              document("criterion", "CRT-0003", "condition: all test_result result in pass\n"));
    dir.write("criteria/CRT-0004.md",
              document("criterion", "CRT-0004", "condition: all test_result verdict in nosuch\n"));
    dir.write("criteria/CRT-0005.md",
              document("criterion", "CRT-0005", "condition: all test_result state in active,nosuch\n"));
    Library library(dir.path);

    const auto met = [&](const char* id) {
        const auto judged = library.traceRows(list(id), std::nullopt, true)[0].judgment;
        return judged ? judged->met : std::nullopt;
    };
    // 一条失败还挂着：有失败结论的有效记录还在，不满足。多一条通过记录也不掩盖旧失败。
    CHECK(met("CRT-0001") == std::optional<bool>(false));
    dir.write("test_results/TR-0001.md",
              document("test_result", "TR-0001", "state: superseded\nverdict: fail\nprocedure: P-0001\n"));
    // 旧失败标成已被取代：退出有效集合，只剩通过的有效结果，满足。它的失败结论仍然留着。
    CHECK(met("CRT-0001") == std::optional<bool>(true));
    CHECK(library.traceRows(list("TR-0001"), std::nullopt, true)[0].dropped == true);

    // 有效记录写了状态但没有结论：算进不满足，不能因为“没填结论”就放过。
    dir.write("test_results/TR-0003.md", document("test_result", "TR-0003", "state: active\nprocedure: P-0001\n"));
    CHECK(met("CRT-0001") == std::optional<bool>(false));
    // 生命周期分布含作废的；结论并进了进展：判定写了 done，通过了几篇的分母是不作废的，没填结论的不算通过。
    const DocumentTrace procedure = library.trace("P-0001", 50, true);
    const TraceGroup* results = groupOf(procedure, "down:test_results:procedure");
    REQUIRE(results != nullptr);
    CHECK(results->total == 3);
    CHECK(results->nonDropped == 2);
    REQUIRE(results->lifecycleDistribution.has_value());
    CHECK(tally(*results->lifecycleDistribution) == list("active=2", "superseded=1", "withdrawn=0", "unset=0"));
    CHECK(progressText(*results) == list("verdict:1/2"));
    CHECK(results->items[0].lifecycle == "superseded");
    CHECK(results->items[0].dropped == true);
    CHECK(results->items[1].lifecycle == "active");
    CHECK(results->items[1].dropped == false);

    // 全被取代：范围里一篇有效的都没有，未判，不是满足。
    dir.write("test_results/TR-0002.md",
              document("test_result", "TR-0002", "state: superseded\nverdict: pass\nprocedure: P-0001\n"));
    dir.write("test_results/TR-0003.md",
              document("test_result", "TR-0003", "state: withdrawn\nprocedure: P-0001\n"));
    CHECK(met("CRT-0001") == std::nullopt);
    CHECK(library.relation("test_result", "procedure", std::nullopt, false, true).unreferenced == list("P-0001"));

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
              document("criterion", "CRT-0001", "state: retired\ncondition: all test_result verdict in pass\nmilestone: MS-0001\n"));
    const DocumentTrace retired = library.trace("MS-0001", 50, true);
    const TraceGroup* allRetired = groupOf(retired, "down:criteria:milestone");
    REQUIRE(allRetired != nullptr);
    CHECK(allRetired->total == 2);
    CHECK(allRetired->nonDropped == 0);
    CHECK(judgedText(*allRetired) == "0,0,0");
    CHECK(library.relation("criterion", "milestone", std::nullopt, false, false).unmet == std::vector<std::string>{});

    // 句子对不上类型声明时的原因，求值和警告各报一遍。
    const auto reasonOf = [&](const char* id) {
        // 先接住再找：指进临时对象的话，语句一完就悬空。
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
    CHECK(reasonOf("CRT-0003") == "target");
    CHECK(reasonOf("CRT-0004") == "values");
    // 几个取值里有一个不在表里就是对不上。
    CHECK(reasonOf("CRT-0005") == "values");
    for (const char* id : {"CRT-0003", "CRT-0004", "CRT-0005"}) {
        const auto judged = library.traceRows(list(id), std::nullopt, true)[0].judgment;
        REQUIRE(judged.has_value());
        CHECK_FALSE(judged->met.has_value());
        CHECK(judged->problem.has_value());
    }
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
              "  state: { type: enum, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  owner: { type: ref, of: person }\n");
    dir.write("types/person.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/team.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  needs: { type: ref, of: team }\n"
              "  waits: { type: ref, of: person }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("items/collection.yaml", collection("item", "I"));
    dir.write("persons/collection.yaml", collection("person", "P"));
    dir.write("teams/collection.yaml", collection("team", "TM"));
    dir.write("criteria/CRT-0001.md", document("criterion", "CRT-0001", "condition: all item state in old\n"));
    dir.write("criteria/CRT-0002.md", document("criterion", "CRT-0002", "condition2: all item state in old\n"));
    dir.write("teams/TM-0001.md", document("team", "TM-0001", "needs: TM-0002\n"));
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

    // 候选按能查的类型给，每个类型带三种形状各自的候选；名字按界面语言。
    const auto options = library.judgmentOptions(true, "zh-CN");
    const auto typeOf = [&](const char* name) -> const JudgmentTypeOption* {
        for (const JudgmentTypeOption& option : options) {
            if (option.value == name) return &option;
        }
        return nullptr;
    };
    const auto names = [](const auto& list) {
        std::vector<std::string> out;
        for (const auto& item : list) out.push_back(item.value);
        return out;
    };
    const JudgmentTypeOption* item = typeOf("item");
    REQUIRE(item != nullptr);
    CHECK(item->label == "item");
    CHECK(names(item->enums) == list("state"));
    CHECK(names(item->enums[0].values) == list("new", "old", "voided"));
    CHECK(item->enums[0].values[1].label == "old");
    CHECK(item->enums[0].done == list("old"));
    CHECK(names(item->links) == list("owner"));
    // where 的候选是对面的枚举字段：person 一个都没有。
    CHECK(item->links[0].wheres.empty());
    // 指向 item 的引用：item 自己的 owner 不指向 item，不算。
    CHECK(item->incoming.empty());
    const JudgmentTypeOption* person = typeOf("person");
    REQUIRE(person != nullptr);
    CHECK(person->enums.empty());
    CHECK(person->links.empty());
    REQUIRE(person->incoming.size() == 2);
    CHECK(person->incoming[0].value == "item.owner");
    CHECK(person->incoming[0].label == "item · owner");
    CHECK(person->incoming[1].value == "team.waits");
    // where 的候选是指过来的那一篇的类型（item）上的枚举字段。
    CHECK(names(person->incoming[0].wheres) == list("state"));
    CHECK(person->incoming[0].wheres[0].done == list("old"));
    const JudgmentTypeOption* team = typeOf("team");
    REQUIRE(team != nullptr);
    CHECK(names(team->links) == list("needs", "waits"));
    CHECK(names(team->incoming) == list("team.needs"));
    // 没有取值的类型三种形状都没有候选，只有它自己。
    const JudgmentTypeOption* bare = typeOf("criterion");
    REQUIRE(bare != nullptr);
    CHECK(bare->enums.empty());
    CHECK(bare->links.empty());
    CHECK(bare->incoming.empty());
    // 不按持有方类型取时没有锚点。
    CHECK(item->scopes.empty());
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
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [planned, reached, cancelled] }\n");
    dir.write("types/project.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done, voided], done: [done], dropped: [voided] }\n"
              "  milestone: { type: refs, of: milestone }\n"
              "  project: { type: ref, of: task }\n"
              "  level: { type: enum, values: [u, v] }\n"
              "  depends: { type: refs, of: task }\n");
    dir.write("types/component.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [new, old, voided], done: [old], dropped: [voided] }\n"
              "  level: { type: enum, values: [a, b] }\n");
    const auto collection = [](const char* type, const char* prefix) {
        return std::string("type: ") + type + "\nidPrefix: " + prefix + "\n" + kViews;
    };
    dir.write("criteria/collection.yaml", collection("criterion", "CRT"));
    dir.write("milestones/collection.yaml", collection("milestone", "MS"));
    dir.write("projects/collection.yaml", collection("project", "PRJ"));
    dir.write("tasks/collection.yaml", collection("task", "T"));
    dir.write("components/collection.yaml", collection("component", "C"));
    dir.write("milestones/MS-0001.md", document("milestone", "MS-0001", "state: planned\n"));
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002", "state: reached\n"));
    dir.write("milestones/MS-0003.md", document("milestone", "MS-0003", "state: planned\n"));
    dir.write("projects/PRJ-0001.md", document("project", "PRJ-0001"));
    const auto criterion = [&](const char* id, std::string_view condition, std::string_view fields = {}) {
        dir.write("criteria/" + std::string(id) + ".md",
                  document("criterion", id, "condition: " + std::string(condition) + "\n" + std::string(fields)));
    };
    // 同一句话挂在两个里程碑下，结果各算各的。
    criterion("CRT-0001", "all task of milestone state in done", "milestone: MS-0001\n");
    criterion("CRT-0002", "all task of milestone state in done", "milestone: MS-0002\n");
    // 不限范围的是全库。
    criterion("CRT-0003", "all task state in done", "milestone: MS-0001\n");
    // 范围里一篇任务都没有；写了 if 的算满足。
    criterion("CRT-0004", "all task of milestone state in done", "milestone: MS-0003\n");
    criterion("CRT-0017", "all task of milestone if state in done", "milestone: MS-0003\n");
    // 锚点没有值；锚点指向找不到的文档。
    criterion("CRT-0005", "all task of milestone state in done");
    criterion("CRT-0006", "all task of milestone state in done", "milestone: MS-9999\n");
    // 枚举的锚点按取值比。
    criterion("CRT-0007", "all component of level state in old", "level: a\n");
    criterion("CRT-0008", "all component of level state in old", "level: b\n");
    // 类型这一层对不上：锚点不是引用或枚举字段；被判的类型上没有同名的归属字段；归属字段指向的类型和锚点对不上；
    // 同名的枚举字段取值对不上，范围永远是空的。
    criterion("CRT-0009", "all task of title state in done");
    criterion("CRT-0010", "all component of milestone state in old", "milestone: MS-0001\n");
    criterion("CRT-0011", "all task of project state in done", "project: PRJ-0001\n");
    criterion("CRT-0012", "all task of level state in done", "level: a\n");
    // any 也能限定范围：一篇都没有是不满足，写 if 是满足。
    criterion("CRT-0013", "any task of milestone state in done", "milestone: MS-0001\n");
    criterion("CRT-0014", "any task of milestone state in done", "milestone: MS-0003\n");
    criterion("CRT-0018", "any task of milestone if state in done", "milestone: MS-0003\n");
    // has 的两种形状也认范围。
    criterion("CRT-0015", "all task of milestone has milestone where state in planned", "milestone: MS-0001\n");
    criterion("CRT-0016", "all task of milestone has task.depends where state in todo", "milestone: MS-0001\n");
    Library library(dir.path);
    const auto result = [&](const char* id) { return library.traceRows(list(id), std::nullopt, true)[0].judgment; };
    const auto verdict = [&](const char* id) {
        const auto judgment = result(id);
        return judgment ? judgment->met : std::nullopt;
    };

    // 东西还没有：判不了，不说满足；any 不满足。
    for (const char* id : {"CRT-0001", "CRT-0002", "CRT-0003", "CRT-0004", "CRT-0007", "CRT-0008"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
    }
    CHECK(verdict("CRT-0013") == std::optional<bool>(false));
    CHECK(verdict("CRT-0014") == std::optional<bool>(false));
    CHECK(verdict("CRT-0017") == std::optional<bool>(true));
    CHECK(verdict("CRT-0018") == std::optional<bool>(true));

    dir.write("tasks/T-0001.md", document("task", "T-0001", "state: todo\nmilestone: [MS-0001]\n"));
    dir.write("tasks/T-0002.md", document("task", "T-0002", "state: done\nmilestone: [MS-0001]\n"));
    dir.write("tasks/T-0003.md", document("task", "T-0003", "state: done\nmilestone: [MS-0002]\n"));
    // 同一句话：挂在 MS-0001 下的不满足，挂在 MS-0002 下的满足。求值按锚点分桶，不拿第一个的结果给第二个。
    CHECK(verdict("CRT-0001") == std::optional<bool>(false));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    CHECK(verdict("CRT-0013") == std::optional<bool>(true));
    // 解释只数范围里的：MS-0001 下两篇任务，一篇没做完。
    const auto first = result("CRT-0001");
    REQUIRE(first.has_value());
    CHECK(first->total == 2);
    CHECK(first->hit == 1);
    CHECK(result("CRT-0002")->total == 1);
    // 不限范围的看全库：别的里程碑下的任务没做完，也算数。
    CHECK(verdict("CRT-0003") == std::optional<bool>(false));
    // has <字段> where：范围里的任务都指着 planned 的里程碑。
    CHECK(verdict("CRT-0015") == std::optional<bool>(true));
    // has <类型>.<字段> where：范围里的任务都被一篇 todo 的任务依赖着才算。
    CHECK(verdict("CRT-0016") == std::optional<bool>(false));
    dir.write("tasks/T-0007.md", document("task", "T-0007", "state: todo\ndepends: [T-0001]\n"));
    dir.write("tasks/T-0008.md", document("task", "T-0008", "state: done\ndepends: [T-0002]\n"));
    CHECK(verdict("CRT-0016") == std::optional<bool>(false));  // T-0008 是 done，不算
    dir.write("tasks/T-0008.md", document("task", "T-0008", "state: todo\ndepends: [T-0002]\n"));
    CHECK(verdict("CRT-0016") == std::optional<bool>(true));   // 依赖者可以不在范围里
    dir.write("tasks/T-0008.md", document("task", "T-0008", "state: voided\ndepends: [T-0002]\n"));
    CHECK(verdict("CRT-0016") == std::optional<bool>(false));  // 作废的依赖者不算指过来

    // 锚点没有值、解析不到有效的文档：判不了，不退回全库。后者是这一篇自己的引用问题，不是判断对不上。
    for (const char* id : {"CRT-0005", "CRT-0006"}) {
        INFO(id);
        CHECK(verdict(id) == std::nullopt);
        CHECK_FALSE(result(id)->problem.has_value());
    }
    CHECK(library.document("CRT-0005", true)->issues.empty());
    const auto unresolved = library.document("CRT-0006", true);
    REQUIRE(unresolved->issues.size() == 1);
    CHECK(unresolved->issues[0].code == issue_code::kDocRefNotFound);
    // 类型这一层对不上是警告，带着原因和锚点的名字；求值那边也是判不了。
    const auto scopeProblem = [&](const char* id, const char* scope) {
        INFO(id);
        const auto doc = library.document(id, true);
        REQUIRE(doc->issues.size() == 1);
        CHECK(doc->issues[0].code == issue_code::kDocConditionInvalid);
        // 参数依次是 field、value、reason、name。
        REQUIRE(doc->issues[0].params.size() == 4);
        CHECK(doc->issues[0].params[2] == Issue::Param("reason", "scope"));
        CHECK(doc->issues[0].params[3] == Issue::Param("name", scope));
        CHECK(verdict(id) == std::nullopt);
        CHECK(result(id)->problem == std::optional<JudgmentProblem>(JudgmentProblem::Scope));
    };
    scopeProblem("CRT-0009", "title");
    scopeProblem("CRT-0010", "milestone");
    scopeProblem("CRT-0011", "project");
    scopeProblem("CRT-0012", "level");

    // 范围里有了东西才算。作废的不在范围里：只剩作废的是判不了。
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: todo\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(false));
    CHECK(verdict("CRT-0014") == std::optional<bool>(false));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: done\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::optional<bool>(true));
    CHECK(verdict("CRT-0014") == std::optional<bool>(true));
    dir.write("tasks/T-0004.md", document("task", "T-0004", "state: voided\nmilestone: [MS-0003]\n"));
    CHECK(verdict("CRT-0004") == std::nullopt);
    CHECK(verdict("CRT-0014") == std::optional<bool>(false));

    // 归属是引用列表：任一项和锚点相等就在范围里。
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: todo\nmilestone: [MS-0002, MS-0003]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(false));
    dir.write("tasks/T-0005.md", document("task", "T-0005", "state: done\nmilestone: [MS-0002, MS-0003]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    CHECK(result("CRT-0002")->total == 2);
    // 归属引用断链的任务不属于任何范围：不影响别的准则，它是那一篇自己的问题。
    dir.write("tasks/T-0006.md", document("task", "T-0006", "state: todo\nmilestone: [MS-9999]\n"));
    CHECK(verdict("CRT-0002") == std::optional<bool>(true));
    const auto stray = library.document("T-0006", true);
    REQUIRE(stray->issues.size() == 1);
    CHECK(stray->issues[0].code == issue_code::kDocRefNotFound);
    dir.remove("tasks/T-0006.md");

    // 枚举的锚点按取值比；没写等级的不在任何一个范围里。
    dir.write("components/C-0001.md", document("component", "C-0001", "state: old\nlevel: a\n"));
    dir.write("components/C-0002.md", document("component", "C-0002", "state: new\nlevel: b\n"));
    dir.write("components/C-0003.md", document("component", "C-0003", "state: new\n"));
    CHECK(verdict("CRT-0007") == std::optional<bool>(true));
    CHECK(verdict("CRT-0008") == std::optional<bool>(false));
    CHECK(result("CRT-0008")->total == 1);

    // 里程碑改成 reached：has milestone where state in planned 就不满足了。
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002", "state: planned\n"));
    criterion("CRT-0019", "all task of milestone has milestone where state in planned", "milestone: MS-0002\n");
    CHECK(verdict("CRT-0019") == std::optional<bool>(true));
    dir.write("milestones/MS-0002.md", document("milestone", "MS-0002", "state: reached\n"));
    CHECK(verdict("CRT-0019") == std::optional<bool>(false));

    // 组头和整条关系读的是同一份求值。MS-0001 下不满足的是 CRT-0001、CRT-0003、CRT-0016，满足的是 CRT-0013、CRT-0015，
    // CRT-0010 的锚点对不上，判不了。
    const auto judgedOf = [&](const std::string& id) {
        for (const TraceGroup& group : library.trace(id, 5, true).groups) {
            if (group.key == "down:criteria:milestone") return group.judged;
        }
        return std::optional<TraceGroup::Judged>();
    };
    const auto underFirst = judgedOf("MS-0001");
    REQUIRE(underFirst.has_value());
    CHECK(underFirst->met == 2);
    CHECK(underFirst->unmet == 3);
    CHECK(underFirst->unjudged == 1);
    const auto underSecond = judgedOf("MS-0002");
    REQUIRE(underSecond.has_value());
    CHECK(underSecond->met == 1);
    CHECK(underSecond->unmet == 1);
    CHECK(underSecond->unjudged == 0);
    const RelationTrace relation = library.relation("criterion", "milestone", std::nullopt, false, true);
    // T-0005 同时属于 MS-0003，所以 MS-0003 名下并不是一篇都没有。
    CHECK(relation.unmet == list("CRT-0001", "CRT-0003", "CRT-0008", "CRT-0016", "CRT-0019"));

    // 候选：按持有方的类型取时，每个类型带着它能配的锚点；不按类型取时没有这一项。
    const auto scopesOf = [](const std::vector<JudgmentTypeOption>& options, const char* type) {
        for (const JudgmentTypeOption& option : options) {
            if (option.value != type) continue;
            std::vector<std::string> out;
            for (const JudgmentOption& scope : option.scopes) out.push_back(scope.value);
            return out;
        }
        return std::vector<std::string>();
    };
    const auto scoped = library.judgmentOptions(true, "zh-CN", "criterion");
    // 任务的 project 指向任务自己，和准则的 project 对不上；任务的 level 取值和准则的等级对不上。都不在候选里。
    CHECK(scopesOf(scoped, "task") == list("milestone"));
    CHECK(scopesOf(scoped, "component") == list("level"));
    CHECK(scopesOf(scoped, "milestone").empty());
    CHECK(scopesOf(library.judgmentOptions(true, "zh-CN"), "task").empty());
    // 候选里的 where 取值：任务的 depends 指向任务自己，指过来的那一篇是任务，它的枚举字段是 state。
    const JudgmentTypeOption* task = nullptr;
    for (const JudgmentTypeOption& option : scoped) {
        if (option.value == "task") task = &option;
    }
    REQUIRE(task != nullptr);
    CHECK(task->scopes.size() == 1);
    CHECK(task->scopes[0].label == "milestone");
    REQUIRE(task->links.size() == 3);
    CHECK(task->links[0].value == "milestone");
    REQUIRE(task->links[0].wheres.size() == 1);
    CHECK(task->links[0].wheres[0].value == "state");
    CHECK(task->links[0].wheres[0].values.size() == 3);
    // 指向任务的有它自己的 project 和 depends，按类型、字段的顺序。
    REQUIRE(task->incoming.size() == 2);
    CHECK(task->incoming[0].value == "task.project");
    CHECK(task->incoming[1].value == "task.depends");
    REQUIRE(task->incoming[1].wheres.size() == 2);
    CHECK(task->incoming[1].wheres[0].value == "state");
    CHECK(task->incoming[1].wheres[1].value == "level");
    try {
        (void)library.judgmentOptions(true, "zh-CN", "nosuchtype");
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == errors::kTypeNotFound);
    }
}
