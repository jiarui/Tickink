#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/query.hpp"
#include "tickink/model/error.hpp"

// 查询模型：一条 Query 的参数推得出几种形状，每种形状是求值器里的一条计划，计划之间共用同一套算子。
// 这里测的是模型本身——范围怎么解析、条件怎么按类型编译、展开怎么当筛选、形状怎么校验——和几条计划之间的
// 不变量：追溯组就是带展开的列表，投影的边就是整条关系的边。各个形状自己的细节在 test_query、test_trace 里。
using namespace tickink;

namespace {

const char* const kTaskType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [todo, doing, done] }
  milestone: { type: ref, of: milestone }
  depends: { type: refs, of: task }
  due: { type: date }
)yaml";
const char* const kMilestoneType = R"yaml(fields:
  title: { type: string, required: true }
  state: { type: enum, values: [planned, reached] }
  goal: { type: string }
)yaml";
// 备注没有 state，due 是字符串：同名字段在别的类型里是另一种字段。
const char* const kNoteType = R"yaml(fields:
  title: { type: string, required: true }
  due: { type: string }
)yaml";
// 定义了却没有集合的类型。
const char* const kGhostType = "fields:\n  title: { type: string, required: true }\n";
const char* const kViews = "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n";

std::string document(std::string_view type, std::string_view title, std::string_view fields, std::string_view body = "正文") {
    std::string out = "---\ntype: ";
    out += type;
    out += "\ntitle: ";
    out += title;
    out += '\n';
    if (!fields.empty()) {
        out += fields;
        if (fields.back() != '\n') out += '\n';
    }
    out += "---\n";
    out += body;
    out += '\n';
    return out;
}

// 任务有两个集合（在用的和归档的），里程碑和备注各一个。T-0001 底下有一篇子项，a、ab 两个文件夹前缀相像。
void makeLibrary(const test::TempDir& dir) {
    dir.write("types/task.yaml", kTaskType);
    dir.write("types/milestone.yaml", kMilestoneType);
    dir.write("types/note.yaml", kNoteType);
    dir.write("types/ghost.yaml", kGhostType);
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + kViews);
    dir.write("archive/collection.yaml", std::string("type: task\nidPrefix: A\n") + kViews);
    dir.write("milestones/collection.yaml", std::string("type: milestone\nidPrefix: M\n") + kViews);
    dir.write("notes/collection.yaml", std::string("type: note\nidPrefix: N\n") + kViews);

    // T-0001 依赖 T-0002，T-0002 依赖 T-0003：both 的两头都有文档。T-0001 的正文链到里程碑一。
    dir.write("tasks/T-0001.md", document("task", "一", "state: todo\nmilestone: M-0001\ndepends: [T-0002]\n", "正文\n\n[里程碑一](M-0001.md)\n"));
    dir.write("tasks/T-0002.md", document("task", "二", "state: done\nmilestone: M-0002\ndepends: [T-0003]\ndue: 2026-01-02\n"));
    dir.write("tasks/T-0003.md", document("task", "三", "milestone: M-0001\n"));
    dir.write("tasks/T-0004.md", document("task", "四", "state: weird\nmilestone: M-0003\n"));
    dir.write("tasks/T-0001/T-0005.md", document("task", "五", "state: todo\n"));
    dir.write("tasks/a/T-0006.md", document("task", "六", "state: todo\n"));
    dir.write("tasks/a/b/T-0007.md", document("task", "七", "state: todo\n"));
    dir.write("tasks/ab/T-0008.md", document("task", "八", "state: todo\n"));
    dir.write("archive/A-0001.md", document("task", "归档", "state: doing\nmilestone: M-0001\n"));
    dir.write("milestones/M-0001.md", document("milestone", "里程碑一", "state: planned\n"));
    dir.write("milestones/M-0002.md", document("milestone", "里程碑二", "state: reached\n"));
    dir.write("notes/N-0001.md", document("note", "备注", "", "正文\n\n[任务一](T-0001.md)\n"));
}

Condition cond(Condition::Op op, const char* field, std::vector<std::string> values = {}, const char* from = "",
               const char* to = "") {
    Condition condition;
    condition.op = op;
    condition.field = field;
    condition.values = std::move(values);
    condition.from = from;
    condition.to = to;
    return condition;
}

Query withCondition(Query query, Condition::Op op, const char* field, std::vector<std::string> values) {
    Condition condition;
    condition.op = op;
    condition.field = field;
    condition.values = std::move(values);
    query.conditions.push_back(std::move(condition));
    return query;
}

Query withExpand(Query query, const char* relation, Expand::Direction direction, std::vector<DocId> target) {
    Expand expand;
    expand.relation = relation;
    expand.direction = direction;
    expand.target = std::move(target);
    query.expand.push_back(std::move(expand));
    return query;
}

// 一条列表查询的编号，按返回的顺序。行是紧凑的还是全字段的无所谓，编号都在。
std::vector<std::string> idsOf(const Query& query, Library& library) {
    Query list = query;
    list.fields = Fields::Compact;
    list.pageSize = kMaxPageSize;
    const Page<TraceRow> page = std::get<Page<TraceRow>>(library.run(list, true));
    std::vector<std::string> out;
    for (const TraceRow& row : page.items) out.push_back(row.id);
    return out;
}

std::vector<std::string> sorted(std::vector<std::string> ids) {
    std::sort(ids.begin(), ids.end());
    return ids;
}

template <typename Fn>
std::string codeOf(Fn&& fn) {
    try {
        fn();
        return "";
    } catch (const tickink::Error& e) {
        return e.code;
    }
}

// 报错时说是哪个键不合法：形状校验的错误对象带着 {param, 键名}。
template <typename Fn>
std::string paramOf(Fn&& fn) {
    try {
        fn();
    } catch (const tickink::Error& e) {
        for (const auto& [key, value] : e.params) {
            if (key == "param") return value;
        }
        if (!e.params.empty()) return e.params.front().first;
    }
    return "";
}

const TraceGroup* groupOf(const DocumentTrace& trace, const std::string& key) {
    for (const TraceGroup& group : trace.groups) {
        if (group.key == key) return &group;
    }
    return nullptr;
}

std::vector<std::string> memberIds(const TraceGroup& group) {
    std::vector<std::string> out;
    for (const TraceRow& row : group.items) out.push_back(row.id);
    return out;
}

DocumentTrace traceOf(Library& library, const DocId& id, Expand::Direction direction = Expand::Direction::Both,
                      Scope scope = Scope()) {
    Query query;
    query.scope = std::move(scope);
    query = withExpand(std::move(query), "*", direction, {id});
    query.groupBy = std::vector<std::string>{"relation"};
    query.fields = Fields::Compact;
    query.pageSize = kMaxPageSize;
    const std::vector<NodeTrace> nodes = std::get<std::vector<NodeTrace>>(library.run(query, true));
    REQUIRE(nodes.size() == 1);
    return nodes.front().trace;
}

}  // namespace

TEST_CASE("a scope is one collection, a type's collections, several types, or the whole library") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query one;
    one.scope = Scope::collection("tasks");
    CHECK(idsOf(one, library) == std::vector<std::string>{"T-0001", "T-0002", "T-0003", "T-0004", "T-0005", "T-0006",
                                                           "T-0007", "T-0008"});
    // 一个类型的全部集合：按集合名排，归档的在任务前面，集合里按编号。
    Query byType;
    byType.scope = Scope::type("task");
    CHECK(idsOf(byType, library) ==
          std::vector<std::string>{"A-0001", "T-0001", "T-0002", "T-0003", "T-0004", "T-0005", "T-0006", "T-0007", "T-0008"});
    Query several;
    several.scope = Scope::types({"task", "milestone"});
    CHECK(idsOf(several, library) ==
          std::vector<std::string>{"A-0001", "M-0001", "M-0002", "T-0001", "T-0002", "T-0003", "T-0004", "T-0005",
                                   "T-0006", "T-0007", "T-0008"});
    Query all;
    CHECK(idsOf(all, library).size() == 12);

    // 类型定义了却没有集合是空范围，不是错；类型和集合不存在才是错。
    Query ghost;
    ghost.scope = Scope::type("ghost");
    CHECK(idsOf(ghost, library).empty());
    Query missingCollection;
    missingCollection.scope = Scope::collection("nope");
    CHECK(codeOf([&] { library.run(missingCollection, true); }) == errors::kCollectionNotFound);
    Query missingType;
    missingType.scope = Scope::type("nope");
    CHECK(codeOf([&] { library.run(missingType, true); }) == errors::kTypeNotFound);
    Query oneMissing;
    oneMissing.scope = Scope::types({"task", "nope"});
    CHECK(codeOf([&] { library.run(oneMissing, true); }) == errors::kTypeNotFound);
}

TEST_CASE("conditions are compiled per type: a condition narrows the scope to the types that declare the field") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);
    Query all;

    // 任务和里程碑都有 state，取值表不同；按值筛各按各的来，备注没有 state，一篇也不命中。
    CHECK(idsOf(withCondition(all, Condition::Op::In, "state", {"todo"}), library) ==
          std::vector<std::string>{"T-0001", "T-0005", "T-0006", "T-0007", "T-0008"});
    CHECK(idsOf(withCondition(all, Condition::Op::In, "state", {"reached"}), library) == std::vector<std::string>{"M-0002"});
    // unset 只看声明了它的类型：没有 state 字段的备注不算“没设置”。
    CHECK(idsOf(withCondition(all, Condition::Op::Unset, "state", {}), library) == std::vector<std::string>{"T-0003"});
    // 兜底收没有值的和取值不在表里的。
    CHECK(idsOf(withCondition(all, Condition::Op::Other, "state", {}), library) ==
          std::vector<std::string>{"T-0003", "T-0004"});

    // 每个类型里都没有的字段是写错了；声明了它的类型里有一个不接受这个条件，也是错。
    Query unknown;
    CHECK(codeOf([&] { library.run(withCondition(unknown, Condition::Op::In, "nope", {"x"}), true); }) == errors::kBadRequest);
    // due 在任务里是日期、在备注里是字符串：全库里 range 不合法，只看任务就合法。
    Query range;
    range.conditions.push_back(cond(Condition::Op::Range, "due", {}, "2026-01-01", ""));
    CHECK(codeOf([&] { library.run(range, true); }) == errors::kBadRequest);
    range.scope = Scope::type("task");
    CHECK(idsOf(range, library) == std::vector<std::string>{"T-0002"});
    // 兜底只对枚举字段成立。
    CHECK(codeOf([&] { library.run(withCondition(all, Condition::Op::Other, "due", {}), true); }) == errors::kBadRequest);
}

TEST_CASE("a sort key has to be the same kind of field in every type of the scope") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query byState;
    byState.scope = Scope::type("task");
    byState.sort.push_back(SortKey{"state", false});
    CHECK(idsOf(byState, library) ==
          // 取值表之外的排最前（下标是 -1），缺值的排最后。
          std::vector<std::string>{"T-0004", "T-0001", "T-0005", "T-0006", "T-0007", "T-0008", "A-0001", "T-0002", "T-0003"});

    // 任务的 state 和里程碑的 state 取值表不同，下标没有可比性。
    Query mixed;
    mixed.scope = Scope::types({"task", "milestone"});
    mixed.sort.push_back(SortKey{"state", false});
    CHECK(codeOf([&] { library.run(mixed, true); }) == errors::kBadRequest);
    // 同一个字段在不同类型里是另一种字段。
    Query due;
    due.scope = Scope::types({"task", "note"});
    due.sort.push_back(SortKey{"due", false});
    CHECK(codeOf([&] { library.run(due, true); }) == errors::kBadRequest);
    // 有的类型没有这个字段。
    Query partial;
    partial.scope = Scope::all();
    partial.sort.push_back(SortKey{"milestone", false});
    CHECK(codeOf([&] { library.run(partial, true); }) == errors::kBadRequest);
    // 每个类型都有的字段照常排。
    Query title;
    title.sort.push_back(SortKey{"title", false});
    CHECK(codeOf([&] { library.run(title, true); }) == "");
}

TEST_CASE("an aggregation only offers the dimensions that are the same field in every type of the scope") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query tasks;
    tasks.scope = Scope::type("task");
    tasks.groupBy = std::vector<std::string>();
    const Facets taskFacets = std::get<Facets>(library.run(tasks, true));
    REQUIRE(taskFacets.fields.size() == 2);
    CHECK(taskFacets.fields[0].field == "state");
    CHECK(taskFacets.fields[1].field == "milestone");
    CHECK(taskFacets.total == 9);

    // 全库里三个类型没有共同的字段维度，只剩标签；点名要 state 也不给。
    Query all;
    all.groupBy = std::vector<std::string>();
    CHECK(std::get<Facets>(library.run(all, true)).fields.empty());
    Query named;
    named.groupBy = std::vector<std::string>{"state"};
    CHECK(std::get<Facets>(library.run(named, true)).fields.empty());
    Query unknown;
    unknown.groupBy = std::vector<std::string>{"nope"};
    CHECK(codeOf([&] { library.run(unknown, true); }) == errors::kBadRequest);

    // 条件和聚合一起用：命中的篇数按条件算，维度按“除自己以外的条件”算。
    Query todo;
    todo.scope = Scope::type("task");
    todo.groupBy = std::vector<std::string>();
    todo.conditions.push_back(cond(Condition::Op::In, "state", {"todo", "doing"}));
    const Facets filtered = std::get<Facets>(library.run(todo, true));
    CHECK(filtered.total == 6);
    REQUIRE(filtered.fields.size() == 2);
    REQUIRE(filtered.fields[0].values.size() == 4);
    CHECK(filtered.fields[0].values[0].value == "todo");
    CHECK(filtered.fields[0].values[0].count == 5);
    CHECK(filtered.fields[0].values[1].count == 1);
    CHECK(filtered.fields[0].values[2].count == 1);
    CHECK(filtered.fields[0].values[3].value == "weird");
}

TEST_CASE("a condition narrows the scope for the sort key and the aggregation dimensions too") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    // in.milestone 只有任务声明：过不了条件的里程碑和备注不参与排序列的核对，按任务的取值表排。
    Query byState;
    byState.conditions.push_back(cond(Condition::Op::In, "milestone", {"M-0001"}));
    byState.sort.push_back(SortKey{"state", false});
    CHECK(idsOf(byState, library) == std::vector<std::string>{"T-0001", "A-0001", "T-0003"});
    // 备注的 due 是字符串，原先让全库里按 due 排不了；它过不了条件，不再挡着。
    Query byDue;
    byDue.conditions.push_back(cond(Condition::Op::In, "milestone", {"M-0001"}));
    byDue.sort.push_back(SortKey{"due", false});
    CHECK(codeOf([&] { library.run(byDue, true); }) == "");

    // 收窄不了的照旧：处处都有的字段不收窄范围，排序列仍得在每个类型里。
    Query everywhere;
    everywhere.conditions.push_back(cond(Condition::Op::In, "title", {"一"}));
    everywhere.sort.push_back(SortKey{"milestone", false});
    CHECK(codeOf([&] { library.run(everywhere, true); }) == errors::kBadRequest);
    // 声明了条件的类型里有人没有排序列，或者排序列的种类对不上，也照旧报。
    Query lacksDue;
    lacksDue.conditions.push_back(cond(Condition::Op::In, "state", {"todo"}));
    lacksDue.sort.push_back(SortKey{"due", false});
    CHECK(codeOf([&] { library.run(lacksDue, true); }) == errors::kBadRequest);
    Query tablesDiffer;
    tablesDiffer.conditions.push_back(cond(Condition::Op::In, "state", {"todo"}));
    tablesDiffer.sort.push_back(SortKey{"state", false});
    CHECK(codeOf([&] { library.run(tablesDiffer, true); }) == errors::kBadRequest);

    // 两条条件的字段分属两个类型：一个类型都过不了，结果是空，排序列不必核对。
    const Condition onlyTasks = cond(Condition::Op::In, "milestone", {"M-0001"});
    const Condition onlyMilestones = cond(Condition::Op::Unset, "goal", {});
    Query none;
    none.conditions = {onlyTasks, onlyMilestones};
    none.sort.push_back(SortKey{"milestone", false});
    CHECK(idsOf(none, library).empty());

    // 聚合的维度也只看过了条件的类型：和只查任务时一样，总数按条件算。
    Query facets;
    facets.conditions = {onlyTasks};
    facets.groupBy = std::vector<std::string>();
    const Facets narrowed = std::get<Facets>(library.run(facets, true));
    CHECK(narrowed.total == 3);
    REQUIRE(narrowed.fields.size() == 2);
    CHECK(narrowed.fields[0].field == "state");
    CHECK(narrowed.fields[1].field == "milestone");
    Query named;
    named.conditions = {onlyTasks};
    named.groupBy = std::vector<std::string>{"state"};
    const Facets one = std::get<Facets>(library.run(named, true));
    REQUIRE(one.fields.size() == 1);
    CHECK(one.fields[0].field == "state");
    // 一个类型都过不了：聚合是空的，点名的维度不必对得上任何类型。
    Query nothing;
    nothing.conditions = {onlyTasks, onlyMilestones};
    nothing.groupBy = std::vector<std::string>{"goal"};
    const Facets empty = std::get<Facets>(library.run(nothing, true));
    CHECK(empty.total == 0);
    CHECK(empty.fields.empty());
}

TEST_CASE("a reference field is matched by identity, the way trace resolves references") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);
    Query all;

    // 补零位数不同是同一个编号：M-2 就是 M-0002。
    CHECK(idsOf(withCondition(all, Condition::Op::In, "milestone", {"M-2"}), library) == std::vector<std::string>{"T-0002"});
    CHECK(idsOf(withCondition(all, Condition::Op::In, "milestone", {"M-0001"}), library) ==
          std::vector<std::string>{"A-0001", "T-0001", "T-0003"});
    // 不是编号写法的值照原文比，比不上就是没有。
    CHECK(idsOf(withCondition(all, Condition::Op::In, "milestone", {"nope"}), library).empty());
}

TEST_CASE("under picks a folder and everything below it") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);
    Query tasks;
    tasks.scope = Scope::collection("tasks");

    CHECK(idsOf(withCondition(tasks, Condition::Op::Under, "folder", {"a"}), library) ==
          std::vector<std::string>{"T-0006", "T-0007"});
    // 以它开头还不够：a 不是 ab 的上级。
    CHECK(idsOf(withCondition(tasks, Condition::Op::Under, "folder", {"a/b"}), library) == std::vector<std::string>{"T-0007"});
    CHECK(idsOf(withCondition(tasks, Condition::Op::Under, "folder", {"T-0001"}), library) == std::vector<std::string>{"T-0005"});
    // 只对 folder 合法。
    CHECK(codeOf([&] { library.run(withCondition(tasks, Condition::Op::Under, "state", {"a"}), true); }) == errors::kBadRequest);
}

TEST_CASE("an expansion with targets is a filter: the list is the other side of the relation") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    // 指进 M-0001 的任务，归档的也在：反向是持有方。
    CHECK(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Reverse, {"M-0001"}), library) ==
          std::vector<std::string>{"A-0001", "T-0001", "T-0003"});
    // 从 T-0001 走出去的：正向是被指向的那一侧。
    CHECK(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Forward, {"T-0001"}), library) ==
          std::vector<std::string>{"M-0001"});
    // 范围管的是出来的那一侧。
    Query inTasks;
    inTasks.scope = Scope::collection("tasks");
    CHECK(idsOf(withExpand(std::move(inTasks), "task.milestone", Expand::Direction::Reverse, {"M-0001"}), library) ==
          std::vector<std::string>{"T-0001", "T-0003"});
    // 和别的条件取交。
    Query todo;
    todo.conditions.push_back(cond(Condition::Op::In, "state", {"todo"}));
    CHECK(idsOf(withExpand(std::move(todo), "task.milestone", Expand::Direction::Reverse, {"M-0001"}), library) ==
          std::vector<std::string>{"T-0001"});

    // 文件夹里的层级和正文链接也是关系。
    CHECK(idsOf(withExpand(Query(), "task.@children", Expand::Direction::Reverse, {"T-0001"}), library) ==
          std::vector<std::string>{"T-0005"});
    CHECK(idsOf(withExpand(Query(), "task.@children", Expand::Direction::Forward, {"T-0005"}), library) ==
          std::vector<std::string>{"T-0001"});
    CHECK(idsOf(withExpand(Query(), "@links", Expand::Direction::Reverse, {"T-0001"}), library) ==
          std::vector<std::string>{"N-0001"});
    CHECK(idsOf(withExpand(Query(), "note.@links", Expand::Direction::Forward, {"N-0001"}), library) ==
          std::vector<std::string>{"T-0001"});

    // * 是全部邻域：T-0001 的里程碑、它依赖的任务、依赖它的、它的子项、链到它的备注。
    CHECK(sorted(idsOf(withExpand(Query(), "*", Expand::Direction::Both, {"T-0001"}), library)) ==
          std::vector<std::string>{"M-0001", "N-0001", "T-0002", "T-0005"});
    CHECK(sorted(idsOf(withExpand(Query(), "*", Expand::Direction::Forward, {"T-0001"}), library)) ==
          std::vector<std::string>{"M-0001", "T-0002"});
    CHECK(sorted(idsOf(withExpand(Query(), "*", Expand::Direction::Reverse, {"T-0001"}), library)) ==
          std::vector<std::string>{"N-0001", "T-0005"});
    // both 对具名关系同样成立：两头都要，一篇只列一次。T-0002 依赖 T-0003，T-0001 依赖 T-0002；T-0001 的正文
    // 链到 M-0001，N-0001 的正文链到 T-0001。
    CHECK(sorted(idsOf(withExpand(Query(), "task.depends", Expand::Direction::Both, {"T-0002"}), library)) ==
          std::vector<std::string>{"T-0001", "T-0003"});
    CHECK(sorted(idsOf(withExpand(Query(), "@links", Expand::Direction::Both, {"T-0001"}), library)) ==
          std::vector<std::string>{"M-0001", "N-0001"});
    // 只有一头有文档时就是那一头。
    CHECK(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Both, {"M-0001"}), library) ==
          std::vector<std::string>{"A-0001", "T-0001", "T-0003"});
    // 找不到的 target 只是空集。
    CHECK(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Reverse, {"M-9999"}), library).empty());
    // 写法不对。
    CHECK(codeOf([&] { library.run(withExpand(Query(), "task.title", Expand::Direction::Reverse, {"M-0001"}), true); }) ==
          errors::kBadRequest);
    CHECK(codeOf([&] { library.run(withExpand(Query(), "task.nope", Expand::Direction::Reverse, {"M-0001"}), true); }) ==
          errors::kBadRequest);
    CHECK(codeOf([&] { library.run(withExpand(Query(), "nope.milestone", Expand::Direction::Reverse, {"M-0001"}), true); }) ==
          errors::kTypeNotFound);
    CHECK(paramOf([&] { library.run(withExpand(Query(), "milestone", Expand::Direction::Reverse, {"M-0001"}), true); }) ==
          "relation");
}

TEST_CASE("a neighbourhood is grouped by relation, in the direction asked, within the scope") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    const DocumentTrace both = traceOf(library, "T-0001");
    const TraceGroup* milestone = groupOf(both, "up:milestone");
    REQUIRE(milestone != nullptr);
    CHECK(memberIds(*milestone) == std::vector<std::string>{"M-0001"});
    CHECK(milestone->total == 1);
    const TraceGroup* depends = groupOf(both, "up:depends");
    REQUIRE(depends != nullptr);
    CHECK(memberIds(*depends) == std::vector<std::string>{"T-0002"});
    const TraceGroup* children = groupOf(both, "down:@children");
    REQUIRE(children != nullptr);
    CHECK(memberIds(*children) == std::vector<std::string>{"T-0005"});
    const TraceGroup* links = groupOf(both, "down:@links");
    REQUIRE(links != nullptr);
    CHECK(memberIds(*links) == std::vector<std::string>{"N-0001"});

    // 方向挑面。
    CHECK(groupOf(traceOf(library, "T-0001", Expand::Direction::Forward), "down:@children") == nullptr);
    CHECK(groupOf(traceOf(library, "T-0001", Expand::Direction::Forward), "up:milestone") != nullptr);
    CHECK(groupOf(traceOf(library, "T-0001", Expand::Direction::Reverse), "up:milestone") == nullptr);
    CHECK(groupOf(traceOf(library, "T-0001", Expand::Direction::Reverse), "down:@children") != nullptr);

    // 范围管的是出来的那一侧：只看里程碑时，列任务的组是空的，列里程碑的组照旧。
    Query scoped;
    scoped.scope = Scope::type("milestone");
    scoped = withExpand(std::move(scoped), "*", Expand::Direction::Both, {"T-0001"});
    scoped.groupBy = std::vector<std::string>{"relation"};
    scoped.fields = Fields::Compact;
    scoped.pageSize = kMaxPageSize;
    const DocumentTrace narrow = std::get<std::vector<NodeTrace>>(library.run(scoped, true)).front().trace;
    CHECK(memberIds(*groupOf(narrow, "up:milestone")) == std::vector<std::string>{"M-0001"});
    CHECK(groupOf(narrow, "down:@children") != nullptr);
    CHECK(groupOf(narrow, "down:@children")->total == 0);

    // 按集合分组：入向的组按持有方的集合各一组；一条关系一组时键里写类型。
    Query byCollection;
    byCollection = withExpand(std::move(byCollection), "*", Expand::Direction::Reverse, {"M-0001"});
    byCollection.groupBy = std::vector<std::string>{"relation", "collection"};
    byCollection.fields = Fields::Compact;
    const DocumentTrace perCollection = std::get<std::vector<NodeTrace>>(library.run(byCollection, true)).front().trace;
    REQUIRE(groupOf(perCollection, "down:tasks:milestone") != nullptr);
    REQUIRE(groupOf(perCollection, "down:archive:milestone") != nullptr);
    CHECK(groupOf(perCollection, "down:task:milestone") == nullptr);
    CHECK(memberIds(*groupOf(perCollection, "down:archive:milestone")) == std::vector<std::string>{"A-0001"});
    const DocumentTrace perRelation = traceOf(library, "M-0001", Expand::Direction::Reverse);
    REQUIRE(groupOf(perRelation, "down:task:milestone") != nullptr);
    CHECK(sorted(memberIds(*groupOf(perRelation, "down:task:milestone"))) ==
          std::vector<std::string>{"A-0001", "T-0001", "T-0003"});

    // 只要组头：每组的行是空的，篇数还在。
    Query heads;
    heads = withExpand(std::move(heads), "*", Expand::Direction::Both, {"T-0001", "M-0001", "M-9999"});
    heads.groupBy = std::vector<std::string>{"relation"};
    heads.fields = Fields::Compact;
    heads.pageSize = 0;
    const std::vector<NodeTrace> nodes = std::get<std::vector<NodeTrace>>(library.run(heads, true));
    REQUIRE(nodes.size() == 2);
    CHECK(nodes[0].id == "T-0001");
    CHECK(nodes[1].id == "M-0001");
    CHECK(memberIds(*groupOf(nodes[0].trace, "up:milestone")).empty());
    CHECK(groupOf(nodes[0].trace, "up:milestone")->total == 1);
}

TEST_CASE("a list over ids alone looks each id up instead of scanning, in snapshot order and within the scope") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    // 重复写着的编号只列一次；顺序是快照顺序，不是请求里的顺序；找不到的不在里面。
    Query dups;
    dups.ids = std::vector<DocId>{"T-0002", "M-0001", "T-0002", "T-9999", "A-0001"};
    dups.fields = Fields::Compact;
    dups.pageSize = kMaxPageSize;
    CHECK(idsOf(dups, library) == std::vector<std::string>{"A-0001", "M-0001", "T-0002"});
    // 范围照旧管用：只看任务的集合时，归档的那篇和里程碑不在结果里。
    dups.scope = Scope::collection("tasks");
    CHECK(idsOf(dups, library) == std::vector<std::string>{"T-0002"});
    // 再叠一个条件就不走点查了，结果和扫描的一样。
    dups.scope = Scope::all();
    dups.conditions.push_back(cond(Condition::Op::In, "state", {"doing", "done"}));
    CHECK(idsOf(dups, library) == std::vector<std::string>{"A-0001", "T-0002"});
    // 空的编号集是空页。
    Query none;
    none.ids = std::vector<DocId>();
    none.fields = Fields::Compact;
    CHECK(idsOf(none, library).empty());
}

TEST_CASE("a whole relation is grouped by target, with the holders as ids") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query whole;
    whole = withExpand(std::move(whole), "task.milestone", Expand::Direction::Forward, {});
    whole.groupBy = std::vector<std::string>{"target"};
    whole.fields = Fields::Ids;
    const RelationTrace relation = std::get<RelationTrace>(library.run(whole, true));
    CHECK(relation.type == "task");
    CHECK(relation.field == "milestone");
    CHECK(relation.groups.size() == 2);
    CHECK(relation.groups[0].id == "M-0001");
    CHECK(relation.groups[0].holders == std::vector<std::string>{"A-0001", "T-0001", "T-0003"});
    CHECK(relation.groups[1].holders == std::vector<std::string>{"T-0002"});
    REQUIRE(relation.missing.size() == 1);
    CHECK(relation.missing[0].ref == "M-0003");

    // 持有方的类型写在关系里，范围是全库时取它；写了类型得一致，写了集合说不清是哪一段。
    whole.scope = Scope::type("task");
    CHECK(std::get<RelationTrace>(library.run(whole, true)).groups.size() == 2);
    whole.scope = Scope::type("milestone");
    CHECK(paramOf([&] { library.run(whole, true); }) == "scope");
    whole.scope = Scope::collection("tasks");
    CHECK(paramOf([&] { library.run(whole, true); }) == "scope");

    // 分布和只要断链。
    Query by;
    by = withExpand(std::move(by), "task.milestone", Expand::Direction::Forward, {});
    by.expand.front().by = "state";
    by.groupBy = std::vector<std::string>{"target"};
    by.fields = Fields::Ids;
    const RelationTrace distributed = std::get<RelationTrace>(library.run(by, true));
    REQUIRE(distributed.groups.size() == 2);
    REQUIRE(distributed.groups[0].distribution.has_value());
    CHECK(distributed.groups[0].distribution->values.size() == 3);
    by.expand.front().missingOnly = true;
    const RelationTrace missingOnly = std::get<RelationTrace>(library.run(by, true));
    CHECK(missingOnly.groups.empty());
    CHECK(missingOnly.missing.size() == 1);
    by.expand.front().by = "title";
    CHECK(codeOf([&] { library.run(by, true); }) == errors::kBadRequest);

    // 文件夹里的层级和正文链接也当关系读。
    Query children;
    children = withExpand(std::move(children), "task.@children", Expand::Direction::Forward, {});
    children.groupBy = std::vector<std::string>{"target"};
    children.fields = Fields::Ids;
    const RelationTrace hierarchy = std::get<RelationTrace>(library.run(children, true));
    REQUIRE(hierarchy.groups.size() == 1);
    CHECK(hierarchy.groups[0].id == "T-0001");
    CHECK(hierarchy.groups[0].holders == std::vector<std::string>{"T-0005"});
    Query links;
    links = withExpand(std::move(links), "note.@links", Expand::Direction::Forward, {});
    links.groupBy = std::vector<std::string>{"target"};
    links.fields = Fields::Ids;
    const RelationTrace citations = std::get<RelationTrace>(library.run(links, true));
    REQUIRE(citations.groups.size() == 1);
    CHECK(citations.groups[0].id == "T-0001");
    CHECK(citations.groups[0].holders == std::vector<std::string>{"N-0001"});
}

TEST_CASE("rows come from a list over ids with compact rows; titles are their own shape") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query rows;
    rows.ids = std::vector<DocId>{"M-0001", "T-9999", "N-0001", "T-0002"};
    rows.fields = Fields::Compact;
    rows.pageSize = kMaxPageSize;
    rows.by = "state";
    const Page<TraceRow> page = std::get<Page<TraceRow>>(library.run(rows, true));
    REQUIRE(page.items.size() == 3);
    // 列表是快照顺序（集合名、编号），顺序照请求由调用方排。
    CHECK(page.items[0].id == "M-0001");
    CHECK(page.items[0].value == std::optional<std::string>("planned"));
    CHECK(page.items[0].type == "milestone");
    CHECK(page.items[0].collection == "milestones");
    CHECK(page.items[0].expandable);
    // 备注没有这个枚举字段：那一行没有 value。
    CHECK(page.items[1].id == "N-0001");
    CHECK(!page.items[1].value.has_value());
    CHECK(page.items[2].id == "T-0002");
    CHECK(page.items[2].value == std::optional<std::string>("done"));

    Query titles;
    titles.scope = Scope::type("task");
    titles.fields = Fields::Titles;
    const std::vector<DocRef> listed = std::get<std::vector<DocRef>>(library.run(titles, true));
    REQUIRE(listed.size() == 9);
    CHECK(listed.front().id == "A-0001");
    CHECK(listed.front().title == "归档");
    titles.scope = Scope::all();
    CHECK(paramOf([&] { library.run(titles, true); }) == "scope");
}

TEST_CASE("a projection lists the chosen fields of the chosen types and the edges of the chosen relations") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    Query projection;
    projection.fields = Fields::Map;
    projection.fieldsByType = {{"task", {"state", "milestone"}}, {"milestone", {}}};
    projection.expand.push_back(Expand{"task.milestone", Expand::Direction::Forward, {}, std::nullopt, false});
    const Projection out = std::get<Projection>(library.run(projection, true));
    // 文档按集合名、快照顺序；字段清单为空的类型也列出它的文档，只是没有字段。
    REQUIRE(out.docs.size() == 11);
    CHECK(out.docs[0].id == "A-0001");
    CHECK(out.docs[0].fields.size() == 2);
    // 清单按类型名排再按集合名排，合起来还是集合名的顺序：归档、里程碑、任务。
    CHECK(out.docs[1].id == "M-0001");
    CHECK(out.docs[1].fields.empty());
    CHECK(out.docs[2].id == "M-0002");
    CHECK(!out.version.empty());
    // 边照扫描顺序：持有方按集合、快照顺序，目标照文件里写的先后。
    REQUIRE(out.relations.size() == 1);
    REQUIRE(out.relations[0].edges.size() == 4);
    CHECK(out.relations[0].edges[0] == std::make_pair(std::string("A-0001"), std::string("M-0001")));
    CHECK(out.relations[0].edges[1] == std::make_pair(std::string("T-0001"), std::string("M-0001")));
    CHECK(out.relations[0].edges[2] == std::make_pair(std::string("T-0002"), std::string("M-0002")));
    CHECK(out.relations[0].edges[3] == std::make_pair(std::string("T-0003"), std::string("M-0001")));

    // 关系的持有方类型得在清单里；写了类型集得和清单一致；字段和类型的错照旧报。
    Query stranger;
    stranger.fields = Fields::Map;
    stranger.fieldsByType = {{"note", {"title"}}};
    stranger.expand.push_back(Expand{"task.milestone", Expand::Direction::Forward, {}, std::nullopt, false});
    CHECK(codeOf([&] { library.run(stranger, true); }) == errors::kBadRequest);
    Query mismatch;
    mismatch.fields = Fields::Map;
    mismatch.fieldsByType = {{"task", {"state"}}};
    mismatch.scope = Scope::types({"task", "note"});
    CHECK(paramOf([&] { library.run(mismatch, true); }) == "scope");
    Query unknownField;
    unknownField.fields = Fields::Map;
    unknownField.fieldsByType = {{"task", {"nope"}}};
    CHECK(codeOf([&] { library.run(unknownField, true); }) == errors::kBadRequest);
    Query unknownType;
    unknownType.fields = Fields::Map;
    unknownType.fieldsByType = {{"nope", {}}};
    CHECK(codeOf([&] { library.run(unknownType, true); }) == errors::kTypeNotFound);
}

TEST_CASE("plans agree: a trace group is a list filtered by the expansion, projection edges are the relation's edges") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    // 每个里程碑：追溯里指着它的那一组，和带反向展开的列表，是同一批文档。
    for (const char* const milestone : {"M-0001", "M-0002"}) {
        const DocumentTrace trace = traceOf(library, milestone, Expand::Direction::Reverse);
        const TraceGroup* inbound = groupOf(trace, "down:task:milestone");
        REQUIRE(inbound != nullptr);
        CHECK(sorted(memberIds(*inbound)) ==
              sorted(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Reverse, {milestone}), library)));
    }
    // 每篇任务的 * 展开，是它各组第一页的并：一篇文档经两条关系连到同一个节点时只列一次。
    for (const char* const task : {"T-0001", "T-0002", "T-0004"}) {
        std::set<std::string> expected;
        const DocumentTrace trace = traceOf(library, task);
        for (const TraceGroup& group : trace.groups) {
            for (const std::string& id : memberIds(group)) expected.insert(id);
        }
        const std::vector<std::string> listed = sorted(idsOf(withExpand(Query(), "*", Expand::Direction::Both, {task}), library));
        CHECK(std::set<std::string>(listed.begin(), listed.end()) == expected);
    }

    // 投影里一条关系的边，就是整条关系按目标分组再摊开的那些对。
    Query projection;
    projection.fields = Fields::Map;
    projection.fieldsByType = {{"task", {}}};
    projection.expand.push_back(Expand{"task.milestone", Expand::Direction::Forward, {}, std::nullopt, false});
    std::set<std::pair<std::string, std::string>> edges;
    const Projection projected = std::get<Projection>(library.run(projection, true));
    REQUIRE(projected.relations.size() == 1);
    for (const auto& [holder, target] : projected.relations[0].edges) {
        edges.emplace(holder, target);
    }
    Query whole;
    whole = withExpand(std::move(whole), "task.milestone", Expand::Direction::Forward, {});
    whole.groupBy = std::vector<std::string>{"target"};
    whole.fields = Fields::Ids;
    std::set<std::pair<std::string, std::string>> grouped;
    const RelationTrace wholeRelation = std::get<RelationTrace>(library.run(whole, true));
    for (const RelationTrace::Group& group : wholeRelation.groups) {
        for (const std::string& holder : group.holders) grouped.emplace(holder, group.id);
    }
    CHECK(edges == grouped);
    CHECK(edges.size() == 4);

    // in.<引用字段> 按身份键比，和反向展开同一个口径。
    for (const char* const milestone : {"M-0001", "M-0002"}) {
        Query byField;
        byField.conditions.push_back(cond(Condition::Op::In, "milestone", {milestone}));
        CHECK(sorted(idsOf(byField, library)) ==
              sorted(idsOf(withExpand(Query(), "task.milestone", Expand::Direction::Reverse, {milestone}), library)));
    }
}

TEST_CASE("the parameters have to add up to one of the shapes") {
    test::TempDir dir;
    makeLibrary(dir);
    Library library(dir.path);

    // 列表：页从 1 起，每页 1 到 500。
    Query zero;
    zero.pageSize = 0;
    CHECK(paramOf([&] { library.run(zero, true); }) == "pageSize");
    Query tooMany;
    tooMany.pageSize = 501;
    CHECK(paramOf([&] { library.run(tooMany, true); }) == "pageSize");
    Query idsOnly;
    idsOnly.fields = Fields::Ids;
    CHECK(paramOf([&] { library.run(idsOnly, true); }) == "fields");
    Query byOnFull;
    byOnFull.fields = Fields::All;
    byOnFull.by = "state";
    CHECK(paramOf([&] { library.run(byOnFull, true); }) == "by");
    Query sinceOnList;
    sinceOnList.since = "0:0";
    CHECK(paramOf([&] { library.run(sinceOnList, true); }) == "since");

    // 聚合：不排序、不分页。
    Query sortedFacets;
    sortedFacets.groupBy = std::vector<std::string>();
    sortedFacets.sort.push_back(SortKey{"id", false});
    CHECK(paramOf([&] { library.run(sortedFacets, true); }) == "groupBy");

    // 追溯：必带 groupBy relation，键只认 relation 和 collection，target 1 到 500。
    // 不分组就是邻域当筛选的列表；分了组键里必须有 relation。
    Query noRelation;
    noRelation = withExpand(std::move(noRelation), "*", Expand::Direction::Both, {"T-0001"});
    noRelation.groupBy = std::vector<std::string>{"collection"};
    CHECK(paramOf([&] { library.run(noRelation, true); }) == "groupBy");
    Query badKey;
    badKey = withExpand(std::move(badKey), "*", Expand::Direction::Both, {"T-0001"});
    badKey.groupBy = std::vector<std::string>{"target"};
    CHECK(paramOf([&] { library.run(badKey, true); }) == "groupBy");
    Query noTargets;
    noTargets = withExpand(std::move(noTargets), "*", Expand::Direction::Both, {});
    CHECK(paramOf([&] { library.run(noTargets, true); }) == "target");
    Query filtered;
    filtered.keyword = "x";
    filtered = withExpand(std::move(filtered), "*", Expand::Direction::Both, {"T-0001"});
    filtered.groupBy = std::vector<std::string>{"relation"};
    CHECK(paramOf([&] { library.run(filtered, true); }) == "expand");

    // 整条关系：group by target，成员是编号，正向。
    Query ungrouped;
    ungrouped = withExpand(std::move(ungrouped), "task.milestone", Expand::Direction::Forward, {});
    CHECK(paramOf([&] { library.run(ungrouped, true); }) == "groupBy");
    Query backwards;
    backwards = withExpand(std::move(backwards), "task.milestone", Expand::Direction::Reverse, {"M-0001"});
    backwards.groupBy = std::vector<std::string>{"target"};
    CHECK(paramOf([&] { library.run(backwards, true); }) == "groupBy");

    // 列表上的展开：一次一条；both 对具名关系同样成立。
    Query both;
    both = withExpand(std::move(both), "task.milestone", Expand::Direction::Both, {"M-0001"});
    CHECK(codeOf([&] { library.run(both, true); }) == "");
    Query two;
    two = withExpand(std::move(two), "task.milestone", Expand::Direction::Reverse, {"M-0001"});
    two = withExpand(std::move(two), "task.depends", Expand::Direction::Reverse, {"M-0001"});
    CHECK(paramOf([&] { library.run(two, true); }) == "expand");

    // 投影：字段清单配 since，展开只能是具名的整条关系。
    Query sinceAlone;
    sinceAlone.since = "0:0";
    CHECK(paramOf([&] { library.run(sinceAlone, true); }) == "since");
    Query neighbourhood;
    neighbourhood.fields = Fields::Map;
    neighbourhood.fieldsByType = {{"task", {}}};
    neighbourhood = withExpand(std::move(neighbourhood), "*", Expand::Direction::Both, {"T-0001"});
    CHECK(paramOf([&] { library.run(neighbourhood, true); }) == "expand");
    Query withTargets;
    withTargets.fields = Fields::Map;
    withTargets.fieldsByType = {{"task", {}}};
    withTargets = withExpand(std::move(withTargets), "task.milestone", Expand::Direction::Reverse, {"M-0001"});
    CHECK(paramOf([&] { library.run(withTargets, true); }) == "target");
}
