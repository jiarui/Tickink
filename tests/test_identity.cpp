#include <catch2/catch_test_macros.hpp>

#include "support/queries.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/value.hpp"

using namespace tickink;

namespace {

FieldValue text(std::string value) { return FieldValue::makeString(std::move(value)); }

const Issue* findIssue(const std::vector<Issue>& issues, std::string_view code) {
    for (const Issue& issue : issues) {
        if (issue.code == code) return &issue;
    }
    return nullptr;
}

void makeMilestoneType(const test::TempDir& dir) {
    dir.write("types/milestone.yaml",
              "label: { zh-CN: 里程碑, en: Milestone }\nfields:\n  title:\n    type: string\n    required: true\n");
    dir.write("milestones/collection.yaml",
              "type: milestone\nidPrefix: M\nviews:\n  - view: table\n    id: list\n    columns: [id, title]\n");
}

}  // namespace

TEST_CASE("deleting a document leaves a fingerprinted tombstone and never reuses its number") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);
    const Library::DocumentContent second = library.create("tasks", "", {{"title", text("第二篇")}});
    CHECK(second.data->id == "T-0002");
    library.remove("T-0002", second.data->rev);

    CHECK(dir.read("tombstones/T_2.tomb") == "rev=" + second.data->rev + "\n");
    // 删除最大号之后，新建继续往后走，不复用。
    CHECK(library.create("tasks", "", {{"title", text("第三篇")}}).data->id == "T-0003");
    // 墓碑重复删除幂等，文件仍在。
    CHECK(std::filesystem::exists(dir.file("tombstones/T_2.tomb")));
}

TEST_CASE("an original restored after deletion revives its identity; a different file with the same number is retired") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: done\n"));
    Library library(dir.path);
    const std::string rev = library.document("T-0002", true)->rev;
    library.remove("T-0002", rev);

    // 指向已删除文档的引用报“已删除”，不是“不存在”。
    // document 每次返回新拼的一份摘要：先把整篇接住再在它的 issues 里找，从临时返回值里取指针，那条语句一结束它就悬空了。
    const std::shared_ptr<const DocSummary> first = library.document("T-0001", true);
    const Issue* deleted = findIssue(first->issues, issue_code::kDocRefDeleted);
    REQUIRE(deleted != nullptr);
    CHECK_FALSE(deleted->isError());
    CHECK(library.create("tasks", "", {{"title", text("第三篇")}}).data->id == "T-0003");

    // 同名但内容不同的文件不接管旧身份：文档报编号退役，引用仍是已删除。
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\n"));
    library.info(true);
    const auto retiredDoc = library.document("~tasks/T-0002.md", true);
    REQUIRE(findIssue(retiredDoc->issues, issue_code::kDocIdRetired) != nullptr);
    CHECK(retiredDoc->number.empty());
    CHECK_FALSE(retiredDoc->canHaveChildren);
    CHECK(findIssue(library.document("T-0001", true)->issues, issue_code::kDocRefDeleted) != nullptr);

    // 内容对得上删除时那一份：按原件复活，旧引用恢复有效。
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: done\n"));
    library.info(true);
    CHECK(library.document("T-0002", true)->issues.empty());
    CHECK(library.document("T-0001", true)->issues.empty());

    // 复活之后在应用里保存一次，墓碑撤掉，身份回到永久有效。
    Library::DocEdit edit;
    edit.hasFields = true;
    edit.fields.emplace_back("title", text("改名后的第二篇"));
    library.patch("T-0002", edit, library.document("T-0002", true)->rev);
    CHECK_FALSE(std::filesystem::exists(dir.file("tombstones/T_2.tomb")));
    CHECK(library.document("T-0002", true)->issues.empty());
}

TEST_CASE("a dangling reference pins its number without burning the floor; body links pin too") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 最大活号 T-0004；挂着一个指向 T-0005 的引用，以及一个手滑写的高号 T-9999。
    dir.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-0005]\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "depends: [T-9999]\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004"));
    Library library(dir.path);

    // T-0005 被悬空引用钉住，跳过；高号 T-9999 不抬地板。
    CHECK(library.create("tasks", "", {{"title", text("新的")}}).data->id == "T-0006");

    // 正文里的编号链接也算指向：把 T-0007 从正文里指出来，下一号跳过 T-0007。
    dir.write("tasks/T-0008.md", test::task("T-0008", "", "见 [旧文档](T-0007.md)"));
    library.info(true);
    CHECK(library.create("tasks", "", {{"title", text("再一个")}}).data->id == "T-0009");
}

TEST_CASE("only real links pin a number: code does not, a reference-style link does") {
    // 每种子样各开一个小库，让候选号恰好是紧挨地板的 T-0005：只要这种写法会被钉住，新建第一号就会跳成 T-0006。
    // 以前靠扫 “](” 认链接，代码里的被钉住、引用式的漏掉，下一次新建拿走号，旧链接就悄悄改指了。
    const auto firstIdWith = [](std::string_view body) {
        test::TempDir dir;
        test::makeTaskLibrary(dir);
        dir.write("tasks/T-0004.md", test::task("T-0004", "", body));
        Library library(dir.path);
        return library.create("tasks", "", {{"title", text("新的")}}).data->id;
    };

    CHECK(firstIdWith("见行内代码里的 `[示例](T-0005.md)`。\n") == "T-0005");
    CHECK(firstIdWith("```\n[块里](T-0005.md)\n```\n") == "T-0005");
    CHECK(firstIdWith("![图](T-0005.md)\n") == "T-0005");
    CHECK(firstIdWith("见 [页内](#锚点)，没有指向别的文档。\n") == "T-0005");
    // 引用式链接渲染时点得开，要钉住 T-0005：第一号跳过它。
    CHECK(firstIdWith("见 [旧文档][r]\n\n[r]: T-0005.md\n") == "T-0006");
}

TEST_CASE("references resolve globally by identity; of only states the expected type") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    makeMilestoneType(dir);
    dir.write("archive/collection.yaml",
              "type: task\nidPrefix: A\nviews:\n  - view: table\n    id: list\n    columns: [id, title]\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "parent: A-0001\n"));
    dir.write("archive/A-0001.md", test::task("A-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "parent: M-0001\n"));
    dir.write("milestones/M-0001.md", "---\ntype: milestone\ntitle: 一期\n---\n");
    Library library(dir.path);

    // 没写别的，parent 的 of 是 task；指向同类型另一个集合的文档照样有效，不报警告。
    CHECK(library.document("T-0001", true)->issues.empty());
    const DocumentTrace from = test::trace(library, "T-0001", 50, false);
    std::vector<std::string> up;
    for (const TraceGroup& group : from.groups) {
        if (group.key != "up:parent") continue;
        CHECK(group.missing.empty());
        for (const TraceRow& row : group.items) up.push_back(row.id);
    }
    CHECK(up == std::vector<std::string>{"A-0001"});

    // 类型不符是警告，不算有效边：行不列出来，missing 里带原因和目标句柄。
    const auto wrong = library.document("T-0002", true);
    REQUIRE(findIssue(wrong->issues, issue_code::kDocRefTypeMismatch) != nullptr);
    CHECK(findIssue(wrong->issues, issue_code::kDocRefNotFound) == nullptr);
    const DocumentTrace mismatch = test::trace(library, "T-0002", 50, false);
    bool checked = false;
    for (const TraceGroup& group : mismatch.groups) {
        if (group.key != "up:parent") continue;
        checked = true;
        CHECK(group.total == 0);
        REQUIRE(group.missingInfo.size() == 1);
        CHECK(group.missingInfo[0].ref == "M-0001");
        CHECK(group.missingInfo[0].reason == "typeMismatch");
        CHECK(group.missingInfo[0].target == "M-0001");
    }
    CHECK(checked);
}

TEST_CASE("reference warning states distinguish deleted, ambiguous and malformed") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-0009]\n"));
    dir.write("tasks/T-0009.md", test::task("T-0009"));
    Library library(dir.path);
    library.remove("T-0009", library.document("T-0009", true)->rev);
    REQUIRE(findIssue(library.document("T-0001", true)->issues, issue_code::kDocRefDeleted) != nullptr);

    // 撞号：两篇文档占着同一个身份键，引用是 ambiguous。
    test::TempDir dup;
    test::makeTaskLibrary(dup);
    dup.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-0005]\n"));
    dup.write("tasks/T-0005.md", test::task("T-0005"));
    dup.write("tasks/sub/T-0005.md", test::task("T-0005"));
    Library doubled(dup.path);
    REQUIRE(findIssue(doubled.document("T-0001", true)->issues, issue_code::kDocRefAmbiguous) != nullptr);

    // 根本不像编号的值是 malformed，和查无此号分开。
    test::TempDir bad;
    test::makeTaskLibrary(bad);
    bad.write("tasks/T-0001.md", test::task("T-0001", "parent: not-a-number\n"));
    Library malformed(bad.path);
    REQUIRE(findIssue(malformed.document("T-0001", true)->issues, issue_code::kDocRefInvalid) != nullptr);
}

TEST_CASE("documents and trace rows carry engine-computed number, parent and child capabilities") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0001/T-0002.md", test::task("T-0002"));
    dir.write("tasks/draft.md", "---\ntype: task\ntitle: 草稿\n---\n");
    Library library(dir.path);

    const auto parentDoc = library.document("T-0001", true);
    CHECK(parentDoc->number == "T-0001");
    CHECK(parentDoc->canHaveChildren);
    CHECK(parentDoc->childFolder == "T-0001");
    CHECK(parentDoc->parentNumber.empty());

    const auto childDoc = library.document("T-0002", true);
    CHECK(childDoc->number == "T-0002");
    CHECK(childDoc->childFolder == "T-0001/T-0002");
    CHECK(childDoc->parentNumber == "T-0001");

    const auto draft = library.document("~tasks/draft.md", true);
    CHECK(draft->number.empty());
    CHECK_FALSE(draft->canHaveChildren);
    CHECK(draft->childFolder.empty());

    const DocumentTrace trace = test::trace(library, "T-0001", 50, false);
    bool sawChild = false;
    for (const TraceGroup& group : trace.groups) {
        if (group.key != "down:@children") continue;
        sawChild = true;
        REQUIRE(group.items.size() == 1);
        CHECK(group.items[0].number == "T-0002");
        CHECK(group.items[0].canHaveChildren);
        CHECK(group.items[0].childFolder == "T-0001/T-0002");
    }
    CHECK(sawChild);

    // in.id 按身份键比，补零位数不同也命中。
    Query query;
    query.scope = Scope::collection("tasks");
    Condition condition;
    condition.field = "id";
    condition.values = {"T-1"};
    query.conditions.push_back(condition);
    const Page<std::shared_ptr<const DocSummary>> page = test::query(library, query, false);
    REQUIRE(page.total == 1);
    CHECK(page.items[0]->id == "T-0001");
}

TEST_CASE("the sort key of a reference value orders ids exactly as comparing them does") {
    const char* ids[] = {"T-1",       "T-0001", "T-2",     "T-10",     "T-100",    "T-99999",
                         "T-0",       "T-00",   "T-01",    "P-1",      "REQ-001",  "REQ-SYS-001",
                         "~tasks/x.md", "nonsense", ""};
    for (const char* a : ids) {
        for (const char* b : ids) {
            const std::string keyA = docIdOrderKey(a);
            const std::string keyB = docIdOrderKey(b);
            const int byKey = keyA == keyB ? 0 : (keyA < keyB ? -1 : 1);
            CHECK(byKey == compareDocIds(a, b));
        }
    }
    // 序号位数超过两个字节存得下的范围：长度字段不截断，长序号仍排在短序号之后。
    const std::string long15 = "T-" + std::string(65535, '1');
    const std::string long16 = "T-" + std::string(65536, '1');
    CHECK(compareDocIds(long15, long16) < 0);
    CHECK(docIdOrderKey(long15) < docIdOrderKey(long16));
    CHECK((compareDocIds("T-2", long16) < 0) == (docIdOrderKey("T-2") < docIdOrderKey(long16)));
}
