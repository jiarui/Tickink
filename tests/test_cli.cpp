#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string_view>
#include <string>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/cli.hpp"
#include "tickink/host/http.hpp"
#include "tickink/library/library.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;
using namespace tickink::host;

namespace {

// 跑一次命令行，收下它写到标准输出和标准错误上的内容。
struct Run {
    int code;
    std::string out;
    std::string err;
};

// exeDir 是 exe 所在的目录，呈现从它旁边的 plugins/ 加载；不传就是真正的那个。
// init 的用例把插件放在临时目录里，不往构建目录里写东西。
Run run(std::vector<std::string> args, const std::filesystem::path& exeDir = {}) {
    std::ostringstream out;
    std::ostringstream err;
    std::streambuf* beforeOut = std::cout.rdbuf(out.rdbuf());
    std::streambuf* beforeErr = std::cerr.rdbuf(err.rdbuf());
    const int code = runCli(args, exeDir);
    std::cout.rdbuf(beforeOut);
    std::cerr.rdbuf(beforeErr);
    return {code, out.str(), err.str()};
}

// 一个临时的安装目录，三个呈现。tracker 有两套种子，notes 只有一套（目录名的写法），bare 没有。
struct Install {
    test::TempDir dir;

    Install() {
        const std::string api = std::to_string(kApiVersion);
        dir.write("plugins/tracker/web/index.html", "<!doctype html>");
        dir.write("plugins/tracker/manifest.json",
                  R"({"name":"tracker","version":"0.1.0","requiresApi":)" + api +
                      R"(,"label":"Tracker","prefix":"/tracker","views":["table"],"default":true,)"
                      R"("seed":{"alt":"seed-alt","default":"seed"}})");
        dir.write("plugins/tracker/seed/types/task.yaml", "label: { en: Task }\nfields: {}\n");
        dir.write("plugins/tracker/seed-alt/types/thing.yaml", "label: { en: Thing }\nfields: {}\n");
        dir.write("plugins/notes/web/index.html", "<!doctype html>");
        dir.write("plugins/notes/manifest.json",
                  R"({"name":"notes","version":"0.1.0","requiresApi":)" + api +
                      R"(,"label":"Notes","prefix":"/notes","views":["notes.graph"],"seed":"seed"})");
        dir.write("plugins/notes/seed/types/note.yaml", "label: { en: Note }\nfields: {}\n");
        dir.write("plugins/bare/web/index.html", "<!doctype html>");
        dir.write("plugins/bare/manifest.json", R"({"name":"bare","version":"0.1.0","requiresApi":)" + api +
                                                    R"(,"label":"Bare","prefix":"/bare","views":["bare.graph"]})");
    }
};

const char* const kDependsType =
    "fields:\n"
    "  title: { type: string, required: true }\n"
    "  depends: { type: refs, of: task, trace: depends }\n";
const char* const kCollection =
    "type: task\n"
    "idPrefix: T\n"
    "views:\n"
    "  - view: table\n"
    "    id: list\n"
    "    name: { zh-CN: 列表, en: List }\n"
    "    columns: [id, title]\n";

// 一篇任务，depends 写在第 4 行。
std::string task(const char* id, const char* depends) {
    return std::string("---\ntype: task\ntitle: ") + id + "\ndepends: [" + depends + "]\n---\n";
}

}  // namespace

TEST_CASE("check prints dependency cycles as warnings, one line each, and passes when they are the only problems") {
    test::TempDir dir;
    dir.write("types/task.yaml", kDependsType);
    dir.write("tasks/collection.yaml", kCollection);
    dir.write("tasks/T-0001.md", task("T-0001", "T-0002"));
    dir.write("tasks/T-0002.md", task("T-0002", "T-0001, T-0099"));
    dir.write("tasks/T-0007.md", task("T-0007", "T-0007"));
    dir.write("tasks/T-0010.md", task("T-0010", "T-0011"));
    dir.write("tasks/T-0011.md", task("T-0011", "T-0012"));
    dir.write("tasks/T-0012.md", task("T-0012", "T-0010"));
    dir.write("tasks/T-0020.md", task("T-0020", ""));  // 字段没设置，不是问题

    const Run check = run({"check", platform::pathToUtf8(dir.path)});
    CHECK(check.code == 0);
    // 文档的问题在前，环在后：一个环一行，挂在入口那一篇写这个字段的地方，按入口的顺序排；最后是汇总。
    CHECK(check.out ==
          "tasks/T-0002.md:4: warning: [DOC_REF_NOT_FOUND] referenced document does not exist: T-0099 (field=depends) "
          "(ref=T-0099)\n"
          "tasks/T-0001.md:4: warning: [DOC_REF_CYCLE] documents wait on each other in a circle: T-0001 -> T-0002 -> "
          "T-0001 (field=depends) (cycle=T-0001, T-0002)\n"
          "tasks/T-0007.md:4: warning: [DOC_REF_CYCLE] documents wait on each other in a circle: T-0007 -> T-0007 "
          "(field=depends) (cycle=T-0007)\n"
          "tasks/T-0010.md:4: warning: [DOC_REF_CYCLE] documents wait on each other in a circle: T-0010 -> T-0011 -> "
          "T-0012 -> T-0010 (field=depends) (cycle=T-0010, T-0011, T-0012)\n"
          "0 error(s), 4 warning(s)\n");
}

TEST_CASE("check fails when there is an error beside the cycles") {
    test::TempDir dir;
    dir.write("types/task.yaml", kDependsType);
    dir.write("tasks/collection.yaml", kCollection);
    dir.write("tasks/T-0001.md", task("T-0001", "T-0001"));
    // 文件名不是编号：错误。
    dir.write("tasks/misc.md", "---\ntype: task\ntitle: 杂项\n---\n");

    const Run check = run({"check", platform::pathToUtf8(dir.path)});
    CHECK(check.code == 1);
    // 编号的问题挂在文件上，没有行号。
    CHECK(check.out ==
          "tasks/misc.md: error: [DOC_ID_INVALID] file name is not a document number (name=misc.md)\n"
          "tasks/T-0001.md:4: warning: [DOC_REF_CYCLE] documents wait on each other in a circle: T-0001 -> T-0001 "
          "(field=depends) (cycle=T-0001)\n"
          "1 error(s), 1 warning(s)\n");
}

TEST_CASE("check without a library path is a usage error") {
    CHECK(run({"check"}).code == 2);
}

TEST_CASE("init copies the default seed set of every presentation") {
    Install install;
    test::TempDir lib;
    const std::string path = platform::pathToUtf8(lib.file("library"));

    const Run init = run({"init", path}, install.dir.path);
    CHECK(init.code == 0);
    CHECK(init.err.empty());
    CHECK(std::filesystem::exists(lib.file("library/types/task.yaml")));
    CHECK(std::filesystem::exists(lib.file("library/types/note.yaml")));
    // 另一套种子不拷。
    CHECK_FALSE(std::filesystem::exists(lib.file("library/types/thing.yaml")));
    CHECK(init.out.find("created types/task.yaml\n") != std::string::npos);
    CHECK(init.out.find("created types/note.yaml\n") != std::string::npos);

    // 再跑一次：已有的文件不覆盖，也没有新文件。
    const Run again = run({"init", path}, install.dir.path);
    CHECK(again.code == 0);
    CHECK(again.out.find("Nothing to add: every seed file is already there.\n") != std::string::npos);
}

TEST_CASE("init --seed copies that set wherever it exists and names the presentations it skipped") {
    Install install;
    test::TempDir lib;
    const std::string path = platform::pathToUtf8(lib.file("library"));

    const Run init = run({"init", path, "--seed", "alt"}, install.dir.path);
    CHECK(init.code == 0);
    CHECK(init.err.empty());
    CHECK(std::filesystem::exists(lib.file("library/types/thing.yaml")));
    CHECK_FALSE(std::filesystem::exists(lib.file("library/types/task.yaml")));
    CHECK_FALSE(std::filesystem::exists(lib.file("library/types/note.yaml")));
    CHECK(init.out.find("created types/thing.yaml\n") != std::string::npos);
    // 没有这一套的呈现说一声；本来就没有种子的呈现不提。
    CHECK(init.out.find("Presentation 'notes' has no seed set 'alt'; skipped.\n") != std::string::npos);
    CHECK(init.out.find("'bare'") == std::string::npos);
}

TEST_CASE("init --seed with a name no presentation has fails before creating anything") {
    Install install;
    test::TempDir lib;
    const std::filesystem::path path = lib.file("library");

    const Run init = run({"init", platform::pathToUtf8(path), "--seed", "al"}, install.dir.path);
    CHECK(init.code == 1);
    CHECK_FALSE(std::filesystem::exists(path));
    // 列出每个呈现有的种子集，名字写错了照着改。
    CHECK(init.err ==
          "tickink: error: no presentation has a seed set 'al'\n"
          "  notes: default\n"
          "  tracker: alt, default\n");
}

TEST_CASE("init with a bad command line is a usage error") {
    CHECK(run({"init"}).code == 2);
    CHECK(run({"init", "x", "--seed"}).code == 2);
    CHECK(run({"init", "x", "--other"}).code == 2);
    CHECK(run({"init", "x", "y"}).code == 2);
}

namespace {

// 一个够导出的小库：T-0001 依赖 T-0002 和找不到的 T-0009，T-0002 不依赖谁，T-0003 的标题里有表格软件在意的字符。
void makeExportLibrary(const test::TempDir& dir) {
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [todo, done], done: [done] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("tasks/collection.yaml", kCollection);
    dir.write("tasks/T-0001.md", task("T-0001", "T-0002, T-0009"));
    dir.write("tasks/T-0002.md", "---\ntype: task\ntitle: T-0002\nstate: done\n---\n");
    dir.write("tasks/T-0003.md", "---\ntype: task\ntitle: '=SUM(1,2) | \"a\", b'\n---\n");
}

// 持有方带 judgment 字段的小库：准则指向里程碑。两个里程碑都已到达；三篇准则分别是满足、不满足、未判。
void makeExportLibraryWithConditions(const test::TempDir& dir) {
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, role: lifecycle, values: [planned, reached], done: [reached] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n");
    const char* const views =
        "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n";
    dir.write("milestones/collection.yaml", std::string("type: milestone\nidPrefix: MS\n") + views);
    dir.write("criteria/collection.yaml", std::string("type: criterion\nidPrefix: CRT\n") + views);
    const auto doc = [](const char* type, const char* title, const char* fields) {
        return std::string("---\ntype: ") + type + "\ntitle: " + title + '\n' + fields + "---\n";
    };
    dir.write("milestones/MS-0001.md", doc("milestone", "MS-0001", "state: reached\n"));
    dir.write("milestones/MS-0002.md", doc("milestone", "MS-0002", "state: reached\n"));
    // 里程碑都已到达：满足。没有还在 planned 的：any 不满足。没写判断：未判。CRT-0003 指向找不到的 MS-0009。
    dir.write("criteria/CRT-0001.md",
              doc("criterion", "CRT-0001", "condition: all milestone state in reached\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md", doc("criterion", "CRT-0002", "condition: any milestone state in planned\n"));
    dir.write("criteria/CRT-0003.md", doc("criterion", "CRT-0003", "milestone: MS-0009\n"));
}

bool has(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

TEST_CASE("export writes one relation as a Markdown table to standard output") {
    test::TempDir dir;
    makeExportLibrary(dir);
    const std::string path = platform::pathToUtf8(dir.path);

    const Run exported = run({"export", path, "--relation", "task.depends"});
    CHECK(exported.code == 0);
    CHECK(exported.err.empty());
    // 表头说清是哪个库、什么时候导的、哪条关系：库里之后怎么变，这份文件不变，它才可以被评审引用。
    CHECK(has(exported.out, "# task.depends\n\n- Library: "));
    CHECK(has(exported.out, "- Engine: tickink " + std::string(host::kTickinkVersion) + "\n"));
    CHECK(has(exported.out, "- Relation: task.depends (depends)\n"));
    // 四种行：指向、没被指向、没设置、指向了找不到的编号。状态是持有方的，竖线转义。
    // 这个类型没有 condition 字段，第六列全是空的。
    CHECK(has(exported.out,
              "| Kind | ID | Title | Other | State | Met |\n|---|---|---|---|---|---|\n"
              "| link | T-0002 | T-0002 | T-0001 |  |  |\n"
              "| uncovered | T-0001 | T-0001 |  |  |  |\n"
              "| uncovered | T-0003 | =SUM(1,2) \\| \"a\", b |  |  |  |\n"
              "| unset | T-0002 | T-0002 |  | done |  |\n"
              "| unset | T-0003 | =SUM(1,2) \\| \"a\", b |  |  |  |\n"
              "| missing | T-0001 | T-0001 | T-0009 |  |  |\n"));
}

TEST_CASE("export writes CSV for spreadsheets and refuses to overwrite an existing file") {
    test::TempDir dir;
    makeExportLibrary(dir);
    const std::string path = platform::pathToUtf8(dir.path);

    const Run exported = run({"export", path, "--relation", "task.depends", "--format", "csv"});
    CHECK(exported.code == 0);
    // 开头是 BOM，行尾是 CRLF。标题里有逗号和引号的那一段用双引号包起来，里面的引号写成两个；
    // 以等号开头的在前面加一个单引号，表格软件不会把它当公式。
    CHECK(has(exported.out, "\xEF\xBB\xBFkind,id,title,other,state,met\r\n"));
    CHECK(has(exported.out, "link,T-0002,T-0002,T-0001,,\r\n"));
    CHECK(has(exported.out, "uncovered,T-0003,\"'=SUM(1,2) | \"\"a\"\", b\",,,\r\n"));
    CHECK(has(exported.out, "unset,T-0002,T-0002,,done,\r\n"));
    CHECK(has(exported.out, "missing,T-0001,T-0001,T-0009,,\r\n"));

    // 写到文件：成功时说一声；同名的文件已经有了就不覆盖，退出码 1。
    std::filesystem::create_directories(dir.file("out"));
    const std::filesystem::path out = dir.file("out/trace.md");
    const std::string outText = platform::pathToUtf8(out);
    const Run written = run({"export", path, "--relation", "task.depends", "--out", outText});
    CHECK(written.code == 0);
    CHECK(written.out == "Exported task.depends to " + outText + " (6 rows)\n");
    const std::string first = dir.read("out/trace.md");
    CHECK(has(first, "# task.depends\n"));
    // 换行是 LF，不带 BOM。
    CHECK(first.find('\r') == std::string::npos);
    CHECK(first.front() == '#');
    dir.write("out/trace.md", "changed by hand");
    const Run again = run({"export", path, "--relation", "task.depends", "--out", outText});
    CHECK(again.code == 1);
    CHECK(has(again.err, "already exists"));
    CHECK(dir.read("out/trace.md") == "changed by hand");
}

TEST_CASE("export writes the verdict of a judgment in the sixth column") {
    test::TempDir dir;
    makeExportLibraryWithConditions(dir);
    const std::string path = platform::pathToUtf8(dir.path);

    // link、unset、missing 行写的是持有方的求值；uncovered、unreached 行的主角是里程碑，它的类型里没有 judgment 字段，是空的。
    // 导出时这两种行本来就不写状态（和这次改动之前一样）。
    // MS-0001 被一条满足的准则指着：到了，不在 unreached 里。MS-0002 一条准则都没有：没到。
    const Run markdown = run({"export", path, "--relation", "criterion.milestone"});
    CHECK(markdown.code == 0);
    CHECK(has(markdown.out,
              "| Kind | ID | Title | Other | State | Met |\n|---|---|---|---|---|---|\n"
              "| link | MS-0001 | MS-0001 | CRT-0001 |  | true |\n"
              "| uncovered | MS-0002 | MS-0002 |  |  |  |\n"
              "| unreached | MS-0002 | MS-0002 |  |  |  |\n"
              "| unset | CRT-0002 | CRT-0002 |  |  | false |\n"
              "| missing | CRT-0003 | CRT-0003 | MS-0009 |  | unjudged |\n"));
    const Run csv = run({"export", path, "--relation", "criterion.milestone", "--format", "csv"});
    CHECK(csv.code == 0);
    CHECK(has(csv.out, "\xEF\xBB\xBFkind,id,title,other,state,met\r\n"));
    CHECK(has(csv.out, "link,MS-0001,MS-0001,CRT-0001,,true\r\n"));
    CHECK(has(csv.out, "uncovered,MS-0002,MS-0002,,,\r\n"));
    CHECK(has(csv.out, "unreached,MS-0002,MS-0002,,,\r\n"));
    CHECK(has(csv.out, "unset,CRT-0002,CRT-0002,,,false\r\n"));
    CHECK(has(csv.out, "missing,CRT-0003,CRT-0003,MS-0009,,unjudged\r\n"));
}

TEST_CASE("export with a bad command line or a bad relation fails without writing") {
    test::TempDir dir;
    makeExportLibrary(dir);
    const std::string path = platform::pathToUtf8(dir.path);

    CHECK(run({"export", path}).code == 2);
    CHECK(run({"export", "--relation", "task.depends"}).code == 2);
    CHECK(run({"export", path, "--relation", "task.depends", "--format", "html"}).code == 2);
    CHECK(run({"export", path, "--relation", "depends"}).code == 2);
    // 库的路径不是目录。
    CHECK(run({"export", platform::pathToUtf8(dir.file("nope")), "--relation", "task.depends"}).code == 1);

    // 关系写对了但类型或字段不存在：是库的问题，退出码 1，错误在标准错误上。
    const Run noType = run({"export", path, "--relation", "nope.depends"});
    CHECK(noType.code == 1);
    CHECK(has(noType.err, "type does not exist: nope"));
    CHECK(noType.out.empty());
    const Run noField = run({"export", path, "--relation", "task.title"});
    CHECK(noField.code == 1);
    CHECK(has(noField.err, "not a reference field"));
    // 要写的文件所在的目录不存在：写不成，也不顺手把目录建出来。
    const Run nowhere =
        run({"export", path, "--relation", "task.depends", "--out", platform::pathToUtf8(dir.file("nowhere/trace.md"))});
    CHECK(nowhere.code == 1);
    CHECK_FALSE(std::filesystem::exists(dir.file("nowhere")));
}
