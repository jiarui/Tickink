#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "support/queries.hpp"
#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/query.hpp"

using namespace tickink;

namespace {

// 五篇各不相同的任务，够把筛选、排序和聚合的每种情况都摆出来。
void writeDocs(const test::TempDir& dir) {
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md",
              test::task("T-0001", "state: todo\npriority: high\ntags: [frontend]\ndue: 2026-12-01\nestimate: 3\n"
                                   "flagged: true\ndepends: [T-0002]\nupdated: 2026-12-01T00:00:00Z\n"));
    dir.write("tasks/官网改版/T-0002.md",
              test::task("T-0002", "state: doing\npriority: medium\ntags: [frontend, auth]\nestimate: 1.5\n"
                                   "flagged: false\nupdated: 2026-12-03T00:00:00Z\n"));
    dir.write("tasks/官网改版/T-0003.md",
              test::task("T-0003", "state: todo\npriority: low\nupdated: 2026-12-02T00:00:00Z\n"));
    dir.write("tasks/T-0004.md",
              test::task("T-0004", "state: done\npriority: urgent\ntags: [auth]\ndue: 2026-11-01\nestimate: 10\n"
                                   "updated: 2026-12-04T00:00:00Z\n"));
    dir.write("tasks/T-0005.md",
              test::task("T-0005", "priority: medium\ntags: [\xE5\x90\x8E\xE7\xAB\xAF]\nupdated: 2026-12-05T00:00:00Z\n"));
}

std::vector<std::string> run(Library& library, Query query) {
    query.scope = Scope::collection("tasks");
    query.pageSize = 100;
    std::vector<std::string> out;
    for (const auto& doc : test::query(library, query, true).items) out.push_back(doc->id);
    return out;
}

Query withSort(const char* field, bool descending) {
    Query query;
    query.sort.push_back(SortKey{field, descending});
    return query;
}

Query withCondition(Condition::Op op, const char* field, const char* value) {
    Query query;
    Condition condition;
    condition.op = op;
    condition.field = field;
    condition.values.push_back(value);
    query.conditions.push_back(std::move(condition));
    return query;
}

std::size_t facetCount(const std::vector<FacetValue>& values, const char* value) {
    for (const FacetValue& entry : values) {
        if (entry.value == value) return entry.count;
    }
    return 999;
}

const FieldFacet* facetOf(const Facets& facets, const char* field) {
    for (const FieldFacet& facet : facets.fields) {
        if (facet.field == field) return &facet;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("queries list a collection in id order") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    Query all;
    all.scope = Scope::collection("tasks");
    const Page<std::shared_ptr<const DocSummary>> page = test::query(library, all, true);
    CHECK(page.total == 5);
    CHECK(page.page == 1);
    CHECK(page.pageSize == 50);  // 默认每页 50 条
    CHECK((run(library, Query{}) == std::vector<std::string>{"T-0001", "T-0002", "T-0003", "T-0004", "T-0005"}));
}

TEST_CASE("filters narrow the list and combine with AND") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    // 关键字匹配标题和编号，不分 ASCII 的大小写。
    Query keyword;
    keyword.keyword = "t-0003";
    CHECK((run(library, keyword) == std::vector<std::string>{"T-0003"}));
    keyword.keyword = "\xE4\xBB\xBB\xE5\x8A\xA1";  // 任务：每篇的标题里都有
    CHECK(run(library, keyword).size() == 5);
    keyword.keyword = "nothing";
    CHECK(run(library, keyword).empty());

    // 多个标签要同时满足。
    Query tags;
    tags.tags.push_back("frontend");
    CHECK((run(library, tags) == std::vector<std::string>{"T-0001", "T-0002"}));
    tags.tags.push_back("auth");
    CHECK((run(library, tags) == std::vector<std::string>{"T-0002"}));
    tags.tags.push_back("\xE5\x90\x8E\xE7\xAB\xAF");
    CHECK(run(library, tags).empty());

    // 枚举多选：同一个条件里放几个取值，是“其中之一”；含“未设置”。
    Query states;
    states.conditions.push_back(Condition{Condition::Op::In, "state", {"todo", "doing"}, {}, {}});
    CHECK((run(library, states) == std::vector<std::string>{"T-0001", "T-0002", "T-0003"}));
    CHECK((run(library, withCondition(Condition::Op::Unset, "state", "")) == std::vector<std::string>{"T-0005"}));

    // 日期和数字的闭区间。
    Query dates;
    dates.conditions.push_back(Condition{Condition::Op::Range, "due", {}, "2026-12-01", ""});
    CHECK((run(library, dates) == std::vector<std::string>{"T-0001"}));
    dates.conditions[0].from.clear();
    dates.conditions[0].to = "2026-12-01";
    CHECK((run(library, dates) == std::vector<std::string>{"T-0001", "T-0004"}));
    Query numbers;
    numbers.conditions.push_back(Condition{Condition::Op::Range, "estimate", {}, "2", ""});
    CHECK((run(library, numbers) == std::vector<std::string>{"T-0001", "T-0004"}));
    // 两头都给时按数值比先后：9 到 10 是正的，按字符串比会把它判成颠倒。
    numbers.conditions[0].from = "9";
    numbers.conditions[0].to = "10";
    CHECK((run(library, numbers) == std::vector<std::string>{"T-0004"}));
    numbers.conditions[0].from = "1.5";
    numbers.conditions[0].to = "3";
    CHECK((run(library, numbers) == std::vector<std::string>{"T-0001", "T-0002"}));

    // 列表字段用“含有”。
    CHECK((run(library, withCondition(Condition::Op::Contains, "depends", "T-0002")) ==
           std::vector<std::string>{"T-0001"}));

    // 子文件夹。
    Query folder;
    folder.folder = "\xE5\xAE\x98\xE7\xBD\x91\xE6\x94\xB9\xE7\x89\x88";  // 官网改版
    CHECK((run(library, folder) == std::vector<std::string>{"T-0002", "T-0003"}));

    // 条件之间是“同时满足”。
    Query both = withCondition(Condition::Op::In, "state", "todo");
    both.tags.push_back("frontend");
    CHECK((run(library, both) == std::vector<std::string>{"T-0001"}));
}

TEST_CASE("sorting is done by the engine with id as the stable secondary key") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    CHECK((run(library, withSort("updated", true)) ==
           std::vector<std::string>{"T-0005", "T-0004", "T-0002", "T-0003", "T-0001"}));

    // 枚举按取值表里的顺序；同值按 id 升序，和升降无关。
    CHECK((run(library, withSort("priority", false)) ==
           std::vector<std::string>{"T-0003", "T-0002", "T-0005", "T-0001", "T-0004"}));
    CHECK((run(library, withSort("priority", true)) ==
           std::vector<std::string>{"T-0004", "T-0001", "T-0002", "T-0005", "T-0003"}));

    // 缺值的行排在最后，降序时也是。
    CHECK((run(library, withSort("due", false)) ==
           std::vector<std::string>{"T-0004", "T-0001", "T-0002", "T-0003", "T-0005"}));
    CHECK((run(library, withSort("due", true)) ==
           std::vector<std::string>{"T-0001", "T-0004", "T-0002", "T-0003", "T-0005"}));
    CHECK((run(library, withSort("estimate", false)) ==
           std::vector<std::string>{"T-0002", "T-0001", "T-0004", "T-0003", "T-0005"}));
    // 布尔：false 在前。
    CHECK((run(library, withSort("flagged", false)) ==
           std::vector<std::string>{"T-0002", "T-0001", "T-0003", "T-0004", "T-0005"}));
}

TEST_CASE("ids are compared by their numeric part, not as strings") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    for (const char* id : {"T-10000", "T-0002", "T-9999", "T-00010"}) {
        dir.write(std::string("tasks/") + id + ".md", test::task(id));
    }
    Library library(dir.path);
    CHECK((run(library, Query{}) == std::vector<std::string>{"T-0002", "T-00010", "T-9999", "T-10000"}));
}

TEST_CASE("pages are cut after sorting") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    Query query;
    query.scope = Scope::collection("tasks");
    query.pageSize = 2;
    for (int page = 1; page <= 2; ++page) {
        query.page = page;
        const auto result = test::query(library, query, true);
        CHECK(result.total == 5);
        CHECK(result.page == page);
        REQUIRE(result.items.size() == 2);
    }
    // 最后一页只有剩下的那一条。
    query.page = 3;
    CHECK(test::query(library, query, true).items.size() == 1);
    query.page = 4;
    CHECK(test::query(library, query, true).items.empty());

    query.pageSize = 4;
    query.page = 2;
    CHECK(test::query(library, query, true).items.size() == 1);
}

TEST_CASE("facets count each dimension without that dimension's own filter") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);
    const char* kBackend = "\xE5\x90\x8E\xE7\xAB\xAF";  // 后端

    Query all;
    all.scope = Scope::collection("tasks");
    const Facets plain = test::facets(library, all, true);
    CHECK(plain.total == 5);
    REQUIRE(plain.tags.size() == 3);  // 按码位排序
    CHECK(plain.tags[0].value == "auth");
    CHECK(plain.tags[2].value == kBackend);
    REQUIRE(plain.fields.size() == 4);  // state、priority、assignee、parent
    CHECK(plain.fields[0].field == "state");
    CHECK(plain.fields[0].values.size() == 3);
    CHECK(facetCount(plain.fields[0].values, "todo") == 2);
    CHECK(facetCount(plain.fields[0].values, "doing") == 1);
    CHECK(plain.fields[0].unset == 1);
    CHECK(plain.fields[1].field == "priority");
    CHECK(facetCount(plain.fields[1].values, "medium") == 2);
    // 这五篇都没写负责人和父任务：两项照样在，取值是空的，未设置是 5。
    CHECK(plain.fields[2].field == "assignee");
    CHECK(plain.fields[2].values.empty());
    CHECK(plain.fields[2].unset == 5);
    CHECK(plain.fields[3].field == "parent");
    CHECK(plain.fields[3].values.empty());
    CHECK(plain.fields[3].unset == 5);

    // 选中 todo 之后，state 自己的计数不变；别的维度按筛选后的范围算。
    Query todo = withCondition(Condition::Op::In, "state", "todo");
    todo.scope = Scope::collection("tasks");
    const Facets byState = test::facets(library, todo, true);
    CHECK(byState.total == 2);
    CHECK(facetCount(byState.fields[0].values, "todo") == 2);
    CHECK(facetCount(byState.fields[0].values, "done") == 1);
    CHECK(facetCount(byState.fields[1].values, "high") == 1);
    CHECK(byState.tags.size() == 1);  // 只有 frontend

    // 选中一个标签之后，其他标签的计数不会全变成 0。
    Query tag;
    tag.scope = Scope::collection("tasks");
    tag.tags.push_back("frontend");
    const Facets byTag = test::facets(library, tag, true);
    CHECK(byTag.total == 2);
    CHECK(facetCount(byTag.tags, "frontend") == 2);
    CHECK(facetCount(byTag.tags, "auth") == 2);
    CHECK(facetCount(byTag.tags, kBackend) == 1);
    CHECK(facetCount(byTag.fields[0].values, "todo") == 1);
    CHECK(facetCount(byTag.fields[0].values, "doing") == 1);
}

TEST_CASE("string and single reference fields count their values for the filter bar") {
    test::TempDir dir;
    writeDocs(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\nassignee: alice\nparent: T-0002\n"));
    dir.write("tasks/官网改版/T-0002.md", test::task("T-0002", "state: doing\nassignee: alice\nparent: T-0001\n"));
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: todo\nassignee: bob\n"));
    Library library(dir.path);

    Query all;
    all.scope = Scope::collection("tasks");
    const Facets plain = test::facets(library, all, true);
    // 取值按码位排序，只列出现过的；没写这个键的算未设置。
    const FieldFacet* assignee = facetOf(plain, "assignee");
    REQUIRE(assignee != nullptr);
    REQUIRE(assignee->values.size() == 2);
    CHECK(assignee->values[0].value == "alice");
    CHECK(assignee->values[0].count == 2);
    CHECK(assignee->values[1].value == "bob");
    CHECK(assignee->values[1].count == 1);
    CHECK(assignee->unset == 2);

    const FieldFacet* parent = facetOf(plain, "parent");
    REQUIRE(parent != nullptr);
    REQUIRE(parent->values.size() == 2);
    CHECK(facetCount(parent->values, "T-0001") == 1);
    CHECK(facetCount(parent->values, "T-0002") == 1);
    CHECK(parent->unset == 3);

    // 和别的维度一样：选中一个负责人之后，它自己的计数不变，别的维度按筛选后的范围算。
    Query alice = withCondition(Condition::Op::In, "assignee", "alice");
    alice.scope = Scope::collection("tasks");
    const Facets byAssignee = test::facets(library, alice, true);
    CHECK(byAssignee.total == 2);
    CHECK(facetCount(facetOf(byAssignee, "assignee")->values, "bob") == 1);
    CHECK(facetOf(byAssignee, "parent")->unset == 0);
}

TEST_CASE("a strings field counts each of its values and filters by any of them") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/task.yaml",
              "fields:\n"
              "  title:\n"
              "    type: string\n"
              "    required: true\n"
              "  assignee:\n"
              "    type: strings\n"
              "  depends:\n"
              "    type: refs\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "assignee: [alice, bob]\n"));
    // 老库里负责人是单个字符串：字段改成 strings 之后，这样的文件照样合法。
    dir.write("tasks/T-0002.md", test::task("T-0002", "assignee: alice\n"));
    dir.write("tasks/T-0003.md", test::task("T-0003", "assignee: [carol, alice, alice]\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", "assignee: []\n"));
    dir.write("tasks/T-0005.md", test::task("T-0005", ""));
    dir.write("tasks/T-0006.md", test::task("T-0006", "assignee: [alice, '']\n"));
    Library library(dir.path);

    // 单个值、列表、空列表都合法，里面有空项的不合法。
    for (const char* id : {"T-0001", "T-0002", "T-0003", "T-0004", "T-0005"}) {
        INFO(id);
        CHECK_FALSE(library.document(id, true)->hasErrors());
    }
    CHECK(library.document("T-0006", true)->hasErrors());

    Query all;
    all.scope = Scope::collection("tasks");
    const Facets facets = test::facets(library, all, true);
    const FieldFacet* facet = facetOf(facets, "assignee");
    REQUIRE(facet != nullptr);
    // 每一项各算一篇：一篇多人的任务，在每个人的计数里都有。同一篇里重复写的只算一次。
    REQUIRE(facet->values.size() == 3);
    CHECK(facet->values[0].value == "alice");
    CHECK(facet->values[0].count == 3);
    CHECK(facet->values[1].value == "bob");
    CHECK(facet->values[1].count == 1);
    CHECK(facet->values[2].value == "carol");
    CHECK(facet->values[2].count == 1);
    // 没写这个键的和写了空列表的都算未设置；值不合法的那篇两边都不算。
    CHECK(facet->unset == 2);

    const auto ids = [&](Condition::Op op, std::vector<std::string> values) {
        Query query;
        query.conditions.push_back(Condition{op, "assignee", std::move(values), {}, {}});
        return run(library, query);
    };
    using Ids = std::vector<std::string>;
    // “其中之一”：一篇多人的任务，选谁都算命中。
    CHECK((ids(Condition::Op::In, {"alice"}) == Ids{"T-0001", "T-0002", "T-0003"}));
    CHECK((ids(Condition::Op::In, {"bob", "carol"}) == Ids{"T-0001", "T-0003"}));
    // “含有”：列出来的人都要在。别的列表字段只有这一种，refs 仍然不认“其中之一”。
    CHECK((ids(Condition::Op::Contains, {"alice"}) == Ids{"T-0001", "T-0002", "T-0003"}));
    CHECK((ids(Condition::Op::Contains, {"alice", "bob"}) == Ids{"T-0001"}));
    CHECK((ids(Condition::Op::Unset, {}) == Ids{"T-0004", "T-0005"}));

    // 列表字段不能排序，也没有区间。
    const auto rejected = [&](Query query) {
        query.scope = Scope::collection("tasks");
        try {
            test::query(library, query, false);
            return false;
        } catch (const tickink::Error& e) {
            return e.code == errors::kBadRequest;
        }
    };
    CHECK(rejected(withSort("assignee", false)));
    CHECK(rejected(withCondition(Condition::Op::Range, "assignee", "x")));
    CHECK(rejected(withCondition(Condition::Op::In, "depends", "T-0001")));
}

TEST_CASE("a strings field with too many distinct values stays out of facets") {
    // 每篇一个人名，再加一个大家共有的：取值的种数比篇数多一。
    const auto writeMany = [](const test::TempDir& dir, int count) {
        test::makeTaskLibrary(dir);
        dir.write("types/task.yaml",
                  "fields:\n"
                  "  title: { type: string, required: true }\n"
                  "  assignee: { type: strings }\n");
        for (int i = 1; i <= count; ++i) {
            const std::string digits = std::to_string(i);
            const std::string id = "T-" + std::string(4 - digits.size(), '0') + digits;
            dir.write("tasks/" + id + ".md", test::task(id, "assignee: [person" + digits + ", shared]\n"));
        }
    };

    Query all;
    all.scope = Scope::collection("tasks");

    // 正好到上限：在，共有的那个人算在里面。
    test::TempDir exact;
    writeMany(exact, 99);
    Library atLimit(exact.path);
    const Facets keptFacets = test::facets(atLimit, all, true);
    const FieldFacet* kept = facetOf(keptFacets, "assignee");
    REQUIRE(kept != nullptr);
    CHECK(kept->values.size() == 100);
    CHECK(facetCount(kept->values, "shared") == 99);

    // 一超过上限就不出这一项。
    test::TempDir over;
    writeMany(over, 100);
    Library pastLimit(over.path);
    CHECK(facetOf(test::facets(pastLimit, all, true), "assignee") == nullptr);
}

TEST_CASE("fields with too many distinct values and the title stay out of facets") {
    const auto writeMany = [](const test::TempDir& dir, int count) {
        test::makeTaskLibrary(dir);
        for (int i = 1; i <= count; ++i) {
            const std::string digits = std::to_string(i);
            const std::string id = "T-" + std::string(4 - digits.size(), '0') + digits;
            dir.write("tasks/" + id + ".md", test::task(id, "assignee: person" + digits + "\nparent: X-" + digits + "\n"));
        }
    };

    Query all;
    all.scope = Scope::collection("tasks");

    // 正好到上限：两项都在。标题从来都不聚合，哪怕只有 100 篇。
    test::TempDir exact;
    writeMany(exact, 100);
    Library atLimit(exact.path);
    const Facets kept = test::facets(atLimit, all, true);
    CHECK(facetOf(kept, "assignee")->values.size() == 100);
    CHECK(facetOf(kept, "parent")->values.size() == 100);
    CHECK(facetOf(kept, "title") == nullptr);

    // 一超过上限就不出这一项，别的字段照常。
    test::TempDir over;
    writeMany(over, 201);
    Library pastLimit(over.path);
    const Facets dropped = test::facets(pastLimit, all, true);
    CHECK(facetOf(dropped, "assignee") == nullptr);
    CHECK(facetOf(dropped, "parent") == nullptr);
    CHECK(facetOf(dropped, "state") != nullptr);
}

TEST_CASE("queries that do not fit the type are rejected") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    const auto rejects = [&](Query query) {
        if (query.scope.kind == Scope::Kind::All) query.scope = Scope::collection("tasks");
        try {
            test::query(library, query, false);
            return false;
        } catch (const tickink::Error& e) {
            return e.code == errors::kBadRequest;
        }
    };
    Query query;
    query.scope = Scope::collection("tasks");
    CHECK(rejects(withCondition(Condition::Op::In, "nope", "x")));
    CHECK(rejects(withCondition(Condition::Op::Range, "assignee", "x")));  // 字符串没有区间
    CHECK(rejects(withCondition(Condition::Op::In, "depends", "T-0002")));  // 列表字段要用“含有”
    CHECK(rejects(withCondition(Condition::Op::Contains, "state", "todo")));
    CHECK(rejects(withSort("tags", false)));   // 列表字段不能排序
    CHECK(rejects(withSort("nope", false)));
    CHECK(rejects(withSort("folder", false)) == false);  // 系统列可以排序
    // 数字区间两头颠倒，或者有一头不是数字（只给一头时也一样）。日期是定长写法，两头颠倒同样不收。
    Query reversed;
    reversed.conditions.push_back(Condition{Condition::Op::Range, "estimate", {}, "100", "99.5"});
    CHECK(rejects(reversed));
    reversed.conditions[0].to = "ten";
    CHECK(rejects(reversed));
    reversed.conditions[0].from.clear();
    CHECK(rejects(reversed));
    reversed.conditions[0].to.clear();
    reversed.conditions[0].from = "ten";
    CHECK(rejects(reversed));
    reversed.conditions[0].field = "due";
    reversed.conditions[0].from = "2026-12-31";
    reversed.conditions[0].to = "2026-12-01";
    CHECK(rejects(reversed));
    query.page = 0;
    CHECK(rejects(query));
    query.page = 1;
    query.pageSize = 0;
    CHECK(rejects(query));

    try {
        Query missing;
        missing.scope = Scope::collection("nope");
        test::query(library, missing, false);
        FAIL("a missing collection must not be queried");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kCollectionNotFound);
    }
}

TEST_CASE("boolean sorting accepts every spelling the validator accepts") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "flagged: true\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "flagged: FALSE\n"));
    dir.write("tasks/T-0003.md", test::task("T-0003", "flagged: TRUE\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", ""));
    Library library(dir.path);

    CHECK((run(library, withSort("flagged", false)) ==
           std::vector<std::string>{"T-0002", "T-0001", "T-0003", "T-0004"}));
    CHECK((run(library, withSort("flagged", true)) ==
           std::vector<std::string>{"T-0001", "T-0003", "T-0002", "T-0004"}));
}

TEST_CASE("unset.folder matches the documents at the collection root") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    // T-0002、T-0003 在子文件夹里。
    CHECK((run(library, withCondition(Condition::Op::Unset, "folder", "")) ==
           std::vector<std::string>{"T-0001", "T-0004", "T-0005"}));
    // id 每篇都有，没有“未设置”的。
    CHECK(run(library, withCondition(Condition::Op::Unset, "id", "")).empty());
}

TEST_CASE("other on an enum field is the catch-all next to the value lanes") {
    test::TempDir dir;
    writeDocs(dir);
    // 一篇的取值不在取值表里，一篇把枚举写成了列表：都不是取值表里的一个值。
    dir.write("tasks/T-0006.md", test::task("T-0006", "state: blocked\npriority: medium\n"));
    dir.write("tasks/T-0007.md", test::task("T-0007", "state: [todo]\n"));
    Library library(dir.path);

    // T-0005 没有状态。取值表里有取值的都不在其中。
    CHECK((run(library, withCondition(Condition::Op::Other, "state", "")) ==
           std::vector<std::string>{"T-0005", "T-0006", "T-0007"}));

    // 每个取值一栏，再加上“其他”，合起来正好把文档分完，也没有重复。
    std::size_t covered = 0;
    for (const char* value : {"todo", "doing", "done"}) {
        covered += run(library, withCondition(Condition::Op::In, "state", value)).size();
    }
    covered += run(library, withCondition(Condition::Op::Other, "state", "")).size();
    CHECK(covered == 7);

    // 和别的条件是“同时满足”。
    Query narrowed = withCondition(Condition::Op::Other, "state", "");
    narrowed.conditions.push_back(Condition{Condition::Op::In, "priority", {"medium"}, {}, {}});
    CHECK((run(library, narrowed) == std::vector<std::string>{"T-0005", "T-0006"}));

    // 只对枚举字段成立：别的字段和系统列没有取值表可对。
    const auto rejects = [&](Query query) {
        query.scope = Scope::collection("tasks");
        try {
            test::query(library, query, false);
            return false;
        } catch (const tickink::Error& e) {
            return e.code == errors::kBadRequest;
        }
    };
    CHECK(rejects(withCondition(Condition::Op::Other, "title", "")));
    CHECK(rejects(withCondition(Condition::Op::Other, "tags", "")));
    CHECK(rejects(withCondition(Condition::Op::Other, "folder", "")));
    CHECK(rejects(withCondition(Condition::Op::Other, "priority", "")) == false);  // 另一个枚举字段可以
}

// unset 只看这一篇自己的键在不在。作废、“无来源”是界面在投影上算的语义，引擎不认：按判断的筛选由界面算成编号集走 ids。
TEST_CASE("unset is a plain structural condition: an empty field counts whatever the document's state, a broken reference does not") {
    test::TempDir dir;
    // done、dropped、trace 是界面解释的声明：引擎原样透传，不报问题。
    dir.write("types/task.yaml",
              "semantics: trace/v1\n"
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, doing, done], done: [done], dropped: [doing] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("tasks/collection.yaml",
              "type: task\nidPrefix: T\nviews:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n"
              "    columns: [id, title]\n");
    // 界面上作废的（state: doing）T-0001 指向 T-0002、T-0003 依赖没写；T-0005 的依赖指向找不到的编号。
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: doing\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: todo\n"));
    dir.write("tasks/T-0003.md", test::task("T-0003", "state: doing\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", "state: todo\ndepends: []\n"));
    dir.write("tasks/T-0005.md", test::task("T-0005", "state: todo\ndepends: [T-0099]\n"));
    Library library(dir.path);
    CHECK(library.type("task", true)->issues.empty());

    // 依赖没写的是 T-0002、T-0003、T-0004（空列表等于没有取值）：作废不作废引擎不认，T-0003 照样命中。
    Query unset = withCondition(Condition::Op::Unset, "depends", "");
    CHECK((run(library, unset) == std::vector<std::string>{"T-0002", "T-0003", "T-0004"}));

    // 写了断链编号的 T-0005 是写了值：不是没设置。断链是它自己的警告，照常挂在文档上。
    const auto broken = library.document("T-0005", true);
    REQUIRE(broken->issues.size() == 1);
    CHECK(broken->issues[0].code == issue_code::kDocRefNotFound);
    CHECK(run(library, withCondition(Condition::Op::In, "state", "todo")).size() == 3);

    // 和别的条件是“同时满足”；聚合也认它。
    Query narrowed = unset;
    narrowed.conditions.push_back(Condition{Condition::Op::In, "state", {"todo"}, {}, {}});
    CHECK((run(library, narrowed) == std::vector<std::string>{"T-0002", "T-0004"}));
    unset.scope = Scope::collection("tasks");
    const Facets facets = test::facets(library, unset, true);
    CHECK(facets.total == 3);
    const FieldFacet* state = facetOf(facets, "state");
    REQUIRE(state != nullptr);
    CHECK(facetCount(state->values, "todo") == 2);
    CHECK(facetCount(state->values, "doing") == 1);
}

TEST_CASE("hasIssues and an explicit id set narrow the list and the facets") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // T-0001 干干净净；T-0002 只有一个警告（引用指向不存在的编号）；T-0003 有错误（必填的标题没写）。
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\ndepends: [T-0099]\n"));
    dir.write("tasks/T-0003.md", "---\ntype: task\nstate: todo\n---\n");
    Library library(dir.path);

    CHECK(library.document("T-0001", true)->issues.empty());
    REQUIRE(library.document("T-0002", true)->issues.size() == 1);
    CHECK_FALSE(library.document("T-0002", true)->hasErrors());
    CHECK(library.document("T-0003", true)->hasErrors());

    // 错误和警告都算。
    Query issues;
    issues.scope = Scope::collection("tasks");
    issues.hasIssues = true;
    CHECK((run(library, issues) == std::vector<std::string>{"T-0002", "T-0003"}));

    // 和字段条件正常取交集。
    Query todoWithIssues = issues;
    todoWithIssues.conditions.push_back(Condition{Condition::Op::In, "state", {"todo"}, {}, {}});
    CHECK((run(library, todoWithIssues) == std::vector<std::string>{"T-0003"}));

    // 分页照旧。
    issues.page = 2;
    issues.pageSize = 1;
    const Page<std::shared_ptr<const DocSummary>> page = test::query(library, issues, true);
    CHECK(page.total == 2);
    REQUIRE(page.items.size() == 1);
    CHECK(page.items[0]->id == "T-0003");

    // 聚合只在有问题的那些里算。
    const Facets withIssues = test::facets(library, issues, true);
    CHECK(withIssues.total == 2);
    const FieldFacet* state = facetOf(withIssues, "state");
    REQUIRE(state != nullptr);
    CHECK(facetCount(state->values, "todo") == 1);
    CHECK(facetCount(state->values, "doing") == 1);
    CHECK(facetCount(state->values, "done") == 0);

    // 编号集的三态：没带键不过滤；带了空集一篇都不命中，聚合也全是 0；带了非空的只命中集合里的。
    CHECK(run(library, Query{}).size() == 3);
    Query emptyIds;
    emptyIds.scope = Scope::collection("tasks");
    emptyIds.ids = std::vector<DocId>{};
    CHECK(run(library, emptyIds).empty());
    CHECK(test::facets(library, emptyIds, true).total == 0);

    Query someIds;
    someIds.scope = Scope::collection("tasks");
    someIds.ids = std::vector<DocId>{"T-0001", "T-0003", "T-0099"};
    CHECK((run(library, someIds) == std::vector<std::string>{"T-0001", "T-0003"}));

    // 和字段条件也是交集：交集本来就可能是空，空集不是“不过滤”。
    Query narrowed = someIds;
    narrowed.conditions.push_back(Condition{Condition::Op::In, "state", {"doing"}, {}, {}});
    CHECK(run(library, narrowed).empty());

    // 和 hasIssues 也是交集。
    Query both = someIds;
    both.hasIssues = true;
    CHECK((run(library, both) == std::vector<std::string>{"T-0003"}));

    // 分页照旧。
    Query paged;
    paged.scope = Scope::collection("tasks");
    paged.ids = std::vector<DocId>{"T-0003", "T-0001", "T-0002"};
    paged.pageSize = 1;
    paged.page = 2;
    const Page<std::shared_ptr<const DocSummary>> secondPage = test::query(library, paged, true);
    CHECK(secondPage.total == 3);
    REQUIRE(secondPage.items.size() == 1);
    CHECK(secondPage.items[0]->id == "T-0002");

    // 聚合同样只在集合里算。
    const Facets byIds = test::facets(library, someIds, true);
    CHECK(byIds.total == 2);
    const FieldFacet* byIdsState = facetOf(byIds, "state");
    REQUIRE(byIdsState != nullptr);
    CHECK(facetCount(byIdsState->values, "todo") == 2);
    CHECK(facetCount(byIdsState->values, "doing") == 0);
}

TEST_CASE("sorting by a reference column orders numbers by value and puts the rest after them") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "parent: T-10\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "parent: T-9\n"));
    dir.write("tasks/T-0003.md", test::task("T-0003", "parent: ~tasks/T-0002.md\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", "parent: nonsense\n"));
    dir.write("tasks/T-0005.md", test::task("T-0005"));
    dir.write("tasks/T-0006.md", test::task("T-0006", "parent: P-1\n"));
    Library library(dir.path);
    // 编号在前：先按前缀，再按序号数值（T-9 在 T-10 前）；不是编号的按码位排在后面；没值的最后。
    CHECK((run(library, withSort("parent", false)) ==
           std::vector<std::string>{"T-0006", "T-0002", "T-0001", "T-0004", "T-0003", "T-0005"}));
    // 降序只翻有值的那些，没值的照样在最后。
    CHECK((run(library, withSort("parent", true)) ==
           std::vector<std::string>{"T-0003", "T-0004", "T-0001", "T-0002", "T-0006", "T-0005"}));
}

TEST_CASE("a list without sort keys pages through the matches in id order, also after a save swaps a document in") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    // 每页两篇，翻到空页或者凑够 total 为止，拼出全部命中的顺序。
    const auto pages = [&](Library& lib, Query query) {
        std::vector<std::string> out;
        for (int page = 1;; ++page) {
            query.scope = Scope::collection("tasks");
            query.page = page;
            query.pageSize = 2;
            const auto result = test::query(lib, query, false);
            for (const auto& doc : result.items) out.push_back(doc->id);
            if (result.items.empty() || out.size() >= result.total) break;
        }
        return out;
    };
    // 不排序按快照顺序取页，就是 id 升序，和显式按 id 排的一样；翻页拼起来不重复、不漏。
    const std::vector<std::string> every{"T-0001", "T-0002", "T-0003", "T-0004", "T-0005"};
    CHECK(pages(library, Query{}) == every);
    CHECK(pages(library, withSort("id", false)) == every);
    // 带筛选的命中按同一个顺序（T-0002 在子文件夹里，顺序只看编号）。
    CHECK((pages(library, withCondition(Condition::Op::In, "state", "todo")) ==
           std::vector<std::string>{"T-0001", "T-0003"}));
    CHECK((pages(library, withCondition(Condition::Op::In, "priority", "medium")) ==
           std::vector<std::string>{"T-0002", "T-0005"}));

    // 保存换入一篇之后还是这一串：换入只换内容，不动位置。
    Library::DocEdit edit;
    edit.hasFields = true;
    edit.fields = {{"state", FieldValue::makeString("done")}};
    library.patch("T-0003", edit, library.document("T-0003", false)->rev);
    CHECK(pages(library, Query{}) == every);
    CHECK((pages(library, withCondition(Condition::Op::In, "state", "done")) ==
           std::vector<std::string>{"T-0003", "T-0004"}));
}

TEST_CASE("facets with several conditions at once still leave each dimension's own conditions out") {
    test::TempDir dir;
    writeDocs(dir);
    dir.write("tasks/T-0001.md",
              test::task("T-0001", "state: todo\npriority: high\ntags: [frontend]\nassignee: alice\n"));
    dir.write("tasks/官网改版/T-0002.md",
              test::task("T-0002", "state: doing\npriority: medium\ntags: [frontend, auth]\nassignee: alice\n"));
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: todo\npriority: low\nassignee: bob\n"));
    Library library(dir.path);

    Query query;
    query.scope = Scope::collection("tasks");
    query.tags.push_back("frontend");
    query.conditions.push_back(Condition{Condition::Op::In, "state", {"todo", "doing"}, {}, {}});
    query.conditions.push_back(Condition{Condition::Op::In, "priority", {"high", "medium"}, {}, {}});
    query.conditions.push_back(Condition{Condition::Op::In, "assignee", {"alice"}, {}, {}});
    const Facets facets = test::facets(library, query, true);
    REQUIRE(facetOf(facets, "state") != nullptr);
    REQUIRE(facetOf(facets, "priority") != nullptr);
    REQUIRE(facetOf(facets, "assignee") != nullptr);
    CHECK(facets.total == 2);
    // 每个维度只去掉自己那一条，其余三条照算。
    CHECK(facetCount(facetOf(facets, "state")->values, "todo") == 1);
    CHECK(facetCount(facetOf(facets, "state")->values, "doing") == 1);
    CHECK(facetCount(facetOf(facets, "state")->values, "done") == 0);
    CHECK(facetCount(facetOf(facets, "priority")->values, "high") == 1);
    CHECK(facetCount(facetOf(facets, "priority")->values, "medium") == 1);
    CHECK(facetCount(facetOf(facets, "priority")->values, "low") == 0);
    CHECK(facetCount(facetOf(facets, "assignee")->values, "alice") == 2);
    CHECK(facetOf(facets, "assignee")->unset == 0);
    // 标签维度去掉的是标签条件，字段条件都还在：T-0002 的 auth 也数到。
    CHECK(facetCount(facets.tags, "frontend") == 2);
    CHECK(facetCount(facets.tags, "auth") == 1);
}

TEST_CASE("facets keep counting each dimension when the conditions do not fit in one mask word") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    // 七十条落在同一个字段上的条件，再加一条别的字段的：位掩码要用两个字才放得下。
    Query query;
    query.scope = Scope::collection("tasks");
    for (int i = 0; i < 70; ++i) query.conditions.push_back(Condition{Condition::Op::In, "state", {"todo"}, {}, {}});
    query.conditions.push_back(Condition{Condition::Op::In, "priority", {"high"}, {}, {}});
    const Facets facets = test::facets(library, query, true);
    REQUIRE(facetOf(facets, "state") != nullptr);
    REQUIRE(facetOf(facets, "priority") != nullptr);
    CHECK(facets.total == 1);
    // state 那一维只去掉自己的七十条，priority 的那条照算：只剩 T-0001。
    CHECK(facetCount(facetOf(facets, "state")->values, "todo") == 1);
    // priority 那一维去掉自己那一条，state 的七十条照算：两篇 todo 一高一低。
    CHECK(facetCount(facetOf(facets, "priority")->values, "high") == 1);
    CHECK(facetCount(facetOf(facets, "priority")->values, "medium") == 0);
    CHECK(facetCount(facetOf(facets, "priority")->values, "low") == 1);
}
