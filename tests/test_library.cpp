#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "support/describe.hpp"
#include "support/queries.hpp"
#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/projection.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;

namespace {

const Issue* find(const std::vector<Issue>& issues, std::string_view code) {
    for (const Issue& issue : issues) {
        if (issue.code == code) return &issue;
    }
    return nullptr;
}

std::vector<std::string> list(Library& library, const std::string& collection) {
    Query query;
    query.scope = Scope::collection(collection);
    query.pageSize = 500;
    std::vector<std::string> out;
    for (const auto& doc : test::query(library, query, true).items) out.push_back(doc->id);
    return out;
}

std::string param(const Issue& issue, std::string_view key) {
    for (const Issue::Param& entry : issue.params) {
        if (entry.first == key) return entry.second;
    }
    return std::string("<missing>");
}

#ifdef _WIN32
std::string quoted(const std::filesystem::path& path) { return "\"" + platform::pathToUtf8(path) + "\""; }
#endif

// 建一个指向 target 的目录链接。Windows 上用目录联接，不用管理员权限；POSIX 上用符号链接。
// 删它只删链接本身，所以 Windows 上必须用 rmdir，不能用 remove_all。
void makeDirectoryLink(const std::filesystem::path& link, const std::filesystem::path& target) {
#ifdef _WIN32
    std::system(("cmd /c mklink /J " + quoted(link) + " " + quoted(target) + " > nul").c_str());
#else
    std::filesystem::create_directory_symlink(target, link);
#endif
}

void removeDirectoryLink(const std::filesystem::path& link) {
#ifdef _WIN32
    std::system(("cmd /c rmdir " + quoted(link)).c_str());
#else
    std::filesystem::remove(link);
#endif
}

}  // namespace

TEST_CASE("a library loads its types, collections and documents") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: doing\npriority: high\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: todo\ntags: [frontend, auth]\n"));
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: done\n"));

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    CHECK(info.issues.empty());
    CHECK_FALSE(info.path.empty());
    REQUIRE(info.collections.size() == 1);

    const CollectionDef& tasks = info.collections[0];
    CHECK(tasks.name == "tasks");
    CHECK(tasks.typeName == "task");
    CHECK(tasks.idPrefix == "T");
    CHECK(tasks.storage == "folder");
    CHECK(tasks.defaultView == "list");
    CHECK_FALSE(tasks.configError);
    CHECK(tasks.docCount == 3);
    CHECK_FALSE(tasks.rawHtml);

    // views 整段归呈现管，库只保证原样递过去，连 null 也是 null。
    REQUIRE(tasks.views.isSequence());
    REQUIRE(tasks.views.sequence.size() == 2);
    CHECK(tasks.views.sequence[0].find("view")->text == "table");
    const FieldValue* order = tasks.views.sequence[1].find("order");
    REQUIRE(order != nullptr);
    CHECK(order->sequence[3].kind == FieldValue::Kind::Null);

    // 子文件夹树只列有文档的文件夹。
    REQUIRE(tasks.folders.size() == 1);
    CHECK(tasks.folders[0].path == "官网改版");
    CHECK(tasks.folders[0].docCount == 1);
    CHECK(tasks.folders[0].children.empty());

    CHECK((list(library, "tasks") == std::vector<std::string>{"T-0001", "T-0002", "T-0003"}));

    const auto doc = library.document("T-0001", false);
    REQUIRE(doc != nullptr);
    CHECK(doc->id == "T-0001");
    CHECK(doc->collection == "tasks");
    CHECK(doc->folder.empty());
    CHECK(doc->path == "tasks/T-0001.md");
    CHECK(doc->typeName == "task");
    CHECK(doc->title == "任务 T-0001");
    CHECK(doc->rev.size() == 16);
    CHECK(doc->field("state")->text == "doing");
    CHECK(doc->editability == DocEditability::Editable);
    CHECK_FALSE(doc->hasErrors());
    CHECK(library.document("T-0003", false)->folder == "官网改版");

    // 类型定义也读得出来。
    const std::optional<TypeDef> type = library.type("task", false);
    REQUIRE(type.has_value());
    CHECK(type->valid());
    CHECK(type->field("state") != nullptr);
    CHECK_FALSE(library.type("note", false).has_value());

    // 正文和原始文件读的是磁盘上此刻的内容。
    const Library::DocumentContent content = library.readDocument("T-0002", false);
    REQUIRE(content.data != nullptr);
    CHECK(content.body == "## 描述\n\n正文");
    CHECK(content.raw == test::task("T-0002", "state: todo\ntags: [frontend, auth]\n"));
    CHECK(content.data->tags == std::vector<std::string>{"frontend", "auth"});
}

TEST_CASE("documents are validated against their type and every problem names the line") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: nope\n"));
    dir.write("tasks/T-0002.md", "---\ntype: task\nstate: todo\n---\n");
    dir.write("tasks/T-0003.md", test::task("T-0003", "parent: T-0099\ndue: 2026-13-40\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", "mood: good\n"));
    dir.write("tasks/T-0005.md", "---\ntype: note\ntitle: 别的类型\n---\n");
    dir.write("tasks/T-0006.md", test::task("T-0006", "due:\n"));
    dir.write("tasks/T-0007.md", test::task("T-0007", "tags: [ok, \"a b\"]\n"));

    Library library(dir.path);

    // 值不合法：错误，行号指到出问题的那一行（文件的第 4 行）。
    const auto bad = library.document("T-0001", false);
    const Issue* invalid = find(bad->issues, issue_code::kDocFieldInvalid);
    REQUIRE(invalid != nullptr);
    CHECK(invalid->file == "tasks/T-0001.md");
    CHECK(invalid->line == 4);
    CHECK(param(*invalid, "field") == "state");
    CHECK(bad->editability == DocEditability::Editable);  // 能在属性面板里改
    CHECK(bad->hasErrors());

    // 必填字段缺失。
    const auto missing = library.document("T-0002", false);
    REQUIRE(find(missing->issues, issue_code::kDocFieldRequired) != nullptr);

    // 引用指向不存在的编号只是警告；日期不合法是错误。
    const auto refs = library.document("T-0003", false);
    const Issue* ref = find(refs->issues, issue_code::kDocRefNotFound);
    REQUIRE(ref != nullptr);
    CHECK(ref->severity == Issue::Severity::Warning);
    CHECK(param(*ref, "ref") == "T-0099");
    CHECK(ref->line == 4);
    REQUIRE(find(refs->issues, issue_code::kDocFieldInvalid) != nullptr);

    // 类型没声明的键原样保留，只提醒。
    const auto extra = library.document("T-0004", false);
    const Issue* undeclared = find(extra->issues, issue_code::kDocKeyUndeclared);
    REQUIRE(undeclared != nullptr);
    CHECK(undeclared->severity == Issue::Severity::Warning);
    CHECK_FALSE(extra->hasErrors());
    CHECK(extra->field("mood")->text == "good");

    // type 和集合不一致：结构问题，应用里只读。
    const auto foreign = library.document("T-0005", false);
    const Issue* mismatch = find(foreign->issues, issue_code::kDocTypeMismatch);
    REQUIRE(mismatch != nullptr);
    CHECK(param(*mismatch, "expected") == "task");
    CHECK(param(*mismatch, "actual") == "note");
    CHECK(foreign->editability == DocEditability::ReadOnly);

    // 没写值（key:）不等于空串。
    REQUIRE(find(library.document("T-0006", false)->issues, issue_code::kDocFieldInvalid) != nullptr);

    // 标签里不能有空白。写成列表时一个值就是一个标签。
    const auto tags = library.document("T-0007", false);
    REQUIRE(find(tags->issues, issue_code::kDocFieldInvalid) != nullptr);
    CHECK(tags->tags == std::vector<std::string>{"ok", "a b"});
}

TEST_CASE("a broken document is listed but read-only") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\nstate: doing\n"));
    dir.write("tasks/T-0002.md", "no frontmatter here\n");
    dir.write("tasks/T-0003.md", "---\ntype: task\ntitle: [unclosed\n---\n");

    Library library(dir.path);
    REQUIRE(library.info(false).collections[0].docCount == 3);
    for (const char* id : {"T-0001", "T-0002", "T-0003"}) {
        INFO(id);
        const auto doc = library.document(id, false);
        CHECK(doc->editability == DocEditability::ReadOnly);
        CHECK(doc->hasErrors());
    }
    REQUIRE(find(library.document("T-0001", false)->issues, issue_code::kDocKeyDuplicate) != nullptr);
    REQUIRE(find(library.document("T-0002", false)->issues, issue_code::kDocFrontmatterMissing) != nullptr);
    REQUIRE(find(library.document("T-0003", false)->issues, issue_code::kDocFrontmatterBroken) != nullptr);
}

TEST_CASE("the id falls back to the path when the file name is not a usable number") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/会议记录.md", test::task("会议记录"));
    dir.write("tasks/X-0002.md", test::task("X-0002"));
    dir.write("tasks/T-0003.md", test::task("T-0003"));
    dir.write("tasks/子目录/T-0003.md", test::task("T-0003"));

    Library library(dir.path);

    // 文件名不符合编号规则。
    const auto notes = library.document("~tasks/会议记录.md", false);
    REQUIRE(notes != nullptr);
    CHECK(notes->id == "~tasks/会议记录.md");
    REQUIRE(find(notes->issues, issue_code::kDocIdInvalid) != nullptr);
    CHECK(notes->editability == DocEditability::Editable);  // 正文和属性照常能改

    // 前缀和集合不一致。
    const auto wrong = library.document("~tasks/X-0002.md", false);
    REQUIRE(wrong != nullptr);
    const Issue* mismatch = find(wrong->issues, issue_code::kDocPrefixMismatch);
    REQUIRE(mismatch != nullptr);
    CHECK(param(*mismatch, "expected") == "T");
    CHECK(param(*mismatch, "actual") == "X");

    // 编号重复：两篇都标成错误，各用各的路径型 id，引擎不猜哪一篇是对的。
    REQUIRE(library.document("~tasks/T-0003.md", false) != nullptr);
    REQUIRE(library.document("~tasks/子目录/T-0003.md", false) != nullptr);
    CHECK(find(library.document("~tasks/T-0003.md", false)->issues, issue_code::kDocIdDuplicate) != nullptr);
    CHECK(find(library.document("~tasks/子目录/T-0003.md", false)->issues, issue_code::kDocIdDuplicate) != nullptr);
    // 这个编号不再指向任何一篇文档。
    CHECK_THROWS_AS(library.document("T-0003", false), tickink::Error);
    CHECK(library.document("T-0001", false) != nullptr);
}

TEST_CASE("titles list the documents a reference can point at, in number order") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/子目录/T-0002.md", test::task("T-0002"));
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/会议记录.md", test::task("会议记录"));
    dir.write("tasks/X-0003.md", test::task("X-0003"));

    Library library(dir.path);

    // 文件名不合规、前缀不对的文档引用不了，不在候选值里。
    const auto titles = test::titles(library, "tasks", false);
    REQUIRE(titles.size() == 2);
    CHECK(titles[0].id == "T-0001");
    CHECK(titles[0].title == "任务 T-0001");
    CHECK(titles[1].id == "T-0002");
    CHECK_THROWS_AS(test::titles(library, "nope", false), tickink::Error);
}

TEST_CASE("a reference to a document of another type is a warning, not an error") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 任务的 parent 写明指向 task。旁边再放一个里程碑的集合，编号是 M-0001。
    dir.write("types/milestone.yaml",
              "label: { zh-CN: 里程碑, en: Milestone }\nfields:\n  title:\n    type: string\n    required: true\n");
    dir.write("milestones/collection.yaml",
              "type: milestone\nidPrefix: M\nviews:\n  - view: table\n    id: list\n    columns: [id, title]\n");
    dir.write("milestones/M-0001.md", "---\ntype: milestone\ntitle: 一期\n---\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "parent: T-0002\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "parent: M-0001\n"));
    Library library(dir.path);

    // 指向任务：对。指向里程碑：编号存在，类型不对，只是警告，文档照常能改。
    CHECK(library.document("T-0001", true)->issues.empty());
    const auto wrong = library.document("T-0002", true);
    const Issue* mismatch = find(wrong->issues, issue_code::kDocRefTypeMismatch);
    REQUIRE(mismatch != nullptr);
    CHECK_FALSE(mismatch->isError());
    CHECK(param(*mismatch, "field") == "parent");
    CHECK(param(*mismatch, "ref") == "M-0001");
    CHECK(param(*mismatch, "of") == "task");
    CHECK(param(*mismatch, "actual") == "milestone");
    CHECK(find(wrong->issues, issue_code::kDocRefNotFound) == nullptr);
    CHECK(wrong->editability == DocEditability::Editable);

    // 警告不挡保存：把 T-0001 的上级改成里程碑，存得进去，警告跟着回来。
    Library::DocEdit edit;
    edit.fields = {{"parent", FieldValue::makeString("M-0001")}};
    edit.hasFields = true;
    const auto saved = library.patch("T-0001", edit, library.document("T-0001", true)->rev);
    REQUIRE(find(saved.data->issues, issue_code::kDocRefTypeMismatch) != nullptr);
    CHECK(dir.read("tasks/T-0001.md").find("parent: M-0001\n") != std::string::npos);
}

TEST_CASE("a broken of is reported once, on the type") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // parent 的 of 指向一个不存在的类型。
    std::string taskType(test::kTaskType);
    taskType.replace(taskType.find("of: task"), sizeof "of: task" - 1, "of: nope");
    dir.write("types/task.yaml", taskType);
    dir.write("tasks/T-0001.md", test::task("T-0001", "parent: T-0002\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    Library library(dir.path);

    REQUIRE(find(library.type("task", true)->issues, issue_code::kTypeFieldOfInvalid) != nullptr);
    // 引用那一头不再按 of 报第二遍。
    CHECK(library.document("T-0001", true)->issues.empty());
}

TEST_CASE("a folder named after a missing document is a warning, not a lock") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0005/T-0001.md", test::task("T-0001"));
    dir.write("tasks/分组/T-0002.md", test::task("T-0002"));
    dir.write("tasks/M-0007/T-0003.md", test::task("T-0003"));
    dir.write("tasks/T-0008.md", test::task("T-0008"));
    dir.write("tasks/T-0008/T-0004.md", test::task("T-0004"));
    Library library(dir.path);

    const auto countWarnings = [](Library& lib) {
        std::size_t count = 0;
        for (const Issue& issue : lib.info(true).issues) {
            if (issue.code == issue_code::kDocParentMissing) ++count;
        }
        return count;
    };

    // T-0005 这一篇不在了，它的文件夹里还有子项。普通名字和别的前缀的文件夹不是哪一篇的子项，不报；
    // T-0008 的子项文件夹旁边有 T-0008.md，也不报。
    const LibraryInfo info = library.info(true);
    REQUIRE(info.collections.size() == 1);
    const Issue* missing = find(info.issues, issue_code::kDocParentMissing);
    REQUIRE(missing != nullptr);
    CHECK_FALSE(missing->isError());
    CHECK(missing->file == "tasks/T-0005");
    CHECK(param(*missing, "folder") == "T-0005");
    CHECK(param(*missing, "parent") == "T-0005");
    CHECK(countWarnings(library) == 1);
    // 挂在集合上，但只是警告：集合不因此只读，里面的文档照常能改。
    CHECK_FALSE(info.collections[0].configError);
    CHECK(find(info.collections[0].issues, issue_code::kDocParentMissing) != nullptr);
    CHECK(library.document("T-0001", false)->editability == DocEditability::Editable);

    // 编号重复也报：分不清这个文件夹是哪一篇的。
    dir.write("tasks/elsewhere/T-0008.md", test::task("T-0008"));
    CHECK(countWarnings(library) == 2);

    // 那一篇回来了就不再报。
    dir.remove("tasks/elsewhere/T-0008.md");
    dir.write("tasks/T-0005.md", test::task("T-0005"));
    CHECK(countWarnings(library) == 0);
}

TEST_CASE("collection configuration errors make the collection read-only") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    // 和 tasks 用同一个前缀：两个集合都算配置错误。
    dir.write("notes/collection.yaml", "type: task\nidPrefix: T\n");
    dir.write("notes/T-0009.md", test::task("T-0009"));
    // 引用了一个不存在的类型。
    dir.write("drafts/collection.yaml", "type: ghost\nidPrefix: D\n");
    dir.write("drafts/D-0001.md", test::task("D-0001"));
    // 前缀的格式不对。
    dir.write("logs/collection.yaml", "type: task\nidPrefix: t\n");
    // 根目录自己不能是集合。
    dir.write("collection.yaml", "type: task\nidPrefix: R\n");

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    REQUIRE(info.collections.size() == 4);

    const auto named = [](const LibraryInfo& source, const std::string& name) -> const CollectionDef* {
        for (const CollectionDef& collection : source.collections) {
            if (collection.name == name) return &collection;
        }
        return nullptr;
    };
    // 和 tasks 用同一个前缀：两个集合都算配置错误。
    REQUIRE(named(info, "notes") != nullptr);
    REQUIRE(named(info, "tasks") != nullptr);
    REQUIRE(named(info, "drafts") != nullptr);
    REQUIRE(named(info, "logs") != nullptr);
    CHECK(named(info, "notes")->configError);
    CHECK(named(info, "tasks")->configError);
    CHECK(named(info, "drafts")->configError);
    CHECK(named(info, "logs")->configError);

    CHECK(find(named(info, "notes")->issues, issue_code::kCollectionPrefixDuplicate) != nullptr);
    CHECK(find(named(info, "tasks")->issues, issue_code::kCollectionPrefixDuplicate) != nullptr);
    const Issue* ghost = find(named(info, "drafts")->issues, issue_code::kCollectionTypeNotFound);
    REQUIRE(ghost != nullptr);
    CHECK(ghost->file == "drafts/collection.yaml");
    CHECK(param(*ghost, "type") == "ghost");
    REQUIRE(find(named(info, "logs")->issues, issue_code::kCollectionPrefixInvalid) != nullptr);
    REQUIRE(find(info.issues, issue_code::kCollectionAtRoot) != nullptr);

    // 配置有错误的集合照常列出，但在应用里只读。
    CHECK(library.document("T-0009", false)->editability == DocEditability::ConfigError);
    CHECK(library.document("D-0001", false)->editability == DocEditability::ConfigError);
    CHECK(library.document("T-0001", false)->editability == DocEditability::ConfigError);
    CHECK(named(info, "logs")->docCount == 0);
}

namespace {

const CollectionDef* collectionNamed(const LibraryInfo& info, const std::string& name) {
    for (const CollectionDef& collection : info.collections) {
        if (collection.name == name) return &collection;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("how a collection numbers its documents is written in its yaml") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 不写新键：前缀加四位序号，和原来一样。
    dir.write("plain/collection.yaml", "type: task\nidPrefix: REQ\n");
    // 编号带上所在的文件夹，序号三位。
    dir.write("design/collection.yaml",
              "type: task\nidPrefix: REQ-SYS\nidFormat: \"{prefix}-{folder}-{number}\"\nidWidth: 3\n");
    // 格式不是那两种写法，位数不是整数。
    dir.write("odd/collection.yaml", "type: task\nidPrefix: O\nidFormat: \"{prefix}_{number}\"\nidWidth: three\n");
    // 带引号的是字符串，不当数字用。
    dir.write("quoted/collection.yaml", "type: task\nidPrefix: Q\nidWidth: \"3\"\n");
    // 超出范围。
    dir.write("wide/collection.yaml", "type: task\nidPrefix: W\nidWidth: 13\n");

    Library library(dir.path);
    const LibraryInfo info = library.info(false);

    REQUIRE(collectionNamed(info, "plain") != nullptr);
    CHECK(collectionNamed(info, "plain")->idWidth == 4);
    CHECK_FALSE(collectionNamed(info, "plain")->idFromFolder);
    CHECK_FALSE(collectionNamed(info, "plain")->configError);

    REQUIRE(collectionNamed(info, "design") != nullptr);
    CHECK(collectionNamed(info, "design")->idWidth == 3);
    CHECK(collectionNamed(info, "design")->idFromFolder);
    CHECK_FALSE(collectionNamed(info, "design")->configError);

    REQUIRE(collectionNamed(info, "odd") != nullptr);
    CHECK(collectionNamed(info, "odd")->configError);
    const Issue* format = find(collectionNamed(info, "odd")->issues, issue_code::kCollectionFormatInvalid);
    REQUIRE(format != nullptr);
    CHECK(param(*format, "value") == "{prefix}_{number}");
    const Issue* width = find(collectionNamed(info, "odd")->issues, issue_code::kCollectionWidthInvalid);
    REQUIRE(width != nullptr);
    CHECK(param(*width, "value") == "three");
    for (const char* name : {"quoted", "wide"}) {
        REQUIRE(collectionNamed(info, name) != nullptr);
        CHECK(collectionNamed(info, name)->configError);
        CHECK(find(collectionNamed(info, name)->issues, issue_code::kCollectionWidthInvalid) != nullptr);
    }
}

TEST_CASE("a number belongs to the collection by its prefix and has at least idWidth digits") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    // 四位的集合里三位不够，不算编号。
    dir.write("tasks/T-12.md", test::task("T-12"));
    dir.write("requirements/collection.yaml",
              "type: task\nidPrefix: REQ\nidFormat: \"{prefix}-{folder}-{number}\"\nidWidth: 3\n");
    // 文件夹进了编号。编号在新建时定，之后挪动不改：放在别的文件夹里也照常认。
    dir.write("requirements/SYS/SW/SECURITY/REQ-SYS-SW-SECURITY-001.md", test::task("REQ-SYS-SW-SECURITY-001"));
    dir.write("requirements/REQ-002.md", test::task("REQ-002"));
    dir.write("requirements/elsewhere/REQ-002-001.md", test::task("REQ-002-001"));  // 子项的编号
    dir.write("requirements/REQ-0001.md", test::task("REQ-0001"));                  // 位数是下限，多了也合法
    // 位数不够。
    dir.write("requirements/REQ-01.md", test::task("REQ-01"));
    // 前缀不是这个集合的。
    dir.write("requirements/SYS/T-0007.md", test::task("T-0007"));
    // 以编号命名、却没有那一篇的文件夹是“缺上级”；位数不够的名字只是分组文件夹。
    dir.write("requirements/REQ-009/REQ-010.md", test::task("REQ-010"));
    dir.write("requirements/REQ-02/REQ-011.md", test::task("REQ-011"));

    Library library(dir.path);
    const std::shared_ptr<const DocSummary> shortInTasks = library.document("~tasks/T-12.md", false);
    CHECK(shortInTasks->id == "~tasks/T-12.md");
    const Issue* tooShort = find(shortInTasks->issues, issue_code::kDocIdInvalid);
    REQUIRE(tooShort != nullptr);
    CHECK(param(*tooShort, "width") == "4");

    CHECK(library.document("REQ-002", false) != nullptr);
    CHECK(library.document("REQ-0001", false) != nullptr);
    CHECK(library.document("REQ-SYS-SW-SECURITY-001", false)->folder == "SYS/SW/SECURITY");
    CHECK(library.document("REQ-002-001", false)->folder == "elsewhere");
    CHECK(find(library.document("~requirements/REQ-01.md", false)->issues, issue_code::kDocIdInvalid) != nullptr);
    const std::shared_ptr<const DocSummary> wrongPrefix = library.document("~requirements/SYS/T-0007.md", false);
    const Issue* mismatch = find(wrongPrefix->issues, issue_code::kDocPrefixMismatch);
    REQUIRE(mismatch != nullptr);
    CHECK(param(*mismatch, "expected") == "REQ");
    CHECK(param(*mismatch, "actual") == "T");

    const LibraryInfo info = library.info(false);
    int missingParents = 0;
    for (const Issue& issue : info.issues) {
        if (issue.code == issue_code::kDocParentMissing) ++missingParents;
    }
    CHECK(missingParents == 1);
    REQUIRE(collectionNamed(info, "requirements") != nullptr);
    const Issue* parent = find(collectionNamed(info, "requirements")->issues, issue_code::kDocParentMissing);
    REQUIRE(parent != nullptr);
    CHECK(param(*parent, "parent") == "REQ-009");
}

TEST_CASE("the same number in two paddings is one number") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("requirements/collection.yaml", "type: task\nidPrefix: REQ\nidWidth: 3\n");
    dir.write("requirements/REQ-001.md", test::task("REQ-001"));
    dir.write("requirements/REQ-0001.md", test::task("REQ-0001"));

    Library library(dir.path);
    // 两篇都标成重复，各用各的路径型 id。
    for (const char* path : {"~requirements/REQ-001.md", "~requirements/REQ-0001.md"}) {
        const std::shared_ptr<const DocSummary> doc = library.document(path, false);
        CHECK(doc->id == path);
        CHECK(find(doc->issues, issue_code::kDocIdDuplicate) != nullptr);
    }
    CHECK_THROWS_AS(library.document("REQ-001", false), tickink::Error);
}

TEST_CASE("a collection whose numbers include folders cannot have another collection's prefix under its own") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("requirements/collection.yaml",
              "type: task\nidPrefix: REQ\nidFormat: \"{prefix}-{folder}-{number}\"\n");
    // 前缀落在 REQ 底下：两边会建出同一个编号，两个集合都报。
    dir.write("design/collection.yaml", "type: task\nidPrefix: REQ-SYS\n");
    // 只是开头相同、没在连字符上分开的不算。
    dir.write("req2/collection.yaml", "type: task\nidPrefix: REQ2\n");

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    for (const char* name : {"requirements", "design"}) {
        REQUIRE(collectionNamed(info, name) != nullptr);
        CHECK(collectionNamed(info, name)->configError);
        CHECK(find(collectionNamed(info, name)->issues, issue_code::kCollectionPrefixOverlap) != nullptr);
    }
    const Issue* under =
        find(collectionNamed(info, "requirements")->issues, issue_code::kCollectionPrefixOverlap);
    REQUIRE(under != nullptr);
    CHECK(param(*under, "other") == "design");
    const Issue* above = find(collectionNamed(info, "design")->issues, issue_code::kCollectionPrefixOverlap);
    REQUIRE(above != nullptr);
    CHECK(param(*above, "other") == "requirements");
    REQUIRE(collectionNamed(info, "req2") != nullptr);
    CHECK_FALSE(collectionNamed(info, "req2")->configError);
}

TEST_CASE("a type file with errors makes the collections that use it read-only") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/task.yaml", "fields:\n  title: { type: stringy }\n");
    dir.write("tasks/T-0001.md", test::task("T-0001"));

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    REQUIRE_FALSE(info.issues.empty());
    REQUIRE(find(info.issues, issue_code::kTypeFieldTypeUnknown) != nullptr);
    CHECK(info.collections[0].configError);
    REQUIRE(find(info.collections[0].issues, issue_code::kCollectionTypeInvalid) != nullptr);
    // 类型不好用，字段校验整个跳过，文档只读。
    const auto doc = library.document("T-0001", false);
    CHECK(doc->editability == DocEditability::ConfigError);
}

TEST_CASE("configuration files that are not UTF-8 are reported by line and make what uses them read-only") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    // “任务”两个字的 GBK 编码：中文 Windows 上的编辑器存成 ANSI 就是这个样子。yaml-cpp 不检查编码。
    dir.write("types/task.yaml", std::string("label: \xC8\xCE\xCE\xF1\nfields:\n  title: { type: string }\n"));
    dir.write("notes/collection.yaml", "type: task\nidPrefix: \xD6\xD0\n");
    dir.write("notes/T-0009.md", test::task("T-0009"));
    // 带 BOM 的 UTF-16（Windows PowerShell 5.1 重定向写出来的就是它）一直读得出来：解析器自己转码。
    static const char wide[] = "\xFF\xFE"
                               "t\0y\0p\0e\0:\0 \0t\0a\0s\0k\0\n\0i\0d\0P\0r\0e\0f\0i\0x\0:\0 \0L\0\n\0";
    dir.write("logs/collection.yaml", std::string(wide, sizeof(wide) - 1));

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    const Issue* type = find(info.issues, issue_code::kTypeEncoding);
    REQUIRE(type != nullptr);
    CHECK(type->file == "types/task.yaml");
    CHECK(type->line == 1);
    CHECK(type->detail == "file is not valid UTF-8");
    const Issue* collection = find(info.issues, issue_code::kCollectionEncoding);
    REQUIRE(collection != nullptr);
    CHECK(collection->file == "notes/collection.yaml");

    // 和别的配置错误一样：类型不可用，引用它的集合只读；文件不动。
    CHECK_FALSE(library.type("task", false)->valid());
    std::size_t flagged = 0;
    for (const CollectionDef& def : info.collections) {
        if (def.name == "logs") continue;
        CHECK(def.configError);
        ++flagged;
    }
    CHECK(flagged == 2);
    CHECK(library.document("T-0001", false)->editability == DocEditability::ConfigError);
    CHECK(dir.read("types/task.yaml") == std::string("label: \xC8\xCE\xCE\xF1\nfields:\n  title: { type: string }\n"));

    // UTF-16 的那份照常读出来。
    const CollectionDef logs = library.collection("logs", false);
    CHECK(logs.idPrefix == "L");
    CHECK(find(logs.issues, issue_code::kCollectionEncoding) == nullptr);
}

TEST_CASE("a tag that is written twice in one document counts once") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "tags: [frontend, auth, frontend]\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "tags: [frontend]\n"));
    Library library(dir.path);

    const auto doc = library.document("T-0001", true);
    CHECK((doc->tags == std::vector<std::string>{"frontend", "auth"}));
    CHECK(doc->issues.empty());

    // 聚合里的数字和筛出来的篇数对得上：两篇都有 frontend。
    Query query;
    query.scope = Scope::collection("tasks");
    query.tags = {"frontend"};
    CHECK(test::query(library, query, true).total == 2);
    const Facets facets = test::facets(library, query, true);
    REQUIRE(facets.tags.size() == 2);
    CHECK(facets.tags[0].value == "auth");
    CHECK(facets.tags[0].count == 1);
    CHECK(facets.tags[1].value == "frontend");
    CHECK(facets.tags[1].count == 2);

    // 带控制字符的标签是错的。
    dir.write("tasks/T-0003.md", test::task("T-0003", "tags: [ok, \"bad\x01\"]\n"));
    CHECK(library.document("T-0003", true)->hasErrors());
}

TEST_CASE("nested collections take their folder out of the parent") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/官网改版/T-0002.md", test::task("T-0002"));
    dir.write("tasks/官网改版/二期/S-0001.md", test::task("S-0001"));
    dir.write("tasks/官网改版/二期/collection.yaml", "type: task\nidPrefix: S\n");

    Library library(dir.path);
    const LibraryInfo info = library.info(false);
    REQUIRE(info.collections.size() == 2);
    CHECK(info.collections[0].name == "tasks");
    CHECK(info.collections[1].name == "tasks/官网改版/二期");
    CHECK(info.collections[0].docCount == 2);
    CHECK(info.collections[1].docCount == 1);
    CHECK(library.document("S-0001", false)->collection == "tasks/官网改版/二期");
    CHECK(library.document("S-0001", false)->folder.empty());

    // 二期 从父集合的树里摘了出去。
    REQUIRE(info.collections[0].folders.size() == 1);
    CHECK(info.collections[0].folders[0].path == "官网改版");
    CHECK(info.collections[0].folders[0].children.empty());
    CHECK(info.collections[0].folders[0].docCount == 1);

    // 子文件夹只用来分组：更深一层的树也列出来。
    dir.write("tasks/官网改版/a/b/T-0003.md", test::task("T-0003"));
    const LibraryInfo rescanned = library.info(true);
    REQUIRE(rescanned.collections[0].folders[0].children.size() == 1);
    CHECK(rescanned.collections[0].folders[0].children[0].path == "官网改版/a");
    CHECK(rescanned.collections[0].folders[0].children[0].children[0].path == "官网改版/a/b");
}

TEST_CASE("files that are not documents are left alone") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("README.md", "---\ntype: task\ntitle: 根目录的说明\n---\n");
    dir.write("files/manual.md", "---\ntype: task\ntitle: 附件目录里的 md\n---\n");
    dir.write("tasks/.隐藏/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.txt", test::task("T-0002"));
    // 扩展名不分大小写：从别的系统同步来的 .MD 也是文档。
    dir.write("tasks/T-0003.MD", test::task("T-0003"));
    dir.write("tasks/draft.md", test::task("draft"));
    dir.write("types/README.yaml", "not a type\n");

    Library library(dir.path);
    REQUIRE(library.info(false).collections.size() == 1);
    // 集合文件夹里文件名不符合编号规则的 md 是“有错误的文档”，不是“不是文档”。
    CHECK((list(library, "tasks") == std::vector<std::string>{"T-0003", "~tasks/draft.md"}));
    CHECK(find(library.document("~tasks/draft.md", false)->issues, issue_code::kDocIdInvalid) != nullptr);
}

#ifdef _WIN32
TEST_CASE("a directory junction inside a collection is not followed") {
    // 目录联接不用管理员权限就能建。建它和删它都交给 cmd；删必须用 rmdir，只删联接本身。
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    test::TempDir outside;
    outside.write("T-9001.md", test::task("T-9001"));
    dir.write("tasks/T-0001.md", test::task("T-0001"));

    const std::filesystem::path link = dir.file("tasks/link");
    const std::string quotedLink = "\"" + platform::pathToUtf8(link) + "\"";
    const std::string quotedTarget = "\"" + platform::pathToUtf8(outside.path) + "\"";
    std::system(("cmd /c mklink /J " + quotedLink + " " + quotedTarget + " > nul").c_str());
    REQUIRE(platform::isJunction(link));
    CHECK_FALSE(platform::isJunction(dir.file("tasks")));
    CHECK_FALSE(platform::isJunction(dir.file("types/task.yaml")));

    Library library(dir.path);
    // 联接指向库外：里面的 md 不是文档，联接自己也不进子文件夹树。
    CHECK((list(library, "tasks") == std::vector<std::string>{"T-0001"}));
    CHECK(library.info(false).collections[0].folders.empty());

    // 往联接里建文档也要被拒：真实路径已经不在集合里了。
    bool rejected = false;
    try {
        library.create("tasks", "link", {{"title", FieldValue::makeString("x")}});
    } catch (const Error& e) {
        rejected = e.code == errors::kPathInvalid;
    }
    CHECK(rejected);

    std::system(("cmd /c rmdir " + quotedLink).c_str());
    CHECK_FALSE(platform::isJunction(link));
}
#endif

TEST_CASE("changes made outside are picked up by the next rescan") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));

    Library library(dir.path);
    const std::string before = library.document("T-0001", false)->rev;

    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: doing\n"));

    // 读请求有节流：刚扫过，还没到下一次。
    CHECK_THROWS_AS(library.document("T-0002", false), tickink::Error);

    // refresh 强制重扫：新建的看得到，改过的 rev 变了。
    CHECK(library.document("T-0002", true) != nullptr);
    CHECK(library.document("T-0001", true)->rev != before);
    CHECK(library.document("T-0001", true)->field("state")->text == "doing");
    CHECK(library.readDocument("T-0001", true).body == "## 描述\n\n正文");

    dir.remove("tasks/T-0002.md");
    CHECK_THROWS_AS(library.document("T-0002", true), tickink::Error);
}

TEST_CASE("documents edited in place are swapped into the index, and the result equals a full rebuild") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 形形色色的文档：带引用和标签的、在子文件夹里的、文件名不合格的、原本就有错的、引用悬空的。
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 登录\nstate: todo\nparent: T-0002\ntags: [frontend, auth]\n---\n\n正文\n");
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\n"));
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: done\npriority: low\n"));
    dir.write("tasks/会议记录.md", "---\ntype: task\ntitle: 会议\nstate: doing\n---\n");
    dir.write("tasks/T-0004.md", test::task("T-0004", "state: pending\n"));
    dir.write("tasks/T-0005.md", test::task("T-0005", "depends: [T-0002, T-9999]\n"));

    Library library(dir.path);
    const std::vector<std::string> ids = list(library, "tasks");
    REQUIRE(ids.size() == 6);

    // 外部改了五篇，文件名都没动。
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: 改过的标题\nstate: done\nparent: T-7777\ntags: [backend]\n---\n\n正文\n");
    dir.write("tasks/T-0002.md", "---\ntype: task\nstate: doing\n---\n\n正文\n");  // 必填的 title 没了
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: done\nfoo: bar\n"));  // 类型没声明的键
    dir.write("tasks/会议记录.md", "---\ntype: task\ntitle: 会议\nstate: doing\n\n正文\n");  // frontmatter 没有收尾
    dir.write("tasks/T-0004.md", test::task("T-0004", "state: doing\n"));  // 原来的错改好了

    library.info(true);

    // 位置和顺序都不变。
    CHECK(list(library, "tasks") == ids);
    const auto first = library.document("T-0001", false);
    CHECK(first->title == "改过的标题");
    CHECK(first->tags == std::vector<std::string>{"backend"});
    REQUIRE(find(first->issues, issue_code::kDocRefNotFound) != nullptr);
    REQUIRE(find(library.document("T-0002", false)->issues, issue_code::kDocFieldRequired) != nullptr);
    REQUIRE(find(library.document("T-0003", false)->issues, issue_code::kDocKeyUndeclared) != nullptr);
    CHECK(library.document("~tasks/会议记录.md", false)->editability == DocEditability::ReadOnly);
    CHECK(library.document("T-0004", false)->issues.empty());
    REQUIRE(find(library.document("T-0005", false)->issues, issue_code::kDocRefNotFound) != nullptr);

    // 和全量重建逐字段相同：另一个实例从零加载同一个库。
    const auto swapped = test::describeAll(library, "tasks");
    Library rebuilt(dir.path);
    CHECK(swapped == test::describeAll(rebuilt, "tasks"));

    // 同一个实例里后来真的全量重建一次（有文件新增），原来那六篇还是一样的。
    dir.write("tasks/T-0006.md", test::task("T-0006"));
    const auto afterRebuild = test::describeAll(library, "tasks");
    REQUIRE(afterRebuild.size() == 7);
    for (std::size_t i = 0; i < 5; ++i) CHECK(afterRebuild[i] == swapped[i]);
    CHECK(afterRebuild[6] == swapped[5]);
}

TEST_CASE("the per-collection issue counts in the library info follow saves and rescans and match a full rebuild") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "depends: [T-9999]\n"));  // 悬空引用：警告
    // 不走夹具的 task()：没有 title 的一篇，必填字段缺失，是错误。
    dir.write("tasks/T-0003.md", "---\ntype: task\n---\n正文\n");
    Library library(dir.path);

    const auto counts = [&](Library& lib) {
        const LibraryInfo info = lib.info(true);
        REQUIRE(info.collections.size() == 1);
        REQUIRE(info.docIssues.size() == 1);
        return std::pair{info.docIssues.at("tasks").errors, info.docIssues.at("tasks").warnings};
    };
    // 和按 hasIssues 查出来的清单对一遍：有错误的等于错误档，带问题的总数等于两档之和。
    const auto byList = [&](Library& lib) {
        Query query;
        query.scope = Scope::collection("tasks");
        query.hasIssues = true;
        std::size_t errors = 0;
        std::size_t all = 0;
        const auto page = test::query(lib, query, true);
        for (const auto& item : page.items) {
            ++all;
            if (item->hasErrors()) ++errors;
        }
        return std::pair{errors, all - errors};
    };
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{1, 1});
    CHECK(counts(library) == byList(library));

    // 把有警告的那篇修好（保存换入）：警告少一篇。
    Library::DocEdit fix;
    fix.fields = {{"depends", std::nullopt}};
    fix.hasFields = true;
    library.patch("T-0002", fix, library.document("T-0002", false)->rev);
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{1, 0});

    // 在界面里把错误的那篇修好（保存换入）：错误少一篇。
    Library::DocEdit repair;
    repair.fields = {{"title", FieldValue::makeString("有了标题")}};
    repair.hasFields = true;
    library.patch("T-0003", repair, library.document("T-0003", false)->rev);
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{0, 0});

    // 外部改文件再重扫（换入）：又多一篇有错误的。
    dir.write("tasks/T-0001.md", "---\ntype: task\n---\n正文\n");
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{1, 0});

    // 外部把一篇改成只剩警告。
    dir.write("tasks/T-0001.md", test::task("T-0001", "depends: [T-9999]\n"));
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{0, 1});

    // 外部一次改两篇，一升一降：一次重扫里换入两篇，两头的计数都要跟上。
    dir.write("tasks/T-0002.md", "---\ntype: task\n---\n正文\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));
    CHECK(counts(library) == std::pair<std::size_t, std::size_t>{1, 0});
    CHECK(counts(library) == byList(library));

    // 和全量重建逐字段相同。
    Library rebuilt(dir.path);
    CHECK(counts(rebuilt) == counts(library));
    const LibraryInfo a = library.info(true);
    const LibraryInfo b = rebuilt.info(true);
    REQUIRE(a.collections.size() == b.collections.size());
    CHECK(a.collections[0].docCount == b.collections[0].docCount);
}

TEST_CASE("added, removed and reconfigured files still rebuild the whole index") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/官网改版/T-0003.md", test::task("T-0003", "state: done\ndepends: [T-0002]\n"));
    Library library(dir.path);

    // 先原地改一篇，走换入那条路。之后的增删和配置变化不能被它带偏。
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: doing\n"));
    CHECK(library.document("T-0001", true)->field("state")->text == "doing");
    CHECK(library.document("T-0001", false)->issues.empty());

    // 引用的目标被挪走：引用它的那一篇要报出悬空的引用，列表里也没有它了。
    dir.remove("tasks/T-0002.md");
    CHECK(list(library, "tasks") == std::vector<std::string>{"T-0001", "T-0003"});
    REQUIRE(find(library.document("T-0003", false)->issues, issue_code::kDocRefNotFound) != nullptr);

    // 加回来，警告消失。
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    CHECK(list(library, "tasks") == std::vector<std::string>{"T-0001", "T-0002", "T-0003"});
    CHECK(library.document("T-0003", false)->issues.empty());

    // 类型文件变了：每一篇都按新类型重新校验，不只是刚才碰过的那些。
    dir.write("types/task.yaml",
              "fields:\n  title:\n    type: string\n  state:\n    type: enum\n    values: [todo, doing]\n  depends:\n    type: refs\n");
    library.info(true);
    REQUIRE(find(library.document("T-0003", false)->issues, issue_code::kDocFieldInvalid) != nullptr);
    CHECK(find(library.document("T-0001", false)->issues, issue_code::kDocFieldInvalid) == nullptr);

    // 集合配置变了：前缀改掉，所有编号都对不上，id 全部退回路径型。
    dir.write("tasks/collection.yaml", "type: task\nidPrefix: X\n");
    CHECK(list(library, "tasks") ==
          std::vector<std::string>{"~tasks/T-0001.md", "~tasks/T-0002.md", "~tasks/官网改版/T-0003.md"});
}

TEST_CASE("things that do not exist raise the documented errors") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);

    try {
        Library library(dir.path / "missing");
        FAIL("a missing directory must not open");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kLibraryNotFound);
    }

    Library library(dir.path);
    try {
        library.collection("nope", false);
        FAIL("a missing collection must not be found");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kCollectionNotFound);
        CHECK(e.params == std::vector<Issue::Param>{{"collection", "nope"}});
    }
    try {
        library.document("T-9999", false);
        FAIL("a missing document must not be found");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kDocNotFound);
    }
    try {
        test::backlinks(library, "T-9999");
        FAIL("backlinks for a missing document must not be found");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kDocNotFound);
    }
    // 没有人从正文链到它时是空的。
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    REQUIRE(library.document("T-0001", true) != nullptr);
    CHECK(test::backlinks(library, "T-0001").empty());
}

TEST_CASE("body links are edges across types and collections, and a pure anchor stays on the page") {
    test::TempDir dir;
    dir.write("types/task.yaml", test::kTaskType);
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    dir.write("notes/collection.yaml", "type: note\nidPrefix: N\n");
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    // 同一篇链到 T-0001 两次，另有一个纯页内锚点：锚点不产边，重复的目标只算一条。
    dir.write("notes/N-0001.md",
              "---\ntype: note\ntitle: 备注\n---\n见 [任务](T-0001.md#验收)、[又是它](T-0001.md) 和 [见下文](#验收)。\n");
    Library library(dir.path);

    const auto groupOf = [](const DocumentTrace& trace, const char* key) -> const TraceGroup* {
        for (const TraceGroup& group : trace.groups) {
            if (group.key == key) return &group;
        }
        return nullptr;
    };
    const auto idsOf = [](const TraceGroup& group) {
        std::vector<std::string> out;
        for (const TraceRow& row : group.items) out.push_back(row.id);
        return out;
    };

    // 纯锚点以前被当成打不开的链接：现在解析到这一篇自己，带锚点，不带警告。
    const Rendered rendered = library.render("N-0001", std::nullopt);
    CHECK(rendered.html.find("<a href=\"#验收\" data-tickink-doc=\"N-0001\" data-tickink-anchor=\"验收\">见下文</a>") !=
          std::string::npos);
    CHECK(rendered.warnings.empty());

    // 查询串写在锚点前面时锚点也不丢。
    const Rendered withQuery = library.render("N-0001", "[任务](T-0001.md?tab=1#验收)");
    CHECK(withQuery.html.find("data-tickink-anchor=\"验收\"") != std::string::npos);
    CHECK(withQuery.warnings.empty());

    // 上游一组：这一篇正文链到谁。正文写的是路径，没有 ids；不参与任何判断，没有分布。
    const DocumentTrace from = test::trace(library, "N-0001", 50, false);
    const TraceGroup* up = groupOf(from, "up:@links");
    REQUIRE(up != nullptr);
    CHECK(up->kind == TraceGroup::Kind::Links);
    CHECK(up->side == TraceGroup::Side::Upstream);
    CHECK(up->holderType == "note");
    CHECK_FALSE(up->ids.has_value());
    CHECK(up->targetTypes == std::vector<std::string>{"task"});
    CHECK(up->total == 1);
    CHECK(idsOf(*up) == std::vector<std::string>{"T-0001"});
    CHECK(up->missing.empty());

    // 下游一组：谁从正文链到这一篇，跨类型跨集合。
    const DocumentTrace to = test::trace(library, "T-0001", 50, false);
    const TraceGroup* down = groupOf(to, "down:@links");
    REQUIRE(down != nullptr);
    CHECK(down->kind == TraceGroup::Kind::Links);
    CHECK(down->side == TraceGroup::Side::Downstream);
    CHECK(down->holderType.empty());
    CHECK(idsOf(*down) == std::vector<std::string>{"N-0001"});
    CHECK(down->targetTypes == std::vector<std::string>{"note"});
    // 两组排在各自那一段的末尾：正文链接在字段和子项之后。
    std::vector<std::string> keys;
    for (const TraceGroup& group : to.groups) keys.push_back(group.key);
    const auto children = std::find(keys.begin(), keys.end(), "down:@children");
    const auto links = std::find(keys.begin(), keys.end(), "down:@links");
    REQUIRE(children != keys.end());
    REQUIRE(links != keys.end());
    CHECK(children < links);
    // 没有正文链接、也没有断链的文档不出这两组。
    const DocumentTrace plain = test::trace(library, "T-0002", 50, false);
    CHECK(groupOf(plain, "up:@links") == nullptr);
    CHECK(groupOf(plain, "down:@links") == nullptr);

    // 整条关系按被链接的文档分组，来源限定在那个类型里。
    const RelationTrace relation = test::relation(library, "note", kLinksRelation, std::nullopt, false);
    CHECK(relation.list);
    CHECK(relation.targetTypes.empty());
    REQUIRE(relation.groups.size() == 1);
    CHECK(relation.groups[0].id == "T-0001");
    CHECK(relation.groups[0].holders == std::vector<std::string>{"N-0001"});
    CHECK(relation.missing.empty());

    // 反向链接：正文链到 T-0001 的来源文档，重复的只列一次。
    const auto backlinks = test::backlinks(library, "T-0001");
    REQUIRE(backlinks.size() == 1);
    CHECK(backlinks[0]->id == "N-0001");

    // 断链：写了链接但解析不到内部文档的，按写它的文档记，带着原因；外部地址和附件不算。
    dir.write("notes/N-0002.md",
              "---\ntype: note\ntitle: 断的\n---\n见 [不存在](T-0099.md)、[打不开](../外面.md) 和 [外站](https://example.com)。\n");
    library.info(true);
    // 先接住再找：指进临时对象的话，语句一完就悬空。
    const DocumentTrace brokenTrace = test::trace(library, "N-0002", 50, false);
    const TraceGroup* broken = groupOf(brokenTrace, "up:@links");
    REQUIRE(broken != nullptr);
    CHECK(broken->items.empty());
    CHECK(broken->missing == std::vector<std::string>{"T-0099.md", "../外面.md"});
    REQUIRE(broken->missingInfo.size() == 2);
    CHECK(broken->missingInfo[0].ref == "T-0099.md");
    CHECK(broken->missingInfo[0].reason == "notFound");
    CHECK(broken->missingInfo[0].target.empty());
    CHECK(broken->missingInfo[1].ref == "../外面.md");
    const RelationTrace whole = test::relation(library, "note", kLinksRelation, std::nullopt, false);
    REQUIRE(whole.missing.size() == 2);
    CHECK(whole.missing[0].id == "N-0002");
    CHECK(whole.missing[0].ref == "T-0099.md");
    CHECK(whole.missing[0].reason == "notFound");
    CHECK(whole.missing[0].target.empty());
    // 只要断链的：groups 是空的，missing 照给。
    const RelationTrace only = test::relation(library, "note", kLinksRelation, std::nullopt, false, true);
    CHECK(only.groups.empty());
    CHECK(only.missing.size() == 2);
    const RelationTrace fieldOnly = test::relation(library, "task", "depends", std::nullopt, false, true);
    CHECK(fieldOnly.groups.empty());

    // 目标删掉之后，指着它的正文链接是“已删除”，不是“找不到”。
    library.remove("T-0001", library.document("T-0001", true)->rev);
    library.info(true);
    const DocumentTrace retiredTrace = test::trace(library, "N-0001", 50, false);
    const TraceGroup* retired = groupOf(retiredTrace, "up:@links");
    REQUIRE(retired != nullptr);
    CHECK(retired->items.empty());
    REQUIRE(retired->missingInfo.size() == 2);
    CHECK(retired->missingInfo[0].ref == "T-0001.md#验收");
    CHECK(retired->missingInfo[0].reason == "deleted");
    CHECK(retired->missingInfo[1].ref == "T-0001.md");
}

TEST_CASE("body links cache follows the collection rawHtml switch without touching documents") {
    test::TempDir dir;
    dir.write("types/task.yaml", test::kTaskType);
    dir.write("tasks/collection.yaml", std::string("render: { rawHtml: false }\n") + test::kTasksCollection);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "", "<div>\n[块里的链接](T-0001.md)\n</div>\n"));
    Library library(dir.path);

    const auto sourceIds = [&](bool refresh) {
        std::vector<std::string> ids;
        for (const auto& doc : test::backlinks(library, "T-0001", refresh)) ids.push_back(doc->id);
        return ids;
    };
    // rawHtml=false 时 HTML 标签当普通文字，div 里的 Markdown 链接照样成边；与预览里能不能点开一致。
    CHECK(sourceIds(true) == std::vector<std::string>{"T-0002"});
    CHECK(library.render("T-0002", std::nullopt).html.find("data-tickink-doc=\"T-0001\"") != std::string::npos);

    // 只改集合的 rawHtml、不动 .md：文件没变也要重抽链接，图上和预览里同时消失。
    dir.write("tasks/collection.yaml", std::string("render: { rawHtml: true }\n") + test::kTasksCollection);
    CHECK(sourceIds(true).empty());
    CHECK(library.render("T-0002", std::nullopt).html.find("data-tickink-doc=\"T-0001\"") == std::string::npos);

    dir.write("tasks/collection.yaml", std::string("render: { rawHtml: false }\n") + test::kTasksCollection);
    CHECK(sourceIds(true) == std::vector<std::string>{"T-0002"});
}

TEST_CASE("the body links graph is rebuilt only when a save touches the links") {
    test::TempDir dir;
    dir.write("types/task.yaml", test::kTaskType);
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n", "[到二](T-0002.md)\n\n没有链接的一段。\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: todo\n"));
    Library library(dir.path);

    const auto sources = [&] {
        std::vector<std::string> ids;
        for (const auto& doc : test::backlinks(library, "T-0002", false)) ids.push_back(doc->id);
        return ids;
    };
    const auto save = [&](const char* id, const Library::DocEdit& edit) {
        library.patch(id, edit, library.document(id, false)->rev);
    };
    Library::DocEdit fields;
    fields.hasFields = true;
    fields.fields = {{"state", FieldValue::makeString("doing")}};

    // 第一张图：来源是 T-0001。
    CHECK(sources() == std::vector<std::string>{"T-0001"});
    REQUIRE(library.linkGraphBuilds() == 1);

    // 只改字段：保存后的快照沿用旧的代号，图不重建，结论照旧。
    save("T-0001", fields);
    CHECK(sources() == std::vector<std::string>{"T-0001"});
    CHECK(library.linkGraphBuilds() == 1);

    // 改正文但不碰链接：也不重建。
    Library::DocEdit text;
    text.body = std::string("[到二](T-0002.md)\n\n改过的一段。\n");
    save("T-0001", text);
    CHECK(sources() == std::vector<std::string>{"T-0001"});
    CHECK(library.linkGraphBuilds() == 1);

    // 把链接拿掉：图重建，来源没了。
    Library::DocEdit unlinked;
    unlinked.body = std::string("没有链接了。\n");
    save("T-0001", unlinked);
    CHECK(sources().empty());
    CHECK(library.linkGraphBuilds() == 2);

    // 加回来：再重建一次。
    Library::DocEdit relinked;
    relinked.body = std::string("[到二](T-0002.md)\n");
    save("T-0001", relinked);
    CHECK(sources() == std::vector<std::string>{"T-0001"});
    CHECK(library.linkGraphBuilds() == 3);

    // 外部改文件再强制重扫：走的是全量重建或者换入，链接没变就不该多建一次。
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\n"));
    CHECK(sources() == std::vector<std::string>{"T-0001"});
    CHECK(library.linkGraphBuilds() == 3);
}

TEST_CASE("backlinks orders cross-collection sources by sortKey") {
    test::TempDir dir;
    dir.write("types/task.yaml", test::kTaskType);
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    // 集合名 aaa 排在 zzz 前面，但按 sortKey（前缀加补零序号）zzz 的 A- 比 aaa 的 Z- 靠前。
    dir.write("aaa/collection.yaml", "type: task\nidPrefix: Z\n");
    dir.write("zzz/collection.yaml", "type: task\nidPrefix: A\n");
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("aaa/Z-0001.md", test::task("Z-0001", "", "[目标](T-0001.md)\n"));
    dir.write("aaa/Z-0002.md", test::task("Z-0002", "", "[目标](T-0001.md)\n"));
    dir.write("zzz/A-0001.md", test::task("A-0001", "", "[目标](T-0001.md)\n"));
    Library library(dir.path);

    std::vector<std::string> ids;
    for (const auto& doc : test::backlinks(library, "T-0001")) ids.push_back(doc->id);
    CHECK(ids == std::vector<std::string>{"A-0001", "Z-0001", "Z-0002"});
}

TEST_CASE("body links report ambiguous when two files share a document number") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("notes/collection.yaml", "type: note\nidPrefix: N\n");
    dir.write("tasks/T-0005.md", test::task("T-0005"));
    dir.write("tasks/sub/T-0005.md", test::task("T-0005"));
    // 来源放在另一个集合目录：按编号撞号后回退相对路径（notes/T-0005.md）也找不到，才不会落到其中一份上。
    dir.write("notes/N-0001.md", "---\ntype: note\ntitle: 备注\n---\n见 [撞号](T-0005.md)。\n");
    Library library(dir.path);

    const DocumentTrace trace = test::trace(library, "N-0001", 50, false);
    const TraceGroup* up = nullptr;
    for (const TraceGroup& group : trace.groups) {
        if (group.key == "up:@links") up = &group;
    }
    REQUIRE(up != nullptr);
    CHECK(up->items.empty());
    REQUIRE(up->missingInfo.size() == 1);
    CHECK(up->missingInfo[0].ref == "T-0005.md");
    CHECK(up->missingInfo[0].reason == "ambiguous");
}

TEST_CASE("projection dedupes requested names, keeps dropped endpoints, and validates requests") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done, off], done: [done], dropped: [off] }\n"
              "  deps: { type: refs, of: task }\n");
    dir.write("tasks/collection.yaml", "type: task\nidPrefix: T\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: off\ndeps: [T-0002, T-0002]\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: off\ndeps: [T-0003]\n"));
    dir.write("tasks/T-0003.md", test::task("T-0003", "state: todo\n"));
    Library library(dir.path);

    test::ProjectionSpec request;
    request.types["task"] = {"state", "state", "title"};
    request.relations = {"task.deps", "task.deps"};
    const Projection out = test::projection(library, request, true);
    REQUIRE(out.docs.size() == 3);
    // 字段去重后只剩 state、title 两项，字段和行号都不重复。
    CHECK(out.docs[0].fields.size() == 2);
    CHECK(out.docs[0].fieldLines.size() == 2);
    CHECK(out.docs[0].fields[0].first == "state");
    CHECK(out.docs[0].fields[0].second.text == "off");
    // 作废两端的边照收，refs 里重复的同一个目标只出一条边，重复请求的关系只回一条。
    REQUIRE(out.relations.size() == 1);
    const std::vector<std::pair<std::string, std::string>> expected = {{"T-0001", "T-0002"}, {"T-0002", "T-0003"}};
    CHECK(out.relations[0].edges == expected);

    const auto errorCodeOf = [&](const test::ProjectionSpec& bad) {
        try {
            test::projection(library, bad, false);
        } catch (const Error& e) {
            return e.code;
        }
        return std::string();
    };
    test::ProjectionSpec unknownField = request;
    unknownField.types["task"] = {"nope"};
    CHECK(errorCodeOf(unknownField) == errors::kBadRequest);
    test::ProjectionSpec nonRefRelation;
    nonRefRelation.relations = {"task.state"};
    CHECK(errorCodeOf(nonRefRelation) == errors::kBadRequest);
    test::ProjectionSpec childrenRelation;
    childrenRelation.relations = {"task.@children"};
    CHECK(errorCodeOf(childrenRelation) == errors::kBadRequest);
    test::ProjectionSpec linksRelation;
    linksRelation.relations = {"task.@links"};
    CHECK(errorCodeOf(linksRelation) == errors::kBadRequest);
    test::ProjectionSpec unknownType;
    unknownType.types["ghost"] = {};
    CHECK(errorCodeOf(unknownType) == errors::kTypeNotFound);
}

TEST_CASE("the projection log reaches back only over swap-ins that are still in it") {
    ProjectionLog log("e1");
    const auto token = [](std::uint64_t number) { return "e1:" + std::to_string(number); };
    // 还什么都没记：0 到 0 之间什么都没变，别的版本都覆盖不到。
    CHECK(log.since(token(0), token(0)).value().empty());
    CHECK_FALSE(log.since(token(0), token(1)).has_value());
    // 启动是整库重建：它之前的一切都覆盖不到，它之后什么都没变。
    const ProjectionVersion start = log.rebuilt();
    CHECK(start.number == 1);
    CHECK(start.token == token(1));
    CHECK(log.since(token(1), token(1)).value().empty());
    CHECK_FALSE(log.since(token(0), token(1)).has_value());

    // 换入：同一篇改几次就出现几次，按先后。
    CHECK(log.changed({"a"}).token == token(2));
    log.changed({"b"});
    log.changed({"a"});
    CHECK(log.since(token(1), token(4)).value() == std::vector<std::string>({"a", "b", "a"}));
    CHECK(log.since(token(2), token(4)).value() == std::vector<std::string>({"b", "a"}));
    CHECK(log.since(token(4), token(4)).value().empty());
    // 手里的版本比引擎现在的还新：覆盖不到。
    CHECK_FALSE(log.since(token(5), token(4)).has_value());
    // 中间夹着一次整库重建：文件增删过，什么都不能保证。
    CHECK(log.rebuilt().token == token(5));
    CHECK_FALSE(log.since(token(1), token(5)).has_value());
    CHECK_FALSE(log.since(token(4), token(5)).has_value());
    CHECK(log.since(token(5), token(5)).value().empty());

    // 只记最近的一段：更早的版本挤出去了，要跨过它的就覆盖不到。
    for (std::size_t i = 0; i < ProjectionLog::kCapacity; ++i) log.changed({"x"});
    const ProjectionVersion last = log.changed({"y"});
    CHECK(last.number == 6 + ProjectionLog::kCapacity);
    std::vector<std::string> expected(ProjectionLog::kCapacity - 1, "x");
    expected.push_back("y");
    CHECK(log.since(token(6), last.token).value() == expected);
    CHECK_FALSE(log.since(token(5), last.token).has_value());

    // 令牌形状：<十六进制 epoch>:<十进制序号>，别的都不认。
    CHECK(ProjectionLog::wellFormed(token(1)));
    for (const char* bad : {"1", "e1:", ":1", "E1:1", "e1:x", "e1:-1", "e1:18446744073709551616", "e1:1:2"}) {
        INFO(bad);
        CHECK_FALSE(ProjectionLog::wellFormed(bad));
    }

    // 引擎重启：新实例即使序号恰好一样，令牌的 epoch 不同也认不出来，必须回整份。
    ProjectionLog restarted("e2");
    const ProjectionVersion fresh = restarted.rebuilt();
    CHECK(fresh.number == 1);
    CHECK(fresh.token == "e2:1");
    CHECK_FALSE(log.since(fresh.token, token(5)).has_value());
    CHECK_FALSE(restarted.since(token(1), fresh.token).has_value());
    // 默认构造的日志各有各的 epoch。
    ProjectionLog first;
    ProjectionLog second;
    CHECK(first.rebuilt().token != second.rebuilt().token);
}

TEST_CASE("attachments are only served from the attachment directories") {
    test::TempDir dir;
    dir.write("types/task.yaml", std::string("attachments: tasks/assets\n") + test::kTaskType);
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("files/截图.png", "png");
    dir.write("tasks/assets/a.png", "png");
    dir.write("tasks/T-0001.md.bak", "secret");
    dir.write("secret.txt", "secret");

    Library library(dir.path);
    CHECK(std::filesystem::equivalent(library.attachmentPath("files/截图.png"), dir.file("files/截图.png")));
    CHECK(std::filesystem::equivalent(library.attachmentPath("tasks/assets/a.png"), dir.file("tasks/assets/a.png")));

    for (const char* bad : {"../secret.txt", "tasks/T-0001.md", "tasks/T-0001.md.bak", "secret.txt", "/files/截图.png",
                            "files/../secret.txt", "files/../../secret.txt", "files/a.png:x", "types/task.yaml",
                            "files\\..\\secret.txt", "files\\..\\..\\types\\task.yaml"}) {
        INFO(bad);
        try {
            library.attachmentPath(bad);
            FAIL(std::string("must be rejected: ") + bad);
        } catch (const tickink::Error& e) {
            CHECK(e.code == errors::kPathInvalid);
        }
    }
    try {
        library.attachmentPath("files/missing.png");
        FAIL("a missing attachment must not be found");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kNotFound);
    }
}

TEST_CASE("a link inside an attachment directory cannot lead somewhere else in the library") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("files/a.png", "png");
    // 链接指向库内的 types/：文本上在 files/ 下，落点却不是附件目录。
    makeDirectoryLink(dir.file("files/inside"), dir.file("types"));

    Library library(dir.path);
    CHECK(std::filesystem::equivalent(library.attachmentPath("files/a.png"), dir.file("files/a.png")));
    try {
        library.attachmentPath("files/inside/task.yaml");
        FAIL("a link that leaves the attachment directories must be rejected");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kPathInvalid);
    }

    removeDirectoryLink(dir.file("files/inside"));
}

#ifndef _WIN32
TEST_CASE("a symlink in an attachment directory cannot lead out of the library or into other library files") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("files/a.png", "png");
    // 库外的临时目录里放一个文件，files/ 下的符号链接指过去。
    test::TempDir outside;
    outside.write("escape.png", "png");
    std::filesystem::create_symlink(outside.file("escape.png"), dir.file("files/escape.png"));
    // 库内的 types/task.yaml 不在附件目录里，链接过去同样不行。
    std::filesystem::create_symlink(dir.file("types/task.yaml"), dir.file("files/task.yaml"));

    Library library(dir.path);
    CHECK(std::filesystem::equivalent(library.attachmentPath("files/a.png"), dir.file("files/a.png")));
    for (const char* bad : {"files/escape.png", "files/task.yaml"}) {
        INFO(bad);
        try {
            library.attachmentPath(bad);
            FAIL("a symlink that leaves the attachment directories must be rejected");
        } catch (const tickink::Error& e) {
            CHECK(e.code == errors::kPathInvalid);
        }
    }
    std::filesystem::remove(dir.file("files/escape.png"));
    std::filesystem::remove(dir.file("files/task.yaml"));
}
#endif

TEST_CASE("attachments uploaded into a directory that did not exist at scan time are served without a rebuild") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    Library library(dir.path);

    // 扫描时 files/ 还没有：一开始自然取不到。
    try {
        library.attachmentPath("files/first.png");
        FAIL("an attachment in a directory that does not exist yet must not be found");
    } catch (const tickink::Error& e) {
        CHECK(e.code == errors::kNotFound);
    }

    // 首次上传现场建目录；快照没有重建，按请求现解析目录真实路径就能取到。
    const std::string path = library.uploadAttachment("T-0001", "first.png", "png");
    CHECK(path == "/files/first.png");
    CHECK(std::filesystem::equivalent(library.attachmentPath("files/first.png"), dir.file("files/first.png")));
}

// 判断句对引擎只是普通字符串：不解析、不和类型声明对、不挡保存。句子对不对由界面按类型声明自己报。
TEST_CASE("a judgment sentence is an ordinary string to the engine: never parsed, never checked against the types") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // 判断字段的写法是 string 加 judgment 标记；标记进 extensions 原样透传，引擎不解释。
    dir.write("types/criterion.yaml",
              "fields:\n  title: { type: string, required: true }\n  condition: { type: string, judgment: true }\n");
    dir.write("criteria/collection.yaml",
              "type: criterion\nidPrefix: CRT\nviews:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n"
              "    columns: [id, title]\n");
    const auto criterion = [](const char* id, const char* condition) {
        return std::string("---\ntype: criterion\ntitle: ") + id + "\ncondition: " + condition + "\n---\n正文\n";
    };
    // 指着不存在的类型；切不成句子的；按旧写法当作判断的。
    dir.write("criteria/CRT-0001.md", criterion("CRT-0001", "all nosuchtype state in done"));
    dir.write("criteria/CRT-0002.md", criterion("CRT-0002", "foo bar"));
    // 写成了列表：按 string 的形状报 DOC_FIELD_INVALID，和别的字符串字段一样。
    dir.write("criteria/CRT-0003.md", criterion("CRT-0003", "[a, b]"));
    Library library(dir.path);

    for (const char* id : {"CRT-0001", "CRT-0002"}) {
        INFO(id);
        const auto doc = library.document(id, true);
        CHECK(doc->issues.empty());
        CHECK(doc->editability == DocEditability::Editable);
    }
    CHECK(library.document("CRT-0001", true)->field("condition")->text == "all nosuchtype state in done");
    const auto shaped = library.document("CRT-0003", true);
    REQUIRE(shaped->hasErrors());
    REQUIRE(shaped->issues.size() == 1);
    CHECK(shaped->issues[0].code == issue_code::kDocFieldInvalid);
    CHECK(param(shaped->issues[0], "field") == "condition");
    CHECK(param(shaped->issues[0], "type") == "string");

    // 任何一段单行文字都存得进去，值原样写回文件。
    Library::DocEdit edit;
    edit.fields = {{"condition", FieldValue::makeString("all task state in done")}};
    edit.hasFields = true;
    const auto saved = library.patch("CRT-0001", edit, library.document("CRT-0001", true)->rev);
    CHECK(saved.data->issues.empty());
    CHECK(dir.read("criteria/CRT-0001.md").find("condition: all task state in done\n") != std::string::npos);
}
#ifndef _WIN32
TEST_CASE("a file name that is not valid UTF-8 is skipped") {
    // Linux 上文件名是字节串，别的工具会留下不是合法 UTF-8 的名字。它进了索引之后，带它的路径序列化不了，
    // 整个集合的列表都会跟着出错。Windows 上这种名字本来就建不出来，所以只在 POSIX 上测。
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write(std::string("tasks/T-0002\xFF.md"), test::task("T-0002"));
    dir.write(std::string("tasks/\xFF/T-0003.md"), test::task("T-0003"));

    Library library(dir.path);
    CHECK(library.info(true).issues.empty());
    CHECK((list(library, "tasks") == std::vector<std::string>{"T-0001"}));
}
#endif
