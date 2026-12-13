#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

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
    query.collection = "tasks";
    query.pageSize = 100;
    std::vector<std::string> out;
    for (const auto& doc : library.query(query, true).items) out.push_back(doc->id);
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

}  // namespace

TEST_CASE("queries list a collection in id order") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    Query all;
    all.collection = "tasks";
    const Page<std::shared_ptr<const DocumentData>> page = library.query(all, true);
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
    query.collection = "tasks";
    query.pageSize = 2;
    for (int page = 1; page <= 2; ++page) {
        query.page = page;
        const auto result = library.query(query, true);
        CHECK(result.total == 5);
        CHECK(result.page == page);
        REQUIRE(result.items.size() == 2);
    }
    // 最后一页只有剩下的那一条。
    query.page = 3;
    CHECK(library.query(query, true).items.size() == 1);
    query.page = 4;
    CHECK(library.query(query, true).items.empty());

    query.pageSize = 4;
    query.page = 2;
    CHECK(library.query(query, true).items.size() == 1);
}

TEST_CASE("facets count each dimension without that dimension's own filter") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);
    const char* kBackend = "\xE5\x90\x8E\xE7\xAB\xAF";  // 后端

    Query all;
    all.collection = "tasks";
    const Facets plain = library.facets(all, true);
    CHECK(plain.total == 5);
    REQUIRE(plain.tags.size() == 3);  // 按码位排序
    CHECK(plain.tags[0].value == "auth");
    CHECK(plain.tags[2].value == kBackend);
    REQUIRE(plain.fields.size() == 2);  // state 和 priority 都是 enum
    CHECK(plain.fields[0].field == "state");
    CHECK(plain.fields[0].values.size() == 3);
    CHECK(facetCount(plain.fields[0].values, "todo") == 2);
    CHECK(facetCount(plain.fields[0].values, "doing") == 1);
    CHECK(plain.fields[0].unset == 1);
    CHECK(plain.fields[1].field == "priority");
    CHECK(facetCount(plain.fields[1].values, "medium") == 2);

    // 选中 todo 之后，state 自己的计数不变；别的维度按筛选后的范围算。
    Query todo = withCondition(Condition::Op::In, "state", "todo");
    todo.collection = "tasks";
    const Facets byState = library.facets(todo, true);
    CHECK(byState.total == 2);
    CHECK(facetCount(byState.fields[0].values, "todo") == 2);
    CHECK(facetCount(byState.fields[0].values, "done") == 1);
    CHECK(facetCount(byState.fields[1].values, "high") == 1);
    CHECK(byState.tags.size() == 1);  // 只有 frontend

    // 选中一个标签之后，其他标签的计数不会全变成 0。
    Query tag;
    tag.collection = "tasks";
    tag.tags.push_back("frontend");
    const Facets byTag = library.facets(tag, true);
    CHECK(byTag.total == 2);
    CHECK(facetCount(byTag.tags, "frontend") == 2);
    CHECK(facetCount(byTag.tags, "auth") == 2);
    CHECK(facetCount(byTag.tags, kBackend) == 1);
    CHECK(facetCount(byTag.fields[0].values, "todo") == 1);
    CHECK(facetCount(byTag.fields[0].values, "doing") == 1);
}

TEST_CASE("queries that do not fit the type are rejected") {
    test::TempDir dir;
    writeDocs(dir);
    Library library(dir.path);

    const auto rejects = [&](Query query) {
        if (query.collection.empty()) query.collection = "tasks";
        try {
            library.query(query, false);
            return false;
        } catch (const tickink::Error& e) {
            return e.code == errors::kBadRequest;
        }
    };
    Query query;
    query.collection = "tasks";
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
        missing.collection = "nope";
        library.query(missing, false);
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
