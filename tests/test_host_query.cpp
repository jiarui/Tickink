#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "support/temp_dir.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/model/error.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

// POST /api/query 是唯一的文档集读端点：一条 Query 的参数推得出几种形状，响应是那个形状自己的 JSON。
// 这里按形状过一遍线上的样子，和请求写错时错误对象里带的那个键。
using namespace tickink;
using namespace tickink::host;

namespace {

struct Serve {
    test::TempDir dir;
    PluginSet plugins;
    // 库要等文件写好再建：构造时就扫一遍，空目录扫出来的是空快照。
    std::unique_ptr<Library> library;
    std::unique_ptr<HttpServer> server;
    int port = 0;
    std::thread serving;

    explicit Serve(void (*fill)(const test::TempDir&)) {
        fill(dir);
        library = std::make_unique<Library>(dir.path);
        server = std::make_unique<HttpServer>(*library, plugins);
        port = server->raw().bind_to_any_port("127.0.0.1");
        REQUIRE(port > 0);
        server->setPort(port);
        serving = std::thread([this] { server->raw().listen_after_bind(); });
    }
    ~Serve() {
        server->raw().stop();
        serving.join();
    }
};

// 任务依赖任务、指向里程碑；T-0003 的依赖指向不存在的编号。
void fillLibrary(const test::TempDir& dir) {
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, doing, done] }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  depends: { type: refs, of: task }\n");
    dir.write("types/milestone.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("tasks/collection.yaml",
              "type: task\nidPrefix: T\nviews:\n  - view: table\n    id: list\n    name: List\n    columns: [id, title]\n");
    dir.write("milestones/collection.yaml", "type: milestone\nidPrefix: M\n");
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: T-0001\nstate: todo\ndepends: [T-0002]\nmilestone: M-0001\n---\n");
    dir.write("tasks/T-0002.md", "---\ntype: task\ntitle: T-0002\nstate: doing\n---\n");
    dir.write("tasks/T-0003.md", "---\ntype: task\ntitle: T-0003\nstate: todo\ndepends: [T-9999]\n---\n");
    dir.write("tasks/T-0004.md", "---\ntype: task\ntitle: T-0004\nstate: done\n---\n");
    dir.write("milestones/M-0001.md", "---\ntype: milestone\ntitle: 里程碑\n---\n");
}

}  // namespace

TEST_CASE("POST /api/query serves every shape of the query model") {
    Serve serve(fillLibrary);
    httplib::Client client("127.0.0.1", serve.port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result ready;
    for (int i = 0; i < 100 && !ready; ++i) {
        ready = client.Get("/api/ping");
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ready);

    const auto post = [&](const std::string& body) {
        return client.Post("/api/query?lang=en", body, "application/json");
    };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };

    SECTION("a list is a page of full rows, filtered, sorted and paged") {
        const httplib::Result all = post(R"json({"scope":{"collection":"tasks"}})json");
        REQUIRE(all);
        REQUIRE(all->status == 200);
        CHECK(json(all)["total"] == 4);
        REQUIRE(json(all)["items"].size() == 4);
        CHECK(json(all)["items"][0]["id"] == "T-0001");
        CHECK(json(all)["items"][0]["type"] == "task");
        CHECK(json(all)["items"][0]["collection"] == "tasks");
        CHECK(json(all)["page"] == 1);
        CHECK(json(all)["pageSize"] == 50);
        const httplib::Result page = post(
            R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"state","values":["todo","doing"]}],
                     "sort":["-id"],"page":2,"pageSize":1})json");
        REQUIRE(page);
        CHECK(json(page)["total"] == 3);
        REQUIRE(json(page)["items"].size() == 1);
        CHECK(json(page)["items"][0]["id"] == "T-0002");
        CHECK(json(page)["page"] == 2);
        // 紧凑行：没有字段，有能不能展开。
        const httplib::Result compact = post(R"json({"scope":{"collection":"tasks"},"fields":"compact"})json");
        REQUIRE(compact);
        CHECK(json(compact)["items"][0]["expandable"] == true);
        CHECK(json(compact)["items"][0].contains("fields") == false);
        // 一个类型的全部集合和全库。
        CHECK(json(post(R"json({"scope":{"type":"task"},"fields":"compact"})json"))["total"] == 4);
        CHECK(json(post(R"json({"scope":{"all":true},"fields":"compact"})json"))["total"] == 5);
        // 展开当筛选：指着 T-0002 的；按引用字段筛按身份键比，M-1 就是 M-0001。
        const httplib::Result pointing = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"task.depends","direction":"reverse","target":["T-0002"]}]})json");
        REQUIRE(pointing);
        REQUIRE(json(pointing)["items"].size() == 1);
        CHECK(json(pointing)["items"][0]["id"] == "T-0001");
        // both 对具名关系也成立：两头都要。
        const httplib::Result both = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"task.depends","direction":"both","target":["T-0002"]}]})json");
        REQUIRE(both);
        CHECK(json(both)["total"] == 1);
        CHECK(json(both)["items"][0]["id"] == "T-0001");
        CHECK(json(post(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"milestone","values":["M-1"]}]})json"))["total"] == 1);
        // ids 键在就按它过滤，空数组是空页；有问题的文档照 hasIssues 来。
        CHECK(json(post(R"json({"scope":{"collection":"tasks"},"ids":[]})json"))["total"] == 0);
        CHECK(json(post(R"json({"scope":{"collection":"tasks"},"hasIssues":true})json"))["total"] == 1);
    }

    SECTION("an aggregation groups by nothing by default and by the named dimensions otherwise") {
        const httplib::Result facets = post(R"json({"scope":{"collection":"tasks"},"groupBy":[]})json");
        REQUIRE(facets);
        CHECK(json(facets)["total"] == 4);
        bool hasState = false;
        const nlohmann::json body = json(facets);
        for (const auto& field : body["fields"]) hasState = hasState || field["field"] == "state";
        CHECK(hasState);
        const httplib::Result named = post(R"json({"scope":{"collection":"tasks"},"groupBy":["nope"]})json");
        REQUIRE(named);
        CHECK(named->status == 400);
    }

    SECTION("a neighbourhood is one entry per target, grouped by relation; pageSize 0 gives the heads") {
        const httplib::Result trace = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"*","direction":"both","target":["T-0001"]}],
                     "groupBy":["relation"],"pageSize":50})json");
        REQUIRE(trace);
        REQUIRE(trace->status == 200);
        REQUIRE(json(trace)["items"].size() == 1);
        CHECK(json(trace)["items"][0]["id"] == "T-0001");
        bool sawDepends = false;
        const nlohmann::json body = json(trace);
        for (const auto& group : body["items"][0]["groups"]) {
            if (group["key"] == "up:depends") {
                sawDepends = true;
                REQUIRE(group["items"].size() == 1);
                CHECK(group["items"][0]["id"] == "T-0002");
                CHECK(group["items"][0]["expandable"] == true);
            }
        }
        CHECK(sawDepends);
        // 一批：顺序照请求，找不到的不在里面，pageSize 0 是只要组头。
        const httplib::Result heads = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"*","direction":"both","target":["M-0001","T-9999","T-0001"]}],
                     "groupBy":["relation","collection"],"pageSize":0})json");
        REQUIRE(heads);
        REQUIRE(json(heads)["items"].size() == 2);
        CHECK(json(heads)["items"][0]["id"] == "M-0001");
        CHECK(json(heads)["items"][1]["id"] == "T-0001");
        // 不分组就是邻域当筛选的列表：T-0001 的里程碑和它依赖的任务。
        const httplib::Result flat = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"*","direction":"both","target":["T-0001"]}],"fields":"compact"})json");
        REQUIRE(flat);
        CHECK(json(flat)["total"] == 2);
    }

    SECTION("a whole relation is grouped by target, with the holders as ids and the broken references as missing") {
        const httplib::Result whole = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"task.depends","by":"state"}],"groupBy":["target"],"fields":"ids"})json");
        REQUIRE(whole);
        REQUIRE(whole->status == 200);
        CHECK(json(whole)["relation"]["type"] == "task");
        REQUIRE(json(whole)["groups"].size() == 1);
        CHECK(json(whole)["groups"][0]["id"] == "T-0002");
        CHECK(json(whole)["groups"][0]["holders"] == nlohmann::json({"T-0001"}));
        CHECK(json(whole)["groups"][0]["distribution"]["values"].size() == 3);
        REQUIRE(json(whole)["missing"].size() == 1);
        CHECK(json(whole)["missing"][0]["ref"] == "T-9999");
        CHECK(json(whole)["missing"][0]["id"] == "T-0003");
        const httplib::Result missingOnly = post(
            R"json({"scope":{"all":true},"expand":[{"relation":"task.depends","missingOnly":true}],"groupBy":["target"]})json");
        REQUIRE(missingOnly);
        CHECK(json(missingOnly)["groups"].empty());
        REQUIRE(json(missingOnly)["missing"].size() == 1);
    }

    SECTION("a projection gives the chosen fields and edges with a version token") {
        const httplib::Result full = post(
            R"json({"scope":{"types":["task"]},"fields":{"task":["state","depends"]},"expand":[{"relation":"task.depends"}]})json");
        REQUIRE(full);
        REQUIRE(full->status == 200);
        CHECK(json(full)["docs"].size() == 4);
        REQUIRE(json(full)["relations"].size() == 1);
        REQUIRE(json(full)["relations"][0]["edges"].size() == 1);
        CHECK(json(full)["relations"][0]["edges"][0] == nlohmann::json({"T-0001", "T-0002"}));
        CHECK(json(full)["version"].is_string());
        CHECK(json(full).contains("delta") == false);
        // 关系的持有方类型得在清单里。
        const httplib::Result stranger = post(
            R"json({"scope":{"types":["milestone"]},"fields":{"milestone":[]},"expand":[{"relation":"task.depends"}]})json");
        REQUIRE(stranger);
        CHECK(stranger->status == 400);
    }

    SECTION("titles are id and title only, for one collection or one type") {
        const httplib::Result titles = post(R"json({"scope":{"type":"task"},"fields":"titles"})json");
        REQUIRE(titles);
        REQUIRE(titles->status == 200);
        REQUIRE(json(titles)["items"].size() == 4);
        CHECK(json(titles)["items"][0]["id"] == "T-0001");
        CHECK(json(titles)["items"][0]["title"] == "T-0001");
        CHECK(json(titles)["items"][0].contains("number") == false);
    }

    SECTION("rows by id are a list over ids with compact rows, in snapshot order") {
        const httplib::Result rows = post(
            R"json({"scope":{"all":true},"ids":["T-0002","T-9999","M-0001"],"fields":"compact","by":"state","pageSize":500})json");
        REQUIRE(rows);
        REQUIRE(json(rows)["items"].size() == 2);
        CHECK(json(rows)["items"][0]["id"] == "M-0001");
        CHECK(json(rows)["items"][0]["type"] == "milestone");
        CHECK(json(rows)["items"][0].contains("value") == false);
        CHECK(json(rows)["items"][1]["id"] == "T-0002");
        CHECK(json(rows)["items"][1]["value"] == "doing");
    }
}

TEST_CASE("a query body has to add up to one of the shapes, and the error names the key that does not fit") {
    Serve serve(fillLibrary);
    httplib::Client client("127.0.0.1", serve.port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result ready;
    for (int i = 0; i < 100 && !ready; ++i) {
        ready = client.Get("/api/ping");
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ready);

    const auto post = [&](const std::string& body) {
        return client.Post("/api/query?lang=en", body, "application/json");
    };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto rejects = [&](const std::string& body, int status, std::string_view expectedCode,
                             const std::string& expectedParam) {
        const httplib::Result res = post(body);
        REQUIRE(res);
        INFO(body);
        CHECK(res->status == status);
        CHECK(json(res)["code"] == std::string(expectedCode));
        if (!expectedParam.empty()) CHECK(json(res)["params"]["param"] == expectedParam);
    };

    rejects("[]", 400, errors::kBadRequest, "");
    rejects("not json", 400, errors::kBadRequest, "");
    rejects(R"json({"nope":1})json", 400, errors::kBadRequest, "body");
    rejects(R"json({"q":"x"})json", 400, errors::kBadRequest, "scope");
    rejects(R"json({"scope":{"collection":"tasks","type":"task"}})json", 400, errors::kBadRequest, "scope");
    rejects(R"json({"scope":{"collection":"nope"}})json", 404, errors::kCollectionNotFound, "");
    rejects(R"json({"scope":{"type":"nope"}})json", 404, errors::kTypeNotFound, "");
    rejects(R"json({"scope":{"collection":"tasks"},"q":1})json", 400, errors::kBadRequest, "q");
    rejects(R"json({"scope":{"collection":"tasks"},"ids":"T-0001"})json", 400, errors::kBadRequest, "ids");
    rejects(R"json({"scope":{"collection":"tasks"},"pageSize":0})json", 400, errors::kBadRequest, "pageSize");
    rejects(R"json({"scope":{"collection":"tasks"},"pageSize":501})json", 400, errors::kBadRequest, "pageSize");
    rejects(R"json({"scope":{"collection":"tasks"},"since":"0:0"})json", 400, errors::kBadRequest, "since");
    rejects(R"json({"scope":{"collection":"tasks"},"groupBy":[],"sort":["id"]})json", 400, errors::kBadRequest, "groupBy");
    rejects(R"json({"scope":{"all":true},"expand":[{"relation":"*","target":["T-0001"]}],"groupBy":["collection"]})json", 400,
            errors::kBadRequest, "groupBy");
    rejects(R"json({"scope":{"all":true},"expand":[{"relation":"*","target":[]}]})json", 400, errors::kBadRequest, "target");
    rejects(R"json({"scope":{"all":true},"expand":[{"relation":"task.depends"}]})json", 400, errors::kBadRequest, "groupBy");
    rejects(R"json({"scope":{"collection":"tasks"},"expand":[{"relation":"task.nope","target":["T-0001"]}]})json", 400, errors::kBadRequest, "");
    rejects(R"json({"scope":{"collection":"tasks"},"expand":[{"relation":"nope.depends","target":["T-0001"]}]})json", 404, errors::kTypeNotFound, "");
    rejects(R"json({"scope":{"all":true},"expand":[{"relation":"task.depends","direction":"sideways","target":["T-0001"]}]})json", 400,
            errors::kBadRequest, "direction");
    rejects(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"unreferenced","field":"task.depends"}]})json", 400,
            errors::kBadRequest, "conditions");
    rejects(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"nope","values":["x"]}]})json", 400,
            errors::kBadRequest, "");
    rejects(R"json({"scope":{"all":true},"fields":"titles","q":"x"})json", 400, errors::kBadRequest, "fields");
    rejects(R"json({"scope":{"all":true},"fields":"ids"})json", 400, errors::kBadRequest, "fields");
    rejects(R"json({"scope":{"types":["task"]},"fields":{"task":["state"]},"since":"nope"})json", 400, errors::kBadRequest, "since");

    // 请求体不是 JSON 内容类型的照旧被守卫挡下。
    const httplib::Result plain = client.Post("/api/query", R"json({"scope":{"collection":"tasks"}})json", "text/plain");
    REQUIRE(plain);
    CHECK(plain->status == 403);
}
