#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/instance.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/host/serialize.hpp"
#include "tickink/model/error.hpp"
#include "tickink/platform/process.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

using namespace tickink;
using namespace tickink::host;

namespace {

const char* const kTrackerManifest =
    R"({"name":"tracker","version":"0.1.0","requiresApi":5,"label":{"zh-CN":"追踪","en":"Tracker"},"prefix":"/tracker","views":["table","kanban"],"default":true,"seed":"seed"})";
// 非默认呈现要写带前缀的视图类型名，就是它出现在集合配置里的那个名字。
const char* const kNotesManifest =
    R"({"name":"notes","version":"0.2.0","requiresApi":5,"label":"Notes","prefix":"/notes","views":["notes.graph"]})";

void makePlugin(const test::TempDir& dir, const char* name, const std::string& manifest, bool withWeb = true) {
    // 清单是空的就当这个插件没有清单。
    if (!manifest.empty()) dir.write(std::string("plugins/") + name + "/manifest.json", manifest);
    if (withWeb) dir.write(std::string("plugins/") + name + "/web/index.html", "<!doctype html><title>app</title>");
}

std::string replaceAll(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

TEST_CASE("presentations are loaded from the plugins directory") {
    test::TempDir dir;
    makePlugin(dir, "tracker", kTrackerManifest);
    makePlugin(dir, "notes", kNotesManifest);
    dir.write("plugins/tracker/README.md", "not read by the host");

    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(dir.path / "plugins", errors);
    REQUIRE(errors.empty());
    CHECK(plugins.warnings.empty());
    REQUIRE(plugins.plugins.size() == 2);

    const Plugin* tracker = plugins.byName("tracker");
    REQUIRE(tracker != nullptr);
    CHECK(tracker->version == "0.1.0");
    CHECK(tracker->prefix == "/tracker");
    CHECK((tracker->views == std::vector<std::string>{"table", "kanban"}));
    CHECK(tracker->isDefault);
    CHECK(tracker->label.resolve("zh-CN") == std::optional<std::string>("追踪"));
    CHECK(tracker->label.resolve("en") == std::optional<std::string>("Tracker"));
    CHECK(std::filesystem::is_directory(tracker->web));
    // 清单里只写一个目录名：它就是 default 那一套。
    REQUIRE(tracker->seeds.size() == 1);
    CHECK(tracker->seeds[0].first == kDefaultSeed);
    CHECK(tracker->seed(kDefaultSeed) == dir.file("plugins/tracker/seed"));
    CHECK(tracker->seed("other").empty());

    // 视图类型认领：不带前缀的归默认呈现，带前缀的归指定呈现。
    CHECK(plugins.defaultPlugin() == tracker);
    CHECK(plugins.byPrefix("/notes") == plugins.byName("notes"));
    CHECK(plugins.viewOwner.at("tracker.table") == "tracker");
    CHECK(plugins.viewOwner.at("tracker.kanban") == "tracker");
    CHECK(plugins.viewOwner.at("table") == "tracker");
    CHECK(plugins.viewOwner.at("notes.graph") == "notes");
    CHECK(plugins.byName("nope") == nullptr);
    // 没写 seed 的呈现没有种子。
    CHECK(plugins.byName("notes")->seeds.empty());
}

TEST_CASE("a presentation can carry several named seed sets") {
    test::TempDir dir;
    makePlugin(dir, "tracker", replaceAll(kTrackerManifest, R"("seed":"seed")",
                                          R"("seed":{"second":"seed-b","default":"seed","third":"seed-c"})"));
    dir.write("plugins/tracker/seed/types/one.yaml", "fields: {}");

    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(dir.path / "plugins", errors);
    REQUIRE(errors.empty());
    CHECK(plugins.warnings.empty());
    const Plugin* tracker = plugins.byName("tracker");
    REQUIRE(tracker != nullptr);

    // 按名字排，和清单里写的顺序无关：报错时列出来的名字是稳定的。
    REQUIRE(tracker->seeds.size() == 3);
    CHECK(tracker->seeds[0].first == "default");
    CHECK(tracker->seeds[0].second == dir.file("plugins/tracker/seed"));
    CHECK(tracker->seeds[1].first == "second");
    CHECK(tracker->seeds[1].second == dir.file("plugins/tracker/seed-b"));
    CHECK(tracker->seeds[2].first == "third");
    CHECK(tracker->seed("third") == dir.file("plugins/tracker/seed-c"));
}

TEST_CASE("a plugins directory that does not exist is not an error") {
    test::TempDir dir;
    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(dir.path / "plugins", errors);
    CHECK(plugins.plugins.empty());
    CHECK(plugins.warnings.empty());
    CHECK(errors.empty());
}

TEST_CASE("a presentation with a broken manifest is skipped with a warning") {
    struct Case {
        const char* name;
        std::string manifest;
        const char* reason;
        bool withWeb = true;
    };
    const std::string good = kTrackerManifest;
    const Case cases[] = {
        {"missing manifest", "", "no manifest.json"},
        {"invalid json", "{ not json", "not valid JSON"},
        {"not an object", "[1, 2]", "must be a JSON object"},
        {"api mismatch", replaceAll(good, "\"requiresApi\":5", "\"requiresApi\":3"), "requiresApi is 3"},
        {"name differs from the directory", replaceAll(good, "\"name\":\"tracker\"", "\"name\":\"other\""),
         "must match the directory name"},
        {"prefix without slash", replaceAll(good, "\"prefix\":\"/tracker\"", "\"prefix\":\"tasks\""), "'prefix' must be"},
        {"prefix is /api", replaceAll(good, "\"prefix\":\"/tracker\"", "\"prefix\":\"/api\""), "'prefix' must be"},
        {"prefix is /raw", replaceAll(good, "\"prefix\":\"/tracker\"", "\"prefix\":\"/raw/x\""), "'prefix' must be"},
        {"prefix is the root", replaceAll(good, "\"prefix\":\"/tracker\"", "\"prefix\":\"/\""), "'prefix' must be"},
        {"label is not text", replaceAll(good, "\"label\":{\"zh-CN\":\"追踪\",\"en\":\"Tracker\"}", "\"label\":[1]"),
         "'label' must be"},
        {"views is not an array", replaceAll(good, "\"views\":[\"table\",\"kanban\"]", "\"views\":\"table\""),
         "'views' must be an array"},
        {"web is missing", good, "web/ directory is missing", false},
        {"seed is a number", replaceAll(good, "\"seed\":\"seed\"", "\"seed\":3"),
         "'seed' must be a directory name or an object"},
        {"seed set is not a directory", replaceAll(good, "\"seed\":\"seed\"", "\"seed\":{\"default\":3}"),
         "'seed' must map a set name to a directory name"},
        {"seed sets without default", replaceAll(good, "\"seed\":\"seed\"", "\"seed\":{\"other\":\"seed-o\"}"),
         "must include one named 'default'"},
        {"seed set name is not lowercase", replaceAll(good, "\"seed\":\"seed\"", "\"seed\":{\"default\":\"seed\",\"Big\":\"seed-b\"}"),
         "'Big' is not a lowercase name"},
        {"seed set directory leaves the plugin",
         replaceAll(good, "\"seed\":\"seed\"", "\"seed\":{\"default\":\"seed\",\"other\":\"../elsewhere\"}"),
         "'seed' must be a relative path inside the plugin directory"},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        test::TempDir dir;
        makePlugin(dir, "tracker", item.manifest, item.withWeb);
        std::vector<std::string> errors;
        const PluginSet plugins = loadPlugins(dir.path / "plugins", errors);
        CHECK(plugins.plugins.empty());
        CHECK(errors.empty());
        REQUIRE(plugins.warnings.size() == 1);
        CHECK(contains(plugins.warnings[0], "'tracker'"));
        CHECK(contains(plugins.warnings[0], item.reason));
    }

    // 一个插件有问题，不影响其他插件。
    test::TempDir dir;
    makePlugin(dir, "tracker", kTrackerManifest);
    makePlugin(dir, "broken", "{");
    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(dir.path / "plugins", errors);
    CHECK(plugins.plugins.size() == 1);
    CHECK(plugins.warnings.size() == 1);
    CHECK(errors.empty());
}

TEST_CASE("conflicts between presentations are load-time errors") {
    const auto load = [&](const std::string& tracker, const std::string& notes) {
        test::TempDir dir;
        makePlugin(dir, "tracker", tracker);
        makePlugin(dir, "notes", notes);
        std::vector<std::string> errors;
        loadPlugins(dir.path / "plugins", errors);
        return errors;
    };

    // 失败时把每条错误都打出来。
    const auto show = [](const std::vector<std::string>& errors) {
        for (std::size_t i = 0; i < errors.size(); ++i) INFO("error " << i << ": " << errors[i]);
    };

    std::vector<std::string> errors = load(kTrackerManifest, replaceAll(kNotesManifest, "\"prefix\":\"/notes\"", "\"prefix\":\"/tracker\""));
    show(errors);
    REQUIRE(errors.size() == 1);
    CHECK(contains(errors[0], "same prefix '/tracker'"));

    // 前缀嵌套：/tracker 会把 /tracker/extra 的请求也接走。
    errors = load(kTrackerManifest, replaceAll(kNotesManifest, "\"prefix\":\"/notes\"", "\"prefix\":\"/tracker/extra\""));
    show(errors);
    REQUIRE(errors.size() == 1);
    CHECK(contains(errors[0], "overlaps"));

    // 两个呈现声明同一个带前缀的视图类型。
    errors = load(kTrackerManifest, replaceAll(kNotesManifest, "\"views\":[\"notes.graph\"]", "\"views\":[\"tracker.graph\"]"));
    show(errors);
    REQUIRE(errors.size() == 1);
    CHECK(contains(errors[0], "belongs to presentation 'tracker'"));

    // 不带前缀的类型名归默认呈现。
    errors = load(kTrackerManifest, replaceAll(kNotesManifest, "\"views\":[\"notes.graph\"]", "\"views\":[\"table\"]"));
    show(errors);
    REQUIRE(errors.size() == 1);
    CHECK(contains(errors[0], "unprefixed view type 'table'"));

    // default: true 的呈现不是一个。
    errors = load(kTrackerManifest, replaceAll(kNotesManifest, R"(,"prefix":"/notes")", R"(,"default":true,"prefix":"/notes")"));
    REQUIRE_FALSE(errors.empty());
    CHECK(contains(errors.back(), "exactly one presentation"));
    errors = load(replaceAll(kTrackerManifest, "\"default\":true,", ""), kNotesManifest);
    REQUIRE_FALSE(errors.empty());
    CHECK(contains(errors.back(), "exactly one presentation"));
}

TEST_CASE("the record of another instance is judged by pid, image path and start time") {
    InstanceRecord record;
    record.pid = 4242;
    record.port = 7465;
    record.startedAt = "111";
    record.exe = "D:\\lib\\tickink.exe";
    record.state = "ready";

    const std::string self = "D:\\lib\\tickink.exe";
    platform::ProcessIdentity live;
    live.pid = 4242;
    live.exe = "D:\\lib\\tickink.exe";
    live.startedAt = "111";

    InstanceProbes probes;
    probes.identity = [&](std::uint64_t pid) -> std::optional<platform::ProcessIdentity> {
        if (pid != 4242) return std::nullopt;
        return live;
    };
    probes.ping = [&](int, std::uint64_t) { return true; };
    probes.sleep = [](int) {};

    CHECK(judgeRecord(std::nullopt, self, probes) == RecordKind::Unreadable);
    CHECK(judgeRecord(record, self, probes) == RecordKind::Live);

    // pid 不存在。
    probes.identity = [](std::uint64_t) -> std::optional<platform::ProcessIdentity> { return std::nullopt; };
    CHECK(judgeRecord(record, self, probes) == RecordKind::Dead);

    // pid 还在，但对不上号：可执行文件路径不同，或者启动时间不同。
    probes.identity = [&](std::uint64_t pid) -> std::optional<platform::ProcessIdentity> {
        if (pid != 4242) return std::nullopt;
        return live;
    };
    platform::ProcessIdentity reused = live;
    reused.exe = "C:\\Windows\\notepad.exe";
    probes.identity = [&](std::uint64_t) -> std::optional<platform::ProcessIdentity> { return reused; };
    CHECK(judgeRecord(record, self, probes) == RecordKind::Reused);
    reused = live;
    reused.startedAt = "222";
    CHECK(judgeRecord(record, self, probes) == RecordKind::Reused);

    // 对得上号：探测结果换回那个活的进程。
    probes.identity = [&](std::uint64_t) -> std::optional<platform::ProcessIdentity> { return live; };

    // 对得上号，但它是另一个位置的 TickInk。
    CHECK(judgeRecord(record, "E:\\elsewhere\\tickink.exe", probes) == RecordKind::Foreign);

    // 对得上号，也是同一个 exe。
    int pingedPort = 0;
    std::uint64_t pingedPid = 0;
    probes.ping = [&](int port, std::uint64_t pid) {
        pingedPort = port;
        pingedPid = pid;
        return true;
    };
    InstanceRecord starting = record;
    starting.state = "starting";
    starting.port = 0;
    CHECK(judgeRecord(starting, self, probes) == RecordKind::Starting);
    CHECK(pingedPort == 0);  // 还没开始服务，不去 ping
    CHECK(judgeRecord(record, self, probes) == RecordKind::Live);
    CHECK(pingedPort == 7465);
    CHECK(pingedPid == 4242);
    probes.ping = [](int, std::uint64_t) { return false; };
    CHECK(judgeRecord(record, self, probes) == RecordKind::Unresponsive);
}

TEST_CASE("instance records round-trip and reject junk") {
    InstanceRecord record;
    record.pid = 123;
    record.port = 7465;
    record.startedAt = "555";
    record.exe = "D:\\tickink.exe";
    record.state = "ready";

    const std::optional<InstanceRecord> decoded = decodeRecord(encodeRecord(record));
    REQUIRE(decoded.has_value());
    CHECK(decoded->pid == 123);
    CHECK(decoded->port == 7465);
    CHECK(decoded->startedAt == "555");
    CHECK(decoded->exe == "D:\\tickink.exe");
    CHECK(decoded->state == "ready");

    CHECK_FALSE(decodeRecord("").has_value());
    CHECK_FALSE(decodeRecord("{").has_value());
    CHECK_FALSE(decodeRecord("[]").has_value());
    CHECK_FALSE(decodeRecord(R"({"port":1})").has_value());
    // 少了几个键也还能读出来，缺的部分按没有处理。
    CHECK(decodeRecord(R"({"pid":7})")->port == 0);
}

TEST_CASE("acquiring the instance record follows the four cases") {
    const platform::ProcessIdentity self = platform::currentProcess();
    test::TempDir dir;
    const std::filesystem::path record = dir.path / ".tickink" / "instance.json";

    InstanceProbes probes;
    probes.sleep = [](int) {};

    SECTION("a library without a record is acquired") {
        AcquireResult out = acquireInstance(record, self, probes);
        REQUIRE(out.status == AcquireResult::Status::Acquired);

        // 抢到就先写下自己的身份，端口等绑定之后再填。
        const std::optional<InstanceRecord> written = decodeRecord(dir.read(".tickink/instance.json"));
        REQUIRE(written.has_value());
        CHECK(written->pid == self.pid);
        CHECK(written->state == "starting");
        CHECK(written->port == 0);

        REQUIRE(out.guard.setPort(7465) == std::error_code{});
        const std::optional<InstanceRecord> ready = decodeRecord(dir.read(".tickink/instance.json"));
        REQUIRE(ready.has_value());
        CHECK(ready->port == 7465);
        CHECK(ready->state == "ready");
        CHECK(ready->startedAt == self.startedAt);

        // 进程退出时删掉记录。
        out.guard.dispose();
        CHECK_FALSE(std::filesystem::exists(record));
    }

    SECTION("a stale record is taken over") {
        // pid 已经不存在。
        InstanceRecord stale;
        stale.pid = self.pid;
        stale.startedAt = self.startedAt;
        stale.exe = self.exe;
        stale.state = "ready";
        stale.port = 7465;
        dir.write(".tickink/instance.json", encodeRecord(stale));
        probes.identity = [](std::uint64_t) -> std::optional<platform::ProcessIdentity> { return std::nullopt; };
        AcquireResult taken = acquireInstance(record, self, probes);
        REQUIRE(taken.status == AcquireResult::Status::Acquired);

        // 接管之后握着的句柄不许别人写，但别人读得到、认得出这个活着的实例。
        // 崩溃过一次之后，“重复执行命令就打开已有实例”靠的正是这个。
        REQUIRE(taken.guard.setPort(7465) == std::error_code{});
        CHECK(decodeRecord(dir.read(".tickink/instance.json"))->pid == self.pid);
        probes.identity = [&](std::uint64_t) { return std::optional<platform::ProcessIdentity>(self); };
        probes.ping = [](int, std::uint64_t) { return true; };
        const AcquireResult next = acquireInstance(record, self, probes);
        CHECK(next.status == AcquireResult::Status::UseExisting);
        CHECK(next.port == 7465);
        taken.guard.dispose();

        // pid 被别的进程复用了：启动时间对不上。
        dir.write(".tickink/instance.json", encodeRecord(stale));
        platform::ProcessIdentity reused;
        reused.pid = self.pid;
        reused.exe = self.exe;
        reused.startedAt = "another-start-time";
        probes.identity = [&](std::uint64_t) -> std::optional<platform::ProcessIdentity> { return reused; };
        REQUIRE(acquireInstance(record, self, probes).status == AcquireResult::Status::Acquired);

        // 读不出来的记录也算陈旧。
        dir.write(".tickink/instance.json", "garbage");
        REQUIRE(acquireInstance(record, self, probes).status == AcquireResult::Status::Acquired);
    }

    SECTION("a live instance is reused, an unresponsive one is an error") {
        InstanceRecord live;
        live.pid = self.pid;
        live.startedAt = self.startedAt;
        live.exe = self.exe;
        live.state = "ready";
        live.port = 7465;
        dir.write(".tickink/instance.json", encodeRecord(live));
        probes.identity = [&](std::uint64_t) { return std::optional<platform::ProcessIdentity>(self); };

        probes.ping = [](int, std::uint64_t) { return true; };
        const AcquireResult reused = acquireInstance(record, self, probes);
        CHECK(reused.status == AcquireResult::Status::UseExisting);
        CHECK(reused.port == 7465);

        probes.ping = [](int, std::uint64_t) { return false; };
        const AcquireResult stuck = acquireInstance(record, self, probes);
        REQUIRE(stuck.status == AcquireResult::Status::Failed);
        CHECK(contains(stuck.message, "not responding"));
        // 不覆盖记录：覆盖的话会出现两个进程同时服务一个库。
        CHECK(dir.read(".tickink/instance.json") == encodeRecord(live));
    }

    SECTION("while the record is held, a second acquisition sees the first instance") {
        probes.identity = [&](std::uint64_t) { return std::optional<platform::ProcessIdentity>(self); };
        probes.ping = [](int, std::uint64_t) { return true; };
        AcquireResult first = acquireInstance(record, self, probes);
        REQUIRE(first.status == AcquireResult::Status::Acquired);
        REQUIRE(first.guard.setPort(7465) == std::error_code{});

        const AcquireResult second = acquireInstance(record, self, probes);
        CHECK(second.status == AcquireResult::Status::UseExisting);
        CHECK(second.port == 7465);
        CHECK(decodeRecord(dir.read(".tickink/instance.json"))->pid == self.pid);
    }
}

TEST_CASE("documents and configuration are serialized to the shape the front-end expects") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: doing\nestimate: 3.5\nflagged: true\ndepends: [T-0002]\n"
                                                       "mood: 0012\nassignee: \"no\"\ntitle2: 5\ncode: \"0012\"\n"));
    Library library(dir.path);
    const auto doc = library.document("T-0001", false);
    const std::optional<TypeDef> type = library.type("task", false);
    REQUIRE(type.has_value());

    const nlohmann::json json = toJson(*doc, "zh-CN");
    CHECK(json["id"] == "T-0001");
    CHECK(json["collection"] == "tasks");
    CHECK(json["type"] == "task");
    CHECK(json["title"] == "任务 T-0001");
    CHECK(json["editability"] == "editable");
    CHECK(json["rev"].get<std::string>().size() == 16);
    CHECK_FALSE(json.contains("body"));  // 摘要不含正文
    // 按字段类型：数字是数字，布尔是布尔，引用是字符串，列表是列表。
    CHECK(json["fields"]["state"] == "doing");
    CHECK(json["fields"]["estimate"] == 3.5);
    CHECK(json["fields"]["flagged"] == true);
    CHECK(json["fields"]["depends"] == std::vector<std::string>{"T-0002"});
    // 类型没声明的键原样递过去，不加引号的标量按核心 schema 定类型。
    // 不加引号的 0012 在核心 schema 里就是数字 12：要它当字符串，得加引号。
    CHECK(json["fields"]["mood"] == 12);
    CHECK(json["fields"]["assignee"] == "no");
    CHECK(json["fields"]["title2"] == 5);
    // 加引号的 0012 始终是字符串，和左边不加引号的 mood 不同。
    CHECK(json["fields"]["code"] == "0012");
    CHECK(json["fields"].count("type") == 0);
    CHECK(json["fields"].count("tags") == 0);

    const nlohmann::json typeJson = toJson(*type, "en");
    CHECK(typeJson["name"] == "task");
    CHECK(typeJson["label"] == "Task");
    CHECK(typeJson["valid"] == true);
    // 类型文件的路径跟着下发：语义层报声明上的问题时拿它配行号。
    CHECK(typeJson["file"] == "types/task.yaml");
    REQUIRE(typeJson["fields"].size() == 11);
    CHECK(typeJson["fields"][1]["name"] == "state");
    CHECK(typeJson["fields"][1]["type"] == "enum");
    CHECK(typeJson["fields"][1]["default"] == "todo");
    CHECK(typeJson["fields"][1]["labels"]["doing"] == "In progress");
    CHECK(typeJson["fields"][9]["managed"] == "created");
    CHECK(typeJson["fields"][10]["managed"] == "updated");
    CHECK(typeJson["fields"][2]["label"] == "priority");  // 没有显示名就回到字段名
    CHECK(typeJson["bodyTemplate"] == "## 描述\n");
    CHECK(typeJson["sections"] == std::vector<std::string>{"描述", "验收标准"});
    // 新建的三个提示只送写了的；占位值按界面语言解析。
    CHECK(typeJson["fields"][0]["ask"] == true);
    CHECK(typeJson["fields"][0]["focus"] == true);
    CHECK(typeJson["fields"][0]["placeholder"] == "Untitled");
    CHECK(typeJson["fields"][1].count("ask") == 0);
    CHECK(typeJson["fields"][1].count("focus") == 0);
    CHECK(typeJson["fields"][1].count("placeholder") == 0);
    CHECK(toJson(*type, "zh-CN")["fields"][0]["placeholder"] == "无标题");

    const nlohmann::json collectionJson = toJson(library.collection("tasks", false), "zh-CN");
    CHECK(collectionJson["name"] == "tasks");
    CHECK(collectionJson["idPrefix"] == "T");
    // 不写新键的集合：编号是前缀加序号，序号四位。
    CHECK(collectionJson["idWidth"] == 4);
    CHECK((collectionJson["idFormat"] == std::vector<std::string>{"prefix", "number"}));
    CHECK(collectionJson["configError"] == false);
    CHECK(collectionJson["docCount"] == 1);
    CHECK(collectionJson["views"][1]["groupBy"] == "state");
    CHECK(collectionJson["views"][1]["order"][3].is_null());
    CHECK(collectionJson["render"]["rawHtml"] == false);

    // 结构损坏的文档给出只读结论。
    dir.write("tasks/T-0002.md", "no frontmatter here\n");
    Library broken(dir.path);
    CHECK(toJson(*broken.document("T-0002", true), "zh-CN")["editability"] == "readonly");
}

TEST_CASE("the trace declarations of a type reach the front-end, and only when declared") {
    test::TempDir dir;
    dir.write("types/x.yaml",
              "label: 东西\n"
              "fields:\n"  // 1
              "  state: { type: enum, values: [open, closed, voided], done: [closed], dropped: [voided], default: open }\n"  // 2
              "  kind: { type: enum, values: [a, b], default: a }\n"                             // 3
              "  other: { type: ref, of: x, trace: related }\n"                                  // 4
              "  target: { type: ref, of: x }\n"                                                 // 5
              "  verdict: { type: enum, values: [a], done: [] }\n"                            // 6
              "  typo: { type: enum, values: [a, b], done: [nope] }\n"                           // 7
              "  owner: { type: strings }\n"                                                     // 8
              "  checked: { type: ref, of: x, independent: { by: owner, from: owner } }\n"       // 9
              "  unchecked: { type: ref, of: x, independent: { by: nobody, from: owner } }\n");  // 10
    dir.write("xs/collection.yaml",
              "type: x\nidPrefix: X\nviews:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n"
              "    columns: [id, title]\n");
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result result;
    for (int i = 0; i < 100 && !result; ++i) {
        result = client.Get("/api/types?lang=en");
        if (!result) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(result);
    CHECK(result->status == 200);
    const nlohmann::json json = nlohmann::json::parse(result->body);
    REQUIRE(json.size() == 1);
    const nlohmann::json& fields = json[0]["fields"];
    REQUIRE(fields.size() == 9);
    // 写了的才带出去：没读到就是不下判断。role 不是声明，是引擎推出来的生命周期字段：写了 dropped 的状态字段。
    CHECK(fields[0]["name"] == "state");
    CHECK(fields[0]["done"] == std::vector<std::string>{"closed"});
    CHECK(fields[0]["dropped"] == std::vector<std::string>{"voided"});
    CHECK(fields[0].count("trace") == 0);
    CHECK(fields[0]["role"] == "lifecycle");
    CHECK(fields[1].count("done") == 0);
    CHECK(fields[1].count("dropped") == 0);
    CHECK(fields[1].count("role") == 0);
    CHECK(fields[2]["trace"] == "related");
    CHECK(fields[2]["of"] == std::vector<std::string>{"x"});
    CHECK(fields[3].count("trace") == 0);
    // 空列表是声明：没有取值算做完。done 任何枚举字段都能写，各管各的进展；它不是生命周期字段。
    CHECK(fields[4]["done"] == std::vector<std::string>{});
    CHECK(fields[4]["done"].is_array());
    CHECK(fields[4].count("role") == 0);
    CHECK(fields[4].count("passed") == 0);
    // 写错的当作没写：接口上没有它，类型上的警告照常带出去。
    CHECK(fields[5].count("done") == 0);
    CHECK(fields[6].count("independent") == 0);
    CHECK(fields[7]["independent"] == nlohmann::json({{"by", "owner"}, {"from", "owner"}}));
    CHECK(fields[8].count("independent") == 0);
    REQUIRE(json[0]["issues"].size() == 2);
    CHECK(json[0]["issues"][0]["code"] == "TYPE_ENUM_DONE_INVALID");
    CHECK(json[0]["issues"][1]["code"] == "TYPE_FIELD_INDEPENDENT_INVALID");
    CHECK(json[0]["valid"] == true);
    server.raw().stop();
    serving.join();
}

TEST_CASE("the trace of a document carries the overlap of a group only where the field declares independence") {
    test::TempDir dir;
    dir.write("types/item.yaml", "fields:\n  title: { type: string, required: true }\n  author: { type: strings }\n");
    dir.write("types/review.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  reviewer: { type: strings }\n"
              "  reviewed: { type: refs, of: item, independent: { by: reviewer, from: author } }\n");
    dir.write("items/collection.yaml",
              "type: item\nidPrefix: I\nviews:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n"
              "    columns: [id, title]\n");
    dir.write("reviews/collection.yaml",
              "type: review\nidPrefix: R\nviews:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n"
              "    columns: [id, title]\n");
    dir.write("items/I-0001.md", "---\ntype: item\ntitle: I-0001\nauthor: alice\n---\n");
    dir.write("reviews/R-0001.md",
              "---\ntype: review\ntitle: R-0001\nreviewer: [alice]\nreviewed: [I-0001]\n---\n");
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result result;
    for (int i = 0; i < 100 && !result; ++i) {
        result = client.Get("/api/doc/trace?id=R-0001");
        if (!result) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(result);
    CHECK(result->status == 200);
    const nlohmann::json groups = nlohmann::json::parse(result->body)["groups"];
    REQUIRE(groups.size() == 2);
    CHECK(groups[0]["key"] == "up:reviewed");
    CHECK(groups[0]["overlap"] == 1);
    // 子项那一组没有字段，不判。
    CHECK(groups[1].count("overlap") == 0);
    server.raw().stop();
    serving.join();
}

TEST_CASE("query bodies intersect big id sets with conditions, paging and facets, and projection gives fields and edges") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    // T-0001 用 CRLF、带 BOM，priority 上面还压了一行注释：投影报出的行号要和真实文件对得上。
    dir.write("tasks/T-0001.md",
              "\xEF\xBB\xBF---\r\ntype: task\r\ntitle: 任务 T-0001\r\n# 优先级先顶着\r\npriority: high\r\n"
              "state: todo\r\ndepends:\r\n  - T-0002\r\n---\r\n正文");
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\npriority: medium\n"));
    // T-0003 的依赖指向不存在的编号：文档有一个警告，投影的边里不该有它。
    dir.write("tasks/T-0003.md", test::task("T-0003", "state: todo\npriority: low\ndepends: [T-9999]\n"));
    dir.write("tasks/T-0004.md", test::task("T-0004", "state: done\npriority: urgent\n"));
    dir.write("tasks/T-0005.md", test::task("T-0005", "priority: medium\n"));
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result ready;
    for (int i = 0; i < 100 && !ready; ++i) {
        ready = client.Get("/api/ping");
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ready);

    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    const auto post = [&](const char* path, const std::string& body) {
        return client.Post(path, body, "application/json");
    };

    SECTION("hasIssues arrives over get and over post") {
        // 只有 T-0003 有问题（一条警告）：错误和警告都算。
        const httplib::Result byGet = client.Get("/api/collection/docs?name=tasks&hasIssues=1");
        REQUIRE(byGet);
        CHECK(json(byGet)["total"] == 1);
        CHECK(json(byGet)["items"][0]["id"] == "T-0003");
        const httplib::Result facetsGet = client.Get("/api/collection/facets?name=tasks&hasIssues=1");
        REQUIRE(facetsGet);
        CHECK(json(facetsGet)["total"] == 1);
        // 值不是 1 就当没写。
        const httplib::Result off = client.Get("/api/collection/docs?name=tasks&hasIssues=0");
        REQUIRE(off);
        CHECK(json(off)["total"] == 5);

        // POST 体里是布尔：docs 和 facets 都按它过滤，非布尔是 BAD_REQUEST。
        const httplib::Result byPost = post("/api/query/docs", R"json({"collection":"tasks","hasIssues":true})json");
        REQUIRE(byPost);
        REQUIRE(byPost->status == 200);
        CHECK(json(byPost)["total"] == 1);
        CHECK(json(byPost)["items"][0]["id"] == "T-0003");
        const httplib::Result facetsPost =
            post("/api/query/facets", R"json({"collection":"tasks","hasIssues":true})json");
        REQUIRE(facetsPost);
        CHECK(facetsPost->status == 200);
        CHECK(json(facetsPost)["total"] == 1);
        const httplib::Result badFlag = post("/api/query/docs", R"json({"collection":"tasks","hasIssues":1})json");
        REQUIRE(badFlag);
        CHECK(badFlag->status == 400);
        CHECK(code(badFlag) == errors::kBadRequest);
    }

    SECTION("a big id set intersects conditions, sort and paging") {
        // 一千多个编号走请求体：大部分不存在，和条件的交集只剩三篇。
        nlohmann::json ids = nlohmann::json::array({"T-0001", "T-0003", "T-0004"});
        for (int i = 0; i < 1200; ++i) ids.push_back("T-9" + std::to_string(10000 + i));
        const nlohmann::json body = {
            {"collection", "tasks"},
            {"ids", ids},
            {"conditions", nlohmann::json::array({nlohmann::json{
                {"op", "in"}, {"field", "state"}, {"values", nlohmann::json::array({"todo", "done"})}}})},
            {"sort", nlohmann::json::array({"-priority"})},
            {"page", 1},
            {"pageSize", 2},
        };
        const httplib::Result docs = post("/api/query/docs", body.dump());
        REQUIRE(docs);
        REQUIRE(docs->status == 200);
        const nlohmann::json page = json(docs);
        // state 在 todo/done 里的剩三篇，按 priority 降序：urgent、high、low。第一页放前两篇。
        CHECK(page["total"] == 3);
        REQUIRE(page["items"].size() == 2);
        CHECK(page["items"][0]["id"] == "T-0004");
        CHECK(page["items"][1]["id"] == "T-0001");

        // 第二页只剩剩下的一篇。
        nlohmann::json nextPage = body;
        nextPage["page"] = 2;
        const httplib::Result page2 = post("/api/query/docs", nextPage.dump());
        REQUIRE(page2);
        CHECK(json(page2)["total"] == 3);
        REQUIRE(json(page2)["items"].size() == 1);
        CHECK(json(page2)["items"][0]["id"] == "T-0003");

        // 聚合也在同一个交集里算，不带分页。
        nlohmann::json facetsBody = body;
        facetsBody.erase("sort");
        facetsBody.erase("page");
        facetsBody.erase("pageSize");
        const httplib::Result facets = post("/api/query/facets", facetsBody.dump());
        REQUIRE(facets);
        CHECK(json(facets)["total"] == 3);
        // 先接住整份响应再找：从临时对象里取出的子项，语句一完就悬空。
        const nlohmann::json facetsJson = json(facets);
        const nlohmann::json state = [&] {
            for (const auto& entry : facetsJson["fields"]) {
                if (entry["field"] == "state") return entry;
            }
            return nlohmann::json();
        }();
        CHECK(state["values"][0] == nlohmann::json({{"value", "todo"}, {"count", 2}}));
        CHECK(state["values"][1] == nlohmann::json({{"value", "doing"}, {"count", 0}}));
        CHECK(state["values"][2] == nlohmann::json({{"value", "done"}, {"count", 1}}));
    }

    SECTION("an empty id set is an empty result, a missing one is not a filter") {
        const httplib::Result none = post("/api/query/docs", R"json({"collection":"tasks","ids":[]})json");
        REQUIRE(none);
        CHECK(json(none)["total"] == 0);
        CHECK(json(none)["items"].empty());
        const httplib::Result facetsNone = post("/api/query/facets", R"json({"collection":"tasks","ids":[]})json");
        REQUIRE(facetsNone);
        CHECK(json(facetsNone)["total"] == 0);

        const httplib::Result all = post("/api/query/docs", R"json({"collection":"tasks"})json");
        REQUIRE(all);
        CHECK(json(all)["total"] == 5);
        REQUIRE(json(all)["items"].size() == 5);
        CHECK(json(all)["items"][0]["id"] == "T-0001");
        const httplib::Result allFacets = post("/api/query/facets", R"json({"collection":"tasks"})json");
        REQUIRE(allFacets);
        CHECK(json(allFacets)["total"] == 5);
    }

    SECTION("broken requests are rejected") {
        // 带 Content-Type 的写请求必须是 JSON：三个 POST 都先过守卫。
        for (const char* path : {"/api/query/docs", "/api/query/facets", "/api/projection"}) {
            INFO(path);
            const httplib::Result wrongType = client.Post(path, "{}", "text/plain");
            REQUIRE(wrongType);
            CHECK(wrongType->status == 403);
            CHECK(code(wrongType) == errors::kRequestRejected);

            const httplib::Result broken = post(path, "{ not json");
            REQUIRE(broken);
            CHECK(broken->status == 400);
            CHECK(code(broken) == errors::kBadRequest);
        }

        // ids 键在就必须是字符串数组，写成 null 不能退化成“不过滤全集合”。
        for (const char* path : {"/api/query/docs", "/api/query/facets"}) {
            INFO(path);
            const httplib::Result nullIds = post(path, R"json({"collection":"tasks","ids":null})json");
            REQUIRE(nullIds);
            CHECK(nullIds->status == 400);
            CHECK(code(nullIds) == errors::kBadRequest);
            const httplib::Result scalarIds =
                post(path, R"json({"collection":"tasks","ids":"T-0001"})json");
            REQUIRE(scalarIds);
            CHECK(scalarIds->status == 400);
        }
        // projection 的 types 每个值也必须是字段名列表，null 不当空列表收。
        const httplib::Result nullFields =
            post("/api/projection", R"json({"types":{"task":null},"relations":[]})json");
        REQUIRE(nullFields);
        CHECK(nullFields->status == 400);
        CHECK(code(nullFields) == errors::kBadRequest);

        // op 只认那几种通用条件：按判断的条件由调用方先算成 ids。
        const httplib::Result badOp =
            post("/api/query/docs", R"json({"collection":"tasks","conditions":[{"op":"unreferenced","field":"task.depends"}]})json");
        REQUIRE(badOp);
        CHECK(badOp->status == 400);
        CHECK(code(badOp) == errors::kBadRequest);
    }

    SECTION("projection gives the requested fields, the real lines and the resolved edges") {
        const httplib::Result projected =
            post("/api/projection", R"json({"types":{"task":["state","priority"]},"relations":["task.depends"]})json");
        REQUIRE(projected);
        CHECK(projected->status == 200);
        const nlohmann::json projection = json(projected);
        REQUIRE(projection["docs"].size() == 5);
        // 顺序照集合、再照快照：五篇都在 tasks 里，按编号排。
        CHECK(projection["docs"][0]["id"] == "T-0001");
        CHECK(projection["docs"][0]["path"] == "tasks/T-0001.md");
        CHECK(projection["docs"][0]["type"] == "task");
        CHECK(projection["docs"][0]["collection"] == "tasks");
        CHECK(projection["docs"][0]["number"] == "T-0001");
        // 只含请求的字段；没写的给 null，键不省略。
        CHECK(projection["docs"][0]["fields"]["state"] == "todo");
        CHECK(projection["docs"][0]["fields"]["priority"] == "high");
        CHECK(projection["docs"][4]["id"] == "T-0005");
        CHECK(projection["docs"][4]["fields"].contains("state"));
        CHECK(projection["docs"][4]["fields"]["state"].is_null());
        CHECK(projection["docs"][4]["fields"]["priority"] == "medium");
        // T-0001 是 CRLF 加 BOM：state 在第 6 行、priority 在第 5 行（键上方还压着一行注释）。
        CHECK(projection["docs"][0]["fieldLines"]["state"] == 6);
        CHECK(projection["docs"][0]["fieldLines"]["priority"] == 5);
        CHECK(projection["docs"][0]["fieldLines"].size() == 2);
        // T-0002 是普通 LF 文件：state 在第 4 行、priority 在第 5 行。
        CHECK(projection["docs"][1]["fieldLines"]["state"] == 4);
        CHECK(projection["docs"][1]["fieldLines"]["priority"] == 5);
        // 没写的键没有行号这一项。
        CHECK_FALSE(projection["docs"][4]["fieldLines"].contains("state"));
        CHECK(projection["docs"][4]["fieldLines"]["priority"] == 4);

        // 只有解析成功的边：T-0001 的依赖算一条，T-0003 写的断链不进。
        REQUIRE(projection["relations"].size() == 1);
        CHECK(projection["relations"][0]["relation"] == "task.depends");
        CHECK(projection["relations"][0]["edges"] ==
              nlohmann::json::array({nlohmann::json::array({"T-0001", "T-0002"})}));

        // 同一关系名重复请求也只回一条。
        const httplib::Result dupRel = post(
            "/api/projection", R"json({"types":{"task":["state"]},"relations":["task.depends","task.depends"]})json");
        REQUIRE(dupRel);
        REQUIRE(dupRel->status == 200);
        CHECK(json(dupRel)["relations"].size() == 1);

        // 一个字段都不要的类型也列出它的文档：被指向的目标常常没有语义字段，到了没到和导出照样要数到它。
        const httplib::Result bare = post("/api/projection", R"json({"types":{"task":[]},"relations":[]})json");
        REQUIRE(bare);
        CHECK(bare->status == 200);
        CHECK(json(bare)["docs"].size() == 5);
        CHECK(json(bare)["docs"][0]["id"] == "T-0001");
        CHECK(json(bare)["docs"][0]["fields"] == nlohmann::json::object());
        CHECK(json(bare)["docs"][0]["fieldLines"] == nlohmann::json::object());

        // 类型不存在是 404。
        const httplib::Result noType =
            post("/api/projection", R"json({"types":{"nope":["state"]},"relations":[]})json");
        REQUIRE(noType);
        CHECK(noType->status == 404);
        CHECK(code(noType) == errors::kTypeNotFound);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("the list endpoints filter by an unreferenced relation and reject malformed ones") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done] }\n"
              "  depends: { type: refs, of: task }\n");
    dir.write("tasks/collection.yaml",
              "type: task\nidPrefix: T\nviews:\n  - view: table\n    id: list\n    name: List\n    columns: [id, title]\n");
    dir.write("tasks/T-0001.md", "---\ntype: task\ntitle: T-0001\nstate: todo\ndepends: [T-0002]\n---\n");
    dir.write("tasks/T-0002.md", "---\ntype: task\ntitle: T-0002\nstate: done\n---\n");
    dir.write("tasks/T-0003.md", "---\ntype: task\ntitle: T-0003\nstate: todo\n---\n");
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    const auto get = [&](const char* path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    httplib::Result ready;
    for (int i = 0; i < 100 && !ready; ++i) {
        ready = get("/api/ping");
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ready);

    // 只有 T-0002 被人指着。同一条关系写两次只算一个条件，值不看。
    for (const char* path : {"/api/collection/docs?name=tasks&unreferenced.task.depends=1",
                             "/api/collection/docs?name=tasks&unreferenced.task.depends=1&unreferenced.task.depends=0"}) {
        const httplib::Result docs = get(path);
        REQUIRE(docs);
        REQUIRE(docs->status == 200);
        const nlohmann::json body = json(docs);
        CHECK(body["total"] == 2);
        REQUIRE(body["items"].size() == 2);
        CHECK(body["items"][0]["id"] == "T-0001");
        CHECK(body["items"][1]["id"] == "T-0003");
    }
    const httplib::Result facets = get("/api/collection/facets?name=tasks&unreferenced.task.depends=1");
    REQUIRE(facets);
    CHECK(json(facets)["total"] == 2);

    // 写法、类型和字段不对都是 400：条件来自地址栏，是请求写错了。
    for (const char* path : {"/api/collection/docs?name=tasks&unreferenced.depends=1",
                             "/api/collection/docs?name=tasks&unreferenced.nope.depends=1",
                             "/api/collection/docs?name=tasks&unreferenced.task.title=1"}) {
        const httplib::Result bad = get(path);
        REQUIRE(bad);
        CHECK(bad->status == 400);
        CHECK(code(bad) == errors::kBadRequest);
    }
    // 旧的 uncovered 条件没有了：覆盖只剩 unreferenced 一个意思，带着旧参数的地址不再筛掉任何文档。
    const httplib::Result old = get("/api/collection/docs?name=tasks&uncovered.task.depends=1");
    REQUIRE(old);
    CHECK(old->status == 200);
    CHECK(json(old)["total"] == 3);
    server.raw().stop();
    serving.join();
}

TEST_CASE("the trace endpoints give the groups of one document and the whole of one relation") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("types/note.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  task: { type: ref, of: task, trace: derive }\n");
    const char* const views = "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n";
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: T\n") + views);
    dir.write("notes/collection.yaml", std::string("type: note\nidPrefix: N\n") + views);
    const auto task = [](const char* id, const char* fields) {
        return std::string("---\ntype: task\ntitle: ") + id + '\n' + fields + "---\n";
    };
    dir.write("tasks/T-0001.md", task("T-0001", "state: todo\ndepends: [T-0002]\n"));
    dir.write("tasks/T-0002.md", task("T-0002", "state: done\ndepends: [T-0001, T-0099]\n"));
    dir.write("tasks/T-0003.md", task("T-0003", "depends: [T-0001]\n"));
    dir.write("tasks/T-0004.md", task("T-0004", ""));
    dir.write("notes/N-0001.md", "---\ntype: note\ntitle: 备注\ntask: T-0001\n---\n");
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto get = [&](const char* path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };

    SECTION("one document: every group in one answer") {
        const httplib::Result trace = get("/api/doc/trace?id=T-0001");
        REQUIRE(trace);
        CHECK(trace->status == 200);
        const nlohmann::json groups = json(trace)["groups"];
        REQUIRE(groups.size() == 4);
        CHECK(groups[0]["key"] == "up:depends");
        CHECK(groups[0]["side"] == "upstream");
        CHECK(groups[0]["kind"] == "field");
        CHECK(groups[0]["holderType"] == "task");
        CHECK(groups[0]["field"] == "depends");
        CHECK(groups[0]["targetTypes"] == std::vector<std::string>{"task"});
        CHECK(groups[0]["collections"] == std::vector<std::string>{"tasks"});
        CHECK(groups[0]["inbound"] == nlohmann::json::array());
        CHECK(groups[0]["ids"] == std::vector<std::string>{"T-0002"});
        CHECK(groups[0]["total"] == 1);
        // 组里没有作废的：全部都作数。
        CHECK(groups[0]["nonDropped"] == 1);
        // 行是紧凑的，不带字段、问题、rev 和路径。
        REQUIRE(groups[0]["items"].size() == 1);
        CHECK(groups[0]["items"][0]["id"] == "T-0002");
        CHECK(groups[0]["items"][0]["title"] == "T-0002");
        CHECK(groups[0]["items"][0]["lifecycle"] == "done");
        CHECK(groups[0]["items"][0]["dropped"] == false);
        // 指向不存在的编号只是警告。
        CHECK(groups[0]["items"][0]["hasErrors"] == false);
        CHECK(groups[0]["items"][0]["expandable"] == true);
        CHECK(groups[0]["items"][0].size() == 12);
        const nlohmann::json distribution = {
            {"field", "state"},
            {"values", {{{"value", "todo"}, {"count", 0}}, {{"value", "done"}, {"count", 1}}}},
            {"unset", 0},
        };
        CHECK(groups[0]["lifecycleDistribution"] == distribution);
        // 组上的几样判断由引擎算好，界面只读：依赖里那一篇做完了，不阻塞；进展一份；不在未覆盖之列，也不是无来源。
        CHECK(groups[0]["progress"] == nlohmann::json({{{"field", "state"}, {"done", 1}, {"total", 1}}}));
        CHECK(groups[0]["blocked"] == 0);
        CHECK(groups[0]["uncovered"] == false);
        CHECK(groups[0]["unsourced"] == false);
        CHECK(groups[0].count("pending") == 0);
        // 结论字段、合格持有方数和结论分布都没有了。
        CHECK(groups[0]["items"][0].count("verdict") == 0);
        CHECK(groups[0].count("verdictDistribution") == 0);
        CHECK(groups[0].count("qualified") == 0);
        CHECK(groups[0]["missing"] == nlohmann::json::array());
        // 这一篇在环上：环从它起。
        const nlohmann::json cycle = {{"members", {"T-0001", "T-0002"}}, {"path", {"T-0001", "T-0002", "T-0001"}}};
        CHECK(groups[0]["cycle"] == cycle);

        CHECK(groups[1]["key"] == "down:notes:task");
        CHECK(groups[1]["side"] == "downstream");
        CHECK(groups[1]["targetTypes"] == std::vector<std::string>{"note"});
        CHECK(groups[1]["ids"].is_null());
        CHECK(groups[1]["inbound"] == nlohmann::json::array({{{"collection", "notes"}, {"type", "note"}, {"field", "task"}}}));
        CHECK(groups[1]["items"][0]["id"] == "N-0001");
        CHECK(groups[1]["lifecycleDistribution"].is_null());
        // notes.task 是 derive，有一篇备注指着它：不是未覆盖。
        CHECK(groups[1]["uncovered"] == false);
        // 不在环上的组没有这一项。
        CHECK(groups[1].count("cycle") == 0);
        CHECK(groups[2]["key"] == "down:tasks:depends");
        // T-0002 和 T-0003 都依赖 T-0001。
        CHECK(groups[2]["total"] == 2);
        CHECK(groups[2]["items"][0]["id"] == "T-0002");
        CHECK(groups[3]["key"] == "down:@children");
        CHECK(groups[3]["kind"] == "children");
        CHECK(groups[3]["total"] == 0);
        CHECK(groups[3]["nonDropped"] == 0);
        CHECK(groups[3]["items"] == nlohmann::json::array());

        // 找不到的编号在 missing 里，不占篇数。
        const nlohmann::json broken = json(get("/api/doc/trace?id=T-0002"))["groups"][0];
        CHECK(broken["total"] == 1);
        CHECK(broken["missing"] == std::vector<std::string>{"T-0099"});

        CHECK(get("/api/doc/trace")->status == 400);
        CHECK(code(get("/api/doc/trace")) == errors::kBadRequest);
        CHECK(get("/api/doc/trace?id=T-0099")->status == 404);
        CHECK(code(get("/api/doc/trace?id=T-0099")) == errors::kDocNotFound);
        CHECK(get("/api/doc/trace?id=T-0001&pageSize=0")->status == 400);
        CHECK(get("/api/doc/trace?id=T-0001&pageSize=501")->status == 400);
        CHECK(get("/api/doc/trace?id=T-0001&pageSize=x")->status == 400);
        CHECK(get("/api/doc/trace?id=T-0001&groupBy=nope")->status == 400);
        CHECK(code(get("/api/doc/trace?id=T-0001&groupBy=nope")) == errors::kBadRequest);
        CHECK(get("/api/doc/trace?id=T-0001&groupBy=%ff")->status == 400);
    }

    SECTION("many documents: the groups of each, without the rows") {
        const httplib::Result batch = get("/api/doc/traces?id=T-0001&id=T-0099&id=T-0002");
        REQUIRE(batch);
        CHECK(batch->status == 200);
        const nlohmann::json body = json(batch);
        REQUIRE(body.size() == 1);
        const nlohmann::json items = body["items"];
        // 顺序照请求，找不到的编号不在里面。
        REQUIRE(items.size() == 2);
        CHECK(items[0]["id"] == "T-0001");
        CHECK(items[1]["id"] == "T-0002");
        CHECK(items[0].size() == 2);
        // 每个节点的组同一篇的追溯：组头、篇数、分布和找不到的编号都在，只是没有行。
        const nlohmann::json groups = items[0]["groups"];
        REQUIRE(groups.size() == 4);
        CHECK(groups[0]["key"] == "up:depends");
        CHECK(groups[0]["total"] == 1);
        CHECK(groups[0]["items"] == nlohmann::json::array());
        // 找不到的编号照旧列出来。
        CHECK(items[1]["groups"][0]["missing"] == std::vector<std::string>{"T-0099"});
        const nlohmann::json alone = json(get("/api/doc/trace?id=T-0001"))["groups"];
        for (std::size_t at = 0; at < groups.size(); ++at) {
            nlohmann::json bare = alone[at];
            bare["items"] = nlohmann::json::array();
            CHECK(groups[at] == bare);
        }
        // 在环上的：环挂在组上，从这一篇起。
        CHECK(items[0]["groups"][0]["cycle"]["members"] == std::vector<std::string>{"T-0001", "T-0002"});
        CHECK(items[1]["groups"][0]["cycle"]["members"] == std::vector<std::string>{"T-0002", "T-0001"});
    }

    SECTION("groups one per relation") {
        // 这里的类型都只有一个集合：组数不变，键里换成持有方的类型，入向的各项都列出来。
        const httplib::Result whole = get("/api/doc/trace?id=T-0001&groupBy=relation");
        REQUIRE(whole);
        CHECK(whole->status == 200);
        const nlohmann::json groups = json(whole)["groups"];
        REQUIRE(groups.size() == 4);
        CHECK(groups[1]["key"] == "down:note:task");
        CHECK(groups[2]["key"] == "down:task:depends");
        CHECK(groups[2]["inbound"][0]["collection"] == "tasks");
        // 行、篇数、分布和按集合分的一样。
        const nlohmann::json split = json(get("/api/doc/trace?id=T-0001"))["groups"];
        CHECK(groups[2]["items"] == split[2]["items"]);
        CHECK(groups[2]["lifecycleDistribution"] == split[2]["lifecycleDistribution"]);
        CHECK(groups[2]["progress"] == split[2]["progress"]);
        CHECK(json(get("/api/doc/trace?id=T-0001&groupBy=collection"))["groups"] == split);

        const httplib::Result batch = get("/api/doc/traces?id=T-0001&groupBy=relation");
        REQUIRE(batch);
        const nlohmann::json heads = json(batch)["items"][0]["groups"];
        REQUIRE(heads.size() == groups.size());
        for (std::size_t at = 0; at < heads.size(); ++at) {
            nlohmann::json bare = groups[at];
            bare["items"] = nlohmann::json::array();
            CHECK(heads[at] == bare);
        }
    }

    SECTION("a batch of traces needs at least one id and at most a page of them") {
        CHECK(get("/api/doc/traces")->status == 400);
        CHECK(code(get("/api/doc/traces")) == errors::kBadRequest);
        std::string many = "/api/doc/traces?";
        // 值要各不相同：HTTP 库把一模一样的“键=值”并成一个参数。
        for (int at = 0; at < 501; ++at) many += "id=T-" + std::to_string(at) + '&';
        CHECK(get(many.c_str())->status == 400);
        CHECK(code(get(many.c_str())) == errors::kBadRequest);
        CHECK(get("/api/doc/traces?id=T-0001&groupBy=%ff")->status == 400);
    }

    SECTION("one relation: who points at whom") {
        const httplib::Result relation = get("/api/trace?relation=task.depends&by=state");
        REQUIRE(relation);
        CHECK(relation->status == 200);
        const nlohmann::json whole = json(relation);
        CHECK(whole["relation"] == nlohmann::json({
                                     {"type", "task"},
                                     {"field", "depends"},
                                     {"list", true},
                                     {"targetTypes", nlohmann::json::array({"task"})},
                                     {"trace", "depends"},
                                 }));
        REQUIRE(whole["groups"].size() == 2);
        CHECK(whole["groups"][0]["id"] == "T-0001");
        // T-0002 和 T-0003 都依赖 T-0001；前者做完了，后者没有状态。
        CHECK(whole["groups"][0]["total"] == 2);
        CHECK(whole["groups"][0]["holders"] == std::vector<std::string>{"T-0002", "T-0003"});
        CHECK(whole["groups"][0]["distribution"] ==
              nlohmann::json({{"field", "state"},
                              {"values", {{{"value", "todo"}, {"count", 0}}, {{"value", "done"}, {"count", 1}}}},
                              {"unset", 1}}));
        CHECK(whole["groups"][1]["id"] == "T-0002");
        CHECK(whole["groups"][1]["holders"] == std::vector<std::string>{"T-0001"});
        CHECK(whole["unset"] == std::vector<std::string>{"T-0004"});
        // 没有任何文档指向的：T-0003 和 T-0004 没有人依赖。只有 unreferenced 一个键，没有旧的 uncovered。
        // 缺的键要用 count 问：这份 nlohmann 对常量对象取不存在的键是断言加越界读，发布构建里断言被裁掉，
        // 会碰巧读出“是 null”。
        CHECK(whole.count("uncovered") == 0);
        CHECK(whole["unreferenced"] == std::vector<std::string>{"T-0003", "T-0004"});
        CHECK(whole["missing"] ==
              nlohmann::json::array({{{"id", "T-0002"}, {"ref", "T-0099"}, {"reason", "notFound"}, {"target", ""}}}));
        CHECK(whole["cycles"] == nlohmann::json::array());

        // 不要 by 就没有分布；要环才给环。
        const httplib::Result plain = get("/api/trace?relation=task.depends");
        REQUIRE(plain);
        CHECK(json(plain)["groups"][0].count("distribution") == 0);
        const httplib::Result withCycles = get("/api/trace?relation=task.depends&cycles=1");
        REQUIRE(withCycles);
        CHECK(json(withCycles)["cycles"] == nlohmann::json::array({{{"members", {"T-0001", "T-0002"}},
                                                                    {"path", {"T-0001", "T-0002", "T-0001"}}}}));

        // 不是 depends 的关系上要环不给，也不报错；没写 trace 的关系没有 trace。
        const httplib::Result derive = get("/api/trace?relation=note.task&cycles=1");
        REQUIRE(derive);
        CHECK(derive->status == 200);
        CHECK(json(derive)["cycles"] == nlohmann::json::array());
        CHECK(json(derive)["relation"]["list"] == false);
        CHECK(json(derive)["relation"]["trace"] == "derive");
        CHECK(json(derive)["relation"]["targetTypes"] == std::vector<std::string>{"task"});
        CHECK(json(derive)["groups"][0]["holders"] == std::vector<std::string>{"N-0001"});

        CHECK(get("/api/trace")->status == 400);
        CHECK(code(get("/api/trace")) == errors::kBadRequest);
        CHECK(get("/api/trace?relation=task")->status == 400);
        CHECK(get("/api/trace?relation=.depends")->status == 400);
        CHECK(get("/api/trace?relation=task.")->status == 400);
        CHECK(get("/api/trace?relation=nope.depends")->status == 404);
        CHECK(code(get("/api/trace?relation=nope.depends")) == errors::kTypeNotFound);
        CHECK(get("/api/trace?relation=task.title")->status == 400);
        CHECK(get("/api/trace?relation=task.nope")->status == 400);
        CHECK(code(get("/api/trace?relation=task.nope")) == errors::kBadRequest);
        CHECK(get("/api/trace?relation=task.depends&by=title")->status == 400);
        CHECK(get("/api/trace?relation=task.depends&by=nope")->status == 400);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("body links are one relation over http, missing alone on request, and backlinks list their sources") {
    test::TempDir dir;
    // semantics 和 trace 是引擎不解释的键：要原样到前端，各带自己所在的行。
    dir.write("types/task.yaml",
              "semantics: trace/v1\n"
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n");
    dir.write("tasks/collection.yaml", "type: task\nidPrefix: T\n");
    dir.write("notes/collection.yaml", "type: note\nidPrefix: N\n");
    const auto task = [](const char* id, const char* fields, const char* body) {
        return std::string("---\ntype: task\ntitle: ") + id + '\n' + fields + "---\n" + body + "\n";
    };
    dir.write("tasks/T-0001.md", task("T-0001", "state: todo\ndepends: [T-0099]\n", "见 [备注](N-0001.md) 和 [没有的](T-0099.md)。"));
    dir.write("notes/N-0001.md", "---\ntype: note\ntitle: N-0001\n---\n提到 [任务](T-0001.md)。\n");
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto get = [&](const std::string& path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    const auto groupOf = [](const nlohmann::json& groups, const char* key) {
        for (const auto& group : groups) {
            if (group["key"] == key) return group;
        }
        return nlohmann::json();
    };

    SECTION("the whole relation is grouped by the linked document and judges nothing") {
        const httplib::Result whole = get("/api/trace?relation=note.@links");
        REQUIRE(whole);
        CHECK(whole->status == 200);
        const nlohmann::json body = json(whole);
        CHECK(body["relation"] == nlohmann::json({{"type", "note"}, {"field", "@links"}, {"list", true},
                                                   {"targetTypes", nlohmann::json::array()}}));
        REQUIRE(body["groups"].size() == 1);
        CHECK(body["groups"][0]["id"] == "T-0001");
        CHECK(body["groups"][0]["holders"] == nlohmann::json::array({"N-0001"}));
        CHECK(body["missing"] == nlohmann::json::array());
        CHECK(body["unreferenced"] == nlohmann::json::array());
        CHECK(body["unset"] == nlohmann::json::array());
        CHECK(body["cycles"] == nlohmann::json::array());
        // 没有这一项就是不下判断：键不出现。
        CHECK_FALSE(body.contains("unmet"));
        CHECK_FALSE(body.contains("unreached"));
        // 来源类型没有枚举字段：by 写什么都不行。
        CHECK(get("/api/trace?relation=note.@links&by=state")->status == 400);
    }

    SECTION("missing only: no groups, on the links relation and on a field relation alike") {
        const httplib::Result links = get("/api/trace?relation=task.@links&missingOnly=1");
        REQUIRE(links);
        CHECK(links->status == 200);
        const nlohmann::json body = json(links);
        CHECK(body["groups"] == nlohmann::json::array());
        REQUIRE(body["missing"].size() == 1);
        CHECK(body["missing"][0] == nlohmann::json({{"id", "T-0001"}, {"ref", "T-0099.md"},
                                                     {"reason", "notFound"}, {"target", ""}}));

        const httplib::Result field = get("/api/trace?relation=task.depends&missingOnly=1&by=state");
        REQUIRE(field);
        const nlohmann::json depedency = json(field);
        CHECK(depedency["groups"] == nlohmann::json::array());
        REQUIRE(depedency["missing"].size() == 1);
        CHECK(depedency["missing"][0]["ref"] == "T-0099");
        // 不带 missingOnly 的同一个请求照常给组。
        CHECK(json(get("/api/trace?relation=note.@links"))["groups"].size() == 1);
    }

    SECTION("the trace of a document carries the groups with kind links") {
        const nlohmann::json from = json(get("/api/doc/trace?id=T-0001&pageSize=50"));
        const nlohmann::json up = groupOf(from["groups"], "up:@links");
        REQUIRE_FALSE(up.is_null());
        CHECK(up["kind"] == "links");
        CHECK(up["side"] == "upstream");
        CHECK(up["holderType"] == "task");
        CHECK(up["field"] == "");
        CHECK(up["ids"].is_null());
        CHECK(up["lifecycleDistribution"].is_null());
        CHECK(up["targetTypes"] == nlohmann::json::array({"note"}));
        REQUIRE(up["items"].size() == 1);
        CHECK(up["items"][0]["id"] == "N-0001");
        CHECK(up["missing"] == nlohmann::json::array({"T-0099.md"}));
        CHECK(up["missingInfo"][0] == nlohmann::json({{"ref", "T-0099.md"}, {"reason", "notFound"}, {"target", ""}}));
        // 备注从正文链到它：下游那一组列的是备注。
        const nlohmann::json mine = groupOf(from["groups"], "down:@links");
        REQUIRE_FALSE(mine.is_null());
        REQUIRE(mine["items"].size() == 1);
        CHECK(mine["items"][0]["id"] == "N-0001");

        const nlohmann::json to = json(get("/api/doc/trace?id=N-0001&pageSize=50"));
        const nlohmann::json down = groupOf(to["groups"], "down:@links");
        REQUIRE_FALSE(down.is_null());
        CHECK(down["kind"] == "links");
        CHECK(down["side"] == "downstream");
        CHECK(down["holderType"] == "");
        REQUIRE(down["items"].size() == 1);
        CHECK(down["items"][0]["id"] == "T-0001");
    }

    SECTION("backlinks list the documents whose body links here") {
        const httplib::Result sources = get("/api/doc/backlinks?id=T-0001");
        REQUIRE(sources);
        CHECK(sources->status == 200);
        const nlohmann::json body = json(sources);
        REQUIRE(body.size() == 1);
        CHECK(body[0]["id"] == "N-0001");
        CHECK(body[0]["type"] == "note");
        // 形状和列表里的摘要一样，带字段。
        CHECK(body[0]["fields"]["title"] == "N-0001");

        const httplib::Result other = get("/api/doc/backlinks?id=N-0001");
        REQUIRE(other);
        const nlohmann::json otherBody = json(other);
        REQUIRE(otherBody.size() == 1);
        CHECK(otherBody[0]["id"] == "T-0001");

        // 保存正文把 N-0001 里的链接去掉：换入快照后不重扫看不到来源，强制重扫复用缓存条目也不会丢这个变化。
        const nlohmann::json note = json(get("/api/doc?id=N-0001"));
        const nlohmann::json patch = {{"rev", note["rev"]}, {"body", "不再链任何任务。\n"}};
        const httplib::Result patched = client.Patch("/api/doc?id=N-0001", patch.dump(), "application/json");
        REQUIRE(patched);
        REQUIRE(patched->status == 200);
        CHECK(json(get("/api/doc/backlinks?id=T-0001")).empty());
        CHECK(json(get("/api/doc/backlinks?id=T-0001&refresh=1")).empty());

        // 在外部直接改盘：backlinks 的 refresh=1 要真的重扫才看得到；再重扫一次也还在。
        dir.write("notes/N-0001.md", "---\ntype: note\ntitle: N-0001\n---\n又链回 [任务](T-0001.md) 了。\n");
        const httplib::Result refreshed = get("/api/doc/backlinks?id=T-0001&refresh=1");
        REQUIRE(refreshed);
        REQUIRE(json(refreshed).size() == 1);
        CHECK(json(refreshed)[0]["id"] == "N-0001");
        const httplib::Result again = get("/api/doc/backlinks?id=T-0001&refresh=1");
        REQUIRE(again);
        CHECK(json(again).size() == 1);

        const httplib::Result missing = get("/api/doc/backlinks?id=T-9999");
        REQUIRE(missing);
        CHECK(missing->status == 404);
        CHECK(code(missing) == errors::kDocNotFound);
    }

    SECTION("types carry the keys the engine does not interpret, each with its line") {
        const httplib::Result types = get("/api/types?refresh=1");
        REQUIRE(types);
        const nlohmann::json body = json(types);
        REQUIRE(body.size() == 2);
        const auto byName = [](const nlohmann::json& items, const char* name) {
            for (const auto& item : items) {
                if (item["name"] == name) return item;
            }
            return nlohmann::json();
        };
        const nlohmann::json taskType = byName(body, "task");
        REQUIRE_FALSE(taskType.is_null());
        CHECK(taskType["extensions"] == nlohmann::json({{"semantics", "trace/v1"}}));
        CHECK(taskType["extensionLines"] == nlohmann::json({{"semantics", 1}}));
        // 一个扩展键都没写的类型：两张表是空对象，不是 null。
        const nlohmann::json noteType = byName(body, "note");
        CHECK(noteType["extensions"] == nlohmann::json::object());
        CHECK(noteType["extensionLines"] == nlohmann::json::object());
        const nlohmann::json titleField = byName(taskType["fields"], "title");
        CHECK(titleField["symmetric"] == false);
        CHECK(titleField["extensions"] == nlohmann::json::object());
        CHECK(titleField["extensionLines"] == nlohmann::json::object());
        // 引擎解释的 of 不进 extensions；行号是文件里的行。
        const nlohmann::json dependsField = byName(taskType["fields"], "depends");
        CHECK(dependsField["symmetric"] == false);
        CHECK(dependsField["extensions"] == nlohmann::json({{"trace", "depends"}}));
        CHECK(dependsField["extensionLines"] == nlohmann::json({{"trace", 5}}));
        const nlohmann::json stateField = byName(taskType["fields"], "state");
        CHECK(stateField["extensions"] == nlohmann::json({{"done", nlohmann::json::array({"done"})}}));
        CHECK(stateField["extensionLines"] == nlohmann::json({{"done", 4}}));
        // 过渡期原来规范化输出的键照旧在。
        CHECK(dependsField["trace"] == "depends");
        CHECK(dependsField["of"] == nlohmann::json::array({"task"}));
        CHECK(stateField["done"] == nlohmann::json::array({"done"}));
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("trace rows come by id, and the folder hierarchy is one relation") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  priority: { type: enum, values: [low, high] }\n");
    dir.write("tasks/collection.yaml",
              std::string("type: task\nidPrefix: T\n") +
                  "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n");
    const auto task = [](const char* id, const char* fields) {
        return std::string("---\ntype: task\ntitle: ") + id + '\n' + fields + "---\n";
    };
    dir.write("tasks/T-0001.md", task("T-0001", "state: done\npriority: high\n"));
    dir.write("tasks/T-0001/T-0002.md", task("T-0002", "state: todo\n"));
    // 以一个不存在的编号命名的文件夹：里面的文档缺上级。
    dir.write("tasks/T-0042/T-0003.md", task("T-0003", ""));
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto get = [&](const std::string& path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };

    SECTION("rows by id: in the order asked, ids that are not there left out") {
        const httplib::Result rows = get("/api/trace/rows?id=T-0003&id=T-0099&id=T-0001");
        REQUIRE(rows);
        CHECK(rows->status == 200);
        const nlohmann::json body = json(rows);
        REQUIRE(body.size() == 1);
        REQUIRE(body["items"].size() == 2);
        CHECK(body["items"][0]["id"] == "T-0003");
        CHECK(body["items"][0]["folder"] == "T-0042");
        CHECK(body["items"][0]["lifecycle"] == "");
        CHECK(body["items"][1]["id"] == "T-0001");
        CHECK(body["items"][1]["title"] == "T-0001");
        CHECK(body["items"][1]["folder"] == "");
        CHECK(body["items"][1]["lifecycle"] == "done");
        // 行是紧凑的，和单篇追溯里的行一样是这十项。
        CHECK(body["items"][1].size() == 12);

        // by 显式指定另一个枚举字段时，它的取值放在 value 里；类型里没有这个字段、或者它不是枚举字段时不带 value，不报错。
        const nlohmann::json byPriority = json(get("/api/trace/rows?id=T-0001&id=T-0002&by=priority"));
        REQUIRE(byPriority["items"].size() == 2);
        CHECK(byPriority["items"][0]["value"] == "high");
        CHECK(byPriority["items"][1]["value"] == "");
        CHECK_FALSE(json(get("/api/trace/rows?id=T-0001&by=title"))["items"][0].contains("value"));
        CHECK(get("/api/trace/rows?id=T-0001&by=%ff")->status == 400);

        CHECK(get("/api/trace/rows")->status == 400);
        CHECK(code(get("/api/trace/rows")) == errors::kBadRequest);
        CHECK(get("/api/trace/rows?id=")->status == 400);
        std::string many = "/api/trace/rows?";
        for (int i = 0; i < 501; ++i) many += "id=T-" + std::to_string(i) + '&';
        CHECK(get(many)->status == 400);
        CHECK(code(get(many)) == errors::kBadRequest);
    }

    SECTION("the folder hierarchy: parents with their children, missing parents in missing") {
        const httplib::Result relation = get("/api/trace?relation=task.@children&by=state");
        REQUIRE(relation);
        CHECK(relation->status == 200);
        const nlohmann::json whole = json(relation);
        CHECK(whole["relation"] == nlohmann::json({
                                     {"type", "task"},
                                     {"field", "@children"},
                                     {"list", true},
                                     {"targetTypes", nlohmann::json::array({"task"})},
                                 }));
        CHECK(whole["relation"].count("trace") == 0);
        REQUIRE(whole["groups"].size() == 1);
        CHECK(whole["groups"][0]["id"] == "T-0001");
        CHECK(whole["groups"][0]["total"] == 1);
        CHECK(whole["groups"][0]["holders"] == std::vector<std::string>{"T-0002"});
        CHECK(whole["groups"][0]["distribution"] ==
              nlohmann::json({{"field", "state"},
                              {"values", {{{"value", "todo"}, {"count", 1}}, {{"value", "done"}, {"count", 0}}}},
                              {"unset", 0}}));
        CHECK(whole["unset"] == nlohmann::json::array());
        // 层级不下判断：没有被指向的。
        CHECK(whole["unreferenced"] == nlohmann::json::array());
        CHECK(whole["missing"] ==
            nlohmann::json::array({{{"id", "T-0003"}, {"ref", "T-0042"}, {"reason", "notFound"}, {"target", ""}}}));
        CHECK(whole["cycles"] == nlohmann::json::array());

        // 要环不给也不报错；写错的照旧是那两种错。
        CHECK(get("/api/trace?relation=task.@children&cycles=1")->status == 200);
        CHECK(get("/api/trace?relation=nope.@children")->status == 404);
        CHECK(code(get("/api/trace?relation=nope.@children")) == errors::kTypeNotFound);
        CHECK(get("/api/trace?relation=task.@children&by=title")->status == 400);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("the presentation manifest is an empty array when no plugin is installed") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    Library library(dir.path);
    PluginSet plugins;
    plugins.warnings.push_back("presentation 'notes' was skipped: no web/ directory");

    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result result;
    for (int i = 0; i < 100 && !result; ++i) {
        result = client.Get("/api/presentations");
        if (!result) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(result);
    CHECK(result->status == 200);
    const nlohmann::json json = nlohmann::json::parse(result->body);
    CHECK(json["presentations"].is_array());
    CHECK(json["presentations"].empty());
    REQUIRE(json["warnings"].size() == 1);
    CHECK(json["warnings"][0] == "presentation 'notes' was skipped: no web/ directory");

    server.raw().stop();
    serving.join();
}

TEST_CASE("a port that is already taken cannot be bound again, and the next port still can") {
    test::TempDir first;
    test::makeTaskLibrary(first);
    test::TempDir second;
    test::makeTaskLibrary(second);
    Library firstLibrary(first.path);
    Library secondLibrary(second.path);
    HttpServer a(firstLibrary, PluginSet{});
    HttpServer b(secondLibrary, PluginSet{});

    const int port = a.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    // HTTP 库默认让地址可重用，在 Windows 上第二个进程照样绑得上，“端口被占用”就探测不出来。
    CHECK_FALSE(b.bindPort(port));

    // 默认端口被占用时要能接着试下一个。HTTP 库的服务对象绑定失败一次就不再接受绑定，所以要能重建。
    const int next = port + 1;
    REQUIRE(b.bindPort(next));
    b.setPort(next);
    std::thread serving([&b] { b.raw().listen_after_bind(); });

    // 重建之后路由都还在：照常应答。
    httplib::Client client("127.0.0.1", next);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    httplib::Result ping;
    for (int i = 0; i < 100 && !(ping && ping->status == 200); ++i) {
        ping = client.Get("/api/ping");
        if (!(ping && ping->status == 200)) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ping);
    CHECK(ping->status == 200);
    CHECK(nlohmann::json::parse(ping->body)["api"] == kApiVersion);

    b.raw().stop();
    serving.join();
}

TEST_CASE("the api takes and gives a strings field as an array and filters it by any of its values") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  assignee: { type: strings }\n"
              "  estimate: { type: number }\n"
              "  flagged: { type: boolean }\n");
    dir.write("tasks/T-0001.md", test::task("T-0001", "assignee: [alice, bob]\n", ""));
    makePlugin(dir, "tracker", kTrackerManifest);
    Library library(dir.path);
    std::vector<std::string> errors;
    HttpServer server(library, loadPlugins(dir.path / "plugins", errors));
    REQUIRE(errors.empty());
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };

    const httplib::Result types = client.Get("/api/types?lang=en");
    REQUIRE(types);
    CHECK(json(types)[0]["fields"][1]["name"] == "assignee");
    CHECK(json(types)[0]["fields"][1]["type"] == "strings");

    // 新建：数组照原样写进文件。
    const nlohmann::json body = {{"fields", {{"title", "新任务"}, {"assignee", {"carol", "dave"}}}}};
    const httplib::Result created = client.Post("/api/collection/docs?name=tasks", body.dump(), "application/json");
    REQUIRE(created);
    CHECK(created->status == 201);
    CHECK(json(created)["fields"]["assignee"] == std::vector<std::string>{"carol", "dave"});
    CHECK(dir.read("tasks/T-0002.md") == "---\ntype: task\ntitle: 新任务\nassignee: [carol, dave]\n---\n");

    // 数组里混了不是字符串的项，是请求写错了。
    const httplib::Result mixed = client.Post(
        "/api/collection/docs?name=tasks", R"({"fields":{"title":"x","assignee":["carol",3]}})", "application/json");
    REQUIRE(mixed);
    CHECK(mixed->status == 400);
    CHECK(code(mixed) == errors::kBadRequest);

    // 读：给前端的始终是数组。
    const httplib::Result doc = client.Get("/api/doc?id=T-0001");
    REQUIRE(doc);
    CHECK(json(doc)["fields"]["assignee"] == std::vector<std::string>{"alice", "bob"});

    // 写：JSON 的数字和布尔经 FieldValue 落盘，再按字段类型读回来。
    const nlohmann::json typed = {
        {"fields", {{"title", "数字和布尔"}, {"assignee", {"erin"}}, {"estimate", 3.5}, {"flagged", true}}}};
    const httplib::Result saved = client.Post("/api/collection/docs?name=tasks", typed.dump(), "application/json");
    REQUIRE(saved);
    CHECK(saved->status == 201);
    CHECK(json(saved)["fields"]["estimate"] == 3.5);
    CHECK(json(saved)["fields"]["flagged"] == true);
    const httplib::Result reread = client.Get(std::string("/api/doc?id=") + json(saved)["id"].get<std::string>());
    REQUIRE(reread);
    CHECK(json(reread)["fields"]["estimate"] == 3.5);
    CHECK(json(reread)["fields"]["flagged"] == true);

    // “其中之一”命中任意一个人；“含有”要求都在；列表字段不能排序。
    const httplib::Result any = client.Get("/api/collection/docs?name=tasks&in.assignee=bob");
    REQUIRE(any);
    CHECK(json(any)["total"] == 1);
    CHECK(json(any)["items"][0]["id"] == "T-0001");
    const httplib::Result either = client.Get("/api/collection/docs?name=tasks&in.assignee=carol&in.assignee=bob");
    REQUIRE(either);
    CHECK(json(either)["total"] == 2);
    const httplib::Result both = client.Get("/api/collection/docs?name=tasks&has.assignee=alice&has.assignee=bob");
    REQUIRE(both);
    CHECK(json(both)["total"] == 1);
    const httplib::Result sorted = client.Get("/api/collection/docs?name=tasks&sort=assignee");
    REQUIRE(sorted);
    CHECK(sorted->status == 400);

    // 聚合按人计数。
    const httplib::Result facets = client.Get("/api/collection/facets?name=tasks");
    REQUIRE(facets);
    REQUIRE(json(facets)["fields"].size() == 1);
    CHECK(json(facets)["fields"][0]["field"] == "assignee");
    CHECK(json(facets)["fields"][0]["values"][0]["value"] == "alice");
    CHECK(json(facets)["fields"][0]["values"][0]["count"] == 1);
    CHECK(json(facets)["fields"][0]["values"][2]["value"] == "carol");
    CHECK(json(facets)["fields"][0]["unset"] == 0);

    // 改：去掉一个人。
    const nlohmann::json patch = {{"rev", json(doc)["rev"]}, {"fields", {{"assignee", {"alice"}}}}};
    const httplib::Result patched = client.Patch("/api/doc?id=T-0001", patch.dump(), "application/json");
    REQUIRE(patched);
    CHECK(patched->status == 200);
    CHECK(json(patched)["fields"]["assignee"] == std::vector<std::string>{"alice"});
    CHECK(dir.read("tasks/T-0001.md") == "---\ntype: task\ntitle: 任务 T-0001\nassignee: [alice]\n---\n");

    server.raw().stop();
    serving.join();
}

TEST_CASE("every error code maps to the status the design table gives it") {
    struct Row {
        std::string_view code;
        int status;
    };
    const Row rows[] = {
        {errors::kBadRequest, 400},
        {errors::kPathInvalid, 400},
        {errors::kRequestRejected, 403},
        {errors::kNotFound, 404},
        {errors::kTypeNotFound, 404},
        {errors::kCollectionNotFound, 404},
        {errors::kDocNotFound, 404},
        {errors::kConfigInvalid, 409},
        {errors::kCollectionPrefixTaken, 409},
        {errors::kDocNotEditable, 409},
        {errors::kRevConflict, 409},
        {errors::kPayloadTooLarge, 413},
        {errors::kFileTypeNotAllowed, 415},
        {errors::kDocInvalid, 422},
        {errors::kEncodingError, 422},
        {errors::kRenderError, 422},
        {errors::kWriteFailed, 500},
        {errors::kInternal, 500},
    };
    for (const Row& row : rows) {
        INFO(row.code);
        CHECK(httpStatusFor(row.code) == row.status);
    }
}

TEST_CASE("the http layer serves the library, the attachments and the presentations") {
    test::TempDir dir;
    test::makeTaskLibrary(dir);
    dir.write("tasks/T-0001.md", test::task("T-0001", "state: todo\n"));
    dir.write("tasks/T-0002.md", test::task("T-0002", "state: doing\n"));
    dir.write("files/a.png", "png");
    dir.write("files/doc.svg", "<svg onload=\"alert(1)\"></svg>");
    dir.write("secret.txt", "secret");
    makePlugin(dir, "tracker", kTrackerManifest);
    dir.write("plugins/tracker/web/app.js", "console.log(1)");
    dir.write("plugins/tracker/web/logo.svg", "<svg/>");
    dir.write("plugins/tracker/secret.txt", "only the web directory is served");

    Library library(dir.path);
    std::vector<std::string> errors;
    HttpServer server(library, loadPlugins(dir.path / "plugins", errors));
    REQUIRE(errors.empty());
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    // 等服务起来。
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto get = [&](const char* path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };

    SECTION("the library api") {
        const httplib::Result ping = get("/api/ping");
        REQUIRE(ping);
        CHECK(ping->status == 200);
        CHECK(json(ping)["api"] == kApiVersion);
        CHECK(json(ping)["version"] == kTickinkVersion);

        // 每个响应都带安全头。
        CHECK(ping->get_header_value("X-Content-Type-Options") == "nosniff");
        CHECK(ping->get_header_value("Cross-Origin-Resource-Policy") == "same-origin");
        CHECK(contains(ping->get_header_value("Content-Security-Policy"), "frame-ancestors 'none'"));
        CHECK(contains(ping->get_header_value("Content-Security-Policy"), "base-uri 'none'"));
        CHECK(contains(ping->get_header_value("Content-Security-Policy"), "form-action 'none'"));
        CHECK(ping->get_header_value("Cache-Control") == "no-store");

        const httplib::Result info = get("/api/library");
        REQUIRE(info);
        CHECK(json(info)["collections"][0]["name"] == "tasks");
        CHECK(json(info)["collections"][0]["docCount"] == 2);

        const httplib::Result docs = get("/api/collection/docs?name=tasks&in.state=doing&lang=zh-CN");
        REQUIRE(docs);
        REQUIRE(json(docs)["items"].size() == 1);
        CHECK(json(docs)["items"][0]["id"] == "T-0002");
        CHECK(json(docs)["total"] == 1);

        // 引用字段的候选值：一个集合里编号正常的文档，只有编号和标题，不分页。
        const httplib::Result titles = get("/api/collection/titles?name=tasks");
        REQUIRE(titles);
        CHECK(titles->status == 200);
        REQUIRE(json(titles).size() == 2);
        CHECK(json(titles)[0] == nlohmann::json({{"id", "T-0001"}, {"title", "任务 T-0001"}}));
        CHECK(json(titles)[1]["id"] == "T-0002");
        CHECK(get("/api/collection/titles")->status == 400);
        CHECK(get("/api/collection/titles?name=nope")->status == 404);

        // 兜底条件 other.<字段>：两篇的状态都在取值表里，“其他”里一篇也没有。参数不被当成没看见：不认的话会列出两篇。
        const httplib::Result other = get("/api/collection/docs?name=tasks&other.state=1");
        REQUIRE(other);
        CHECK(other->status == 200);
        CHECK(json(other)["total"] == 0);
        // 只对枚举字段成立。
        const httplib::Result otherOnText = get("/api/collection/docs?name=tasks&other.title=1");
        REQUIRE(otherOnText);
        CHECK(otherOnText->status == 400);
        CHECK(code(otherOnText) == errors::kBadRequest);

        const auto entryOf = [](const nlohmann::json& entries, const char* key, const char* value) {
            for (const auto& entry : entries) {
                if (entry[key] == value) return entry;
            }
            return nlohmann::json();
        };

        const httplib::Result facets = get("/api/collection/facets?name=tasks");
        REQUIRE(facets);
        CHECK(json(facets)["fields"][0]["field"] == "state");
        CHECK(json(facets)["fields"][0]["values"][0]["count"] == 1);
        // 取值有限的 string 字段和单个 ref 字段也在聚合里，形状和枚举一样。
        CHECK_FALSE(entryOf(json(facets)["fields"], "field", "assignee").is_null());
        CHECK(entryOf(json(facets)["fields"], "field", "parent")["unset"] == 2);

        const httplib::Result doc = get("/api/doc?id=T-0001");
        REQUIRE(doc);
        CHECK(json(doc)["body"] == "## 描述\n\n正文");
        CHECK(json(doc)["raw"] == test::task("T-0001", "state: todo\n"));
        CHECK(json(doc)["fields"]["state"] == "todo");

        const httplib::Result types = get("/api/types?lang=en");
        REQUIRE(types);
        CHECK(json(types)[0]["label"] == "Task");
        // 引用字段指向哪个类型也交给界面，它据此决定去哪里找候选值。
        CHECK(entryOf(json(types)[0]["fields"], "name", "parent")["of"] == std::vector<std::string>{"task"});

        // 渲染：链接目标在引擎里解析好。
        const httplib::Result rendered =
            client.Post("/api/render", R"json({"id":"T-0001","markdown":"[x](T-0002.md) [y](T-9999.md)"})json",
                        "application/json");
        REQUIRE(rendered);
        CHECK(rendered->status == 200);
        CHECK(contains(json(rendered)["html"].get<std::string>(), "data-tickink-doc=\"T-0002\""));
        REQUIRE(json(rendered)["warnings"].size() == 1);
        CHECK(json(rendered)["warnings"][0]["target"] == "T-9999.md");

        // markdown 不是字符串是请求写错了，不能悄悄当成“渲染磁盘上的正文”。
        const httplib::Result badMarkdown =
            client.Post("/api/render", R"json({"id":"T-0001","markdown":123})json", "application/json");
        REQUIRE(badMarkdown);
        CHECK(badMarkdown->status == 400);
        CHECK(code(badMarkdown) == errors::kBadRequest);
    }

    SECTION("a configuration file that is not UTF-8 is reported instead of breaking the api") {
        // “任务”的 GBK 编码。yaml-cpp 不检查编码：不拦的话，非法字节会跟着显示名走进响应，
        // 序列化抛异常，类型表发不出去，所有集合页都打不开。
        dir.write("types/task.yaml", std::string("label: \xC8\xCE\xCE\xF1\nfields:\n  title: { type: string }\n"));

        const httplib::Result types = get("/api/types?refresh=1");
        REQUIRE(types);
        CHECK(types->status == 200);
        const nlohmann::json parsed = nlohmann::json::parse(types->body);
        REQUIRE(parsed.size() == 1);
        CHECK(parsed[0]["valid"] == false);
        REQUIRE(parsed[0]["issues"].size() == 1);
        CHECK(parsed[0]["issues"][0]["code"] == "TYPE_ENCODING");
        CHECK(parsed[0]["issues"][0]["file"] == "types/task.yaml");
        CHECK(parsed[0]["issues"][0]["line"] == 1);

        // 文档照常列得出来。
        const httplib::Result docs = get("/api/collection/docs?name=tasks");
        REQUIRE(docs);
        CHECK(docs->status == 200);
        CHECK(json(docs)["total"] == 2);
        CHECK(json(get("/api/library"))["collections"][0]["configError"] == true);
        const httplib::Result doc = get("/api/doc?id=T-0001");
        REQUIRE(doc);
        CHECK(doc->status == 200);
        CHECK(json(doc)["editability"] == "configError");
    }

    SECTION("a query parameter name that is not UTF-8 is a bad request") {
        // 字段名取自参数的键，错误对象也会原样带上它。不先查的话，错误对象自己序列化不出来，请求以 500 结束。
        for (const char* path : {"/api/collection/docs?name=tasks&in.%FF=abc", "/api/collection/docs?name=tasks&%FF=%FF",
                                 "/api/collection/facets?name=tasks&has.%FE=1"}) {
            INFO(path);
            const httplib::Result res = get(path);
            REQUIRE(res);
            CHECK(res->status == 400);
            CHECK(code(res) == errors::kBadRequest);
        }
        // 值不合法的也是 400，报的是值所属的那个参数。
        const httplib::Result badValue = get("/api/collection/docs?name=tasks&in.state=%FF");
        REQUIRE(badValue);
        CHECK(badValue->status == 400);
        CHECK(json(badValue)["params"]["param"] == "in.state");
    }

    SECTION("the presentation manifest api") {
        const httplib::Result result = get("/api/presentations?lang=en");
        REQUIRE(result);
        CHECK(result->status == 200);
        CHECK(json(result)["engine"]["version"] == kTickinkVersion);
        CHECK(json(result)["engine"]["apiVersion"] == kApiVersion);
        REQUIRE(json(result)["presentations"].size() == 1);
        CHECK(json(result)["presentations"][0]["name"] == "tracker");
        CHECK(json(result)["presentations"][0]["version"] == "0.1.0");
        CHECK(json(result)["presentations"][0]["label"] == "Tracker");
        CHECK(json(result)["presentations"][0]["prefix"] == "/tracker");
        CHECK((json(result)["presentations"][0]["views"] == std::vector<std::string>{"table", "kanban"}));
        CHECK(json(result)["presentations"][0]["default"] == true);
        CHECK(json(result)["warnings"].is_array());
        CHECK(json(result)["warnings"].empty());

        // 和 /api/types 一样按 lang 解析 label；空参数归 en。
        const httplib::Result zh = get("/api/presentations?lang=zh-CN");
        REQUIRE(zh);
        CHECK(json(zh)["presentations"][0]["label"] == "追踪");
    }

    SECTION("the write api") {
        const nlohmann::json body = {{"fields", {{"title", "新任务"}}}};
        // fields 的形状：不写或者写成 null 都当没写，别的形状是请求写错了。下面这几种都没有建出文档。
        CHECK(client.Post("/api/collection/docs?name=tasks", R"({"fields":[]})", "application/json")->status == 400);
        CHECK(client.Post("/api/collection/docs?name=tasks", R"({"fields":"x"})", "application/json")->status == 400);
        CHECK(client.Post("/api/collection/docs?name=tasks", R"({"fields":null})", "application/json")->status == 422);
        const httplib::Result created = client.Post("/api/collection/docs?name=tasks", body.dump(), "application/json");
        REQUIRE(created);
        CHECK(created->status == 201);
        CHECK(json(created)["id"] == "T-0003");
        CHECK(json(created)["rev"].get<std::string>().size() == 16);
        CHECK(json(created)["fields"]["state"] == "todo");
        CHECK(json(created)["fields"]["title"] == "新任务");
        // 写端点的响应不带正文和原始文件：前端只从里面取 rev、issues 和托管字段，正文是它自己刚发出去的。
        CHECK_FALSE(json(created).contains("body"));
        CHECK_FALSE(json(created).contains("raw"));
        CHECK(get("/api/doc?id=T-0003")->status == 200);

        // 正文可以随新建一起给，草稿保存下来的就是这一篇的全文；不是字符串就拒绝。
        CHECK(client.Post("/api/collection/docs?name=tasks", R"({"fields":{"title":"x"},"body":1})", "application/json")->status == 400);
        const httplib::Result withBody = client.Post(
            "/api/collection/docs?name=tasks", R"({"fields":{"title":"带正文"},"body":"## 描述\n\n第一行\n"})", "application/json");
        REQUIRE(withBody);
        CHECK(withBody->status == 201);
        const httplib::Result read = client.Get("/api/doc?id=" + json(withBody)["id"].get<std::string>());
        REQUIRE(read);
        CHECK(json(read)["body"] == "## 描述\n\n第一行\n");

        // folder 也要是合法的 UTF-8。
        const httplib::Result badFolder =
            client.Post("/api/collection/docs?name=tasks&folder=%FF", body.dump(), "application/json");
        REQUIRE(badFolder);
        CHECK(badFolder->status == 400);
        CHECK(code(badFolder) == errors::kBadRequest);

        // 新建一层子文件夹：201，返回相对集合根的路径。已经在了也返回 201。请求体不读，给了什么都行。
        const auto makeFolder = [&](const char* query) {
            return client.Post(std::string("/api/collection/folders?") + query, "{}", "application/json");
        };
        const httplib::Result made = makeFolder("name=tasks&folder=%E5%AE%98%E7%BD%91");
        REQUIRE(made);
        CHECK(made->status == 201);
        CHECK(json(made)["path"] == "官网");
        CHECK(makeFolder("name=tasks&folder=%E5%AE%98%E7%BD%91")->status == 201);
        CHECK(std::filesystem::is_directory(dir.file("tasks/官网")));
        // 缺参数、父目录不存在、名字不是合法的 UTF-8 都是 400；集合不存在是 404。
        CHECK(makeFolder("name=tasks")->status == 400);
        CHECK(makeFolder("name=tasks&folder=a%2Fb")->status == 400);
        CHECK(makeFolder("name=tasks&folder=%FF")->status == 400);
        CHECK(makeFolder("name=nope&folder=x")->status == 404);
        CHECK_FALSE(std::filesystem::exists(dir.file("tasks/a")));

        // 新建集合：201，返回集合名。文件里键的顺序照请求里的写，views 里键的顺序也是。
        const httplib::Result collection = client.Post(
            "/api/collections",
            R"({"name":"notes","type":"task","idPrefix":"N","idWidth":3,"idFormat":["prefix","folder","number"],"defaultView":"list",)"
            R"("views":[{"view":"table","id":"list","columns":["id","title"],"sort":{"dir":"desc","by":"id"}}]})",
            "application/json");
        REQUIRE(collection);
        CHECK(collection->status == 201);
        CHECK(json(collection)["name"] == "notes");
        // 单字母 N 在 YAML 1.1 里是布尔，所以写出来带引号。
        CHECK(dir.read("notes/collection.yaml") ==
              "type: task\nidPrefix: \"N\"\nidFormat: \"{prefix}-{folder}-{number}\"\nidWidth: 3\ndefaultView: list\n"
              "views:\n  - view: table\n    id: list\n    columns: [id, title]\n    sort: {dir: desc, by: id}\n");
        // 不带 refresh 也读得到：建完就重扫过。
        const httplib::Result notedResult = get("/api/collection?name=notes");
        REQUIRE(notedResult);
        CHECK(notedResult->status == 200);
        if (notedResult->status == 200) {
            const nlohmann::json noted = json(notedResult);
            CHECK(noted["idWidth"] == 3);
            CHECK((noted["idFormat"] == std::vector<std::string>{"prefix", "folder", "number"}));
        }

        // 形状不对是 400，类型不存在是 404，前缀已被占用是 409。什么都没留下。
        const auto makeCollection = [&](const std::string& payload) {
            return client.Post("/api/collections", payload, "application/json");
        };
        CHECK(makeCollection(R"({"name":"a","type":"task"})")->status == 400);
        CHECK(makeCollection(R"({"name":"a","type":"task","idPrefix":"X","idFormat":["prefix","date","number"],"views":[{"view":"table"}]})")->status == 400);
        CHECK(makeCollection(R"({"name":"a","type":"task","idPrefix":"X","views":[]})")->status == 400);
        CHECK(makeCollection(R"({"name":"a","type":"ghost","idPrefix":"X","views":[{"view":"table"}]})")->status == 404);
        CHECK(makeCollection(R"({"name":"a","type":"task","idPrefix":"T","views":[{"view":"table"}]})")->status == 409);
        CHECK_FALSE(std::filesystem::exists(dir.file("a")));

        const std::string rev = json(created)["rev"];
        const auto patch = [&](const nlohmann::json& payload) {
            return client.Patch("/api/doc?id=T-0003", payload.dump(), "application/json");
        };

        // 改一个字段：响应带着新的 rev 和字段，不带正文。
        const httplib::Result saved = patch({{"rev", rev}, {"fields", {{"state", "done"}}}});
        REQUIRE(saved);
        CHECK(saved->status == 200);
        CHECK(json(saved)["fields"]["state"] == "done");
        CHECK(json(saved)["rev"] != rev);
        CHECK_FALSE(json(saved).contains("body"));
        CHECK_FALSE(json(saved).contains("raw"));
        CHECK(contains(dir.read("tasks/T-0003.md"), "state: done\n"));

        // 旧 rev 是冲突，响应里带当前的 rev。
        const httplib::Result conflict = patch({{"rev", rev}, {"fields", {{"state", "todo"}}}});
        REQUIRE(conflict);
        CHECK(conflict->status == 409);
        CHECK(code(conflict) == errors::kRevConflict);
        const std::string current = json(conflict)["params"]["rev"];
        CHECK(current != rev);
        const httplib::Result retried = patch({{"rev", current}, {"fields", {{"state", "todo"}}}});
        REQUIRE(retried->status == 200);
        const std::string latest = json(retried)["rev"];

        // 请求体不对：缺 rev、未知字段、枚举取值不存在。
        CHECK(patch({{"fields", {{"state", "done"}}}})->status == 400);
        CHECK(patch({{"rev", latest}, {"fields", {{"nope", "x"}}}})->status == 400);
        const httplib::Result rejected = patch({{"rev", latest}, {"fields", {{"state", "pending"}}}});
        REQUIRE(rejected);
        CHECK(rejected->status == 422);
        CHECK(code(rejected) == errors::kDocInvalid);
        REQUIRE_FALSE(json(rejected)["details"].empty());
        CHECK(json(rejected)["details"][0]["code"] == "DOC_FIELD_INVALID");
        CHECK(json(rejected)["details"][0]["params"]["field"] == "state");

        // 看板拖到“未设置”列：fields 里给 null 表示删键，default 不回填。
        const httplib::Result cleared = patch({{"rev", latest}, {"fields", {{"state", nullptr}}}});
        REQUIRE(cleared);
        CHECK(cleared->status == 200);
        CHECK_FALSE(json(cleared)["fields"].contains("state"));
        CHECK(dir.read("tasks/T-0003.md").find("state:") == std::string::npos);
        const std::string lastRev = json(cleared)["rev"];
        const httplib::Result restored = patch({{"rev", lastRev}, {"fields", {{"state", "todo"}}}});
        REQUIRE(restored);
        CHECK(restored->status == 200);
        const std::string finalRev = json(restored)["rev"];

        // 删除不带 Content-Type 也能过这一关，响应没有内容。
        const httplib::Result removed = client.Delete("/api/doc?id=T-0003&rev=" + finalRev);
        REQUIRE(removed);
        CHECK(removed->status == 204);
        CHECK(removed->body.empty());
        CHECK(get("/api/doc?id=T-0003")->status == 404);
        CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0003.md")));

        // 带请求体的写请求仍然要求 JSON：text/plain 会被挡下。
        const httplib::Result plainEdit =
            client.Patch("/api/doc?id=T-0001", R"json({"rev":"x","fields":{}})json", "text/plain");
        REQUIRE(plainEdit);
        CHECK(plainEdit->status == 403);
    }

    SECTION("attachments can be uploaded and served back") {
        const auto upload = [&](const std::string& query, const std::string& body, const char* type) {
            return client.Post("/api/files?" + query, body, type);
        };

        const httplib::Result first =
            upload("doc=T-0001&name=%E6%88%AA%E5%9B%BE.png", "png-bytes", "application/octet-stream");
        REQUIRE(first);
        CHECK(first->status == 201);
        CHECK(json(first)["path"] == "/files/截图.png");

        // 返回的路径可以直接写进正文：渲染时引擎会把它映射成 /raw/...。
        const httplib::Result back = get("/raw/files/%E6%88%AA%E5%9B%BE.png");
        REQUIRE(back);
        CHECK(back->status == 200);
        CHECK(back->get_header_value("Content-Type") == "image/png");
        CHECK(back->body == "png-bytes");

        // 重名加序号，不覆盖。
        const httplib::Result second =
            upload("doc=T-0001&name=%E6%88%AA%E5%9B%BE.png", "second", "application/octet-stream");
        REQUIRE(second);
        CHECK(second->status == 201);
        CHECK(json(second)["path"] == "/files/截图-1.png");

        // 不在上传白名单里。
        const httplib::Result exe = upload("doc=T-0001&name=run.exe", "x", "application/octet-stream");
        REQUIRE(exe);
        CHECK(exe->status == 415);
        CHECK(code(exe) == errors::kFileTypeNotAllowed);

        // 空请求体、缺参数、文档不存在。
        CHECK(upload("doc=T-0001&name=a.png", "", "application/octet-stream")->status == 400);
        CHECK(upload("doc=T-0001", "x", "application/octet-stream")->status == 400);
        CHECK(upload("doc=T-9999&name=a.png", "x", "application/octet-stream")->status == 404);

        // 上传也是写请求：内容类型必须是 octet-stream。
        CHECK(upload("doc=T-0001&name=a.png", "x", "application/json")->status == 403);
    }

    SECTION("requests that are not allowed are rejected") {
        // DNS 重绑定：Host 不是本机的名字。
        httplib::Client evil("127.0.0.1", port);
        evil.set_default_headers({{"Host", "evil.test:" + std::to_string(port)}});
        const httplib::Result rebinding = evil.Get("/api/library");
        REQUIRE(rebinding);
        CHECK(rebinding->status == 403);
        CHECK(code(rebinding) == errors::kRequestRejected);

        // localhost 也可以。
        httplib::Client local("127.0.0.1", port);
        local.set_default_headers({{"Host", "localhost:" + std::to_string(port)}});
        CHECK(local.Get("/api/ping")->status == 200);

        // 别的网页发的写请求。
        httplib::Result cross = client.Post("/api/render", {{"Origin", "http://evil.test"}}, "{}", "application/json");
        REQUIRE(cross);
        CHECK(cross->status == 403);
        CHECK(code(cross) == errors::kRequestRejected);

        // 写请求的类型不对：application/json 会触发跨域预检。
        httplib::Result plain = client.Post("/api/render", "{}", "text/plain");
        REQUIRE(plain);
        INFO(plain->body);
        CHECK(plain->status == 403);

        // 同源的写请求可以。
        httplib::Result same = client.Post("/api/render", {{"Origin", "http://127.0.0.1:" + std::to_string(port)}},
                                           R"({"id":"T-0001"})", "application/json");
        REQUIRE(same);
        CHECK(same->status == 200);

        // 不存在的端点和参数。
        const httplib::Result missing = get("/api/nothing");
        REQUIRE(missing);
        CHECK(missing->status == 404);
        CHECK(code(missing) == errors::kNotFound);
        const httplib::Result noCollection = get("/api/collection?name=nope");
        REQUIRE(noCollection);
        CHECK(noCollection->status == 404);
        CHECK(code(noCollection) == errors::kCollectionNotFound);
        CHECK(json(noCollection)["params"]["collection"] == "nope");
        const httplib::Result badPage = get("/api/collection/docs?name=tasks&page=0");
        REQUIRE(badPage);
        CHECK(badPage->status == 400);
        CHECK(code(badPage) == errors::kBadRequest);
        const httplib::Result badBody = client.Post("/api/render", "{", "application/json");
        REQUIRE(badBody);
        CHECK(badBody->status == 400);
    }

    SECTION("attachments are served only from the attachment directories") {
        const httplib::Result image = get("/raw/files/a.png");
        REQUIRE(image);
        CHECK(image->status == 200);
        CHECK(image->get_header_value("Content-Type") == "image/png");
        CHECK(image->body == "png");

        // svg 不在提供白名单里：取得到，但只能下载。
        const httplib::Result svg = get("/raw/files/doc.svg");
        REQUIRE(svg);
        CHECK(svg->status == 200);
        CHECK(svg->get_header_value("Content-Type") == "application/octet-stream");
        CHECK(contains(svg->get_header_value("Content-Disposition"), "attachment"));
        CHECK(svg->body == "<svg onload=\"alert(1)\"></svg>");

        for (const char* bad : {"/raw/secret.txt", "/raw/tasks/T-0001.md", "/raw/files/../secret.txt", "/raw/..%2Fsecret.txt",
                                "/raw/files/%2e%2e/secret.txt", "/raw/types/task.yaml", "/raw/C:/Windows/win.ini",
                                "/raw/files/a.png:$DATA", "/raw//etc/passwd"}) {
            INFO(bad);
            const httplib::Result res = get(bad);
            REQUIRE(res);
            CHECK(res->status == 400);
            CHECK(code(res) == errors::kPathInvalid);
        }
        // 不是合法 UTF-8 的路径也是请求不合法，不是引擎内部错误。
        const httplib::Result badBytes = get("/raw/files/%ff.png");
        REQUIRE(badBytes);
        CHECK(badBytes->status == 400);
        CHECK(code(badBytes) == errors::kPathInvalid);
        const httplib::Result missing = get("/raw/files/none.png");
        REQUIRE(missing);
        CHECK(missing->status == 404);
    }

    SECTION("a presentation's web directory is served under its prefix") {
        const httplib::Result index = get("/tracker/");
        REQUIRE(index);
        CHECK(index->status == 200);
        CHECK(index->get_header_value("Content-Type") == "text/html; charset=utf-8");
        CHECK(index->body == "<!doctype html><title>app</title>");
        CHECK(index->get_header_value("Cache-Control") == "no-cache");

        // 插件的 web/ 是可信内容，html 和 svg 都内联提供。
        const httplib::Result logo = get("/tracker/logo.svg");
        REQUIRE(logo);
        CHECK(logo->status == 200);
        CHECK(logo->get_header_value("Content-Type") == "image/svg+xml");
        CHECK(get("/tracker/app.js")->get_header_value("Content-Type") == "text/javascript; charset=utf-8");

        // 单页应用的回退：没有扩展名的路径交给 index.html。
        const httplib::Result route = get("/tracker/d?id=T-0001");
        REQUIRE(route);
        CHECK(route->status == 200);
        CHECK(route->body == "<!doctype html><title>app</title>");
        // 带扩展名的找不到就是真没有。
        CHECK(get("/tracker/missing.js")->status == 404);
        CHECK(get("/tracker/missing.css")->status == 404);

        // 只提供 web/，插件目录里的其他文件拿不到；也不能穿出去。
        CHECK(get("/tracker/../secret.txt")->status == 404);
        CHECK(get("/tracker/..%2Fsecret.txt")->status == 404);
        CHECK(get("/tracker/%2e%2e/manifest.json")->status == 404);

        // 根路径重定向到默认呈现的入口，没有扩展名也没有斜杠的入口补上斜杠。
        const httplib::Result root = get("/");
        REQUIRE(root);
        CHECK(root->status == 302);
        CHECK(root->get_header_value("Location") == "/tracker/");
        CHECK(get("/tracker")->status == 302);
        CHECK(server.entryUrl() == "/tracker/");
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("the verdict of a judgment reaches the front-end as met, unmet and unjudged") {
    test::TempDir dir;
    dir.write("types/milestone.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [planned, reached], done: [reached] }\n");
    dir.write("types/criterion.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  condition: { type: condition }\n"
              "  milestone: { type: ref, of: milestone }\n");
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  milestone: { type: ref, of: milestone }\n"
              "  depends: { type: refs, of: task, trace: depends }\n");
    const char* const views =
        "views:\n  - view: table\n    id: list\n    name: { zh-CN: 列表, en: List }\n    columns: [id, title]\n";
    dir.write("milestones/collection.yaml", std::string("type: milestone\nidPrefix: MS\n") + views);
    dir.write("criteria/collection.yaml", std::string("type: criterion\nidPrefix: CRT\n") + views);
    dir.write("tasks/collection.yaml", std::string("type: task\nidPrefix: TSK\n") + views);
    const auto doc = [](const char* type, const char* title, const char* fields) {
        return std::string("---\ntype: ") + type + "\ntitle: " + title + '\n' + fields + "---\n";
    };
    dir.write("milestones/MS-0001.md", doc("milestone", "MS-0001", ""));
    dir.write("tasks/TSK-0001.md", doc("task", "TSK-0001", "state: todo\nmilestone: MS-0001\n"));
    dir.write("tasks/TSK-0002.md", doc("task", "TSK-0002", "state: done\nmilestone: MS-0001\n"));
    // 不满足、满足、未判各一篇。
    dir.write("criteria/CRT-0001.md",
              doc("criterion", "CRT-0001", "condition: all task state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0002.md",
              doc("criterion", "CRT-0002", "condition: any task state in done\nmilestone: MS-0001\n"));
    dir.write("criteria/CRT-0003.md", doc("criterion", "CRT-0003", "milestone: MS-0001\n"));
    Library library(dir.path);
    PluginSet plugins;
    HttpServer server(library, plugins);
    const int port = server.raw().bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    server.setPort(port);
    std::thread serving([&server] { server.raw().listen_after_bind(); });

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(std::chrono::milliseconds(2000));
    for (int i = 0; i < 100 && !client.Get("/api/ping"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto get = [&](const char* path) { return client.Get(path); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    // 在一组里按键找那个组；找不到时是空的 json。
    const auto groupOf = [](const nlohmann::json& groups, const char* key) {
        for (const nlohmann::json& group : groups) {
            if (group["key"] == key) return group;
        }
        return nlohmann::json();
    };

    // 接口主版本升到 5：判断换成了一句话，行上的求值和候选的形状都变了。
    const httplib::Result ping = get("/api/ping");
    REQUIRE(ping);
    CHECK(json(ping)["api"] == 5);

    // 类型：那个字段的 type 是 judgment；别的类型的字段都不是。
    const httplib::Result types = get("/api/types");
    REQUIRE(types);
    const nlohmann::json all = json(types);
    const nlohmann::json* criterion = nullptr;
    const nlohmann::json* taskType = nullptr;
    for (const nlohmann::json& type : all) {
        if (type["name"] == "criterion") criterion = &type;
        if (type["name"] == "task") taskType = &type;
    }
    REQUIRE(criterion != nullptr);
    REQUIRE(taskType != nullptr);
    CHECK((*criterion)["fields"][1]["name"] == "condition");
    CHECK((*criterion)["fields"][1]["type"] == "judgment");
    for (const nlohmann::json& field : (*taskType)["fields"]) CHECK(field["type"] != "judgment");

    // 候选：按能查的类型给，每个类型带三种形状各自的候选。
    const httplib::Result options = get("/api/judgments?lang=zh-CN");
    REQUIRE(options);
    CHECK(options->status == 200);
    // 按类型名找那一项；找不到时是空的 json。
    const auto typeOf = [](const nlohmann::json& options, const char* name) {
        for (const nlohmann::json& option : options) {
            if (option["value"] == name) return option;
        }
        return nlohmann::json();
    };
    const auto lists = [](const nlohmann::json& list, const char* value) {
        for (const nlohmann::json& item : list) {
            if (item["value"] == value) return true;
        }
        return false;
    };
    const nlohmann::json allOptions = json(options);
    const nlohmann::json task = typeOf(allOptions, "task");
    REQUIRE_FALSE(task.is_null());
    CHECK(lists(task["enums"], "state"));
    CHECK(lists(task["links"], "milestone"));
    CHECK(lists(task["links"], "depends"));
    CHECK(lists(task["incoming"], "task.depends"));
    CHECK(task["enums"][0]["values"][0] == nlohmann::json({{"value", "todo"}, {"label", "todo"}}));
    // 指向任务的 depends 能配 where：指过来的那一篇是任务，它的枚举字段是 state。
    for (const nlohmann::json& link : task["incoming"]) {
        if (link["value"] != "task.depends") continue;
        REQUIRE(link["wheres"].size() == 1);
        CHECK(link["wheres"][0]["value"] == "state");
    }
    // 不带 holder 时没有锚点这一项。
    for (const nlohmann::json& option : allOptions) CHECK_FALSE(option.contains("scopes"));
    // 带了持有方的类型时，每个类型另带它能配的锚点：准则有 milestone 这个引用字段，任务的 milestone 和它指向同一个类型。
    const httplib::Result scoped = get("/api/judgments?lang=zh-CN&holder=criterion");
    REQUIRE(scoped);
    CHECK(scoped->status == 200);
    nlohmann::json expectedScopes = nlohmann::json::array();
    expectedScopes.push_back({{"value", "milestone"}, {"label", "milestone"}});
    CHECK(typeOf(json(scoped), "task")["scopes"] == expectedScopes);
    CHECK_FALSE(typeOf(json(scoped), "milestone").contains("scopes"));
    // holder 不是类型名时是 404。
    CHECK(get("/api/judgments?holder=nosuchtype")->status == 404);

    // 判断在接口上是一段文字。
    const httplib::Result read = get("/api/doc?id=CRT-0001");
    REQUIRE(read);
    CHECK(json(read)["fields"]["condition"] == "all task state in done");

    // 一篇的追溯：准则那一组带 judged，行上带求值（met 是 false、true、null）。
    const httplib::Result trace = get("/api/doc/trace?id=MS-0001");
    REQUIRE(trace);
    CHECK(trace->status == 200);
    const nlohmann::json traceJson = json(trace);
    const nlohmann::json criteria = groupOf(traceJson["groups"], "down:criteria:milestone");
    REQUIRE_FALSE(criteria.is_null());
    CHECK(criteria["judged"] == nlohmann::json({{"met", 1}, {"unmet", 1}, {"unjudged", 1}}));
    CHECK(criteria["nonDropped"] == 3);
    REQUIRE(criteria["items"].size() == 3);
    CHECK(criteria["items"][0]["id"] == "CRT-0001");
    // 查了两篇任务，满足了一篇。对不上类型声明时才另带 reason，这里没有。
    CHECK(criteria["items"][0]["judgment"] == nlohmann::json({{"met", false}, {"total", 2}, {"hit", 1}}));
    CHECK(criteria["items"][0].size() == 13);
    CHECK(criteria["items"][1]["judgment"] == nlohmann::json({{"met", true}, {"total", 2}, {"hit", 1}}));
    CHECK(criteria["items"][2]["judgment"] == nlohmann::json({{"met", nullptr}, {"total", 0}, {"hit", 0}}));
    // 到了没到挂在准则那一组上：三篇里满足一篇、不满足一篇、判不了一篇，没到。四个数：到了没有、准则数、满足、判不了。
    CHECK(criteria["reached"] == nlohmann::json({{"reached", false}, {"total", 3}, {"met", 1}, {"unjudged", 1}}));
    // 任务的组没有 judged、reached 这两个键，行上没有 judgment 这个键，是十二项。
    const nlohmann::json tasks = groupOf(traceJson["groups"], "down:tasks:milestone");
    REQUIRE_FALSE(tasks.is_null());
    CHECK(tasks.count("judged") == 0);
    CHECK(tasks.count("reached") == 0);
    REQUIRE(tasks["items"].size() == 2);
    CHECK(tasks["items"][0].count("judgment") == 0);
    CHECK(tasks["items"][0].size() == 12);

    // 一批的组头也带。
    const httplib::Result heads = get("/api/doc/traces?id=MS-0001");
    REQUIRE(heads);
    const nlohmann::json head = groupOf(json(heads)["items"][0]["groups"], "down:criteria:milestone");
    REQUIRE_FALSE(head.is_null());
    CHECK(head["judged"] == nlohmann::json({{"met", 1}, {"unmet", 1}, {"unjudged", 1}}));
    CHECK(head["reached"] == nlohmann::json({{"reached", false}, {"total", 3}, {"met", 1}, {"unjudged", 1}}));
    CHECK(head["items"] == nlohmann::json::array());

    // 整条关系带 unmet 和没到的 unreached；关系写在没带判断的类型上时没有这两个键。
    const httplib::Result relation = get("/api/trace?relation=criterion.milestone");
    REQUIRE(relation);
    CHECK(json(relation)["unmet"] == std::vector<std::string>{"CRT-0001"});
    CHECK(json(relation)["unreached"] == std::vector<std::string>{"MS-0001"});
    const httplib::Result plain = get("/api/trace?relation=task.milestone");
    REQUIRE(plain);
    CHECK(json(plain).count("unmet") == 0);
    CHECK(json(plain).count("unreached") == 0);

    // 按编号取的行同上。里程碑那一行没有判断，带到了没到；准则的行反过来。
    const httplib::Result rows = get("/api/trace/rows?id=CRT-0001&id=CRT-0002&id=CRT-0003&id=TSK-0001&id=MS-0001");
    REQUIRE(rows);
    const nlohmann::json items = json(rows)["items"];
    REQUIRE(items.size() == 5);
    CHECK(items[0]["judgment"]["met"] == false);
    CHECK(items[1]["judgment"]["met"] == true);
    CHECK(items[2]["judgment"]["met"].is_null());
    CHECK(items[3].count("judgment") == 0);
    for (int at = 0; at < 4; ++at) CHECK(items[at].count("reached") == 0);
    CHECK(items[4].count("judgment") == 0);
    CHECK(items[4]["reached"] == nlohmann::json({{"reached", false}, {"total", 3}, {"met", 1}, {"unjudged", 1}}));

    // 列表的每一行：里程碑带着到了没到、没有判断；准则带着判断、没有到了没到。
    const httplib::Result milestones = get("/api/collection/docs?name=milestones");
    REQUIRE(milestones);
    const nlohmann::json msItems = json(milestones)["items"];
    REQUIRE(msItems.size() == 1);
    CHECK(msItems[0]["reached"] == nlohmann::json({{"reached", false}, {"total", 3}, {"met", 1}, {"unjudged", 1}}));
    CHECK(msItems[0].count("judgment") == 0);
    const httplib::Result criteriaList = get("/api/collection/docs?name=criteria");
    REQUIRE(criteriaList);
    const nlohmann::json crtItems = json(criteriaList)["items"];
    REQUIRE(crtItems.size() == 3);
    CHECK(crtItems[0]["judgment"]["met"] == false);
    CHECK(crtItems[1]["judgment"]["met"] == true);
    CHECK(crtItems[2]["judgment"]["met"].is_null());
    for (const nlohmann::json& item : crtItems) CHECK(item.count("reached") == 0);

    // 两个筛选条件：unreached 写“类型.字段”，落在被指向的那一头；unmet 只写类型，落在准则自己的集合里，
    // 判不了的（CRT-0003）不算不满足。聚合也认它们。
    const httplib::Result unmet = get("/api/collection/docs?name=criteria&unmet.criterion=1");
    REQUIRE(unmet);
    CHECK(json(unmet)["total"] == 1);
    CHECK(json(unmet)["items"][0]["id"] == "CRT-0001");
    const httplib::Result unreached = get("/api/collection/docs?name=milestones&unreached.criterion.milestone=1");
    REQUIRE(unreached);
    CHECK(json(unreached)["total"] == 1);
    CHECK(json(unreached)["items"][0]["id"] == "MS-0001");
    const httplib::Result unreachedFacets = get("/api/collection/facets?name=milestones&unreached.criterion.milestone=1");
    REQUIRE(unreachedFacets);
    CHECK(json(unreachedFacets)["total"] == 1);
    // 写法不对、类型里没有 judgment 字段、集合不是该落的那一头：400。
    for (const char* path : {"/api/collection/docs?name=milestones&unreached.criterion=1",
                             "/api/collection/docs?name=milestones&unreached.task.milestone=1",
                             "/api/collection/docs?name=tasks&unreached.criterion.milestone=1",
                             "/api/collection/docs?name=criteria&unmet.criterion.milestone=1",
                             "/api/collection/docs?name=criteria&unmet.task=1",
                             "/api/collection/docs?name=milestones&unmet.criterion=1"}) {
        const httplib::Result malformed = get(path);
        REQUIRE(malformed);
        CHECK(malformed->status == 400);
        CHECK(code(malformed) == errors::kBadRequest);
    }

    // 形状不对存不进去：422，码是 DOC_INVALID，details 里是 DOC_FIELD_INVALID。文件没动，rev 还能用。
    const std::string rev = json(read)["rev"];
    const nlohmann::json bad = {{"rev", rev}, {"fields", {{"condition", "undone task"}}}};
    const httplib::Result rejected = client.Patch("/api/doc?id=CRT-0001", bad.dump(), "application/json");
    REQUIRE(rejected);
    CHECK(rejected->status == 422);
    CHECK(code(rejected) == errors::kDocInvalid);
    CHECK(json(rejected)["details"][0]["code"] == "DOC_FIELD_INVALID");
    CHECK(json(rejected)["details"][0]["params"]["type"] == "judgment");
    // 形状对、对不上类型声明的存得进去，响应里带着那条警告和原因。
    const nlohmann::json kept = {{"rev", rev}, {"fields", {{"condition", "all nosuchtype state in done"}}}};
    const httplib::Result saved = client.Patch("/api/doc?id=CRT-0001", kept.dump(), "application/json");
    REQUIRE(saved);
    CHECK(saved->status == 200);
    // 先接住再遍历：对临时 JSON 的下标结果做范围 for，临时对象在循环开始前就没了。
    const nlohmann::json savedJson = json(saved);
    CHECK(savedJson["fields"]["condition"] == "all nosuchtype state in done");
    bool warned = false;
    for (const nlohmann::json& issue : savedJson["issues"]) {
        warned = warned || (issue["code"] == "DOC_CONDITION_INVALID" && issue["params"]["reason"] == "target" &&
                            issue["params"]["name"] == "nosuchtype");
    }
    CHECK(warned);
    server.raw().stop();
    serving.join();
}

TEST_CASE("the projection is written straight into json text, byte for byte as nlohmann would dump it") {
    // 这个响应有几 MB、十几万个键，不建树直接写正文。规则要和 dump 的一致：键按字典序，引号、反斜杠和控制字符
    // 转义，数字和布尔照 nlohmann 的写法，非法 UTF-8 换成替换字符。
    Projection projection;
    ProjectionDoc doc;
    doc.id = "T-0001";
    doc.path = "tasks/g000/T-0001.md";
    doc.number = "T-0001";
    doc.type = "task";
    doc.collection = "tasks";
    // 请求的顺序是反的：写出来仍按字典序。
    doc.fields.emplace_back("title", FieldValue::makeString("引号 \" 反斜杠 \\ 换行\n 控制\x01\x1f 制表\t 中文 é 😀"));
    doc.fields.emplace_back("state", FieldValue());
    doc.fields.emplace_back("count", FieldValue::makeNumber("42"));
    doc.fields.emplace_back("ratio", FieldValue::makeNumber("3.5"));
    doc.fields.emplace_back("flag", FieldValue::makeBoolean(true));
    doc.fields.emplace_back("tags", FieldValue::makeSequence({FieldValue::makeString("a"), FieldValue::makeString("b")}));
    doc.fields.emplace_back("broken", FieldValue::makeString("x\xFFy"));
    doc.fieldLines.emplace_back("title", 3);
    doc.fieldLines.emplace_back("state", 4);
    projection.docs.push_back(doc);
    ProjectionRelation relation;
    relation.relation = "task.depends";
    relation.edges.emplace_back("T-0001", "T-0002");
    projection.relations.push_back(relation);

    const std::string text = projectionToJsonText(projection);
    CHECK(text == R"({"docs":[{"collection":"tasks","fieldLines":{"state":4,"title":3},"fields":{"broken":)"
                     "\"x\xEF\xBF\xBDy\""
                     R"(,"count":42,"flag":true,"ratio":3.5,"state":null,"tags":["a","b"],)"
                     R"("title":"引号 \" 反斜杠 \\ 换行\n 控制\u0001\u001f 制表\t 中文 é 😀"},)"
                     R"("id":"T-0001","number":"T-0001","path":"tasks/g000/T-0001.md","type":"task"}],)"
                     R"("relations":[{"edges":[["T-0001","T-0002"]],"relation":"task.depends"}]})");
    // 解析回来再 dump，还是这一段文字：和建树再 dump 的老写法逐字节相同。
    CHECK(nlohmann::json::parse(text).dump() == text);
    CHECK(projectionToJsonText(Projection{}) == R"({"docs":[],"relations":[]})");
}
