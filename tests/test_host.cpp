#include <catch2/catch_test_macros.hpp>
#include "support/queries.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/instance.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/host/serialize.hpp"
#include "tickink/library/projection_log.hpp"
#include "tickink/model/error.hpp"
#include "tickink/platform/process.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

using namespace tickink;
using namespace tickink::host;

namespace {

const char* const kTrackerManifest =
    R"({"name":"tracker","version":"0.1.0","requiresApi":6,"label":{"zh-CN":"追踪","en":"Tracker"},"prefix":"/tracker","views":["table","kanban"],"default":true,"seed":"seed"})";
// 非默认呈现要写带前缀的视图类型名，就是它出现在集合配置里的那个名字。
const char* const kNotesManifest =
    R"({"name":"notes","version":"0.2.0","requiresApi":6,"label":"Notes","prefix":"/notes","views":["notes.graph"]})";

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
        {"api mismatch", replaceAll(good, "\"requiresApi\":6", "\"requiresApi\":5"), "requiresApi is 5"},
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
    // 语义上的声明和界面上的提示引擎不解释：原值进 extensions（不按语言解析），行号进 extensionLines。
    // 顶层不再有 ask、focus、placeholder、trace、role、done、dropped、independent；symmetric 恒有。
    CHECK(typeJson["fields"][0]["extensions"]["ask"] == true);
    CHECK(typeJson["fields"][0]["extensions"]["focus"] == true);
    CHECK(typeJson["fields"][0]["extensions"]["placeholder"]["en"] == "Untitled");
    CHECK(typeJson["fields"][0]["extensions"]["placeholder"]["zh-CN"] == "无标题");
    CHECK(typeJson["fields"][0]["extensionLines"]["ask"] == 9);
    CHECK(typeJson["fields"][0]["extensionLines"]["focus"] == 10);
    CHECK(typeJson["fields"][0]["extensionLines"]["placeholder"] == 11);
    CHECK(typeJson["fields"][0]["symmetric"] == false);
    CHECK(typeJson["fields"][1]["extensions"] == nlohmann::json::object());
    CHECK(typeJson["fields"][1]["extensionLines"] == nlohmann::json::object());
    for (const char* key : {"ask", "focus", "placeholder", "trace", "role", "done", "dropped", "independent"}) {
        INFO(key);
        CHECK(typeJson["fields"][0].count(key) == 0);
    }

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

TEST_CASE("the declarations the engine does not interpret reach the front-end in extensions with their lines, and none of them is reported") {
    test::TempDir dir;
    dir.write("types/x.yaml",
              "semantics: trace/v1\n"                                                                   // 1
              "label: 东西\n"                                                                           // 2
              "fields:\n"                                                                              // 3
              "  state: { type: enum, values: [open, closed, voided], done: [closed], dropped: [voided], default: open }\n"  // 4
              "  kind: { type: enum, values: [a, b], default: a }\n"                                   // 5
              "  other: { type: ref, of: x, trace: related, symmetric: true }\n"                       // 6
              "  target: { type: ref, of: x }\n"                                                       // 7
              "  verdict: { type: enum, values: [a], done: [] }\n"                                     // 8
              "  typo: { type: enum, values: [a, b], done: [nope] }\n"                                 // 9
              "  owner: { type: strings }\n"                                                           // 10
              "  checked: { type: ref, of: x, independent: { by: owner, from: owner } }\n"             // 11
              "  unchecked: { type: ref, of: x, independent: { by: nobody, from: owner } }\n");        // 12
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
    // 类型一级：semantics 原样透传，行号是它自己那一行。
    REQUIRE(json[0]["extensions"].size() == 1);
    CHECK(json[0]["extensions"]["semantics"] == "trace/v1");
    CHECK(json[0]["extensionLines"]["semantics"] == 1);
    const nlohmann::json& fields = json[0]["fields"];
    REQUIRE(fields.size() == 9);
    CHECK(fields[0]["name"] == "state");
    CHECK(fields[0]["extensions"]["done"] == std::vector<std::string>{"closed"});
    CHECK(fields[0]["extensions"]["dropped"] == std::vector<std::string>{"voided"});
    CHECK(fields[0]["extensionLines"]["done"] == 4);
    CHECK(fields[0]["extensionLines"]["dropped"] == 4);
    CHECK(fields[0]["extensionLines"].size() == 2);
    CHECK(fields[0]["symmetric"] == false);
    // 没写任何扩展键的字段：两样都是空对象，前端不用判空。
    CHECK(fields[1]["extensions"] == nlohmann::json::object());
    CHECK(fields[1]["extensionLines"] == nlohmann::json::object());
    // 旧写法 trace: related 原样透传；分组只看 symmetric。
    CHECK(fields[2]["extensions"]["trace"] == "related");
    CHECK(fields[2]["extensionLines"]["trace"] == 6);
    CHECK(fields[2]["symmetric"] == true);
    CHECK(fields[2]["of"] == std::vector<std::string>{"x"});
    CHECK(fields[3]["extensions"] == nlohmann::json::object());
    // 空列表也是声明；写错的（取值不在表里、字段名不存在）原样透传，引擎不报：这里没有警告，类型有效。
    CHECK(fields[4]["extensions"]["done"] == std::vector<std::string>{});
    CHECK(fields[4]["extensions"]["done"].is_array());
    CHECK(fields[5]["extensions"]["done"] == std::vector<std::string>{"nope"});
    CHECK(fields[7]["extensions"]["independent"]["by"] == "owner");
    CHECK(fields[7]["extensions"]["independent"]["from"] == "owner");
    CHECK(fields[7]["extensionLines"]["independent"] == 11);
    CHECK(fields[8]["extensions"]["independent"]["by"] == "nobody");
    // 顶层不再有 role、done、dropped、trace、independent 和三个提示。
    for (const auto& field : fields) {
        for (const char* key : {"role", "done", "dropped", "trace", "independent", "ask", "focus", "placeholder"}) {
            INFO(key);
            CHECK(field.count(key) == 0);
        }
        CHECK(field["symmetric"].is_boolean());
        CHECK(field["extensions"].is_object());
        CHECK(field["extensionLines"].is_object());
    }
    CHECK(json[0]["issues"] == nlohmann::json::array());
    CHECK(json[0]["valid"] == true);
    server.raw().stop();
    serving.join();
}

TEST_CASE("a list intersects big id sets with conditions, paging and facets, and a projection gives fields and edges") {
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

    SECTION("hasIssues is a boolean in the body: error and warning both count") {
        // 只有 T-0003 有问题（一条警告）：错误和警告都算。
        const httplib::Result byPost = post("/api/query", R"json({"scope":{"collection":"tasks"},"hasIssues":true})json");
        REQUIRE(byPost);
        REQUIRE(byPost->status == 200);
        CHECK(json(byPost)["total"] == 1);
        CHECK(json(byPost)["items"][0]["id"] == "T-0003");
        const httplib::Result facetsPost =
            post("/api/query", R"json({"scope":{"collection":"tasks"},"groupBy":[],"hasIssues":true})json");
        REQUIRE(facetsPost);
        CHECK(facetsPost->status == 200);
        CHECK(json(facetsPost)["total"] == 1);
        const httplib::Result off = post("/api/query", R"json({"scope":{"collection":"tasks"},"hasIssues":false})json");
        REQUIRE(off);
        CHECK(json(off)["total"] == 5);
        const httplib::Result badFlag = post("/api/query", R"json({"scope":{"collection":"tasks"},"hasIssues":1})json");
        REQUIRE(badFlag);
        CHECK(badFlag->status == 400);
        CHECK(code(badFlag) == errors::kBadRequest);
    }

    SECTION("the library info carries per-collection issue counts; a single collection does not") {
        // T-0003 的悬空依赖是警告：库信息里集合带着两个计数，单取一个集合的接口不带。
        const httplib::Result info = client.Get("/api/library");
        REQUIRE(info);
        REQUIRE(info->status == 200);
        CHECK(json(info)["collections"][0]["docErrors"] == 0);
        CHECK(json(info)["collections"][0]["docWarnings"] == 1);
        const httplib::Result one = client.Get("/api/collection?name=tasks");
        REQUIRE(one);
        REQUIRE(one->status == 200);
        const nlohmann::json collection = json(one);
        CHECK(collection["docCount"] == 5);
        CHECK_FALSE(collection.contains("docErrors"));
        CHECK_FALSE(collection.contains("docWarnings"));

        // 保存把它修好：计数是读的时候从快照现算的，不用重扫就跟上。
        const nlohmann::json note = json(client.Get("/api/doc?id=T-0003"));
        const nlohmann::json patch = {{"rev", note["rev"]}, {"fields", {{"depends", nullptr}}}};
        const httplib::Result patched = client.Patch("/api/doc?id=T-0003", patch.dump(), "application/json");
        REQUIRE(patched);
        REQUIRE(patched->status == 200);
        const httplib::Result after = client.Get("/api/library");
        REQUIRE(after);
        CHECK(json(after)["collections"][0]["docErrors"] == 0);
        CHECK(json(after)["collections"][0]["docWarnings"] == 0);
    }

    SECTION("a big id set intersects conditions, sort and paging") {
        // 一千多个编号走请求体：大部分不存在，和条件的交集只剩三篇。
        nlohmann::json ids = nlohmann::json::array({"T-0001", "T-0003", "T-0004"});
        for (int i = 0; i < 1200; ++i) ids.push_back("T-9" + std::to_string(10000 + i));
        const nlohmann::json body = {
            {"scope", {{"collection", "tasks"}}},
            {"ids", ids},
            {"conditions", nlohmann::json::array({nlohmann::json{
                {"op", "in"}, {"field", "state"}, {"values", nlohmann::json::array({"todo", "done"})}}})},
            {"sort", nlohmann::json::array({"-priority"})},
            {"page", 1},
            {"pageSize", 2},
        };
        const httplib::Result docs = post("/api/query", body.dump());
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
        const httplib::Result page2 = post("/api/query", nextPage.dump());
        REQUIRE(page2);
        CHECK(json(page2)["total"] == 3);
        REQUIRE(json(page2)["items"].size() == 1);
        CHECK(json(page2)["items"][0]["id"] == "T-0003");

        // 聚合也在同一个交集里算，不带分页。
        nlohmann::json facetsBody = body;
        facetsBody.erase("sort");
        facetsBody.erase("page");
        facetsBody.erase("pageSize");
        facetsBody["groupBy"] = nlohmann::json::array();
        const httplib::Result facets = post("/api/query", facetsBody.dump());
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
        const httplib::Result none = post("/api/query", R"json({"scope":{"collection":"tasks"},"ids":[]})json");
        REQUIRE(none);
        CHECK(json(none)["total"] == 0);
        CHECK(json(none)["items"].empty());
        const httplib::Result facetsNone =
            post("/api/query", R"json({"scope":{"collection":"tasks"},"groupBy":[],"ids":[]})json");
        REQUIRE(facetsNone);
        CHECK(json(facetsNone)["total"] == 0);

        const httplib::Result all = post("/api/query", R"json({"scope":{"collection":"tasks"}})json");
        REQUIRE(all);
        CHECK(json(all)["total"] == 5);
        REQUIRE(json(all)["items"].size() == 5);
        CHECK(json(all)["items"][0]["id"] == "T-0001");
        const httplib::Result allFacets = post("/api/query", R"json({"scope":{"collection":"tasks"},"groupBy":[]})json");
        REQUIRE(allFacets);
        CHECK(json(allFacets)["total"] == 5);
    }

    SECTION("broken requests are rejected") {
        // 带 Content-Type 的写请求必须是 JSON：查询的 POST 也先过守卫。
        for (const char* path : {"/api/query"}) {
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
        const httplib::Result nullIds = post("/api/query", R"json({"scope":{"collection":"tasks"},"ids":null})json");
        REQUIRE(nullIds);
        CHECK(nullIds->status == 400);
        CHECK(code(nullIds) == errors::kBadRequest);
        const httplib::Result scalarIds = post("/api/query", R"json({"scope":{"collection":"tasks"},"ids":"T-0001"})json");
        REQUIRE(scalarIds);
        CHECK(scalarIds->status == 400);
        // 投影的字段清单每个值也必须是字段名列表，null 不当空列表收。
        const httplib::Result nullFields =
            post("/api/query", R"json({"scope":{"types":["task"]},"fields":{"task":null}})json");
        REQUIRE(nullFields);
        CHECK(nullFields->status == 400);
        CHECK(code(nullFields) == errors::kBadRequest);

        // op 只认那几种通用条件：按判断的条件由调用方先算成 ids。
        const httplib::Result badOp = post(
            "/api/query",
            R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"unreferenced","field":"task.depends"}]})json");
        REQUIRE(badOp);
        CHECK(badOp->status == 400);
        CHECK(code(badOp) == errors::kBadRequest);
    }

    SECTION("projection gives the requested fields, the real lines and the resolved edges") {
        const httplib::Result projected =
            post("/api/query",
                 R"json({"scope":{"types":["task"]},"fields":{"task":["state","priority"]},"expand":[{"relation":"task.depends"}]})json");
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
            "/api/query",
            R"json({"scope":{"types":["task"]},"fields":{"task":["state"]},"expand":[{"relation":"task.depends"},{"relation":"task.depends"}]})json");
        REQUIRE(dupRel);
        REQUIRE(dupRel->status == 200);
        CHECK(json(dupRel)["relations"].size() == 1);

        // 一个字段都不要的类型也列出它的文档：被指向的目标常常没有语义字段，到了没到和导出照样要数到它。
        const httplib::Result bare = post("/api/query", R"json({"scope":{"types":["task"]},"fields":{"task":[]}})json");
        REQUIRE(bare);
        CHECK(bare->status == 200);
        CHECK(json(bare)["docs"].size() == 5);
        CHECK(json(bare)["docs"][0]["id"] == "T-0001");
        CHECK(json(bare)["docs"][0]["fields"] == nlohmann::json::object());
        CHECK(json(bare)["docs"][0]["fieldLines"] == nlohmann::json::object());

        // 类型不存在是 404。
        const httplib::Result noType =
            post("/api/query", R"json({"scope":{"types":["nope"]},"fields":{"nope":["state"]}})json");
        REQUIRE(noType);
        CHECK(noType->status == 404);
        CHECK(code(noType) == errors::kTypeNotFound);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("a list takes only structural conditions: a judgment op in the body is a mistake, a structural one that does not fit is too") {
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
    const auto post = [&](const std::string& body) { return client.Post("/api/query", body, "application/json"); };
    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    httplib::Result ready;
    for (int i = 0; i < 100 && !ready; ++i) {
        ready = client.Get("/api/ping");
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    REQUIRE(ready);

    // op 只认那几种通用的：按判断的条件由调用方先算成 ids 走列表，写进条件里是请求写错了。
    const httplib::Result badOp = post(
        R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"unreferenced","field":"task.depends"}]})json");
    REQUIRE(badOp);
    CHECK(badOp->status == 400);
    CHECK(code(badOp) == errors::kBadRequest);
    // 结构条件照旧：没写依赖的是两篇。
    const httplib::Result unset = post(
        R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"unset","field":"depends"}]})json");
    REQUIRE(unset);
    CHECK(json(unset)["total"] == 2);
    // 结构条件写错了才是 400。
    for (const char* body : {R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"nope","values":["x"]}]})json",
                             R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"other","field":"title"}]})json"}) {
        const httplib::Result bad = post(body);
        REQUIRE(bad);
        CHECK(bad->status == 400);
        CHECK(code(bad) == errors::kBadRequest);
    }
    server.raw().stop();
    serving.join();
}

TEST_CASE("a neighbourhood gives the groups of one document or of many, and a whole relation says who points at whom") {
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

    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    // 追溯和整条关系都是一条 Query 的形状：这里按原来几个端点的样子拼请求体。
    const auto post = [&](const nlohmann::json& body) { return client.Post("/api/query", body.dump(), "application/json"); };
    const auto neighbourhood = [&](std::vector<std::string> ids, const char* grouping = "collection",
                                   std::optional<int> pageSize = 50) {
        const nlohmann::json groupBy =
            std::string(grouping) == "relation"
                ? nlohmann::json::array({"relation"})
                : (std::string(grouping) == "collection" ? nlohmann::json::array({"relation", "collection"})
                                                        : nlohmann::json::array({"relation", grouping}));
        nlohmann::json body = {
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({{{"relation", "*"}, {"direction", "both"}, {"target", ids}}})},
            {"groupBy", groupBy},
            {"fields", "compact"},
        };
        if (pageSize) body["pageSize"] = *pageSize;
        return post(body);
    };
    const auto traceOf = [&](const char* id, const char* grouping = "collection", std::optional<int> pageSize = 50) {
        return neighbourhood({id}, grouping, pageSize);
    };
    // 一批节点的组头：pageSize 0 是只要组。
    const auto heads = [&](std::vector<std::string> ids, const char* grouping = "collection") {
        return neighbourhood(std::move(ids), grouping, 0);
    };
    const auto groupsOf = [&](const httplib::Result& res) { return json(res)["items"][0]["groups"]; };
    const auto wholeOf = [&](const std::string& relation, std::optional<std::string> by = std::nullopt,
                             bool missingOnly = false) {
        nlohmann::json expand = {{"relation", relation}};
        if (by) expand["by"] = *by;
        if (missingOnly) expand["missingOnly"] = true;
        return post(nlohmann::json({
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({expand})},
            {"groupBy", nlohmann::json::array({"target"})},
            {"fields", "ids"},
        }));
    };

    SECTION("one document: every group in one answer") {
        const httplib::Result trace = traceOf("T-0001");
        REQUIRE(trace);
        CHECK(trace->status == 200);
        const nlohmann::json groups = groupsOf(trace);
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
        // 行是紧凑的，不带字段、问题、rev 和路径；也不带任何判断（作废、满足、到了没到）。
        REQUIRE(groups[0]["items"].size() == 1);
        CHECK(groups[0]["items"][0]["id"] == "T-0002");
        CHECK(groups[0]["items"][0]["title"] == "T-0002");
        // 指向不存在的编号只是警告。
        CHECK(groups[0]["items"][0]["hasErrors"] == false);
        CHECK(groups[0]["items"][0]["expandable"] == true);
        CHECK(groups[0]["items"][0].size() == 10);
        CHECK(groups[0]["missing"] == nlohmann::json::array());
        // 组上只有原始邻接（十二项外加 missingInfo）：分布、进展、阻塞、覆盖、来源、环都没有，那些由界面在投影上算。
        CHECK(groups[0].size() == 13);
        for (const char* key : {"nonDropped", "lifecycleDistribution", "progress", "blocked", "uncovered", "unsourced",
                                "pending", "cycle", "overlap", "judged", "reached"}) {
            INFO(key);
            CHECK(groups[0].count(key) == 0);
        }
        for (const char* key : {"lifecycle", "dropped", "judgment", "reached"}) {
            INFO(key);
            CHECK(groups[0]["items"][0].count(key) == 0);
        }

        CHECK(groups[1]["key"] == "down:notes:task");
        CHECK(groups[1]["side"] == "downstream");
        CHECK(groups[1]["targetTypes"] == std::vector<std::string>{"note"});
        CHECK(groups[1]["ids"].is_null());
        CHECK(groups[1]["inbound"] == nlohmann::json::array({{{"collection", "notes"}, {"type", "note"}, {"field", "task"}}}));
        CHECK(groups[1]["items"][0]["id"] == "N-0001");
        CHECK(groups[2]["key"] == "down:tasks:depends");
        // T-0002 和 T-0003 都依赖 T-0001。
        CHECK(groups[2]["total"] == 2);
        CHECK(groups[2]["items"][0]["id"] == "T-0002");
        CHECK(groups[3]["key"] == "down:@children");
        CHECK(groups[3]["kind"] == "children");
        CHECK(groups[3]["total"] == 0);
        CHECK(groups[3]["items"] == nlohmann::json::array());

        // 找不到的编号在 missing 里，不占篇数。
        const nlohmann::json broken = groupsOf(traceOf("T-0002"))[0];
        CHECK(broken["total"] == 1);
        CHECK(broken["missing"] == std::vector<std::string>{"T-0099"});

        // 没有目标、页大小越界、分组键不认识、正文不是合法 UTF-8，都是 400。
        CHECK(neighbourhood({})->status == 400);
        CHECK(code(neighbourhood({})) == errors::kBadRequest);
        CHECK(traceOf("T-0001", "collection", 501)->status == 400);
        const httplib::Result notANumber = post(nlohmann::json{
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({{{"relation", "*"}, {"direction", "both"}, {"target", nlohmann::json::array({"T-0001"})}}})},
            {"groupBy", nlohmann::json::array({"relation"})},
            {"fields", "compact"},
            {"pageSize", "x"},
        });
        CHECK(notANumber->status == 400);
        CHECK(traceOf("T-0001", "nope")->status == 400);
        CHECK(code(traceOf("T-0001", "nope")) == errors::kBadRequest);
        // 找不到的编号只是不在结果里，不再是 404。
        const httplib::Result absent = traceOf("T-0099");
        REQUIRE(absent);
        CHECK(absent->status == 200);
        CHECK(json(absent)["items"].empty());
    }

    SECTION("many documents: the groups of each, without the rows") {
        const httplib::Result batch = heads({"T-0001", "T-0099", "T-0002"});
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
        // 每个节点的组同一篇的追溯：组头、篇数和找不到的编号都在，只是没有行。
        const nlohmann::json groups = items[0]["groups"];
        REQUIRE(groups.size() == 4);
        CHECK(groups[0]["key"] == "up:depends");
        CHECK(groups[0]["total"] == 1);
        CHECK(groups[0]["items"] == nlohmann::json::array());
        // 找不到的编号照旧列出来。
        CHECK(items[1]["groups"][0]["missing"] == std::vector<std::string>{"T-0099"});
        const nlohmann::json alone = groupsOf(traceOf("T-0001"));
        for (std::size_t at = 0; at < groups.size(); ++at) {
            nlohmann::json bare = alone[at];
            bare["items"] = nlohmann::json::array();
            CHECK(groups[at] == bare);
        }
        // 依赖成环（T-0001 和 T-0002 互相依赖）不再由引擎找：接口上没有这一项。
        CHECK(items[0]["groups"][0].count("cycle") == 0);
    }

    SECTION("groups one per relation") {
        // 这里的类型都只有一个集合：组数不变，键里换成持有方的类型，入向的各项都列出来。
        const httplib::Result whole = traceOf("T-0001", "relation");
        REQUIRE(whole);
        CHECK(whole->status == 200);
        const nlohmann::json groups = groupsOf(whole);
        REQUIRE(groups.size() == 4);
        CHECK(groups[1]["key"] == "down:note:task");
        CHECK(groups[2]["key"] == "down:task:depends");
        CHECK(groups[2]["inbound"][0]["collection"] == "tasks");
        // 行、篇数和按集合分的一样。
        const nlohmann::json split = groupsOf(traceOf("T-0001"));
        CHECK(groups[2]["items"] == split[2]["items"]);
        CHECK(groupsOf(traceOf("T-0001", "collection")) == split);

        const httplib::Result batch = heads({"T-0001"}, "relation");
        REQUIRE(batch);
        const nlohmann::json bareHeads = json(batch)["items"][0]["groups"];
        REQUIRE(bareHeads.size() == groups.size());
        for (std::size_t at = 0; at < bareHeads.size(); ++at) {
            nlohmann::json bare = groups[at];
            bare["items"] = nlohmann::json::array();
            CHECK(bareHeads[at] == bare);
        }
    }

    SECTION("a neighbourhood takes one to a page of targets") {
        CHECK(heads({})->status == 400);
        CHECK(code(heads({})) == errors::kBadRequest);
        std::vector<std::string> many;
        for (int at = 0; at < 501; ++at) many.push_back("T-" + std::to_string(at));
        CHECK(heads(many)->status == 400);
        CHECK(code(heads(many)) == errors::kBadRequest);
        // 正文不是合法的 UTF-8：JSON 解析就过不去。
        const httplib::Result invalid = client.Post(
            "/api/query",
            "{\"scope\":{\"all\":true},\"expand\":[{\"relation\":\"*\",\"direction\":\"both\",\"target\":[\"\xff\"]}],"
            "\"groupBy\":[\"relation\"],\"fields\":\"compact\"}",
            "application/json");
        REQUIRE(invalid);
        CHECK(invalid->status == 400);
        CHECK(code(invalid) == errors::kBadRequest);
    }

    SECTION("one relation: who points at whom") {
        const httplib::Result relation = wholeOf("task.depends", "state");
        REQUIRE(relation);
        CHECK(relation->status == 200);
        const nlohmann::json whole = json(relation);
        CHECK(whole["relation"] == nlohmann::json({
                                     {"type", "task"},
                                     {"field", "depends"},
                                     {"list", true},
                                     {"targetTypes", nlohmann::json::array({"task"})},
                                 }));
        CHECK(whole.size() == 3);
        for (const char* key : {"unset", "unreferenced", "cycles", "unmet", "unreached"}) {
            INFO(key);
            CHECK(whole.count(key) == 0);
        }
        CHECK(whole["relation"].count("trace") == 0);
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
        CHECK(whole["missing"] ==
              nlohmann::json::array({{{"id", "T-0002"}, {"ref", "T-0099"}, {"reason", "notFound"}, {"target", ""}}}));

        // 不要 by 就没有分布。旧的 cycles 参数不再认得：写进请求体是请求写错了。
        const httplib::Result plain = wholeOf("task.depends");
        REQUIRE(plain);
        CHECK(json(plain)["groups"][0].count("distribution") == 0);
        const httplib::Result withCycles = post(nlohmann::json({
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({{{"relation", "task.depends"}}})},
            {"groupBy", nlohmann::json::array({"target"})},
            {"cycles", true},
        }));
        REQUIRE(withCycles);
        CHECK(withCycles->status == 400);

        // 没写 trace 的关系照样是一条关系。
        const httplib::Result derive = wholeOf("note.task");
        REQUIRE(derive);
        CHECK(derive->status == 200);
        CHECK(json(derive)["relation"]["list"] == false);
        CHECK(json(derive)["relation"].size() == 4);
        CHECK(json(derive)["relation"]["targetTypes"] == std::vector<std::string>{"task"});
        CHECK(json(derive)["groups"][0]["holders"] == std::vector<std::string>{"N-0001"});

        CHECK(wholeOf("")->status == 400);
        CHECK(code(wholeOf("")) == errors::kBadRequest);
        CHECK(wholeOf("task")->status == 400);
        CHECK(wholeOf(".depends")->status == 400);
        CHECK(wholeOf("task.")->status == 400);
        CHECK(wholeOf("nope.depends")->status == 404);
        CHECK(code(wholeOf("nope.depends")) == errors::kTypeNotFound);
        CHECK(wholeOf("task.title")->status == 400);
        CHECK(wholeOf("task.nope")->status == 400);
        CHECK(code(wholeOf("task.nope")) == errors::kBadRequest);
        CHECK(wholeOf("task.depends", "title")->status == 400);
        CHECK(wholeOf("task.depends", "nope")->status == 400);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("body links are one relation over http, missing alone on request, and an expansion by @links lists the sources") {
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
    const auto post = [&](const std::string& path, const nlohmann::json& body) {
        return client.Post(path, body.dump(), "application/json");
    };
    // 整条关系和邻域都是一条 Query 的形状；反向链接是 @links 上的反向展开当筛选的列表。
    const auto wholeOf = [&](const std::string& relation, std::optional<std::string> by = std::nullopt,
                             bool missingOnly = false) {
        nlohmann::json expand = {{"relation", relation}};
        if (by) expand["by"] = *by;
        if (missingOnly) expand["missingOnly"] = true;
        return post("/api/query", nlohmann::json({
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({expand})},
            {"groupBy", nlohmann::json::array({"target"})},
            {"fields", "ids"},
        }));
    };
    const auto traceOf = [&](const char* id) {
        return post("/api/query", nlohmann::json{
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({{{"relation", "*"}, {"direction", "both"}, {"target", nlohmann::json::array({id})}}})},
            {"groupBy", nlohmann::json::array({"relation", "collection"})},
            {"fields", "compact"},
            {"pageSize", 50},
        });
    };
    const auto groupsOf = [&](const httplib::Result& res) { return json(res)["items"][0]["groups"]; };
    const auto backlinksOf = [&](const char* id, const char* path = "/api/query") {
        return post(path, nlohmann::json{
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({{{"relation", "@links"}, {"direction", "reverse"}, {"target", nlohmann::json::array({id})}}})},
            {"sort", nlohmann::json::array({"id"})},
        });
    };
    const auto groupOf = [](const nlohmann::json& groups, const char* key) {
        for (const auto& group : groups) {
            if (group["key"] == key) return group;
        }
        return nlohmann::json();
    };

    SECTION("the whole relation is grouped by the linked document and judges nothing") {
        const httplib::Result whole = wholeOf("note.@links");
        REQUIRE(whole);
        CHECK(whole->status == 200);
        const nlohmann::json body = json(whole);
        CHECK(body["relation"] == nlohmann::json({{"type", "note"}, {"field", "@links"}, {"list", true},
                                                   {"targetTypes", nlohmann::json::array()}}));
        REQUIRE(body["groups"].size() == 1);
        CHECK(body["groups"][0]["id"] == "T-0001");
        CHECK(body["groups"][0]["holders"] == nlohmann::json::array({"N-0001"}));
        CHECK(body["missing"] == nlohmann::json::array());
        // 只有邻接和断链：没有清单、没有环、没有任何判断，键都不出现。
        CHECK(body.size() == 3);
        // 来源类型没有枚举字段：by 写什么都不行。
        CHECK(wholeOf("note.@links", "state")->status == 400);
    }

    SECTION("missing only: no groups, on the links relation and on a field relation alike") {
        const httplib::Result links = wholeOf("task.@links", std::nullopt, true);
        REQUIRE(links);
        CHECK(links->status == 200);
        const nlohmann::json body = json(links);
        CHECK(body["groups"] == nlohmann::json::array());
        REQUIRE(body["missing"].size() == 1);
        CHECK(body["missing"][0] == nlohmann::json({{"id", "T-0001"}, {"ref", "T-0099.md"},
                                                     {"reason", "notFound"}, {"target", ""}}));

        const httplib::Result field = wholeOf("task.depends", "state", true);
        REQUIRE(field);
        const nlohmann::json depedency = json(field);
        CHECK(depedency["groups"] == nlohmann::json::array());
        REQUIRE(depedency["missing"].size() == 1);
        CHECK(depedency["missing"][0]["ref"] == "T-0099");
        // 不带 missingOnly 的同一个请求照常给组。
        CHECK(json(wholeOf("note.@links"))["groups"].size() == 1);
    }

    SECTION("the trace of a document carries the groups with kind links") {
        const nlohmann::json from = groupsOf(traceOf("T-0001"));
        const nlohmann::json up = groupOf(from, "up:@links");
        REQUIRE_FALSE(up.is_null());
        CHECK(up["kind"] == "links");
        CHECK(up["side"] == "upstream");
        CHECK(up["holderType"] == "task");
        CHECK(up["field"] == "");
        CHECK(up["ids"].is_null());
        CHECK(up["targetTypes"] == nlohmann::json::array({"note"}));
        REQUIRE(up["items"].size() == 1);
        CHECK(up["items"][0]["id"] == "N-0001");
        CHECK(up["missing"] == nlohmann::json::array({"T-0099.md"}));
        CHECK(up["missingInfo"][0] == nlohmann::json({{"ref", "T-0099.md"}, {"reason", "notFound"}, {"target", ""}}));
        // 备注从正文链到它：下游那一组列的是备注。
        const nlohmann::json mine = groupOf(from, "down:@links");
        REQUIRE_FALSE(mine.is_null());
        REQUIRE(mine["items"].size() == 1);
        CHECK(mine["items"][0]["id"] == "N-0001");

        const nlohmann::json to = groupsOf(traceOf("N-0001"));
        const nlohmann::json down = groupOf(to, "down:@links");
        REQUIRE_FALSE(down.is_null());
        CHECK(down["kind"] == "links");
        CHECK(down["side"] == "downstream");
        CHECK(down["holderType"] == "");
        REQUIRE(down["items"].size() == 1);
        CHECK(down["items"][0]["id"] == "T-0001");
    }

    SECTION("the sources of the body links here are a list over the @links expansion") {
        const httplib::Result sources = backlinksOf("T-0001");
        REQUIRE(sources);
        CHECK(sources->status == 200);
        const nlohmann::json body = json(sources)["items"];
        REQUIRE(body.size() == 1);
        CHECK(body[0]["id"] == "N-0001");
        CHECK(body[0]["type"] == "note");
        // 形状和列表里的摘要一样，带字段。
        CHECK(body[0]["fields"]["title"] == "N-0001");

        const httplib::Result other = backlinksOf("N-0001");
        REQUIRE(other);
        const nlohmann::json otherBody = json(other)["items"];
        REQUIRE(otherBody.size() == 1);
        CHECK(otherBody[0]["id"] == "T-0001");

        // 保存正文把 N-0001 里的链接去掉：换入快照后不重扫看不到来源，强制重扫复用缓存条目也不会丢这个变化。
        const nlohmann::json note = json(get("/api/doc?id=N-0001"));
        const nlohmann::json patch = {{"rev", note["rev"]}, {"body", "不再链任何任务。\n"}};
        const httplib::Result patched = client.Patch("/api/doc?id=N-0001", patch.dump(), "application/json");
        REQUIRE(patched);
        REQUIRE(patched->status == 200);
        CHECK(json(backlinksOf("T-0001"))["items"].empty());
        CHECK(json(backlinksOf("T-0001", "/api/query?refresh=1"))["items"].empty());

        // 在外部直接改盘：backlinks 的 refresh=1 要真的重扫才看得到；再重扫一次也还在。
        dir.write("notes/N-0001.md", "---\ntype: note\ntitle: N-0001\n---\n又链回 [任务](T-0001.md) 了。\n");
        const httplib::Result refreshed = backlinksOf("T-0001", "/api/query?refresh=1");
        REQUIRE(refreshed);
        REQUIRE(json(refreshed)["items"].size() == 1);
        CHECK(json(refreshed)["items"][0]["id"] == "N-0001");
        const httplib::Result again = backlinksOf("T-0001", "/api/query?refresh=1");
        REQUIRE(again);
        CHECK(json(again)["items"].size() == 1);

        // 找不到的文档只是没有来源，不是错。
        const httplib::Result missing = backlinksOf("T-9999");
        REQUIRE(missing);
        CHECK(missing->status == 200);
        CHECK(json(missing)["items"].empty());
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
        // 引擎解释的 of 照旧在顶层；trace、done 只在 extensions 里，顶层没有它们。
        CHECK(dependsField["of"] == nlohmann::json::array({"task"}));
        CHECK(dependsField.count("trace") == 0);
        CHECK(stateField.count("done") == 0);
    }

    SECTION("the types list is revalidated by its etag: unchanged means 304 without a body") {
        const httplib::Result first = client.Get("/api/types?lang=en");
        REQUIRE(first);
        REQUIRE(first->status == 200);
        REQUIRE(first->has_header("ETag"));
        CHECK(first->get_header_value("Cache-Control") == "no-cache");
        const std::string etag = first->get_header_value("ETag");
        // 带着标签再问：304，没有正文，标签照给。
        httplib::Headers ask;
        ask.emplace("If-None-Match", etag);
        const httplib::Result same = client.Get("/api/types?lang=en", ask);
        REQUIRE(same);
        CHECK(same->status == 304);
        CHECK(same->body.empty());
        CHECK(same->get_header_value("ETag") == etag);
        // 弱比较：带 W/ 前缀也算同一个。
        httplib::Headers weak;
        weak.emplace("If-None-Match", "W/" + etag);
        REQUIRE(client.Get("/api/types?lang=en", weak));
        CHECK(client.Get("/api/types?lang=en", weak)->status == 304);
        // 类型文件改了（强制重扫之后）：新标签，整份。
        dir.write("types/note.yaml", "fields:\n  title: { type: string, required: true }\n  body: { type: string }\n");
        httplib::Headers stale;
        stale.emplace("If-None-Match", etag);
        const httplib::Result changed = client.Get("/api/types?lang=en&refresh=1", stale);
        REQUIRE(changed);
        CHECK(changed->status == 200);
        REQUIRE(changed->get_header_value("ETag") != etag);
        CHECK_FALSE(changed->body.empty());
        // 再问一次就是 304 了。
        httplib::Headers fresh;
        fresh.emplace("If-None-Match", changed->get_header_value("ETag"));
        REQUIRE(client.Get("/api/types?lang=en", fresh));
        CHECK(client.Get("/api/types?lang=en", fresh)->status == 304);
    }

    server.raw().stop();
    serving.join();
}

TEST_CASE("rows come from a list over ids, and the folder hierarchy is one relation") {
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

    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const auto code = [&](const httplib::Result& res) { return json(res)["code"].get<std::string>(); };
    const auto post = [&](const nlohmann::json& body) { return client.Post("/api/query", body.dump(), "application/json"); };
    // 按编号取行是编号集加紧凑行的列表：快照顺序的一页，顺序照请求由调用方排。
    const auto rowsOf = [&](std::vector<std::string> ids, std::optional<std::string> by = std::nullopt) {
        nlohmann::json body = {{"scope", {{"all", true}}}, {"ids", ids}, {"fields", "compact"}, {"pageSize", 500}};
        if (by) body["by"] = *by;
        return post(body);
    };
    const auto wholeOf = [&](const std::string& relation, std::optional<std::string> by = std::nullopt) {
        nlohmann::json expand = {{"relation", relation}};
        if (by) expand["by"] = *by;
        return post(nlohmann::json({
            {"scope", {{"all", true}}},
            {"expand", nlohmann::json::array({expand})},
            {"groupBy", nlohmann::json::array({"target"})},
            {"fields", "ids"},
        }));
    };

    SECTION("rows by id: a page in snapshot order, ids that are not there left out") {
        const httplib::Result rows = rowsOf({"T-0003", "T-0099", "T-0001"});
        REQUIRE(rows);
        CHECK(rows->status == 200);
        const nlohmann::json body = json(rows);
        REQUIRE(body.size() == 4);
        REQUIRE(body["items"].size() == 2);
        // 快照顺序（集合名、编号），不是请求里的顺序；调用方按自己的顺序排回去。
        CHECK(body["items"][0]["id"] == "T-0001");
        CHECK(body["items"][0]["title"] == "T-0001");
        CHECK(body["items"][0]["folder"] == "");
        CHECK(body["items"][1]["id"] == "T-0003");
        CHECK(body["items"][1]["folder"] == "T-0042");
        // 行是紧凑的，和单篇追溯里的行一样是这十项；状态不带，要状态就给 by。
        CHECK(body["items"][0].size() == 10);
        CHECK_FALSE(body["items"][0].contains("lifecycle"));

        // by 显式指定另一个枚举字段时，它的取值放在 value 里；类型里没有这个字段、或者它不是枚举字段时不带 value，不报错。
        const nlohmann::json byPriority = json(rowsOf({"T-0001", "T-0002"}, "priority"));
        REQUIRE(byPriority["items"].size() == 2);
        CHECK(byPriority["items"][0]["value"] == "high");
        CHECK(byPriority["items"][1]["value"] == "");
        // 状态取哪个字段由界面按类型声明挑：by=state 时 value 就是它。
        CHECK(json(rowsOf({"T-0001"}, "state"))["items"][0]["value"] == "done");
        CHECK_FALSE(json(rowsOf({"T-0001"}, "title"))["items"][0].contains("value"));
        // 空的编号集是空页；by 只跟紧凑行走。
        CHECK(json(rowsOf({}))["items"].empty());
        const httplib::Result byOnFull = post(nlohmann::json({
            {"scope", {{"all", true}}}, {"ids", nlohmann::json::array({"T-0001"})}, {"by", "state"}}));
        REQUIRE(byOnFull);
        CHECK(byOnFull->status == 400);
        CHECK(code(byOnFull) == errors::kBadRequest);
    }

    SECTION("the folder hierarchy: parents with their children, missing parents in missing") {
        const httplib::Result relation = wholeOf("task.@children", "state");
        REQUIRE(relation);
        CHECK(relation->status == 200);
        const nlohmann::json whole = json(relation);
        CHECK(whole["relation"] == nlohmann::json({
                                     {"type", "task"},
                                     {"field", "@children"},
                                     {"list", true},
                                     {"targetTypes", nlohmann::json::array({"task"})},
                                 }));
        REQUIRE(whole["groups"].size() == 1);
        CHECK(whole["groups"][0]["id"] == "T-0001");
        CHECK(whole["groups"][0]["total"] == 1);
        CHECK(whole["groups"][0]["holders"] == std::vector<std::string>{"T-0002"});
        CHECK(whole["groups"][0]["distribution"] ==
              nlohmann::json({{"field", "state"},
                              {"values", {{{"value", "todo"}, {"count", 1}}, {{"value", "done"}, {"count", 0}}}},
                              {"unset", 0}}));
        CHECK(whole["missing"] ==
            nlohmann::json::array({{{"id", "T-0003"}, {"ref", "T-0042"}, {"reason", "notFound"}, {"target", ""}}}));
        CHECK(whole.size() == 3);

        // 写错的照旧是那两种错。
        CHECK(wholeOf("nope.@children")->status == 404);
        CHECK(code(wholeOf("nope.@children")) == errors::kTypeNotFound);
        CHECK(wholeOf("task.@children", "title")->status == 400);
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
    // 紧挨着的端口也可能被别的进程占着：依次往下试，绑上哪一个都算。
    int next = 0;
    for (int candidate = port + 1; candidate <= port + 10 && next == 0; ++candidate) {
        if (b.bindPort(candidate)) next = candidate;
    }
    REQUIRE(next != 0);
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
    const auto post = [&](const std::string& body) { return client.Post("/api/query?lang=en", body, "application/json"); };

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
    const httplib::Result any = post(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"assignee","values":["bob"]}]})json");
    REQUIRE(any);
    CHECK(json(any)["total"] == 1);
    CHECK(json(any)["items"][0]["id"] == "T-0001");
    const httplib::Result either = post(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"assignee","values":["carol","bob"]}]})json");
    REQUIRE(either);
    CHECK(json(either)["total"] == 2);
    const httplib::Result both = post(R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"has","field":"assignee","values":["alice","bob"]}]})json");
    REQUIRE(both);
    CHECK(json(both)["total"] == 1);
    const httplib::Result sorted = post(R"json({"scope":{"collection":"tasks"},"sort":["assignee"]})json");
    REQUIRE(sorted);
    CHECK(sorted->status == 400);

    // 聚合按人计数。
    const httplib::Result facets = post(R"json({"scope":{"collection":"tasks"},"groupBy":[]})json");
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
    const auto post = [&](const char* path, const std::string& body) {
        return client.Post(path, body, "application/json");
    };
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

        const httplib::Result docs = post(
            "/api/query?lang=zh-CN",
            R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"state","values":["doing"]}]})json");
        REQUIRE(docs);
        REQUIRE(json(docs)["items"].size() == 1);
        CHECK(json(docs)["items"][0]["id"] == "T-0002");
        CHECK(json(docs)["total"] == 1);

        // 引用字段的候选值：一个集合里编号正常的文档，只有编号和标题，不分页。
        const httplib::Result titles = post("/api/query", R"json({"scope":{"collection":"tasks"},"fields":"titles"})json");
        REQUIRE(titles);
        CHECK(titles->status == 200);
        REQUIRE(json(titles)["items"].size() == 2);
        CHECK(json(titles)["items"][0] == nlohmann::json({{"id", "T-0001"}, {"title", "任务 T-0001"}}));
        CHECK(json(titles)["items"][1]["id"] == "T-0002");
        CHECK(post("/api/query", R"json({"scope":{"all":true},"fields":"titles"})json")->status == 400);
        CHECK(post("/api/query", R"json({"scope":{"collection":"nope"},"fields":"titles"})json")->status == 404);

        // 兜底条件 other.<字段>：两篇的状态都在取值表里，“其他”里一篇也没有。参数不被当成没看见：不认的话会列出两篇。
        const httplib::Result other = post(
            "/api/query", R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"other","field":"state"}]})json");
        REQUIRE(other);
        CHECK(other->status == 200);
        CHECK(json(other)["total"] == 0);
        // 只对枚举字段成立。
        const httplib::Result otherOnText = post(
            "/api/query", R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"other","field":"title"}]})json");
        REQUIRE(otherOnText);
        CHECK(otherOnText->status == 400);
        CHECK(code(otherOnText) == errors::kBadRequest);

        const auto entryOf = [](const nlohmann::json& entries, const char* key, const char* value) {
            for (const auto& entry : entries) {
                if (entry[key] == value) return entry;
            }
            return nlohmann::json();
        };

        const httplib::Result facets = post("/api/query", R"json({"scope":{"collection":"tasks"},"groupBy":[]})json");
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
        const httplib::Result docs = post("/api/query", R"json({"scope":{"collection":"tasks"}})json");
        REQUIRE(docs);
        CHECK(docs->status == 200);
        CHECK(json(docs)["total"] == 2);
        CHECK(json(get("/api/library"))["collections"][0]["configError"] == true);
        const httplib::Result doc = get("/api/doc?id=T-0001");
        REQUIRE(doc);
        CHECK(doc->status == 200);
        CHECK(json(doc)["editability"] == "configError");
    }

    SECTION("a body that is not UTF-8 is a bad request") {
        // 条件里的字段名和值会原样进错误对象。请求体不是合法 UTF-8 的话 JSON 解析就过不去，报 400，不会以 500 结束。
        for (const std::string& body :
             {std::string("{\"scope\":{\"collection\":\"tasks\"},\"conditions\":[{\"op\":\"in\",\"field\":\"\xff\",\"values\":[\"a\"]}]}"),
              std::string("{\"scope\":{\"collection\":\"tasks\"},\"conditions\":[{\"op\":\"in\",\"field\":\"state\",\"values\":[\"\xff\"]}]}"),
              std::string("{\"scope\":{\"collection\":\"tasks\"},\"\xfe\":1}")}) {
            INFO(body.size());
            const httplib::Result res = post("/api/query", body);
            REQUIRE(res);
            CHECK(res->status == 400);
            CHECK(code(res) == errors::kBadRequest);
        }
        // 字段不存在报的是这个字段。
        const httplib::Result badValue = post(
            "/api/query", R"json({"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"nope","values":["x"]}]})json");
        REQUIRE(badValue);
        CHECK(badValue->status == 400);
        CHECK(json(badValue)["params"]["field"] == "nope");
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

        // 旧 rev 删除也是冲突，响应里带当前的 rev，文件不动。
        const httplib::Result staleDelete = client.Delete("/api/doc?id=T-0003&rev=" + rev);
        REQUIRE(staleDelete);
        CHECK(staleDelete->status == 409);
        CHECK(code(staleDelete) == errors::kRevConflict);
        CHECK(json(staleDelete)["params"]["rev"] == finalRev);
        CHECK(std::filesystem::exists(dir.file("tasks/T-0003.md")));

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

    SECTION("a document can be moved under another document") {
        const auto revOf = [&](const char* id) {
            return json(client.Get(std::string("/api/doc?id=") + id))["rev"].get<std::string>();
        };
        const auto move = [&](const std::string& query) {
            return client.Post("/api/doc/move?" + query, "{}", "application/json");
        };

        // 挪到 T-0002 下面：200，响应和保存的同形（挪完的这一篇，不带正文），rev 不变。
        const std::string rev = revOf("T-0001");
        const httplib::Result moved = move("id=T-0001&folder=T-0002&rev=" + rev);
        REQUIRE(moved);
        CHECK(moved->status == 200);
        CHECK(json(moved)["id"] == "T-0001");
        CHECK(json(moved)["folder"] == "T-0002");
        CHECK(json(moved)["parentNumber"] == "T-0002");
        CHECK(json(moved)["childFolder"] == "T-0002/T-0001");
        CHECK(json(moved)["rev"] == rev);
        CHECK_FALSE(json(moved).contains("body"));
        CHECK_FALSE(std::filesystem::exists(dir.file("tasks/T-0001.md")));
        CHECK(std::filesystem::exists(dir.file("tasks/T-0002/T-0001.md")));
        // 不带 refresh 也读得到新位置：挪完就重扫过。
        CHECK(json(get("/api/doc?id=T-0001"))["path"] == "tasks/T-0002/T-0001.md");

        // folder 不写就是集合根。
        const httplib::Result back = move("id=T-0001&rev=" + rev);
        REQUIRE(back);
        CHECK(back->status == 200);
        CHECK(json(back)["folder"] == "");
        CHECK(std::filesystem::exists(dir.file("tasks/T-0001.md")));

        // 缺参数 400；rev 不对 409 并带当前的 rev；找不到 404；自己的子文件夹、不是 UTF-8 都是 400。都没动。
        CHECK(move("folder=T-0002&rev=" + rev)->status == 400);
        CHECK(move("id=T-0001")->status == 400);
        const httplib::Result conflict = move("id=T-0001&folder=T-0002&rev=stale");
        REQUIRE(conflict);
        CHECK(conflict->status == 409);
        CHECK(code(conflict) == errors::kRevConflict);
        CHECK(json(conflict)["params"]["rev"] == rev);
        CHECK(move("id=T-9999&folder=T-0002&rev=" + rev)->status == 404);
        CHECK(move("id=T-0001&folder=T-0001&rev=" + rev)->status == 400);
        CHECK(move("id=T-0001&folder=%FF&rev=" + rev)->status == 400);
        CHECK(std::filesystem::exists(dir.file("tasks/T-0001.md")));

        // 带请求体的写请求仍然要求 JSON。
        const httplib::Result plain = client.Post("/api/doc/move?id=T-0001&rev=" + rev, "x", "text/plain");
        REQUIRE(plain);
        CHECK(plain->status == 403);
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
        const httplib::Result badPage = post("/api/query", R"json({"scope":{"collection":"tasks"},"page":0})json");
        REQUIRE(badPage);
        CHECK(badPage->status == 400);
        CHECK(code(badPage) == errors::kBadRequest);
        const httplib::Result noScope = post("/api/query", R"json({"q":"x"})json");
        REQUIRE(noScope);
        CHECK(noScope->status == 400);
        CHECK(json(noScope)["params"]["param"] == "scope");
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

        // 扩展名不分大小写：大写的 .PNG 照样按图片内联提供，不带下载头。
        dir.write("files/PIC.PNG", "png");
        const httplib::Result upper = get("/raw/files/PIC.PNG");
        REQUIRE(upper);
        CHECK(upper->status == 200);
        CHECK(upper->get_header_value("Content-Type").rfind("image/png", 0) == 0);
        CHECK_FALSE(upper->has_header("Content-Disposition"));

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

        // 附件也带校验器：带着回来的 ETag 再要一次，对得上就是 304，不带正文。换了文件标签就换。
        const std::string etag = image->get_header_value("ETag");
        REQUIRE_FALSE(etag.empty());
        CHECK(image->get_header_value("Cache-Control") == "no-cache");
        httplib::Headers headers;
        headers.emplace("If-None-Match", etag);
        const httplib::Result cached = client.Get("/raw/files/a.png", headers);
        REQUIRE(cached);
        CHECK(cached->status == 304);
        CHECK(cached->body.empty());
        CHECK(cached->get_header_value("ETag") == etag);
        dir.write("files/a.png", "png2");
        const httplib::Result replaced = client.Get("/raw/files/a.png", headers);
        REQUIRE(replaced);
        CHECK(replaced->status == 200);
        CHECK(replaced->body == "png2");
        CHECK(replaced->get_header_value("ETag") != etag);
        // 只能下载的那些也照样能协商：协商成功就不带下载头，正文也不发。
        dir.write("files/doc.svg", "<svg onload=\"alert(1)\"></svg>changed");
        const httplib::Result svgAgain = get("/raw/files/doc.svg");
        httplib::Headers svgHeaders;
        svgHeaders.emplace("If-None-Match", svgAgain->get_header_value("ETag"));
        CHECK(client.Get("/raw/files/doc.svg", svgHeaders)->status == 304);

        // 续传带 If-Range：校验器还是换掉之前那个，对不上，Range 不套用，回整包 200，续传的不会接成新旧两截；
        // 对得上才给那一段。写日期或弱标签的也对不上。
        const auto ranged = [&](const std::string& validator) {
            httplib::Headers headers;
            headers.emplace("Range", "bytes=0-1");
            headers.emplace("If-Range", validator);
            return client.Get("/raw/files/a.png", headers);
        };
        const httplib::Result whole = ranged(etag);
        REQUIRE(whole);
        CHECK(whole->status == 200);
        CHECK(whole->body == "png2");
        CHECK(ranged("Wed, 21 Oct 2015 07:28:00 GMT")->status == 200);
        CHECK(ranged("W/" + replaced->get_header_value("ETag"))->status == 200);
        const httplib::Result part = ranged(replaced->get_header_value("ETag"));
        REQUIRE(part);
        CHECK(part->status == 206);
        CHECK(part->body == "pn");
    }

    SECTION("a presentation's web directory is served under its prefix") {
        const httplib::Result index = get("/tracker/");
        REQUIRE(index);
        CHECK(index->status == 200);
        CHECK(index->get_header_value("Content-Type") == "text/html; charset=utf-8");
        CHECK(index->body == "<!doctype html><title>app</title>");
        CHECK(index->get_header_value("Cache-Control") == "no-cache");

        // 协商缓存：带回来的 ETag 对得上就回 304，不带正文。按弱比较，W/"x" 和 "x" 算相等；* 对谁都成立；列表里有它也成立。
        const auto withTag = [&](const char* path, const std::string& tag) {
            httplib::Headers headers;
            headers.emplace("If-None-Match", tag);
            return client.Get(path, headers);
        };
        const std::string etag = index->get_header_value("ETag");
        REQUIRE_FALSE(etag.empty());
        const httplib::Result cached = withTag("/tracker/", etag);
        REQUIRE(cached);
        CHECK(cached->status == 304);
        CHECK(cached->body.empty());
        CHECK(cached->get_header_value("ETag") == etag);
        CHECK(cached->get_header_value("Cache-Control") == "no-cache");
        CHECK(withTag("/tracker/", "W/" + etag)->status == 304);
        CHECK(withTag("/tracker/", "*")->status == 304);
        CHECK(withTag("/tracker/", "\"other\", " + etag)->status == 304);
        // 写坏了的（没引号、引号没闭合）当成对不上，照常给正文，不能当成 304。
        CHECK(withTag("/tracker/", "junk")->status == 200);
        CHECK(withTag("/tracker/", "\"unterminated")->status == 200);
        // 对不上照常给正文；单页应用的回退走同一个文件，同样能协商。
        const httplib::Result stale = withTag("/tracker/", "\"other\"");
        REQUIRE(stale);
        CHECK(stale->status == 200);
        CHECK(stale->body == "<!doctype html><title>app</title>");
        CHECK(withTag("/tracker/d?id=T-0001", etag)->status == 304);
        // 文件换了，标签跟着换：缓存的那份作废。
        const httplib::Result script = get("/tracker/app.js");
        REQUIRE(script);
        CHECK(withTag("/tracker/app.js", script->get_header_value("ETag"))->status == 304);
        dir.write("plugins/tracker/web/app.js", "console.log(1); // replaced");
        const httplib::Result replaced = withTag("/tracker/app.js", script->get_header_value("ETag"));
        REQUIRE(replaced);
        CHECK(replaced->status == 200);
        CHECK(replaced->get_header_value("ETag") != script->get_header_value("ETag"));

        // 构建产物里带哈希文件名的资源在 assets/ 下：内容变了名字就变，可以一直缓存，连协商都不必。
        dir.write("plugins/tracker/web/assets/index-abc123.js", "console.log(1);");
        const httplib::Result asset = get("/tracker/assets/index-abc123.js");
        REQUIRE(asset);
        CHECK(asset->status == 200);
        CHECK(asset->get_header_value("Cache-Control") == "public, max-age=31536000, immutable");
        CHECK(asset->get_header_value("Content-Type") == "text/javascript; charset=utf-8");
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

TEST_CASE("a projection that asks with since gets only what changed, and the whole when the engine cannot reach back") {
    test::TempDir dir;
    dir.write("types/task.yaml",
              "fields:\n"
              "  title: { type: string, required: true }\n"
              "  state: { type: enum, values: [todo, done], done: [done] }\n"
              "  depends: { type: refs, of: task }\n");
    dir.write("tasks/collection.yaml", "type: task\nidPrefix: T\n");
    const auto task = [](const char* id, const char* state, const char* depends) {
        return std::string("---\ntype: task\ntitle: ") + id + "\nstate: " + state + "\ndepends: [" + depends +
               "]\n---\n正文。\n";
    };
    dir.write("tasks/T-0001.md", task("T-0001", "todo", "T-0002"));
    dir.write("tasks/T-0002.md", task("T-0002", "todo", ""));
    dir.write("tasks/T-0003.md", task("T-0003", "done", "T-0001"));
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

    const auto json = [](const httplib::Result& res) { return nlohmann::json::parse(res->body); };
    const nlohmann::json ask = {
        {"scope", {{"types", {"task"}}}},
        {"fields", {{"task", {"state", "depends"}}}},
        {"expand", nlohmann::json::array({{{"relation", "task.depends"}}})},
    };
    const auto post = [&](const nlohmann::json& body, bool refresh = false) {
        return client.Post(refresh ? "/api/query?refresh=1" : "/api/query", body.dump(), "application/json");
    };
    // 问 since：把手里那份的版本令牌原样带上。
    const auto since = [&](const std::string& version) {
        nlohmann::json body = ask;
        body["since"] = version;
        return body;
    };
    // 同一个 epoch 里更大的序号：形状合法，但引擎没走到那儿，应当覆盖不到。
    const auto bumped = [](const std::string& token, std::uint64_t by) {
        const std::size_t colon = token.find(':');
        return token.substr(0, colon + 1) + std::to_string(std::stoull(token.substr(colon + 1)) + by);
    };
    // 按增量的规则把整份修补一遍：文档按 id 换，每条关系里持有方变化了的旧边去掉再并入新边。
    const auto merged = [](nlohmann::json whole, const nlohmann::json& delta) {
        REQUIRE(delta["delta"] == true);
        std::set<std::string> changed;
        for (const auto& doc : delta["docs"]) {
            changed.insert(doc["id"].get<std::string>());
            bool replaced = false;
            for (auto& old : whole["docs"]) {
                if (old["id"] == doc["id"]) {
                    old = doc;
                    replaced = true;
                }
            }
            CHECK(replaced);
        }
        nlohmann::json kept = nlohmann::json::array();
        for (const auto& edge : whole["relations"][0]["edges"]) {
            if (!changed.contains(edge[0].get<std::string>())) kept.push_back(edge);
        }
        for (const auto& edge : delta["relations"][0]["edges"]) kept.push_back(edge);
        // 修补之后的边不保证还是整份那个顺序，比之前两边都排一下。
        std::sort(kept.begin(), kept.end(), [](const nlohmann::json& a, const nlohmann::json& b) { return a.dump() < b.dump(); });
        whole["relations"][0]["edges"] = kept;
        whole["version"] = delta["version"];
        whole.erase("delta");
        return whole;
    };
    const auto sortedEdges = [](nlohmann::json projection) {
        auto& edges = projection["relations"][0]["edges"];
        std::sort(edges.begin(), edges.end(), [](const nlohmann::json& a, const nlohmann::json& b) { return a.dump() < b.dump(); });
        return projection;
    };
    const auto patchFields = [&](const char* id, nlohmann::json fields) {
        const nlohmann::json doc = json(client.Get(std::string("/api/doc?id=") + id));
        const nlohmann::json patch = {{"rev", doc["rev"]}, {"fields", std::move(fields)}};
        const httplib::Result patched = client.Patch(std::string("/api/doc?id=") + id, patch.dump(), "application/json");
        REQUIRE(patched);
        REQUIRE(patched->status == 200);
    };

    // 整份：没有 delta 键，带着版本号。
    const httplib::Result first = post(ask);
    REQUIRE(first);
    REQUIRE(first->status == 200);
    const nlohmann::json whole = json(first);
    REQUIRE(whole["docs"].size() == 3);
    CHECK_FALSE(whole.contains("delta"));
    const std::string v1 = whole["version"].get<std::string>();
    REQUIRE_FALSE(v1.empty());
    REQUIRE(ProjectionLog::wellFormed(v1));

    SECTION("nothing changed since: an empty delta at the same version") {
        const httplib::Result again = post(since(v1));
        REQUIRE(again);
        REQUIRE(again->status == 200);
        const nlohmann::json body = json(again);
        CHECK(body["delta"] == true);
        CHECK(body["version"] == v1);
        CHECK(body["docs"] == nlohmann::json::array());
        REQUIRE(body["relations"].size() == 1);
        CHECK(body["relations"][0]["relation"] == "task.depends");
        CHECK(body["relations"][0]["edges"] == nlohmann::json::array());
    }

    SECTION("a save swaps one document in: the delta carries it and its edges, and patched it equals the whole") {
        patchFields("T-0002", {{"depends", {"T-0001"}}});

        const httplib::Result incremental = post(since(v1));
        REQUIRE(incremental);
        REQUIRE(incremental->status == 200);
        const nlohmann::json delta = json(incremental);
        CHECK(delta["delta"] == true);
        const std::string saved = delta["version"].get<std::string>();
        CHECK(ProjectionLog::wellFormed(saved));
        CHECK(saved != v1);
        REQUIRE(delta["docs"].size() == 1);
        CHECK(delta["docs"][0]["id"] == "T-0002");
        CHECK(delta["docs"][0]["fields"]["depends"] == nlohmann::json::array({"T-0001"}));
        // 只有持有方变化了的边：T-0001 和 T-0003 的边没动，不在里面。
        CHECK(delta["relations"][0]["edges"] == nlohmann::json::array({nlohmann::json::array({"T-0002", "T-0001"})}));

        // 不带 since 取整份，和修补出来的相同。
        const httplib::Result full = post(ask);
        REQUIRE(full);
        CHECK(sortedEdges(json(full)) == merged(whole, delta));
        // 从增量的版本再问：什么都没变。
        const nlohmann::json none = json(post(since(saved)));
        CHECK(none["delta"] == true);
        CHECK(none["docs"] == nlohmann::json::array());

        // since 只认字符串令牌；不是字符串、或者形状不对的字符串都是请求写错。
        for (const char* bad : {"-1", "\"1\"", "1.5", "true", "[]", "\"bad\"", "\"e1:\""}) {
            INFO(bad);
            nlohmann::json body = ask;
            body["since"] = nlohmann::json::parse(bad);
            const httplib::Result rejected = post(body);
            REQUIRE(rejected);
            CHECK(rejected->status == 400);
        }
        // 形状对但 epoch 不是这个引擎的：覆盖不到，照常回整份。
        CHECK_FALSE(json(post(since("deadbeef:1"))).contains("delta"));
        // null 等于没带：整份。
        nlohmann::json nullSince = ask;
        nullSince["since"] = nullptr;
        CHECK_FALSE(json(post(nullSince)).contains("delta"));
    }

    SECTION("a rescan that finds an edited file swaps it in too, and the delta reports it") {
        dir.write("tasks/T-0003.md", task("T-0003", "todo", "T-0002"));
        const httplib::Result incremental = post(since(v1), true);
        REQUIRE(incremental);
        REQUIRE(incremental->status == 200);
        const nlohmann::json delta = json(incremental);
        CHECK(delta["delta"] == true);
        REQUIRE(delta["docs"].size() == 1);
        CHECK(delta["docs"][0]["id"] == "T-0003");
        CHECK(delta["docs"][0]["fields"]["state"] == "todo");
        CHECK(delta["relations"][0]["edges"] == nlohmann::json::array({nlohmann::json::array({"T-0003", "T-0002"})}));
        const httplib::Result full = post(ask);
        REQUIRE(full);
        CHECK(sortedEdges(json(full)) == merged(whole, delta));
        // 什么都没变的强制重扫不记新版本：再问还是空的增量。
        REQUIRE(post(ask, true));
        const nlohmann::json none = json(post(since(delta["version"].get<std::string>())));
        CHECK(none["delta"] == true);
        CHECK(none["docs"] == nlohmann::json::array());
    }

    SECTION("saving the same document twice still reports that document once in the delta") {
        patchFields("T-0002", {{"depends", {"T-0001"}}});
        patchFields("T-0002", {{"depends", {}}});
        const nlohmann::json delta = json(post(since(v1)));
        REQUIRE(delta["delta"] == true);
        REQUIRE(delta["docs"].size() == 1);
        CHECK(delta["docs"][0]["id"] == "T-0002");
        CHECK(delta["docs"][0]["fields"]["depends"].is_null());
    }

    SECTION("a rebuild, a version from before the restart or one nobody has reached gives the whole") {
        // 文件增删走全量重建：之前的 since 一律覆盖不到。
        dir.write("tasks/T-0004.md", task("T-0004", "todo", ""));
        const httplib::Result rebuilt = post(since(v1), true);
        REQUIRE(rebuilt);
        const nlohmann::json body = json(rebuilt);
        CHECK_FALSE(body.contains("delta"));
        CHECK(body["docs"].size() == 4);
        const std::string v2 = body["version"].get<std::string>();
        CHECK(v2 != v1);
        // 重建之后保存一篇，再从重建之前问：中间夹着重建，还是整份。
        patchFields("T-0004", {{"state", "done"}});
        CHECK_FALSE(json(post(since(v1))).contains("delta"));
        // 从重建之后问：拿到保存的那一篇。
        const nlohmann::json delta = json(post(since(v2)));
        CHECK(delta["delta"] == true);
        REQUIRE(delta["docs"].size() == 1);
        CHECK(delta["docs"][0]["id"] == "T-0004");
        // 比现在还新的序号、别的进程的令牌：都是整份。
        CHECK_FALSE(json(post(since(bumped(v2, 100)))).contains("delta"));
        CHECK_FALSE(json(post(since("deadbeef:1"))).contains("delta"));

        // 挪动文档是文件改名：同样走全量重建，挪之前拿到的版本覆盖不到。
        const std::string rev = json(client.Get("/api/doc?id=T-0002"))["rev"].get<std::string>();
        const httplib::Result moved =
            client.Post("/api/doc/move?id=T-0002&folder=T-0003&rev=" + rev, "{}", "application/json");
        REQUIRE(moved);
        REQUIRE(moved->status == 200);
        CHECK_FALSE(json(post(since(v2))).contains("delta"));

        // 重启：新实例的版本号从 1 数起，和旧实例的 v1（序号也是 1）撞号；令牌里的 epoch 不同，必须回整份。
        Library restarted(dir.path);
        test::ProjectionSpec stale;
        stale.types = {{"task", {"state"}}};
        stale.since = v1;
        CHECK_FALSE(test::projection(restarted, stale, false).delta);
        // 就算序号更大（旧实例的 v2 在新实例的日志范围内），epoch 对不上也还是整份。
        stale.since = v2;
        CHECK_FALSE(test::projection(restarted, stale, false).delta);
    }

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

    projection.version = "0123456789abcdef0123456789abcdef:12";
    const std::string text = projectionToJsonText(projection);
    CHECK(text == R"({"docs":[{"collection":"tasks","fieldLines":{"state":4,"title":3},"fields":{"broken":)"
                     "\"x\xEF\xBF\xBDy\""
                     R"(,"count":42,"flag":true,"ratio":3.5,"state":null,"tags":["a","b"],)"
                     R"("title":"引号 \" 反斜杠 \\ 换行\n 控制\u0001\u001f 制表\t 中文 é 😀"},)"
                     R"("id":"T-0001","number":"T-0001","path":"tasks/g000/T-0001.md","type":"task"}],)"
                     R"("relations":[{"edges":[["T-0001","T-0002"]],"relation":"task.depends"}],)"
                     R"("version":"0123456789abcdef0123456789abcdef:12"})");
    // 解析回来再 dump，还是这一段文字：和建树再 dump 的老写法逐字节相同。
    CHECK(nlohmann::json::parse(text).dump() == text);
    CHECK(projectionToJsonText(Projection{}) == R"({"docs":[],"relations":[],"version":""})");
    // 增量把 delta 放在最前面：调用方看第一个键就知道该修补手里那份还是整个换掉。
    Projection delta;
    delta.delta = true;
    delta.version = "abc:7";
    const std::string deltaText = projectionToJsonText(delta);
    CHECK(deltaText == R"({"delta":true,"docs":[],"relations":[],"version":"abc:7"})");
    CHECK(nlohmann::json::parse(deltaText).dump() == deltaText);
}
