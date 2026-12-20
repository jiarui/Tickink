#include <catch2/catch_test_macros.hpp>

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/cli.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;
using namespace tickink::host;

namespace {

// 跑一次命令行，收下它写到标准输出上的内容。
struct Run {
    int code;
    std::string out;
};

Run run(std::vector<std::string> args) {
    std::ostringstream out;
    std::streambuf* before = std::cout.rdbuf(out.rdbuf());
    const int code = runCli(args);
    std::cout.rdbuf(before);
    return {code, out.str()};
}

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
