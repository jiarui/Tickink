#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "support/describe.hpp"
#include "support/queries.hpp"
#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;

namespace {

FieldValue text(std::string value) { return FieldValue::makeString(std::move(value)); }

FieldValue strings(std::vector<std::string> items) {
    FieldValue::Sequence sequence;
    for (std::string& item : items) sequence.push_back(text(std::move(item)));
    return FieldValue::makeSequence(std::move(sequence));
}

Library::DocEdit fields(std::vector<std::pair<std::string, std::optional<FieldValue>>> entries) {
    Library::DocEdit edit;
    edit.fields = std::move(entries);
    edit.hasFields = true;
    return edit;
}

std::optional<Error> catchError(const std::function<void()>& body) {
    try {
        body();
    } catch (const Error& error) {
        return error;
    }
    return std::nullopt;
}

std::string paramOf(const Error& error, std::string_view key) {
    for (const Issue::Param& param : error.params) {
        if (param.first == key) return param.second;
    }
    return std::string("<missing>");
}

std::size_t countFiles(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec) return 0;
    std::size_t count = 0;
    for (const std::filesystem::directory_entry& entry : it) {
        if (entry.is_regular_file(ec) && !ec) ++count;
    }
    return count;
}

// 某篇文档的副本在备份目录里留了几份。名字是“编号.哈希.md”。
std::size_t countBackups(const test::TempDir& dir, const std::string& stem) {
    const std::string prefix = stem + ".";
    std::error_code ec;
    std::size_t count = 0;
    for (std::filesystem::directory_iterator it(dir.file(".tickink/backup/tasks"), ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::string name = platform::pathToUtf8(it->path().filename());
        if (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0 && name.ends_with(".md")) ++count;
    }
    return count;
}

// 托管字段的值是当前时间，测试里只看它们是否存在，比较文件时先抹掉这两行。
std::string withoutManagedTimes(std::string text) {
    for (const char* key : {"created: ", "updated: "}) {
        std::size_t at = text.find(key);
        while (at != std::string::npos) {
            const std::size_t end = text.find('\n', at);
            if (end == std::string::npos) break;
            text.erase(at, end - at + 1);
            at = text.find(key);
        }
    }
    return text;
}

const char* const kDoc =
    "---\ntype: task\ntitle: 登录\nstate: doing\ncreated: 2026-12-01T00:00:00Z\n"
    "updated: 2026-12-01T00:00:00Z\n---\n\n正文\n";

// tasks 集合里 state 是某个取值的文档。
Query withState(std::string_view state) {
    Query query;
    query.scope = Scope::collection("tasks");
    Condition condition;
    condition.field = "state";
    condition.values.emplace_back(state);
    query.conditions.push_back(std::move(condition));
    return query;
}

// 聚合里某个字段某个取值的计数。
std::size_t countOf(const Facets& facets, std::string_view field, std::string_view value) {
    for (const FieldFacet& facet : facets.fields) {
        if (facet.field != field) continue;
        for (const FacetValue& entry : facet.values) {
            if (entry.value == value) return entry.count;
        }
    }
    return 0;
}

}  // namespace

TEST_CASE("create writes the first document with defaults and the body template") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    const Library::DocumentContent created = library.create("tasks", "", {{"title", text("实现登录页")}});
    CHECK(created.data->id == "T-0001");
    CHECK(created.data->title == "实现登录页");
    CHECK(created.data->issues.empty());

    const std::string raw = dir.read("tasks/T-0001.md");
    const std::size_t createdAt = raw.find("created: ");
    REQUIRE(createdAt != std::string::npos);
    CHECK(raw.substr(0, createdAt) == "---\ntype: task\ntitle: 实现登录页\nstate: todo\npriority: medium\n");
    const std::size_t createdEnd = raw.find('\n', createdAt);
    REQUIRE(createdEnd != std::string::npos);
    CHECK(isDatetime(raw.substr(createdAt + 9, createdEnd - createdAt - 9)));

    const std::size_t updated = raw.find("updated: ", createdEnd);
    REQUIRE(updated != std::string::npos);
    const std::size_t updatedEnd = raw.find('\n', updated);
    CHECK(isDatetime(raw.substr(updated + 9, updatedEnd - updated - 9)));
    CHECK(raw.substr(updatedEnd) == "\n---\n## 描述\n");
}

TEST_CASE("create takes the body it is given instead of the type's template") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    // 正文给了就整篇用它，类型的模板不再出现；浏览器送来的 CRLF 按新文件的规矩写成 LF。
    const Library::DocumentContent created =
        library.create("tasks", "", {{"title", text("带正文")}}, std::string("## 描述\r\n\r\n第一行\r\n"));
    CHECK(created.body == "## 描述\n\n第一行\n");
    CHECK(dir.read("tasks/T-0001.md").ends_with("---\n## 描述\n\n第一行\n"));

    // 空正文也算给了：文件到 frontmatter 的结尾为止。
    CHECK(library.create("tasks", "", {{"title", text("空正文")}}, std::string()).data->path == "tasks/T-0002.md");
    CHECK(dir.read("tasks/T-0002.md").ends_with("---\n"));

    // 不是合法的 UTF-8 就不建，编号也不占。
    const auto broken = catchError([&] { library.create("tasks", "", {{"title", text("坏")}}, std::string("a\xFF" "b")); });
    REQUIRE(broken.has_value());
    CHECK(broken->code == errors::kEncodingError);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0003.md")));
    CHECK(library.create("tasks", "", {{"title", text("好的")}}).data->id == "T-0003");
}

TEST_CASE("the next number is the largest existing one plus one, and deleted numbers stay retired") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0007.md", test::task("T-0007"));
    dir.write("tasks/官网改版/T-0009.md", test::task("T-0009"));
    Library library(dir.path);

    CHECK(library.create("tasks", "", {{"title", text("下一个")}}).data->id == "T-0010");
    // 序号按数值比较，不按字符串：T-9999 之后是 T-10000。
    dir.write("tasks/T-9999.md", test::task("T-9999"));
    CHECK(library.create("tasks", "", {{"title", text("再一个")}}).data->id == "T-10000");
    // 删掉序号最大的那篇：墓碑记着这个号，下一号继续往后走，不复用。
    const std::string rev = library.document("T-10000", true)->rev;
    library.remove("T-10000", rev);
    CHECK(library.create("tasks", "", {{"title", text("又一篇")}}).data->id == "T-10001");
}

TEST_CASE("a document with an uppercase extension still occupies its number") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 扩展名不分大小写，从别的系统同步来的 .MD 也是文档：分配编号时照样要数到它。
    dir.write("tasks/T-0001.MD", test::task("T-0001"));
    Library library(dir.path);

    CHECK(library.create("tasks", "", {{"title", text("大写扩展名")}}).data->id == "T-0002");
    CHECK(std::filesystem::exists(dir.file("tasks/T-0002.md")));
    CHECK(dir.read("tasks/T-0001.MD") == test::task("T-0001"));
    // 两篇的编号都正常，没有撞号。
    CHECK(library.document("T-0001", true)->issues.empty());
    CHECK(library.document("T-0002", true)->issues.empty());

    // 副本的名字也按编号起，不带着原来的扩展名。
    library.patch("T-0001", fields({{"state", text("done")}}), library.document("T-0001", true)->rev);
    CHECK(countBackups(dir, "T-0001") == 1);
}

TEST_CASE("create refuses to write an invalid document") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    // title 必填且没有默认值。
    const auto missing = catchError([&] { library.create("tasks", "", {}); });
    REQUIRE(missing);
    CHECK(missing->code == errors::kDocInvalid);
    REQUIRE_FALSE(missing->details.empty());
    CHECK(missing->details[0].code == issue_code::kDocFieldRequired);
    // 字段名在 details 里，前端按字段名定位到属性面板。
    REQUIRE_FALSE(missing->details[0].params.empty());
    CHECK(missing->details[0].params.front().second == "title");
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));

    CHECK(catchError([&] { library.create("tasks", "", {{"nope", text("x")}}); })->code == errors::kBadRequest);
    CHECK(catchError([&] { library.create("tasks", "", {{"state", text("pending")}}); })->code == errors::kDocInvalid);
    CHECK(catchError([&] { library.create("nope", "", {}); })->code == errors::kCollectionNotFound);
}

TEST_CASE("a strings field is written as a list, and a single value from an older file still reads as one item") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  assignee: { type: strings }\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "assignee: alice\n", ""));
    Library library(dir.path);

    const auto before = library.document("T-0001", true);
    CHECK_FALSE(before->hasErrors());

    // 加一个人：只动这一个键块，单个值的写法顺势换成列表。
    const Library::DocumentContent added =
        library.patch("T-0001", fields({{"assignee", strings({"alice", "bob"})}}), before->rev);
    CHECK(dir.read("tasks/T-0001.md") == "---\ntype: task\ntitle: 任务 T-0001\nassignee: [alice, bob]\n---\n");

    // 清空就是删掉这个键。
    library.patch("T-0001", fields({{"assignee", std::nullopt}}), added.data->rev);
    CHECK(dir.read("tasks/T-0001.md") == "---\ntype: task\ntitle: 任务 T-0001\n---\n");

    // 新建时给的列表照原样写进去，一个人的也写成列表。
    library.create("tasks", "", {{"title", text("多人")}, {"assignee", strings({"carol"})}});
    CHECK(dir.read("tasks/T-0002.md") == "---\ntype: task\ntitle: 多人\nassignee: [carol]\n---\n");

    // 里面有空项的不收，文件不动。
    const auto current = library.document("T-0002", true);
    const auto bad = catchError([&] {
        library.patch("T-0002", fields({{"assignee", strings({"carol", ""})}}), current->rev);
    });
    REQUIRE(bad);
    CHECK(bad->code == errors::kDocInvalid);
    CHECK(dir.read("tasks/T-0002.md") == "---\ntype: task\ntitle: 多人\nassignee: [carol]\n---\n");
}

TEST_CASE("create puts the document in the folder it was given") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/官网改版/.keep", "");
    Library library(dir.path);

    const Library::DocumentContent created =
        library.create("tasks", "官网改版", {{"title", text("子文件夹里的")}});
    CHECK(created.data->path == "tasks/官网改版/T-0001.md");
    CHECK(created.data->folder == "官网改版");

    CHECK(catchError([&] { library.create("tasks", "没有这个文件夹", {}); })->code == errors::kPathInvalid);
    CHECK(catchError([&] { library.create("tasks", "../escape", {}); })->code == errors::kPathInvalid);
}

TEST_CASE("a folder named after a document number keeps that number occupied") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    // 子项放在和父文档同名的文件夹里。父文档不在了，文件夹里的子项还在：这一号不能再分给别人，
    // 否则新文档会认领这些子项。
    dir.write("tasks/T-0003/T-0002.md", test::task("T-0002"));
    CHECK(library.create("tasks", "", {{"title", text("新的")}}).data->id == "T-0004");

    // 删除过的号由墓碑占着，空文件夹放不放开都一样：地板是发出过的最大号 T-0004。
    dir.remove("tasks/T-0003/T-0002.md");
    dir.write("tasks/T-0003/.keep", "");
    library.remove("T-0004", library.document("T-0004", true)->rev);
    CHECK(library.create("tasks", "", {{"title", text("再一个")}}).data->id == "T-0005");

    // 别的前缀的文件夹不占号；T-0005 删掉之后墓碑也一样不让它回来。
    dir.write("tasks/M-0009/T-0006.md", test::task("T-0006"));
    library.remove("T-0005", library.document("T-0005", true)->rev);
    CHECK(library.create("tasks", "", {{"title", text("又一个")}}).data->id == "T-0007");
}

TEST_CASE("numbers are given under the prefix the folder adds") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("requirements/collection.yaml",
              "type: task\nidPrefix: REQ\nidFormat: \"{prefix}-{folder}-{number}\"\nidWidth: 3\n");
    Library library(dir.path);

    // 集合根上只有前缀和序号，补到三位。
    CHECK(library.create("requirements", "", {{"title", text("根")}}).data->id == "REQ-001");
    CHECK(library.create("requirements", "", {{"title", text("根")}}).data->id == "REQ-002");

    // 文件夹进了编号，每个前缀各数各的。
    library.createFolder("requirements", "SYS");
    library.createFolder("requirements", "SYS/SW");
    library.createFolder("requirements", "SYS/SW/SECURITY");
    library.createFolder("requirements", "SYS/HW");
    CHECK(library.create("requirements", "SYS/SW/SECURITY", {{"title", text("安全")}}).data->id == "REQ-SYS-SW-SECURITY-001");
    CHECK(library.create("requirements", "SYS/SW/SECURITY", {{"title", text("安全")}}).data->id == "REQ-SYS-SW-SECURITY-002");
    CHECK(library.create("requirements", "SYS/HW", {{"title", text("硬件")}}).data->id == "REQ-SYS-HW-001");

    // 子项接在上级的编号后面，子项的子项再接一级。
    library.createFolder("requirements", "REQ-002");
    CHECK(library.create("requirements", "REQ-002", {{"title", text("子")}}).data->id == "REQ-002-001");
    library.createFolder("requirements", "REQ-002/REQ-002-001");
    CHECK(library.create("requirements", "REQ-002/REQ-002-001", {{"title", text("孙")}}).data->id == "REQ-002-001-001");
    // 子项文件夹里再分一组，从上级的编号接下去。
    library.createFolder("requirements", "REQ-002/EXTRA");
    CHECK(library.create("requirements", "REQ-002/EXTRA", {{"title", text("另一组")}}).data->id == "REQ-002-EXTRA-001");

    // 进了编号的文件夹只能用大写字母和数字：中文不行，带连字符的也不行（那是子项文件夹的写法）。
    library.createFolder("requirements", "官网改版");
    const auto chinese = catchError([&] { library.create("requirements", "官网改版", {{"title", text("x")}}); });
    REQUIRE(chinese.has_value());
    CHECK(chinese->code == errors::kPathInvalid);
    library.createFolder("requirements", "SW-UI");
    const auto hyphen = catchError([&] { library.create("requirements", "SW-UI", {{"title", text("x")}}); });
    REQUIRE(hyphen.has_value());
    CHECK(hyphen->code == errors::kPathInvalid);
    CHECK(std::filesystem::is_empty(dir.file("requirements/官网改版")));
    CHECK(std::filesystem::is_empty(dir.file("requirements/SW-UI")));
}

TEST_CASE("idWidth is a floor, and a long fixed prefix works without folders") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("requirements/collection.yaml", "type: task\nidPrefix: REQ-SYS-SW-SECURITY\nidWidth: 3\n");
    Library library(dir.path);

    // 三位起步。
    CHECK(library.create("requirements", "", {{"title", text("x")}}).data->id == "REQ-SYS-SW-SECURITY-001");
    // 数过最大的三位数之后自然长一位。
    dir.write("requirements/REQ-SYS-SW-SECURITY-999.md", test::task("REQ-SYS-SW-SECURITY-999"));
    CHECK(library.create("requirements", "", {{"title", text("x")}}).data->id == "REQ-SYS-SW-SECURITY-1000");
}

TEST_CASE("a collection is created with a file the engine can read back") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    // 一份最小的视图配置，形状同种子：views 是映射的列表，行上的列表写在行内。
    const auto views = [] {
        return FieldValue::makeSequence(
            {FieldValue::makeMapping({{"view", text("table")}, {"columns", strings({"id", "title"})}})});
    };

    Library::NewCollection spec;
    spec.name = "requirements";
    spec.typeName = "task";
    spec.idPrefix = "REQ";
    spec.idWidth = 3;
    spec.idFromFolder = true;
    spec.defaultView = "tree";
    spec.views = views();

    CHECK(library.createCollection(spec) == "requirements");
    CHECK(dir.read("requirements/collection.yaml") ==
          "type: task\n"
          "idPrefix: REQ\n"
          "idFormat: \"{prefix}-{folder}-{number}\"\n"
          "idWidth: 3\n"
          "defaultView: tree\n"
          "views:\n"
          "  - view: table\n"
          "    columns: [id, title]\n");
    // 新集合马上能用：编号按它的配置分配。
    const CollectionDef created = library.collection("requirements", false);
    CHECK_FALSE(created.configError);
    CHECK(created.idFromFolder);
    CHECK(created.defaultView == "tree");
    CHECK(library.create("requirements", "", {{"title", text("x")}}).data->id == "REQ-001");

    // 默认的编号方式照实写出来，位数是默认的、没有默认视图的就不写。单字母 N 在 YAML 1.1 里是布尔，所以带引号。
    spec.name = "notes";
    spec.idPrefix = "N";
    spec.idWidth = 4;
    spec.idFromFolder = false;
    spec.defaultView = "";
    CHECK(library.createCollection(spec) == "notes");
    CHECK(dir.read("notes/collection.yaml") ==
          "type: task\nidPrefix: \"N\"\nidFormat: \"{prefix}-{number}\"\nviews:\n  - view: table\n    columns: [id, title]\n");
}

TEST_CASE("creating a collection leaves nothing behind when it is refused") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    const auto views = [] {
        return FieldValue::makeSequence({FieldValue::makeMapping({{"view", text("table")}})});
    };
    Library::NewCollection spec;
    spec.typeName = "task";
    spec.idPrefix = "REQ";
    spec.views = views();

    const auto refused = [&](std::string_view why, std::string_view code) {
        const auto error = catchError([&] { library.createCollection(spec); });
        INFO(why);
        REQUIRE(error.has_value());
        CHECK(error->code == code);
    };

    // 名字：已经有的、只差大小写的、引擎自己用的目录、点开头、带路径、上溯，都不行。
    spec.name = "tasks";
    refused("an existing collection", errors::kBadRequest);
    spec.name = "TASKS";
    refused("the same name in another case", errors::kBadRequest);
    spec.name = "types";
    refused("a directory the engine uses", errors::kBadRequest);
    spec.name = "files";
    refused("a directory the engine uses", errors::kBadRequest);
    spec.name = ".hidden";
    refused("a dotted name", errors::kBadRequest);
    spec.name = "a/b";
    refused("a path", errors::kBadRequest);
    spec.name = "..";
    refused("a parent reference", errors::kBadRequest);
    // 类型、前缀、位数、视图。
    spec.name = "misc";
    spec.typeName = "ghost";
    refused("an unknown type", errors::kTypeNotFound);
    spec.typeName = "task";
    spec.idPrefix = "T";
    refused("a prefix that is taken", errors::kCollectionPrefixTaken);
    spec.idPrefix = "REQ2";
    spec.idWidth = 13;
    refused("a width out of range", errors::kBadRequest);
    spec.idWidth = 4;
    spec.idPrefix = "r";
    refused("a prefix that is not valid", errors::kBadRequest);
    spec.idPrefix = "REQ3";
    spec.views = FieldValue();
    refused("views that are not a list", errors::kBadRequest);
    spec.views = views();

    // 前缀重叠：已有的集合编号带文件夹，新集合的前缀落在它底下。
    Library::NewCollection design;
    design.name = "design";
    design.typeName = "task";
    design.idPrefix = "REQ";
    design.idFromFolder = true;
    design.views = views();
    CHECK(library.createCollection(design) == "design");
    spec.idPrefix = "REQ-SYS";
    refused("a prefix under a collection whose numbers include folders", errors::kCollectionPrefixTaken);

    // 被拒绝的那些一个都没留下，库里只有原来的 tasks 和建成的 design。
    CHECK(std::filesystem::exists(dir.file("design/collection.yaml")));
    for (const char* name : {"misc", ".hidden", "REQ3"}) {
        INFO(name);
        CHECK_FALSE(std::filesystem::exists(dir.file(name)));
    }
    CHECK(library.info(false).collections.size() == 2);
}

TEST_CASE("a sub-folder is created one level at a time") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/sub/collection.yaml", "type: task\nidPrefix: S\n");
    Library library(dir.path);

    CHECK(library.createFolder("tasks", "官网改版") == "官网改版");
    CHECK(std::filesystem::is_directory(dir.file("tasks/官网改版")));
    CHECK(library.createFolder("tasks", "官网改版/登录") == "官网改版/登录");
    CHECK(std::filesystem::is_directory(dir.file("tasks/官网改版/登录")));

    // 已经在了按成功返回：调用方不必先查再建，也不怕手里的文件夹树是两秒前的旧数据。
    CHECK(library.createFolder("tasks", "官网改版") == "官网改版");
    CHECK(library.createFolder("tasks", "官网改版/") == "官网改版");
    CHECK(countFiles(dir.file("tasks")) == 1);

    // 只建一层：父目录必须已经存在，并且过新建文档时的那套校验。
    const auto refused = [&](std::string_view folder) {
        const std::optional<Error> error = catchError([&] { library.createFolder("tasks", std::string(folder)); });
        REQUIRE(error.has_value());
        CHECK(error->code == errors::kPathInvalid);
        CHECK(paramOf(*error, "folder") == folder);
    };
    refused("a/b");
    refused("");
    refused("../escape");
    refused("sub/deep");
    // 不可移植的名字：Windows 不认的字符、设备名、结尾的点。
    refused("a:b");
    refused("CON");
    refused("trailing.");
    CHECK(countFiles(dir.file("tasks")) == 1);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/a")));

    CHECK(catchError([&] { library.createFolder("nope", "x"); })->code == errors::kCollectionNotFound);

    // 建好之后可以带着它新建文档，路径和事先在资源管理器里建的一样。
    CHECK(library.create("tasks", "官网改版/登录", {{"title", text("子文件夹里的")}}).data->path ==
          "tasks/官网改版/登录/T-0001.md");
}

TEST_CASE("a folder that differs from an existing entry only by case is refused") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/website/.keep", "");
    dir.write("tasks/plain", "not a folder");
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    // Windows 上文件系统不分大小写，引擎自己查：这样写出来的库挪到哪个平台都一样。
    CHECK(catchError([&] { library.createFolder("tasks", "WebSite"); })->code == errors::kPathInvalid);
    // 大小写完全一致才算已经在；同名的是文件也不行。
    CHECK(library.createFolder("tasks", "website") == "website");
    CHECK(catchError([&] { library.createFolder("tasks", "plain"); })->code == errors::kPathInvalid);
    // 和文档同名的文件夹可以并排：一个文档的子项就放在和它同名的文件夹里。
    CHECK(library.createFolder("tasks", "T-0001") == "T-0001");
    CHECK(countFiles(dir.file("tasks")) == 3);
}

TEST_CASE("patch rewrites only the changed block and the updated stamp") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const auto before = library.document("T-0001", true);
    const Library::DocumentContent after = library.patch("T-0001", fields({{"state", text("done")}}), before->rev);
    CHECK(after.data->rev != before->rev);

    const std::string raw = dir.read("tasks/T-0001.md");
    CHECK(raw.substr(0, raw.find("updated: ")) ==
          "---\ntype: task\ntitle: 登录\nstate: done\ncreated: 2026-12-01T00:00:00Z\n");
    const std::size_t at = raw.find("updated: ") + 9;
    const std::size_t lineEnd = raw.find('\n', at);
    CHECK(isDatetime(raw.substr(at, lineEnd - at)));
    CHECK(raw.substr(lineEnd) == "\n---\n\n正文\n");
}

TEST_CASE("patch keeps the comment and blank lines above the keys it changes") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md",
              "---\ntype: task\ntitle: 登录\n# 状态\nstate: doing\n\n# 优先级\npriority: low\n---\n\n正文\n");
    Library library(dir.path);

    library.patch("T-0001", fields({{"state", text("done")}, {"priority", text("high")}}),
                  library.document("T-0001", true)->rev);
    // 注释和空行原样留着；补上的托管字段追加在末尾。
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\ntype: task\ntitle: 登录\n# 状态\nstate: done\n\n# 优先级\npriority: high\n---\n\n正文\n");
}

TEST_CASE("patch writes the body and the fields in one go") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    Library::DocEdit edit = fields({{"priority", text("high")}});
    edit.body = "## 新正文\n";
    const Library::DocumentContent after = library.patch("T-0001", edit, rev);
    CHECK(after.body == "## 新正文\n");

    const std::string raw = dir.read("tasks/T-0001.md");
    CHECK(raw.find("priority: high\n") != std::string::npos);
    CHECK(raw.substr(raw.find("\n---\n") + 5) == "## 新正文\n");
}

TEST_CASE("a stale rev is a conflict and leaves the file alone") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const auto rev = library.document("T-0001", true)->rev;
    const std::string before = dir.read("tasks/T-0001.md");

    const auto conflict = catchError([&] { library.patch("T-0001", fields({{"state", text("done")}}), "0000000000000000"); });
    REQUIRE(conflict);
    CHECK(conflict->code == errors::kRevConflict);
    CHECK(paramOf(*conflict, "rev") == rev);
    CHECK(dir.read("tasks/T-0001.md") == before);

    // 外部改了文件，用旧 rev 保存照样撞上。
    dir.write("tasks/T-0001.md", std::string(kDoc) + "\n外部追加\n");
    CHECK(catchError([&] { library.patch("T-0001", fields({{"state", text("done")}}), rev); })->code ==
          errors::kRevConflict);
}

TEST_CASE("patch rejects unknown fields and values the type does not accept") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);
    const std::string before = dir.read("tasks/T-0001.md");

    auto rev = [&] { return library.document("T-0001", true)->rev; };
    CHECK(catchError([&] { library.patch("T-0001", fields({{"nope", text("x")}}), rev()); })->code ==
          errors::kBadRequest);
    CHECK(catchError([&] { library.patch("T-0001", fields({{"type", text("note")}}), rev()); })->code ==
          errors::kBadRequest);

    const auto invalid = catchError([&] { library.patch("T-0001", fields({{"state", text("pending")}}), rev()); });
    REQUIRE(invalid);
    CHECK(invalid->code == errors::kDocInvalid);
    CHECK_FALSE(invalid->details.empty());
    CHECK(invalid->details[0].code == issue_code::kDocFieldInvalid);
    CHECK(dir.read("tasks/T-0001.md") == before);

    // 日期不是真实日期也一样被挡下。
    CHECK(catchError([&] { library.patch("T-0001", fields({{"due", text("2026-02-30")}}), rev()); })->code ==
          errors::kDocInvalid);
    CHECK(dir.read("tasks/T-0001.md") == before);

    // 判断字段是普通字符串：引擎不解析句子，切不成句子的也照常存得进去。
    dir.write("types/check.yaml",
              "fields:\n  title: { type: string, required: true }\n  condition: { type: string, judgment: true }\n");
    dir.write("checks/collection.yaml",
              "type: check\nidPrefix: C\nviews:\n  - view: table\n    id: list\n    name: List\n    columns: [id, title]\n");
    dir.write("checks/C-0001.md", "---\ntype: check\ntitle: C-0001\n---\n");
    const auto kept = library.patch("C-0001", fields({{"condition", text("all nosuchtype state in done")}}),
                                    library.document("C-0001", true)->rev);
    CHECK(kept.data->field("condition")->text == "all nosuchtype state in done");
    CHECK(kept.data->issues.empty());
    CHECK(dir.read("checks/C-0001.md").find("condition: all nosuchtype state in done\n") != std::string::npos);
}

TEST_CASE("a document that already has errors can be repaired one field at a time") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 两个错：必填的 title 没写，state 不在取值表里。
    dir.write("tasks/T-0001.md", "---\ntype: task\nstate: pending\npriority: low\n---\n\n正文\n");
    Library library(dir.path);
    REQUIRE(library.document("T-0001", true)->issues.size() == 2);

    // 只改其中一个字段：被改的字段合法就放行，另一个错误原样留着，用户才修得下去。
    const Library::DocumentContent first =
        library.patch("T-0001", fields({{"state", text("todo")}}), library.document("T-0001", true)->rev);
    REQUIRE(first.data->issues.size() == 1);
    CHECK(first.data->issues[0].code == issue_code::kDocFieldRequired);
    CHECK(dir.read("tasks/T-0001.md").find("state: todo\n") != std::string::npos);

    // 把没问题的字段改坏，或者把有错的字段改成另一个错值：拒绝，文件不动。
    const std::string afterFirst = dir.read("tasks/T-0001.md");
    CHECK(catchError([&] { library.patch("T-0001", fields({{"priority", text("someday")}}), first.data->rev); })->code ==
          errors::kDocInvalid);
    CHECK(catchError([&] { library.patch("T-0001", fields({{"state", text("pending")}}), first.data->rev); })->code ==
          errors::kDocInvalid);
    CHECK(dir.read("tasks/T-0001.md") == afterFirst);

    // 改完最后一个错，文档就干净了。
    const Library::DocumentContent fixed =
        library.patch("T-0001", fields({{"title", text("补上标题")}}), first.data->rev);
    CHECK(fixed.data->issues.empty());
}

TEST_CASE("saving the same values again does not write") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const auto first = library.patch("T-0001", fields({{"state", text("done")}}), library.document("T-0001", true)->rev);
    const auto second = library.patch("T-0001", fields({{"state", text("done")}}), first.data->rev);
    CHECK(second.data->rev == first.data->rev);
}

TEST_CASE("managed fields are filled in and cannot be changed by the client") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 一篇没有 created 的文档。
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 登录\nstate: doing\n---\n\n正文\n");
    Library library(dir.path);

    const auto after = library.patch("T-0001", fields({{"state", text("done")}, {"updated", text("1999-01-01T00:00:00Z")}}),
                                     library.document("T-0001", true)->rev);
    const std::string raw = dir.read("tasks/T-0001.md");
    CHECK(raw.find("created: ") != std::string::npos);
    CHECK(raw.find("1999-01-01") == std::string::npos);
    CHECK(after.data->issues.empty());
}

TEST_CASE("a document that cannot be rewritten is read-only") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 重复的键：引擎没法按键块改写。
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 一\ntitle: 二\n---\n");
    Library library(dir.path);

    const auto rev = library.document("T-0001", true)->rev;
    CHECK(catchError([&] { library.patch("T-0001", fields({{"title", text("三")}}), rev); })->code ==
          errors::kDocNotEditable);

    // 但可以删掉：删除不需要按键块改写。
    library.remove("T-0001", rev);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));

    // type 和集合不一致也是结构问题：扫描和写路径给出同一个只读结论，PATCH 照样拒绝。
    dir.write("tasks/T-0002.md", "---\ntype: note\ntitle: 别的类型\n---\n");
    const auto foreign = library.document("T-0002", true);
    REQUIRE(foreign->editability == DocEditability::ReadOnly);
    CHECK(catchError([&] { library.patch("T-0002", fields({{"title", text("改")}}), foreign->rev); })->code ==
          errors::kDocNotEditable);
    // 删掉这篇只读文档仍然可以。
    library.remove("T-0002", foreign->rev);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0002.md")));
}

TEST_CASE("documents with a bad file name can still be edited through their path id") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/会议记录.md", "---\ntype: task\ntitle: 会议\nstate: doing\n---\n");
    Library library(dir.path);

    const auto doc = library.document("~tasks/会议记录.md", true);
    const auto after = library.patch(doc->id, fields({{"state", text("done")}}), doc->rev);
    CHECK(after.data->id == "~tasks/会议记录.md");
    CHECK(dir.read("tasks/会议记录.md").find("state: done") != std::string::npos);
}

TEST_CASE("remove deletes the file and leaves a backup behind") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const auto doc = library.document("T-0001", true);
    library.remove("T-0001", doc->rev);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));
    CHECK(countFiles(dir.file(".tickink/backup/tasks")) == 1);
    CHECK(catchError([&] { library.document("T-0001", true); })->code == errors::kDocNotFound);
    // 删除之后索引里也不能还留着它：作废缓存之后，重扫必须真的重建。
    Query query;
    query.scope = Scope::collection("tasks");
    CHECK(test::query(library, query, true).items.empty());

    // 再删一次：文档已经在索引里没有了，按不存在处理。
    CHECK(catchError([&] { library.remove("T-0001", doc->rev); })->code == errors::kDocNotFound);
}

TEST_CASE("backups keep one copy per ten minutes and prune to twenty") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    // 十分钟内连续覆盖两次，只留第一份副本。
    auto rev = library.document("T-0001", true)->rev;
    rev = library.patch("T-0001", fields({{"state", text("done")}}), rev).data->rev;
    rev = library.patch("T-0001", fields({{"priority", text("high")}}), rev).data->rev;
    CHECK(countFiles(dir.file(".tickink/backup/tasks")) == 1);

    // 删除前的副本不受这个限制。
    library.remove("T-0001", rev);
    CHECK(countFiles(dir.file(".tickink/backup/tasks")) == 2);

    // 上限：预先放 25 份副本，修改时间从半小时前排到几分钟前，再触发一次清理。
    dir.write("tasks/T-0002.md", kDoc);
    const auto now = std::filesystem::file_time_type::clock::now();
    std::vector<std::filesystem::path> seeded;
    for (int i = 0; i < 25; ++i) {
        char name[64] = {};
        std::snprintf(name, sizeof name, "tasks/T-0002.%012x.md", i);
        dir.write(std::string(".tickink/backup/") + name, "old");
        seeded.push_back(dir.file(std::string(".tickink/backup/") + name));
        std::filesystem::last_write_time(seeded.back(), now - std::chrono::minutes(30 - i));
    }
    Library again(dir.path);
    again.remove("T-0002", again.document("T-0002", true)->rev);
    // T-0002 只留 20 份：删的是最旧的 6 份，这次删除前留的那份还在。T-0001 的两份不受影响。
    CHECK(countBackups(dir, "T-0002") == 20);
    for (int i = 0; i < 25; ++i) {
        INFO(i);
        CHECK(std::filesystem::exists(seeded[static_cast<std::size_t>(i)]) == (i >= 6));
    }
    CHECK(countFiles(dir.file(".tickink/backup/tasks")) == 20 + 2);
}

TEST_CASE("a backup that cannot be written is reported and does not block the save") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    // 用一个同名文件占住备份目录，副本就写不进去。
    dir.write(".tickink/backup", "in the way");
    std::vector<std::string> logged;
    Library library(dir.path, [&](std::string_view message) { logged.emplace_back(message); });

    library.patch("T-0001", fields({{"state", text("done")}}), library.document("T-0001", true)->rev);
    // 保存照常落盘，失败只在日志里说一声。
    CHECK(dir.read("tasks/T-0001.md").find("state: done\n") != std::string::npos);
    REQUIRE(logged.size() == 1);
    CHECK(logged[0].find("backup directory") != std::string::npos);
}

// 保存进行到留副本的时候，别的程序写了这篇文档。用一个同名文件占住备份目录，留副本失败时会走一次日志，
// 就在日志回调里模拟那次外部写入。
TEST_CASE("a document written by another program while a save is under way is not overwritten") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    dir.write(".tickink/backup", "in the way");
    const std::string external = std::string(kDoc) + "\n外部追加\n";
    bool written = false;
    Library library(dir.path, [&](std::string_view) {
        if (written) return;
        written = true;
        dir.write("tasks/T-0001.md", external);
    });
    const auto rev = library.document("T-0001", true)->rev;

    const auto conflict = catchError([&] { library.patch("T-0001", fields({{"state", text("done")}}), rev); });
    REQUIRE(written);
    REQUIRE(conflict);
    CHECK(conflict->code == errors::kRevConflict);
    // 磁盘上是外部写的那一版，不是这次保存的内容。
    CHECK(dir.read("tasks/T-0001.md") == external);

    // 用户选择覆盖：带着磁盘上现在的 rev 再存一次，这一版要先留副本。冲突那一次没有用掉 10 分钟的窗口。
    const std::string current = revToString(hashContent(external));
    CHECK(paramOf(*conflict, "rev") == current);
    dir.remove(".tickink/backup");
    library.patch("T-0001", fields({{"state", text("done")}}), current);
    CHECK(dir.read("tasks/T-0001.md").find("state: done\n") != std::string::npos);
    CHECK(countFiles(dir.file(".tickink/backup/tasks")) == 1);
    CHECK(dir.read(".tickink/backup/tasks/T-0001." + current.substr(0, 12) + ".md") == external);
}

TEST_CASE("a document changed by another program while its deletion is under way is kept") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    dir.write(".tickink/backup", "in the way");
    const std::string external = std::string(kDoc) + "\n外部追加\n";
    Library library(dir.path, [&](std::string_view) { dir.write("tasks/T-0001.md", external); });
    const auto rev = library.document("T-0001", true)->rev;

    const auto conflict = catchError([&] { library.remove("T-0001", rev); });
    REQUIRE(conflict);
    CHECK(conflict->code == errors::kRevConflict);
    CHECK(dir.read("tasks/T-0001.md") == external);
}

TEST_CASE("a collection with configuration errors refuses writes") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/collection.yaml", "type: task\nidPrefix: T\nidPrefix2: x\n");
    dir.write("types/other.yaml", "fields: {}\n");
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    // 前缀重复：两个集合抢同一个前缀。
    dir.write("extra/collection.yaml", "type: task\nidPrefix: T\n");
    dir.write("extra/T-0002.md", kDoc);
    Library broken(dir.path);
    CHECK(broken.collection("tasks", true).configError);
    CHECK(catchError([&] { broken.create("tasks", "", {{"title", text("x")}}); })->code == errors::kConfigInvalid);
    CHECK(catchError([&] {
        broken.patch("T-0001", fields({{"state", text("done")}}), broken.document("T-0001", true)->rev);
    })->code == errors::kConfigInvalid);
}

TEST_CASE("concurrent creates get distinct numbers") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    constexpr int kThreads = 8;
    std::vector<std::thread> threads;
    std::atomic<int> created{0};
    threads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([&library, &created, i] {
            try {
                library.create("tasks", "", {{"title", text("并发 " + std::to_string(i))}});
                ++created;
            } catch (const Error&) {
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    CHECK(created.load() == kThreads);

    std::vector<std::string> files;
    std::error_code ec;
    std::filesystem::directory_iterator it(dir.file("tasks"), ec);
    for (const std::filesystem::directory_entry& entry : it) {
        const std::string name = platform::pathToUtf8(entry.path().filename());
        if (name.size() > 3 && name.substr(name.size() - 3) == ".md") files.push_back(name);
    }
    CHECK(files.size() == kThreads);
    std::sort(files.begin(), files.end());
    CHECK(std::unique(files.begin(), files.end()) == files.end());
}

TEST_CASE("two saves with the same rev: one wins, one is a conflict") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    std::atomic<int> ok{0};
    std::atomic<int> conflict{0};
    const auto save = [&](const char* value) {
        try {
            library.patch("T-0001", fields({{"state", text(value)}}), rev);
            ++ok;
        } catch (const Error& error) {
            if (error.code == errors::kRevConflict) ++conflict;
        }
    };
    std::thread first([&] { save("done"); });
    std::thread second([&] { save("todo"); });
    first.join();
    second.join();
    CHECK(ok.load() == 1);
    CHECK(conflict.load() == 1);
}

TEST_CASE("patch latency on a large library", "[.][bench]") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    for (int i = 1; i <= 5000; ++i) {
        char name[64] = {};
        std::snprintf(name, sizeof name, "tasks/T-%04d.md", i);
        dir.write(name, test::task(name, "state: todo\n"));
    }
    Library library(dir.path);
    // 刚写出来的文件在 2 秒的“修改时间窗口”里，重扫会逐个读内容比对哈希。
    // 这里等过这个窗口，量到的才是真实库的日常开销。
    std::this_thread::sleep_for(std::chrono::milliseconds(2200));
    library.info(true);
    const auto doc = library.document("T-2500", true);
    const auto start = std::chrono::steady_clock::now();
    library.patch("T-2500", fields({{"state", text("done")}}), doc->rev);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    WARN("patch on 5000 documents took " << elapsed.count() << " ms");
    CHECK(elapsed.count() < 1000);
}

TEST_CASE("create refuses a folder inside another collection") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/sub/collection.yaml", "type: task\nidPrefix: S\n");
    dir.write("tasks/sub/deep/.keep", "");
    Library library(dir.path);

    // 编号按外层 tasks 分配，文件却会落进 tasks/sub 的地盘。
    const std::optional<Error> nested =
        catchError([&] { library.create("tasks", "sub/deep", {{"title", text("嵌套")}}); });
    REQUIRE(nested.has_value());
    CHECK(nested->code == errors::kPathInvalid);
    CHECK(paramOf(*nested, "folder") == "sub/deep");

    // 直接落在子集合的根上也不行。
    CHECK(catchError([&] { library.create("tasks", "sub", {{"title", text("子集合")}}); })->code ==
          errors::kPathInvalid);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/sub/T-0001.md")));
}

TEST_CASE("a field is a single line of printable text, and anything else is refused without touching the file") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);
    const std::string before = dir.read("tasks/T-0001.md");
    const auto fieldOf = [](const Issue& issue) {
        for (const Issue::Param& param : issue.params) {
            if (param.first == "field") return param.second;
        }
        return std::string("<missing>");
    };

    struct Case {
        const char* field;
        std::string value;
    };
    // 引用以前接受任意标量：带控制字符的多行值会被写成不合规范的 YAML，别的解析器读不回来。
    const Case cases[] = {
        {"parent", "T-0002\n\n\n"},
        {"parent", "T-0002\nT-0003"},
        {"parent", "T-0002\x01"},
        {"title", "a\x01" "b"},
        {"title", "a\x7F" "b"},
        {"assignee", "a\x01" "b"},
    };
    for (const Case& item : cases) {
        INFO(item.field << " = [" << item.value << ']');
        const auto error = catchError([&] {
            library.patch("T-0001", fields({{item.field, text(item.value)}}), library.document("T-0001", true)->rev);
        });
        REQUIRE(error.has_value());
        CHECK(error->code == errors::kDocInvalid);
        REQUIRE_FALSE(error->details.empty());
        CHECK(error->details[0].code == issue_code::kDocFieldInvalid);
        CHECK(fieldOf(error->details[0]) == item.field);
        CHECK(dir.read("tasks/T-0001.md") == before);
    }

    // 引用列表里的每一项也是。
    const auto list = catchError([&] {
        library.patch("T-0001", fields({{"depends", strings({"T-0002", "T-0003\n"})}}), library.document("T-0001", true)->rev);
    });
    REQUIRE(list.has_value());
    CHECK(list->code == errors::kDocInvalid);
    CHECK(dir.read("tasks/T-0001.md") == before);

    // 制表符没问题：它能原样写进 YAML。
    const auto tabbed = library.patch("T-0001", fields({{"title", text("a\tb")}}), library.document("T-0001", true)->rev);
    CHECK(tabbed.data->field("title")->text == "a\tb");
}

TEST_CASE("an empty tags value means no tags") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 空值\ntags:\n---\n");
    dir.write("tasks/T-0002.md", "---\ntype: task\ntitle: 空串\ntags: \"\"\n---\n");
    Library library(dir.path);

    for (const char* id : {"T-0001", "T-0002"}) {
        const auto doc = library.document(id, true);
        CHECK(doc->tags.empty());
        CHECK_FALSE(doc->hasErrors());
    }
}

TEST_CASE("a reference list item containing a comma stays one item") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-0002]\n"));
    Library library(dir.path);

    const auto saved = library.patch("T-0001", fields({{"depends", strings({"T-0002,T-0003"})}}),
                                     library.document("T-0001", true)->rev);
    const FieldValue* block = saved.data->field("depends");
    REQUIRE(block != nullptr);
    REQUIRE(block->sequence.size() == 1);
    CHECK(block->sequence[0].text == "T-0002,T-0003");
    CHECK(dir.read("tasks/T-0001.md").find("depends: [\"T-0002,T-0003\"]") != std::string::npos);
}

TEST_CASE("renameNoReplace refuses to overwrite an existing file") {
    test::TempDir dir;
    dir.write("a.txt", "old");
    dir.write("b.txt", "new");

    // 目标已经存在：报错，两个文件都不动。附件上传靠这一步实现“重名换序号”。
    CHECK(platform::renameNoReplace(dir.file("b.txt"), dir.file("a.txt")));
    CHECK(dir.read("a.txt") == "old");
    CHECK(dir.read("b.txt") == "new");

    CHECK_FALSE(platform::renameNoReplace(dir.file("b.txt"), dir.file("c.txt")));
    CHECK(dir.read("c.txt") == "new");
    CHECK_FALSE(std::filesystem::exists(dir.file("b.txt")));
}

TEST_CASE("renameNoReplace moves a directory and refuses to replace one") {
    test::TempDir dir;
    dir.write("from/inner.txt", "x");
    dir.write("taken/inner.txt", "y");

    // 目标已经是一个目录：不覆盖，两边都不动。
    CHECK(platform::renameNoReplace(dir.file("from"), dir.file("taken")));
    CHECK(dir.read("from/inner.txt") == "x");
    CHECK(dir.read("taken/inner.txt") == "y");

    CHECK_FALSE(platform::renameNoReplace(dir.file("from"), dir.file("elsewhere")));
    CHECK_FALSE(std::filesystem::exists(dir.file("from")));
    CHECK(dir.read("elsewhere/inner.txt") == "x");
}

TEST_CASE("move puts a document under another document, sub-folder and all") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/T-0001/T-0003.md", test::task("T-0003"));
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    const Library::DocumentContent moved = library.move("T-0001", "T-0002", rev);
    CHECK(moved.data->id == "T-0001");
    CHECK(moved.data->number == "T-0001");
    CHECK(moved.data->folder == "T-0002");
    CHECK(moved.data->path == "tasks/T-0002/T-0001.md");
    CHECK(moved.data->parentNumber == "T-0002");
    CHECK(moved.data->childFolder == "T-0002/T-0001");
    CHECK(moved.data->rev == rev);

    // 盘上：文件进了另一篇的同名文件夹，自己的子项文件夹整个跟过去，内容一个字节没动。
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));
    CHECK(dir.read("tasks/T-0002/T-0001.md") == test::task("T-0001"));
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001")));
    CHECK(dir.read("tasks/T-0002/T-0001/T-0003.md") == test::task("T-0003"));

    // 索引和重新起一个库看到的一样：子项的上级不变，旧路径不再在索引里。
    Library reopened(dir.path);
    CHECK(test::describeAll(library, "tasks") == test::describeAll(reopened, "tasks"));
    CHECK(library.document("T-0003", true)->parentNumber == "T-0001");
    CHECK(catchError([&] { library.document("~tasks/T-0001.md", true); })->code == errors::kDocNotFound);
}

TEST_CASE("move builds the missing level, and moves back to the root or into a group folder") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/归档/.keep", "");
    Library library(dir.path);

    // 另一篇的同名文件夹还没有：建一层。
    const std::string rev = library.document("T-0001", true)->rev;
    CHECK(library.move("T-0001", "T-0002", rev).data->folder == "T-0002");
    CHECK(std::filesystem::is_directory(dir.file("tasks/T-0002")));

    CHECK(library.move("T-0001", "", rev).data->folder.empty());
    CHECK(std::filesystem::exists(dir.file("tasks/T-0001.md")));
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0002/T-0001.md")));

    CHECK(library.move("T-0001", "归档", rev).data->path == "tasks/归档/T-0001.md");

    // 父目录不在的不建：一次只建一层，和新建文件夹一样。
    const std::string rev2 = library.document("T-0002", true)->rev;
    CHECK(catchError([&] { library.move("T-0002", "没有/这一层", rev2); })->code == errors::kPathInvalid);
    CHECK(std::filesystem::exists(dir.file("tasks/T-0002.md")));
}

TEST_CASE("move refuses what would break the tree") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0001/T-0002.md", test::task("T-0002"));
    dir.write("tasks/T-0001/T-0002/T-0003.md", test::task("T-0003"));
    dir.write("tasks/T-0001/分组/.keep", "");
    dir.write("tasks/.藏/.keep", "");
    dir.write("tasks/别的集合/collection.yaml", "type: task\nidPrefix: X\n");
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    // 自己的子文件夹，和它里面的任何一层。
    CHECK(catchError([&] { library.move("T-0001", "T-0001", rev); })->code == errors::kPathInvalid);
    CHECK(catchError([&] { library.move("T-0001", "T-0001/分组", rev); })->code == errors::kPathInvalid);
    CHECK(catchError([&] { library.move("T-0001", "T-0001/T-0002", rev); })->code == errors::kPathInvalid);
    // 点开头的文件夹扫描时跳过，放进去文档就从库里消失。
    CHECK(catchError([&] { library.move("T-0001", ".藏", rev); })->code == errors::kPathInvalid);
    CHECK(catchError([&] { library.createFolder("tasks", "a/.b"); })->code == errors::kPathInvalid);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/a")));
    // 别的集合里的不行：目标自己带着 collection.yaml，新建文件夹也不认它。
    CHECK(catchError([&] { library.move("T-0001", "别的集合", rev); })->code == errors::kPathInvalid);
    CHECK(catchError([&] { library.createFolder("tasks", "别的集合"); })->code == errors::kPathInvalid);
    // 都没动。
    CHECK(std::filesystem::exists(dir.file("tasks/T-0001.md")));
    CHECK(std::filesystem::exists(dir.file("tasks/T-0001/T-0002.md")));
}

TEST_CASE("move checks rev, refuses documents without a number, and shrugs at the current folder") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/会议记录.md", test::task("T-0001"));
    Library library(dir.path);

    // 在盘上改过：和保存、删除一样报冲突，带上当前的 rev，什么都不动。
    const std::string stale = library.document("T-0001", true)->rev;
    dir.write("tasks/T-0001.md", test::task("T-0001") + "\n改过了\n");
    const auto conflict = catchError([&] { library.move("T-0001", "", stale); });
    REQUIRE(conflict.has_value());
    CHECK(conflict->code == errors::kRevConflict);
    CHECK(paramOf(*conflict, "rev") == library.document("T-0001", true)->rev);

    // 没有可用编号的文档：句柄就是路径，挪了就对不上。
    const auto numbered = library.document("~tasks/会议记录.md", true);
    CHECK(catchError([&] { library.move("~tasks/会议记录.md", "", numbered->rev); })->code == errors::kDocNotEditable);

    // 目标就是现在所在的文件夹：不动盘，按成功返回。
    const std::string rev = library.document("T-0001", true)->rev;
    const auto same = library.move("T-0001", "", rev);
    CHECK(same.data->path == "tasks/T-0001.md");
    CHECK(dir.read("tasks/T-0001.md") == test::task("T-0001") + "\n改过了\n");

    CHECK(catchError([&] { library.move("T-9999", "", rev); })->code == errors::kDocNotFound);
}

TEST_CASE("move puts the document back when its sub-folder cannot be moved") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/T-0001/T-0003.md", test::task("T-0003"));
    // 目标里已经有一个叫 T-0001 的文件：子文件夹挪不进去。
    dir.write("tasks/T-0002/T-0001", "占着");
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    const auto failed = catchError([&] { library.move("T-0001", "T-0002", rev); });
    REQUIRE(failed.has_value());
    CHECK(failed->code == errors::kWriteFailed);
    // 文件挪回去了，子项原地不动，占位的文件也没被盖掉。
    CHECK(dir.read("tasks/T-0001.md") == test::task("T-0001"));
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0002/T-0001.md")));
    CHECK(std::filesystem::exists(dir.file("tasks/T-0001/T-0003.md")));
    CHECK(dir.read("tasks/T-0002/T-0001") == "占着");
    CHECK(library.document("T-0001", true)->path == "tasks/T-0001.md");
}

TEST_CASE("a body is written with the file's dominant line endings") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 手写一个 CRLF 文件：frontmatter 和正文都是 CRLF。
    dir.write("tasks/T-0001.md",
              "---\r\ntype: task\r\ntitle: 任务 T-0001\r\nstate: todo\r\n---\r\n\r\n第一行\r\n第二行\r\n");
    Library library(dir.path);

    // 浏览器把 textarea 的行尾统一成 LF，保存时按文件的主导行尾写回去。
    const std::string rev = library.document("T-0001", true)->rev;
    const Library::DocumentContent saved = library.patch("T-0001", Library::DocEdit{std::string("\n第一行改\n第二行\n"), {}, false}, rev);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\r\ntype: task\r\ntitle: 任务 T-0001\r\nstate: todo\r\n---\r\n\r\n第一行改\r\n第二行\r\n");
    CHECK(saved.body == "\r\n第一行改\r\n第二行\r\n");

    // LF 文件保持 LF。
    dir.write("tasks/T-0002.md", "---\ntype: task\ntitle: 任务 T-0002\n---\n\n第一行\n第二行\n");
    const std::string rev2 = library.document("T-0002", true)->rev;
    library.patch("T-0002", Library::DocEdit{std::string("\n第一行改\n第二行\n"), {}, false}, rev2);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0002.md")) ==
          "---\ntype: task\ntitle: 任务 T-0002\n---\n\n第一行改\n第二行\n");
}

TEST_CASE("a body with a single newline follows the file's line endings") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 正文里没有换行，判不出主导行尾：看文件。frontmatter 是 CRLF。
    dir.write("tasks/T-0001.md", "---\r\ntype: task\r\ntitle: 任务\r\n---\r\n正文");
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    library.patch("T-0001", Library::DocEdit{std::string("正文\n新行"), {}, false}, rev);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\r\ntype: task\r\ntitle: 任务\r\n---\r\n正文\r\n新行");
}

TEST_CASE("a mixed-ending body that did not change is kept byte for byte") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 正文混着 CRLF 和 LF：只改字段、正文原样（被浏览器统一成了 LF）送回的保存，
    // 按归一后的形式比出内容没变，整段正文按原字节写回，行尾一处也不动。
    dir.write("tasks/T-0001.md",
              "---\ntype: task\ntitle: 任务 T-0001\nstate: todo\n---\n\n第一行\r\n第二行\n第三行\r\n");
    Library library(dir.path);

    const std::string rev = library.document("T-0001", true)->rev;
    const std::string sent = "\n第一行\n第二行\n第三行\n";
    const Library::DocumentContent saved =
        library.patch("T-0001", Library::DocEdit{sent, {{"state", text("done")}}, true}, rev);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\ntype: task\ntitle: 任务 T-0001\nstate: done\n---\n\n第一行\r\n第二行\n第三行\r\n");
    CHECK(saved.body == "\n第一行\r\n第二行\n第三行\r\n");
}

TEST_CASE("attachments are uploaded to files/ with a unique name") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    CHECK(library.uploadAttachment("T-0001", "截图.png", "one") == "/files/截图.png");
    CHECK(library.uploadAttachment("T-0001", "截图.png", "two") == "/files/截图-1.png");
    CHECK(library.uploadAttachment("T-0001", "截图.png", "three") == "/files/截图-2.png");
    CHECK(dir.read("files/截图.png") == "one");
    CHECK(dir.read("files/截图-2.png") == "three");

    // 临时文件不留下来。
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir.file("files"))) {
        CHECK(platform::pathToUtf8(entry.path().filename()).rfind(".upload-", 0) != 0);
    }
}

TEST_CASE("attachments go to the directory the type declares") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/task.yaml", std::string(test::kTaskType) + "attachments: tasks/assets\n");
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    CHECK(library.uploadAttachment("T-0001", "a.png", "png") == "/tasks/assets/a.png");
    CHECK(dir.read("tasks/assets/a.png") == "png");
}

TEST_CASE("attachment names are cleaned so they can go into a markdown link") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    // 路径分隔符、括号、# 都会破坏链接或找错文件，统一换成 -。
    CHECK(library.uploadAttachment("T-0001", "a/b.png", "x") == "/files/ab.png");
    CHECK(library.uploadAttachment("T-0001", "a(b)#c.png", "y") == "/files/a-b-c.png");
    CHECK(library.uploadAttachment("T-0001", " ../../etc.png", "z") == "/files/etc.png");
    CHECK(library.uploadAttachment("T-0001", "截图 (1).png", "v") == "/files/截图-1.png");
    CHECK(library.uploadAttachment("T-0001", "con.png", "w") == "/files/_con.png");
}

TEST_CASE("uploads reject what they cannot serve") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    const auto error = catchError([&] { library.uploadAttachment("T-0001", "run.exe", "x"); });
    REQUIRE(error);
    CHECK(error->code == errors::kFileTypeNotAllowed);

    const auto oversized = catchError([&] {
        library.uploadAttachment("T-0001", "big.png", std::string(20u * 1024u * 1024u + 1, 'x'));
    });
    REQUIRE(oversized);
    CHECK(oversized->code == errors::kPayloadTooLarge);

    // 清洗之后没有名字。
    const auto unnamed = catchError([&] { library.uploadAttachment("T-0001", "///", "x"); });
    REQUIRE(unnamed);
    CHECK(unnamed->code == errors::kBadRequest);

    const auto missing = catchError([&] { library.uploadAttachment("T-9999", "a.png", "x"); });
    REQUIRE(missing);
    CHECK(missing->code == errors::kDocNotFound);

    // 失败不建目录、不留文件。
    CHECK_FALSE(std::filesystem::exists(dir.file("files")));
}

TEST_CASE("uploads accept mixed-case extensions and long names, but not a bare extension") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    // 只剩扩展名的名字没有“文件名”可言，落盘还会是隐藏文件：按缺名字拒绝，而不是报扩展名不许可。
    const auto bare = catchError([&] { library.uploadAttachment("T-0001", ".png", "x"); });
    REQUIRE(bare);
    CHECK(bare->code == errors::kBadRequest);
    CHECK(paramOf(*bare, "param") == "name");
    CHECK_FALSE(std::filesystem::exists(dir.file("files")));

    // 扩展名不分大小写：清洗保住大写，按小写的扩展名判类型，落盘的名字原样带着 .PNG。
    const std::string photo = library.uploadAttachment("T-0001", "photo.PNG", "png");
    CHECK(photo.compare(photo.size() - std::string("/photo.PNG").size(), std::string::npos, "/photo.PNG") == 0);
    CHECK(dir.read(photo.substr(1)) == "png");

    // 大写的 exe 照样拦下。
    const auto exe = catchError([&] { library.uploadAttachment("T-0001", "run.EXE", "x"); });
    REQUIRE(exe);
    CHECK(exe->code == errors::kFileTypeNotAllowed);

    // 超长的多字节名字截到上限，不切断 UTF-8 序列，扩展名保住。
    std::string longName;
    for (int i = 0; i < 21; ++i) longName += "\xE6\x88\xAA\xE5\x9B\xBE";  // 截图
    longName += ".png";
    REQUIRE(longName.size() >= 130);
    const std::string longPath = library.uploadAttachment("T-0001", longName, "png");
    const std::string fileName = longPath.substr(longPath.rfind('/') + 1);
    CHECK(fileName.size() <= 120);
    CHECK(isValidUtf8(fileName));
    CHECK(fileName.ends_with(".png"));
    CHECK(dir.read(longPath.substr(1)) == "png");
}

TEST_CASE("concurrent uploads of the same name all get their own file") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    constexpr int kThreads = 8;
    std::vector<std::string> paths(kThreads);
    std::vector<std::string> payloads;
    payloads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i) payloads.push_back("payload-" + std::to_string(i));

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([&, i] { paths[static_cast<std::size_t>(i)] = library.uploadAttachment("T-0001", "same.png", payloads[static_cast<std::size_t>(i)]); });
    }
    for (std::thread& thread : threads) thread.join();

    std::sort(paths.begin(), paths.end());
    CHECK(std::adjacent_find(paths.begin(), paths.end()) == paths.end());
    for (const std::string& path : paths) {
        CHECK(path.compare(0, 7, "/files/") == 0);
        CHECK(std::filesystem::exists(dir.file(path.substr(1))));
    }
}

TEST_CASE("uploading to a document the snapshot has not seen yet rescans first") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);

    // 外部刚建的文档。重扫有节流，上传按节流取快照，里面还没有 T-0001：找不到才强制重扫。
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    CHECK(library.uploadAttachment("T-0001", "a.png", "png") == "/files/a.png");
    CHECK(dir.read("files/a.png") == "png");
}

TEST_CASE("deleting a field removes the key and does not refill its default") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 任务\nstate: todo\npriority: high\n---\n");
    Library library(dir.path);

    // 看板拖到“未设置”列发的就是这一下：删键，`default: todo` 不会把它补回来。
    const std::string rev = library.document("T-0001", true)->rev;
    const Library::DocumentContent cleared = library.patch("T-0001", fields({{"state", std::nullopt}}), rev);
    CHECK(cleared.data->field("state") == nullptr);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\ntype: task\ntitle: 任务\npriority: high\n---\n");

    // 拖回某一列时才重新写这个键；新键按 M2 的规则追加在 frontmatter 末尾。
    library.patch("T-0001", fields({{"state", text("doing")}}), cleared.data->rev);
    CHECK(withoutManagedTimes(dir.read("tasks/T-0001.md")) ==
          "---\ntype: task\ntitle: 任务\npriority: high\nstate: doing\n---\n");
}

TEST_CASE("a saved document is in the index right away, without a rescan") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    std::string rev = library.document("T-0001", false)->rev;
    rev = library.patch("T-0001", fields({{"state", text("done")}, {"title", text("做完登录")}}), rev).data->rev;

    // 都不强制重扫：读请求走节流，拿到的是保存时换进快照的那一篇。筛选和聚合跟着它走。
    const auto doc = library.document("T-0001", false);
    CHECK(doc->rev == rev);
    CHECK(doc->title == "做完登录");
    CHECK(doc->field("state")->text == "done");
    CHECK(library.readDocument("T-0001", false).body == "\n正文\n");
    CHECK(test::query(library, withState("done"), false).total == 1);
    CHECK(test::query(library, withState("doing"), false).total == 0);

    Query all;
    all.scope = Scope::collection("tasks");
    const Facets facets = test::facets(library, all, false);
    CHECK(countOf(facets, "state", "done") == 1);
    CHECK(countOf(facets, "state", "doing") == 0);

    // 连着再存，正文和字段一起：上一笔返回的 rev 直接能用，不用等重扫。
    Library::DocEdit edit;
    edit.body = "## 新正文\n";
    edit.fields.emplace_back("state", text("todo"));
    edit.hasFields = true;
    rev = library.patch("T-0001", edit, rev).data->rev;
    CHECK(library.document("T-0001", false)->rev == rev);
    CHECK(library.document("T-0001", false)->field("state")->text == "todo");
    CHECK(library.readDocument("T-0001", false).body == "## 新正文\n");
    CHECK(test::query(library, withState("todo"), false).total == 1);
    CHECK(countOf(test::facets(library, all, false), "state", "todo") == 1);
    const std::string swapped = test::describe(*library.document("T-0001", false));

    // 强制重扫读的是同一个文件：换进去的那一篇要和重新读出来的一模一样。
    library.info(true);
    CHECK(test::describe(*library.document("T-0001", false)) == swapped);
}

TEST_CASE("a document with an unusable file name keeps its file-name problem after a save") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/会议记录.md", "---\ntype: task\ntitle: 会议\nstate: doing\n---\n");
    Library library(dir.path);
    const std::string id = "~tasks/会议记录.md";

    const std::string rev = library.document(id, false)->rev;
    library.patch(id, fields({{"state", text("done")}}), rev);

    // 文件名的错误以前靠下一次重扫补回来。换进快照的那一篇自己就带着它，和重新读出来的一样。
    const auto doc = library.document(id, false);
    CHECK(doc->field("state")->text == "done");
    REQUIRE(doc->hasErrors());
    const std::string swapped = test::describe(*doc);
    library.info(true);
    CHECK(test::describe(*library.document(id, false)) == swapped);
}

TEST_CASE("saving a document the snapshot has not seen yet rescans first") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", kDoc);
    Library library(dir.path);

    const std::string rev = library.document("T-0001", false)->rev;
    // 外部把文件挪成了另一个编号。重扫有节流，快照里还没有 T-0005；rev 是内容的哈希，挪动不改它。
    std::filesystem::rename(dir.file("tasks/T-0001.md"), dir.file("tasks/T-0005.md"));
    const Library::DocumentContent saved = library.patch("T-0005", fields({{"state", text("done")}}), rev);
    CHECK(saved.data->id == "T-0005");
    CHECK(dir.read("tasks/T-0005.md").find("state: done\n") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));

    // 旧编号已经不在了，强制重扫之后也找不到。
    CHECK(catchError([&] { library.patch("T-0001", fields({{"state", text("todo")}}), rev); })->code ==
          errors::kDocNotFound);
}

TEST_CASE("saves and rescans running together keep the index in step with the disk") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 每个线程负责自己的一批文档，照前端的用法：读当前的 rev，再保存。
    constexpr int kDocs = 40;
    constexpr int kWriters = 4;
    constexpr int kRounds = 2;
    const char* const values[] = {"todo", "doing", "done"};
    for (int number = 1; number <= kDocs; ++number) {
        char name[64] = {};
        std::snprintf(name, sizeof name, "tasks/T-%04d.md", number);
        dir.write(name, test::task(name, "state: todo\n"));
        // 刚写出来的文件在“修改时间窗口”里，每次重扫都要重读一遍。拨到一小时前，像真实的库：
        // 之后只有刚保存过的那一篇会被重读。
        std::filesystem::last_write_time(dir.file(name), std::filesystem::file_time_type::clock::now() -
                                                              std::chrono::hours(1));
    }
    Library library(dir.path);
    library.info(true);

    const auto idOf = [](int number) {
        char id[16] = {};
        std::snprintf(id, sizeof id, "T-%04d", number);
        return std::string(id);
    };

    std::atomic<bool> done{false};
    std::atomic<int> failed{0};
    const auto write = [&](int index) {
        for (int round = 0; round < kRounds; ++round) {
            for (int number = index + 1; number <= kDocs; number += kWriters) {
                try {
                    const std::string id = idOf(number);
                    const std::string rev = library.document(id, false)->rev;
                    library.patch(id, fields({{"state", text(values[round % 3])}}), rev);
                } catch (const Error&) {
                    // 快照要是落后于磁盘，读到的是旧 rev，保存就成了冲突。
                    ++failed;
                }
            }
        }
    };
    // 读的线程强制重扫、再读一篇，和保存抢同一把重扫锁。读到的 rev 必须和盘上的内容对得上。
    const auto read = [&] {
        Query query;
        query.scope = Scope::collection("tasks");
        query.pageSize = 500;
        int number = 1;
        while (!done.load()) {
            try {
                library.info(true);
                if (test::query(library, query, false).total != static_cast<std::size_t>(kDocs)) ++failed;
                const Library::DocumentContent content = library.readDocument(idOf(number), false);
                if (revToString(hashContent(content.raw)) != content.data->rev) ++failed;
            } catch (const Error&) {
                ++failed;
            }
            // 这里要的是和保存交错，不是把重扫锁压满：保存写完之后要拿着它发布快照，读的不歇手保存就一直排队。
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            number = number % kDocs + 1;
        }
    };

    std::vector<std::thread> threads;
    for (int index = 0; index < kWriters; ++index) threads.emplace_back(write, index);
    threads.emplace_back(read);
    threads.emplace_back(read);
    for (int index = 0; index < kWriters; ++index) threads[static_cast<std::size_t>(index)].join();
    done.store(true);
    threads[static_cast<std::size_t>(kWriters)].join();
    threads[static_cast<std::size_t>(kWriters) + 1].join();
    CHECK(failed.load() == 0);

    // 都停下来之后强制重扫：每一篇都是盘上的最后一次保存。
    for (int number = 1; number <= kDocs; ++number) {
        INFO(number);
        const std::string id = idOf(number);
        const auto doc = library.document(id, true);
        CHECK(doc->field("state")->text == values[(kRounds - 1) % 3]);
        CHECK(revToString(hashContent(library.readDocument(id, false).raw)) == doc->rev);
    }
}
