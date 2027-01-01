// 基准：在进程里直接量库的热路径，不经 HTTP。平时不进 CTest（带 [bench] 标签），手工跑：
//   build/windows-release/tests/tickink_tests.exe "[bench]"
// 量的库由环境变量 TICKINK_BENCH_LIBRARY 指定，没设就跳过。
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "tickink/library/projection.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/platform/path.hpp"

#include "tickink/library/library.hpp"
#include "tickink/model/query.hpp"

using namespace tickink;

namespace {

// 取多次的最小值：受杀毒、调度影响的那些次不作数。
double bestMs(int runs, const std::function<void()>& action) {
    double best = 1e9;
    for (int i = 0; i < runs; ++i) {
        const auto start = std::chrono::steady_clock::now();
        action();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (ms < best) best = ms;
    }
    return best;
}

}  // namespace

TEST_CASE("the hot paths of the library on a big knowledge base", "[bench]") {
    const char* path = std::getenv("TICKINK_BENCH_LIBRARY");
    if (path == nullptr) return;
    Library library(platform::utf8ToPath(path));
    library.info(true);

    Query list;
    list.collection = "tasks";
    WARN("list (id order)         " << bestMs(15, [&] { library.query(list, false); }) << " ms");
    Query sorted = list;
    sorted.sort.push_back(SortKey{"priority", true});
    WARN("list by priority        " << bestMs(15, [&] { library.query(sorted, false); }) << " ms");
    Query byDue = list;
    byDue.sort.push_back(SortKey{"due", false});
    WARN("list by due             " << bestMs(15, [&] { library.query(byDue, false); }) << " ms");
    Query filtered = list;
    filtered.conditions.push_back(Condition{Condition::Op::In, "state", {"todo", "doing"}, {}, {}});
    filtered.conditions.push_back(Condition{Condition::Op::In, "priority", {"high", "medium"}, {}, {}});
    filtered.sort.push_back(SortKey{"due", true});
    WARN("list filtered + sorted  " << bestMs(15, [&] { library.query(filtered, false); }) << " ms");
    Query facets;
    facets.collection = "tasks";
    WARN("facets (no filter)      " << bestMs(15, [&] { library.facets(facets, false); }) << " ms");
    Query facetsFiltered = filtered;
    WARN("facets (3 conditions)   " << bestMs(15, [&] { library.facets(facetsFiltered, false); }) << " ms");
    WARN("relation depends + by   " << bestMs(15, [&] { library.relation("task", "depends", std::string("state"), false); })
                               << " ms");
    WARN("relation @links         " << bestMs(15, [&] { library.relation("task", kLinksRelation, std::nullopt, false); })
                               << " ms");
    WARN("trace rows x50          " << bestMs(15, [&] {
            std::vector<DocId> ids;
            for (int i = 1; i <= 50; ++i) ids.push_back("T-" + std::string(4 - (i / 10 > 0 ? 1 : 0), '0') + std::to_string(i));
            library.traceRows(ids, std::string("state"), false);
        }) << " ms");
    ProjectionRequest projection;
    projection.types = {{"task", {"state", "priority", "milestone", "depends", "project"}},
                        {"criterion", {"milestone", "condition"}}};
    projection.relations = {"task.milestone", "task.depends", "task.project", "criterion.milestone"};
    WARN("projection (library)    " << bestMs(8, [&] { library.projection(projection, false); }) << " ms");
}
