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

bool has(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

// 命令行只剩 init 和 browser。列出问题和导出关系都搬进了界面：问题在设置页的问题汇总里，导出在浏览器里下载。
TEST_CASE("check and export are no longer commands: unknown, exit code 2, absent from the usage") {
    test::TempDir dir;
    const std::string path = platform::pathToUtf8(dir.path);

    const Run check = run({"check", path});
    CHECK(check.code == 2);
    CHECK(has(check.err, "unknown command 'check'"));
    CHECK(check.out.empty());

    const Run exported = run({"export", path, "--relation", "task.depends"});
    CHECK(exported.code == 2);
    CHECK(has(exported.err, "unknown command 'export'"));
    CHECK(exported.out.empty());

    const Run usage = run({"--help"});
    CHECK(usage.code == 0);
    CHECK_FALSE(has(usage.out, "tickink check"));
    CHECK_FALSE(has(usage.out, "tickink export"));
    CHECK(has(usage.out, "tickink init <path>"));
    CHECK(has(usage.out, "tickink browser <path>"));
}

TEST_CASE("init copies the default seed set of every presentation and points at the Settings page for problems") {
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
    // 配置和文档的问题只在界面上看：建完库说一声去哪里。
    CHECK(has(init.out, "issues are listed on the Settings page"));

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
