#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/cli.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;

namespace {

std::filesystem::path sourcePlugin() {
    return platform::utf8ToPath(TICKINK_SOURCE_PLUGINS_DIR);
}

// 照暂存插件之后的样子搭一个安装目录：真实的清单（版本占位符换成引擎的版本）和两套种子。
// web/ 只补一个占位文件，加载时要求它存在。
void stagePlugin(const test::TempDir& dir) {
    const std::filesystem::path source = sourcePlugin();
    REQUIRE(std::filesystem::is_directory(source));

    std::filesystem::create_directories(dir.file("plugins/tracker/web"));
    std::filesystem::copy_file(source / "manifest.json", dir.file("plugins/tracker/manifest.json"));
    std::filesystem::copy(source / "seed", dir.file("plugins/tracker/seed"), std::filesystem::copy_options::recursive);
    std::filesystem::copy(source / "seed-do178c", dir.file("plugins/tracker/seed-do178c"),
                          std::filesystem::copy_options::recursive);
    dir.write("plugins/tracker/web/index.html", "<!doctype html>");
    // 版本不在源码的清单里：暂存插件时 CMake 把 @TICKINK_VERSION@ 换成 project() 的版本，这里照做。
    std::string manifest = dir.read("plugins/tracker/manifest.json");
    const std::string placeholder = "@TICKINK_VERSION@";
    const std::size_t at = manifest.find(placeholder);
    REQUIRE(at != std::string::npos);
    manifest.replace(at, placeholder.size(), host::kTickinkVersion);
    dir.write("plugins/tracker/manifest.json", manifest);
}

// 一篇文档：frontmatter 里是 type、title 和调用方给的字段。
std::string document(std::string_view type, std::string_view title, std::string_view fields = {}) {
    std::string out = "---\ntype: ";
    out += type;
    out += "\ntitle: ";
    out += title;
    out += '\n';
    out += fields;
    if (!fields.empty() && fields.back() != '\n') out += '\n';
    out += "---\n正文\n";
    return out;
}

// 一篇追溯里“关系写在 holder 这个类型的 field 上”的那一组，没有时是 nullptr。
// 同一个字段名可以出现在好几个类型上（准则和任务都有 milestone 字段），所以不能只按字段名找。
const TraceGroup* groupFrom(const DocumentTrace& trace, TraceGroup::Side side, std::string_view holder,
                            std::string_view field) {
    for (const TraceGroup& group : trace.groups) {
        if (group.side == side && group.kind == TraceGroup::Kind::Field && group.holderType == holder &&
            group.field == field) {
            return &group;
        }
    }
    return nullptr;
}

// 分布里某个取值的篇数。
std::size_t countOf(const FieldFacet& distribution, std::string_view value) {
    for (const FacetValue& entry : distribution.values) {
        if (entry.value == value) return entry.count;
    }
    return 0;
}

// 透传的声明里某个键的标量文字：semantics: trace/v1、trace: derive 这类。
std::string extensionText(const FieldValue& extensions, std::string_view key) {
    const FieldValue* value = extensions.find(key);
    REQUIRE(value != nullptr);
    return value->text;
}

// 透传的声明里某个列表键的各标量项：done: [done]、dropped: [rejected] 这类。没写时是空的。
std::vector<std::string> listed(const FieldValue& extensions, std::string_view key) {
    std::vector<std::string> out;
    if (const FieldValue* value = extensions.find(key); value != nullptr && value->isSequence()) {
        for (const FieldValue& item : value->sequence) out.push_back(item.text);
    }
    return out;
}

}  // namespace

// 种子的结构（字段、类型、of）由引擎校验；语义上的声明（semantics、trace、done、dropped、independent、judgment）
// 和界面上的提示（ask、placeholder、focus）引擎不解释，只要求原样透传到 extensions，写得对不对由呈现的种子测试查。
TEST_CASE("the tracker plugin's manifest and seed load cleanly") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir dir;
    // 用真实的 manifest 和两套种子搭一个安装目录。
    stagePlugin(dir);

    std::vector<std::string> errors;
    const host::PluginSet plugins = host::loadPlugins(dir.file("plugins"), errors);
    CHECK(errors.empty());
    REQUIRE(plugins.plugins.size() == 1);

    const host::Plugin* tracker = plugins.byName("tracker");
    REQUIRE(tracker != nullptr);
    CHECK(tracker->version == host::kTickinkVersion);
    CHECK(tracker->prefix == "/tracker");
    CHECK(tracker->isDefault);
    CHECK(tracker->views == std::vector<std::string>{"table", "kanban", "tree", "trace", "matrix"});
    // 清单里列着两套：默认的任务追踪，和 DO-178C 的那一套。
    REQUIRE(tracker->seeds.size() == 2);
    CHECK(tracker->seed(host::kDefaultSeed) == dir.file("plugins/tracker/seed"));
    CHECK(tracker->seed("do178c") == dir.file("plugins/tracker/seed-do178c"));

    // 种子拷进知识库，和 tickink init 一样是整棵目录：类型和集合都要没有错误。
    std::filesystem::create_directories(dir.file("lib"));
    std::filesystem::copy(source / "seed", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    const LibraryInfo info = library.info(true);
    CHECK(info.issues.empty());
    REQUIRE(info.collections.size() == 3);
    const CollectionDef* tasksInfo = nullptr;
    const CollectionDef* milestones = nullptr;
    const CollectionDef* projects = nullptr;
    for (const CollectionDef& collection : info.collections) {
        if (collection.name == "tasks") tasksInfo = &collection;
        if (collection.name == "milestones") milestones = &collection;
        if (collection.name == "projects") projects = &collection;
    }
    REQUIRE(tasksInfo != nullptr);
    CHECK_FALSE(tasksInfo->configError);
    CHECK(tasksInfo->idPrefix == "T");
    REQUIRE(milestones != nullptr);
    CHECK_FALSE(milestones->configError);
    CHECK(milestones->idPrefix == "M");
    CHECK(tasksInfo->idWidth == 4);
    CHECK_FALSE(tasksInfo->idFromFolder);
    // 项目是前缀加四位序号，和任务、里程碑一样不带文件夹。
    REQUIRE(projects != nullptr);
    CHECK_FALSE(projects->configError);
    CHECK(projects->idPrefix == "P");
    CHECK(projects->idWidth == 4);
    CHECK_FALSE(projects->idFromFolder);
    CHECK(projects->defaultView == "list");

    const std::optional<TypeDef> type = library.type("task", false);
    REQUIRE(type.has_value());
    CHECK(type->valid());
    // 种子的任务类型不带正文模板：小节由 sections 声明，编辑器里各有一栏，写了内容才写进正文。
    // 工作记录只是其中一栏，不为它另做类型和接口。
    CHECK_FALSE(type->bodyTemplate.has_value());
    CHECK(type->sections == std::vector<std::string>{"描述", "验收标准", "工作记录"});
    CHECK(type->field("title") != nullptr);
    CHECK(type->field("title")->required);
    // 种子不声明 updated：文件的修改时间就是它的更新时间。created 仍然由引擎托管。
    CHECK(type->field("updated") == nullptr);
    CHECK(type->field("created") != nullptr);
    CHECK(type->field("created")->managed == Managed::Created);
    // 里程碑和依赖都写明指向的类型，那两个类型也都在种子里：没有 of 的警告。
    CHECK(type->issues.empty());
    // 种子的类型都启用了追溯语义：semantics: trace/v1 原样进 extensions，引擎不解释它（解释在呈现的语义层里）。
    const std::string seeded[] = {"task", "project", "milestone"};
    for (const std::string& name : seeded) {
        INFO(name);
        // 按值返回的 TypeDef 先接住再取指针：从临时值里取的指针，这条语句一结束就失效了。
        const std::optional<TypeDef> seededType = library.type(name, false);
        REQUIRE(seededType.has_value());
        CHECK(extensionText(seededType->extensions, "semantics") == "trace/v1");
        const auto line = seededType->extensionLines.find("semantics");
        REQUIRE(line != seededType->extensionLines.end());
        CHECK(line->second > 0);
    }
    // 负责人是字符串列表，一个任务可以有多个人。
    const FieldDef* assignee = type->field("assignee");
    REQUIRE(assignee != nullptr);
    CHECK(assignee->type == FieldType::Strings);
    const FieldDef* milestone = type->field("milestone");
    REQUIRE(milestone != nullptr);
    CHECK(milestone->type == FieldType::Ref);
    CHECK(milestone->of == std::vector<std::string>{"milestone"});
    const FieldDef* depends = type->field("depends");
    REQUIRE(depends != nullptr);
    CHECK(depends->type == FieldType::Refs);
    CHECK(depends->of == std::vector<std::string>{"task"});
    // 这项工作计入哪个项目。任务和里程碑的项目引用各自独立，引擎不比较它们。
    const FieldDef* taskProject = type->field("project");
    REQUIRE(taskProject != nullptr);
    CHECK(taskProject->type == FieldType::Ref);
    CHECK(taskProject->of == std::vector<std::string>{"project"});
    // 追溯的声明原样透传：任务等它依赖的任务；项目没有写 trace。
    CHECK(extensionText(depends->extensions, "trace") == "depends");
    CHECK(taskProject->extensions.find("trace") == nullptr);
    // 任务只有“已完成”算做完。
    CHECK(listed(type->field("state")->extensions, "done") == std::vector<std::string>{"done"});
    // 新建的提示写在字段上：任务的标题缺值时先占位，建好之后焦点落在它上面。占位值是按语言给的表。
    const FieldDef* title = type->field("title");
    const FieldValue* placeholder = title->extensions.find("placeholder");
    REQUIRE(placeholder != nullptr);
    const FieldValue* untitled = placeholder->find("en");
    REQUIRE(untitled != nullptr);
    CHECK(untitled->text == "Untitled");
    CHECK(extensionText(title->extensions, "focus") == "true");
    CHECK(title->extensions.find("ask") == nullptr);

    const std::optional<TypeDef> milestoneType = library.type("milestone", false);
    REQUIRE(milestoneType.has_value());
    CHECK(milestoneType->valid());
    CHECK(milestoneType->field("updated") == nullptr);
    CHECK(milestoneType->issues.empty());
    // 里程碑多半是在任务里就地新建的：标题和目标日期都要问。
    CHECK(extensionText(milestoneType->field("title")->extensions, "ask") == "true");
    CHECK(extensionText(milestoneType->field("title")->extensions, "focus") == "true");
    CHECK(milestoneType->field("title")->extensions.find("placeholder") != nullptr);
    CHECK(extensionText(milestoneType->field("due")->extensions, "ask") == "true");
    REQUIRE(milestoneType->field("project") != nullptr);
    CHECK(milestoneType->field("project")->of == std::vector<std::string>{"project"});

    // 项目：标题在就地新建的表单里问，所以不写占位值，建出来的项目有自己的名字。健康度是人的判断，没有默认值。
    const std::optional<TypeDef> projectType = library.type("project", false);
    REQUIRE(projectType.has_value());
    CHECK(projectType->valid());
    CHECK(projectType->issues.empty());
    CHECK(projectType->sections ==
          std::vector<std::string>{"目标", "范围", "交付物", "风险与决策", "复盘"});
    const FieldDef* projectTitle = projectType->field("title");
    REQUIRE(projectTitle != nullptr);
    CHECK(projectTitle->required);
    CHECK(extensionText(projectTitle->extensions, "ask") == "true");
    CHECK(extensionText(projectTitle->extensions, "focus") == "true");
    CHECK(projectTitle->extensions.find("placeholder") == nullptr);
    const FieldDef* health = projectType->field("health");
    REQUIRE(health != nullptr);
    CHECK(health->type == FieldType::Enum);
    CHECK_FALSE(health->default_.has_value());
    // 项目里完成才算做完的是 state，健康度没有写 done。
    CHECK(listed(projectType->field("state")->extensions, "done") == std::vector<std::string>{"completed"});
    CHECK(health->extensions.find("done") == nullptr);
}

TEST_CASE("the DO-178C seed loads cleanly and its relations are declared") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir dir;
    // 种子拷进知识库，同 tickink init 一样是整棵目录。
    std::filesystem::copy(source / "seed-do178c", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    const LibraryInfo info = library.info(true);
    // of 写错只是警告，类型和集合照样能用。所以不只要求没有错误，还要求一条警告都没有。
    CHECK(info.issues.empty());
    CHECK(info.collections.size() == 18);
    for (const CollectionDef& collection : info.collections) CHECK_FALSE(collection.configError);
    // 里程碑、准则、任务是后加的三个集合：编号是前缀加三位序号，不带文件夹，默认进列表。
    const auto named = [&](const char* name) -> const CollectionDef* {
        for (const CollectionDef& def : info.collections)
            if (def.name == name) return &def;
        return nullptr;
    };
    REQUIRE(named("milestones") != nullptr);
    CHECK(named("milestones")->idPrefix == "MS");
    REQUIRE(named("criteria") != nullptr);
    CHECK(named("criteria")->idPrefix == "CRT");
    REQUIRE(named("tasks") != nullptr);
    CHECK(named("tasks")->idPrefix == "TSK");
    for (const CollectionDef* def : {named("milestones"), named("criteria"), named("tasks")}) {
        INFO(def->name);
        CHECK(def->idWidth == 3);
        CHECK_FALSE(def->idFromFolder);
        CHECK(def->defaultView == "list");
    }

    // 某个类型的某个字段：类型得在、得有效、没有警告，字段得在。
    const auto fieldOf = [&](const char* holder, const char* name) {
        const std::optional<TypeDef> type = library.type(holder, false);
        REQUIRE(type.has_value());
        CHECK(type->valid());
        CHECK(type->issues.empty());
        const FieldDef* field = type->field(name);
        REQUIRE(field != nullptr);
        return *field;
    };

    // 状态字段：工作型类型各有 done；记录型没有 done，但带 dropped 的作废出口。这些都原样透传，这里只看得到没到接口上。
    // 计划和标准没有作废的取值：修订一份就是改这一篇，每一版的内容在版本管理里，库里只留此刻的状态。
    struct Status {
        const char* type;
        const char* field;
        std::vector<std::string> done;
        std::vector<std::string> dropped;
    };
    const Status statuses[] = {
        {"plan", "state", {"approved"}, {}},
        {"standard", "state", {"approved"}, {}},
        {"hlr", "state", {"approved"}, {"withdrawn"}},
        {"llr", "state", {"approved"}, {"withdrawn"}},
        {"component", "state", {"approved"}, {"withdrawn"}},
        {"code_unit", "state", {"done"}, {}},
        {"test_case", "state", {"approved"}, {"rejected"}},
        {"test_procedure", "state", {"approved"}, {"rejected"}},
        {"test_result", "state", {}, {"superseded", "withdrawn"}},
        {"review", "state", {}, {"superseded", "withdrawn"}},
        {"problem_report", "state", {"closed"}, {"rejected"}},
        {"sqa_record", "state", {"closed"}, {}},
        {"milestone", "state", {}, {"cancelled"}},
        {"task", "state", {"done"}, {}},
        {"criterion", "state", {}, {"retired"}},
        {"load", "state", {}, {"retired"}},
    };
    for (const Status& status : statuses) {
        INFO(status.type);
        const FieldDef field = fieldOf(status.type, status.field);
        CHECK(field.type == FieldType::Enum);
        CHECK(listed(field.extensions, "done") == status.done);
        CHECK(listed(field.extensions, "dropped") == status.dropped);
    }
    // 计划和标准的小节按种类变：按取值的那一份写在引擎不认识的键里，原样透传并带着行号，由编辑器挑；
    // 通用的小节照旧在 sections 上。引擎不解释它，这里只看它没在加载时丢掉。
    for (const auto& [name, count] : {std::pair{"plan", 5u}, std::pair{"standard", 3u}}) {
        INFO(name);
        const std::optional<TypeDef> type = library.type(name, false);
        REQUIRE(type.has_value());
        CHECK(type->sections.size() == count);
        REQUIRE(type->extensions.find("sectionsBy") != nullptr);
        const auto line = type->extensionLines.find("sectionsBy");
        REQUIRE(line != type->extensionLines.end());
        CHECK(line->second > 0);
    }
    // 记录的判定字段在自己的 done 里写上 pass 算做完。
    for (const auto& [name, fieldName] : {std::pair{"test_result", "verdict"}, std::pair{"review", "result"}}) {
        INFO(name);
        CHECK(listed(fieldOf(name, fieldName).extensions, "done") == std::vector<std::string>{"pass"});
    }
    // 没有生命周期的类型只有系统需求和目标：它们的状态不归这个库管，也没有可退役的记录。
    for (const char* name : {"sysreq", "objective"}) {
        INFO(name);
        const std::optional<TypeDef> type = library.type(name, false);
        REQUIRE(type.has_value());
        CHECK(type->valid());
        CHECK(type->issues.empty());
        CHECK(type->field("state") == nullptr);
        CHECK(fieldOf(name, "title").type == FieldType::String);
    }

    // 六条追溯链各声明一次，都是 derive：被指向的那一头据此判断有没有被落实、被实现、被覆盖、被执行。
    struct Link {
        const char* holder;
        const char* field;
        std::vector<std::string> of;
    };
    const Link chains[] = {
        {"hlr", "source", {"sysreq"}},
        {"llr", "source", {"hlr"}},
        {"code_unit", "implements", {"llr"}},
        {"test_case", "covers", {"hlr", "llr"}},
        {"test_procedure", "cases", {"test_case"}},
        {"test_result", "procedure", {"test_procedure"}},
    };
    for (const Link& link : chains) {
        INFO(link.holder << '.' << link.field);
        const FieldDef field = fieldOf(link.holder, link.field);
        CHECK(field.of == link.of);
        CHECK(extensionText(field.extensions, "trace") == "derive");
    }

    // 评审记录指向可以被评审的十种类型，独立性提醒比的是评审人和被评审那一篇的作者。被指向的每个类型都得有
    // author 字段：这条由呈现的语义层查，这里只确认结构都在。
    const FieldDef target = fieldOf("review", "target");
    CHECK(target.of == std::vector<std::string>{"hlr",         "llr",          "component",    "code_unit",
                                                "load",       "test_case",    "test_procedure", "test_result",
                                                "plan",       "standard"});
    CHECK(extensionText(target.extensions, "trace") == "derive");
    const FieldValue* independent = target.extensions.find("independent");
    REQUIRE(independent != nullptr);
    CHECK(extensionText(*independent, "by") == "reviewer");
    CHECK(extensionText(*independent, "from") == "author");
    for (const std::string& name : target.of) CHECK(fieldOf(name.c_str(), "author").type == FieldType::Strings);

    // 证据类型在目标和准则上同名、同取值：判断句按它限定范围时，两头的枚举得对得上。其余三个是验证过程加的枚举：
    // 目标从哪一级起要独立做、规程的测试方法、停用代码的类别。
    const std::vector<std::string> evidence{"record", "test"};
    CHECK(fieldOf("objective", "evidence").values == evidence);
    CHECK(fieldOf("criterion", "evidence").values == evidence);
    CHECK(fieldOf("objective", "independent").values == std::vector<std::string>{"a", "b"});
    CHECK(fieldOf("test_procedure", "method").values ==
          std::vector<std::string>{"hw_sw_integration", "sw_integration", "low_level"});
    CHECK(fieldOf("code_unit", "deactivated").values == std::vector<std::string>{"category_1", "category_2"});

    // 问题报告作用在它指向的那一篇上：affects 的方向和 derive 相反。
    const FieldDef affects = fieldOf("problem_report", "affects");
    CHECK(affects.of == std::vector<std::string>{"sysreq",    "hlr",         "llr",        "component",
                                                 "code_unit", "test_case",   "test_procedure", "plan",
                                                 "standard"});
    CHECK(extensionText(affects.extensions, "trace") == "affects");

    // 目标的证据有两处：评审记录和测试用例。
    CHECK(extensionText(fieldOf("review", "objectives").extensions, "trace") == "derive");
    CHECK(extensionText(fieldOf("test_case", "objectives").extensions, "trace") == "derive");

    // 里程碑、准则、任务是后加的三个类型：库就是项目，里程碑不挂在项目下。
    // 准则的满足与否只由判断算，退役了留档但不进检查单。
    const std::optional<TypeDef> criterion = library.type("criterion", false);
    REQUIRE(criterion.has_value());
    CHECK(listed(fieldOf("criterion", "state").extensions, "done").empty());
    CHECK(listed(fieldOf("criterion", "state").extensions, "dropped") == std::vector<std::string>{"retired"});
    // 判断是一句写在字符串字段上的话，字段上标 judgment: true：引擎只当字符串存、原样透传标记，求值在呈现的语义层里。
    const FieldDef judgmentField = fieldOf("criterion", "condition");
    CHECK(judgmentField.type == FieldType::String);
    CHECK_FALSE(judgmentField.required);
    const FieldValue* judgment = judgmentField.extensions.find("judgment");
    REQUIRE(judgment != nullptr);
    CHECK(judgment->text == "true");
    const auto judgmentLine = judgmentField.extensionLines.find("judgment");
    REQUIRE(judgmentLine != judgmentField.extensionLines.end());
    CHECK(judgmentLine->second > 0);
    // 准则属于哪个里程碑：必填；不写 trace。
    const FieldDef owner = fieldOf("criterion", "milestone");
    CHECK(owner.type == FieldType::Ref);
    CHECK(owner.of == std::vector<std::string>{"milestone"});
    CHECK(owner.required);
    CHECK(owner.extensions.find("trace") == nullptr);
    // 任务属于哪个里程碑，落在哪些数据项上。数据项只是归属：不写 trace，也不写 affects。
    CHECK(fieldOf("task", "milestone").of == std::vector<std::string>{"milestone"});
    const FieldDef items = fieldOf("task", "items");
    CHECK(items.type == FieldType::Refs);
    CHECK(items.of == std::vector<std::string>{"hlr",            "llr",            "component",    "code_unit",
                                               "test_case",      "test_procedure", "test_result",  "review",
                                               "problem_report", "plan",           "standard"});
    CHECK(items.extensions.find("trace") == nullptr);
    // 任务带依赖：阻塞和依赖成环的判断要有关系可写，示例准则里也有一条看它。
    CHECK(extensionText(fieldOf("task", "depends").extensions, "trace") == "depends");
    // 质量保证记录可以检查一个里程碑（比如一次符合性审查）。
    CHECK(fieldOf("sqa_record", "concerns").of == std::vector<std::string>{"plan", "standard", "milestone"});

    // 这一套的每个类型都启用 trace/v1：写了 done、dropped、trace、independent、judgment 的要靠它才算数；被判断句点名的
    // 类型（准则查的 task、hlr、load、objective 这些）和被判断关系指着的那一头（standard、sysreq）不启用就判不了。
    // 漏一个，呈现的语义层就会在设置页上报一条 TYPE_SEMANTICS_MISSING。
    const std::string enabled[] = {"code_unit", "component",  "criterion", "hlr",     "llr",          "milestone",
                                   "objective", "plan",       "problem_report", "review", "sqa_record", "standard",
                                   "sysreq",    "task",       "test_case", "test_procedure", "test_result", "load"};
    for (const std::string& name : enabled) {
        INFO(name);
        // 同上：先接住按值返回的类型，再取指向它的指针。
        const std::optional<TypeDef> enabledType = library.type(name, false);
        REQUIRE(enabledType.has_value());
        CHECK(extensionText(enabledType->extensions, "semantics") == "trace/v1");
    }

    SECTION("the declared relations come out as raw adjacency") {
        // 一条链的头两环，外加一个没人落实的系统需求。
        dir.write("lib/sysreqs/SYSREQ-001.md", document("sysreq", "已落实的系统需求"));
        dir.write("lib/sysreqs/SYSREQ-002.md", document("sysreq", "没人落实的需求"));
        dir.write("lib/hlrs/HLR-001.md",
                  document("hlr", "高层需求", "state: approved\nsource: [SYSREQ-001]\nauthor: zhangsan\n"));
        dir.write("lib/hlrs/HLR-002.md",
                  document("hlr", "撤销的高层需求", "state: withdrawn\nsource: [SYSREQ-002]\nauthor: zhangsan\n"));
        dir.write("lib/reviews/RVW-001.md",
                  document("review", "自评", "result: pass\nmethod: review\nreviewer: [zhangsan]\ntarget: [HLR-001]\n"));
        dir.write("lib/reviews/RVW-002.md",
                  document("review", "同行的评审", "result: fail\nmethod: review\nreviewer: [lisi]\ntarget: [HLR-001]\n"));
        dir.write("lib/problem_reports/PR-001.md",
                  document("problem_report", "算错了", "state: open\naffects: [HLR-001]\nfound_in: [RVW-002]\n"));
        dir.write("lib/problem_reports/PR-002.md",
                  document("problem_report", "不成立", "state: rejected\naffects: [HLR-001]\nfound_in: [RVW-002]\n"));
        CHECK(library.info(true).issues.empty());

        // 整条关系只有原始邻接：两个系统需求各被一篇高层需求指着，撤销的也在（作废不作废由界面在投影上判）。
        const RelationTrace allocated = library.relation("hlr", "source", std::nullopt, true);
        REQUIRE(allocated.groups.size() == 2);
        CHECK(allocated.groups[0].id == "SYSREQ-001");
        CHECK(allocated.groups[0].holders == std::vector<std::string>{"HLR-001"});
        CHECK(allocated.groups[1].id == "SYSREQ-002");
        CHECK(allocated.groups[1].holders == std::vector<std::string>{"HLR-002"});
        CHECK(allocated.missing.empty());

        // by 指定枚举字段时，每组带持有方按它的分布。
        const RelationTrace byState = library.relation("hlr", "source", std::optional<std::string>("state"), true);
        REQUIRE(byState.groups.size() == 2);
        REQUIRE(byState.groups[1].distribution.has_value());
        CHECK(byState.groups[1].distribution->field == "state");
        CHECK(countOf(*byState.groups[1].distribution, "withdrawn") == 1);

        // 高层需求那一篇的追溯：评审记录一组两篇、问题报告一组两篇，只是成员和篇数。
        const DocumentTrace trace = library.trace("HLR-001", 50, true);
        const TraceGroup* reviews = groupFrom(trace, TraceGroup::Side::Downstream, "review", "target");
        REQUIRE(reviews != nullptr);
        CHECK(reviews->total == 2);
        REQUIRE(reviews->items.size() == 2);
        CHECK(reviews->items[0].id == "RVW-001");
        CHECK(reviews->items[1].id == "RVW-002");
        CHECK(reviews->items[0].value == std::nullopt);
        const TraceGroup* reports = groupFrom(trace, TraceGroup::Side::Downstream, "problem_report", "affects");
        REQUIRE(reports != nullptr);
        CHECK(reports->total == 2);
        CHECK(reports->missing.empty());
        // 按编号取行时 by 指定行上的状态取哪个枚举字段：作废不作废，行上只有取值。
        const std::vector<TraceRow> rows = library.traceRows({"PR-001", "PR-002"}, std::optional<std::string>("state"), true);
        REQUIRE(rows.size() == 2);
        CHECK(rows[0].value == std::optional<std::string>("open"));
        CHECK(rows[1].value == std::optional<std::string>("rejected"));
        CHECK(rows[0].expandable);
    }
}

TEST_CASE("tickink init --seed do178c copies only that seed set") {
    test::TempDir dir;
    stagePlugin(dir);
    const std::filesystem::path lib = dir.file("lib");
    // runCli 的第二个参数是 exe 所在的目录：指到临时目录，插件就从它的 plugins/ 里加载。
    CHECK(host::runCli({"init", platform::pathToUtf8(lib), "--seed", "do178c"}, dir.path) == 0);
    // 拷进去的是 DO-178C 那一套。默认那一套独有的文件都不在：types/task.yaml 和 tasks/ 两套都有，不能再当判据。
    CHECK(std::filesystem::exists(lib / "types/review.yaml"));
    CHECK(std::filesystem::exists(lib / "reviews/collection.yaml"));
    CHECK(std::filesystem::exists(lib / "types/criterion.yaml"));
    CHECK(std::filesystem::exists(lib / "criteria/collection.yaml"));
    CHECK_FALSE(std::filesystem::exists(lib / "types/project.yaml"));
    CHECK_FALSE(std::filesystem::exists(lib / "projects"));
    // 示例文档也在种子里，init 一起拷进库。
    CHECK(std::filesystem::exists(lib / "milestones/MS-001.md"));
    CHECK(std::filesystem::exists(lib / "criteria/CRT-019.md"));

    Library library(lib);
    const LibraryInfo info = library.info(true);
    CHECK(info.issues.empty());
    CHECK(info.collections.size() == 18);
}

TEST_CASE("the sample documents are a starting point that loads cleanly") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir dir;
    // 同 tickink init 一样是整棵目录：示例文档也在种子里，一起拷进库。
    std::filesystem::copy(source / "seed-do178c", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    CHECK(library.info(true).issues.empty());

    // 七个里程碑、三十七条准则、五份计划、三种标准、五十七个目标，编号是前缀加三位序号，连着排下来（没有缺号，也没有重复）。
    // titles 只收编号正常的文档。
    const std::vector<DocRef> milestones = library.titles("milestones", true);
    const std::vector<DocRef> criteria = library.titles("criteria", true);
    const std::vector<DocRef> plans = library.titles("plans", true);
    const std::vector<DocRef> standards = library.titles("standards", true);
    const std::vector<DocRef> objectives = library.titles("objectives", true);
    REQUIRE(milestones.size() == 7);
    REQUIRE(criteria.size() == 37);
    REQUIRE(plans.size() == 5);
    REQUIRE(standards.size() == 3);
    REQUIRE(objectives.size() == 57);
    const auto padded = [](std::size_t n) {
        const std::string digits = std::to_string(n);
        return std::string(3 - digits.size(), '0') + digits;
    };
    for (std::size_t i = 0; i < milestones.size(); ++i) CHECK(milestones[i].id == "MS-" + padded(i + 1));
    for (std::size_t i = 0; i < criteria.size(); ++i) CHECK(criteria[i].id == "CRT-" + padded(i + 1));
    for (std::size_t i = 0; i < plans.size(); ++i) CHECK(plans[i].id == "PLN-" + padded(i + 1));
    for (std::size_t i = 0; i < standards.size(); ++i) CHECK(standards[i].id == "STD-" + padded(i + 1));
    for (std::size_t i = 0; i < objectives.size(); ++i) CHECK(objectives[i].id == "OBJ-" + padded(i + 1));

    // 每篇示例都没有问题：必填的都在，引用都指得到（没有 DOC_REF_NOT_FOUND）。判断句对引擎只是一段字符串，
    // 和类型声明对不对得上由呈现的语义层查（前端的种子测试和差分测试）。正文的第一行是那句标记，说明它是起点。
    const std::string marker = "> 这是种子给的起点，按本项目的情况增删、改写。";
    const auto sample = [&](const DocRef& ref) {
        INFO(ref.id);
        // readDocument 按值返回，正文和摘要都是这个返回值自己的成员。先把整个返回值接住，再读它：
        // 从临时的返回值里取视图或指针，这条语句一结束它就销毁了，编译器不报，运行时读到的是释放了的内存。
        const Library::DocumentContent content = library.readDocument(ref.id, true);
        CHECK(content.data->issues.empty());
        CHECK(content.data->editability == DocEditability::Editable);
        // 正文从结束分隔线的下一行起，开头有一个空行。换行随检出走：Windows 上 autocrlf 把种子示例检成
        // CRLF 时，这个空行跟着变成 \r\n，所以两种行尾都剥，断言只看第一行的内容。
        std::string_view rest = content.body;
        while (rest.starts_with('\n') || rest.starts_with('\r')) rest.remove_prefix(1);
        CHECK(rest.starts_with(marker));
    };
    for (const DocRef& ref : milestones) sample(ref);
    for (const DocRef& ref : criteria) sample(ref);
    for (const DocRef& ref : plans) sample(ref);
    for (const DocRef& ref : standards) sample(ref);
    for (const DocRef& ref : objectives) sample(ref);

    // 占位的目标只填表里的事实：每篇都有所属过程、最低适用等级、证据类型和出处，独立验证只可能是 A 级或 A、B 两级
    // （空着是不要求）。取值和取值表对不对由前端的种子测试核。
    for (const DocRef& ref : objectives) {
        INFO(ref.id);
        const std::shared_ptr<const DocSummary> doc = library.document(ref.id, true);
        for (const char* name : {"process", "level", "evidence", "reference"}) {
            const FieldValue* value = doc->field(name);
            REQUIRE(value != nullptr);
            CHECK_FALSE(value->text.empty());
        }
        const FieldValue* independent = doc->field("independent");
        if (independent != nullptr) CHECK((independent->text == "a" || independent->text == "b"));
    }

    // 判断句是一段单行字符串，每篇准则都写了。
    for (const DocRef& ref : criteria) {
        INFO(ref.id);
        const std::shared_ptr<const DocSummary> doc = library.document(ref.id, true);
        const FieldValue* condition = doc->field("condition");
        REQUIRE(condition != nullptr);
        CHECK(condition->kind == FieldValue::Kind::String);
        CHECK_FALSE(condition->text.empty());
    }

    // 准则分给七个里程碑：6、3、5、4、2、14、3（计划获同意那一个多了计划、标准和审定方同意的四条；开发过程的三个
    // 转换点各多了评审记录那一条，低层需求与架构基线还多一条高层需求都有细化的；集成完成多了加载件的评审记录，
    // 验证完成多了需求的用例覆盖、两个“至少有”和用例、规程、结果的评审记录）。满足与否由呈现的语义层按句子算
    // （前端有黄金差分测试），引擎只给结构：组头的篇数、第一页，行上不带求值。
    const std::size_t expected[] = {6, 3, 5, 4, 2, 14, 3};
    for (std::size_t i = 0; i < milestones.size(); ++i) {
        INFO(milestones[i].id);
        const DocumentTrace trace = library.trace(milestones[i].id, 50, true);
        // 准则那一组按持有方的类型认：任务那一组的字段也叫 milestone，只按字段名会找错。
        const TraceGroup* owned = groupFrom(trace, TraceGroup::Side::Downstream, "criterion", "milestone");
        REQUIRE(owned != nullptr);
        CHECK(owned->total == expected[i]);
        REQUIRE(owned->items.size() == expected[i]);
        CHECK(owned->targetTypes == std::vector<std::string>{"criterion"});
        const TraceGroup* tasks = groupFrom(trace, TraceGroup::Side::Downstream, "task", "milestone");
        REQUIRE(tasks != nullptr);
        CHECK(tasks->total == 0);
    }

    // 整条关系：三十七条准则都指得到，没有断链。七个里程碑都有准则指着。
    const RelationTrace related = library.relation("criterion", "milestone", std::nullopt, true);
    REQUIRE(related.groups.size() == 7);
    for (std::size_t i = 0; i < related.groups.size(); ++i) {
        INFO(related.groups[i].id);
        CHECK(related.groups[i].id == milestones[i].id);
        CHECK(related.groups[i].holders.size() == expected[i]);
        CHECK_FALSE(related.groups[i].distribution.has_value());
    }
    CHECK(related.missing.empty());

    // 追溯视图只要组头（pageSize 为 0，走 traces）。
    TraceRequest request;
    request.ids = {milestones[4].id, milestones[5].id};
    request.grouping = TraceGrouping::PerRelation;
    request.pageSize = 0;
    const std::vector<NodeTrace> heads = library.traces(request, true);
    REQUIRE(heads.size() == 2);
    const TraceGroup* head = groupFrom(heads[0].trace, TraceGroup::Side::Downstream, "criterion", "milestone");
    REQUIRE(head != nullptr);
    CHECK(head->items.empty());
    CHECK(head->total == expected[4]);
}
