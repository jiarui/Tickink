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

// 一篇追溯里落在某个字段上的那一组，没有时是 nullptr。
const TraceGroup* groupOf(const DocumentTrace& trace, TraceGroup::Side side, std::string_view field) {
    for (const TraceGroup& group : trace.groups) {
        if (group.side == side && group.kind == TraceGroup::Kind::Field && group.field == field) return &group;
    }
    return nullptr;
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

}  // namespace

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
    REQUIRE(info.collections.size() == 4);
    const CollectionDef* tasksInfo = nullptr;
    const CollectionDef* milestones = nullptr;
    const CollectionDef* requirements = nullptr;
    const CollectionDef* projects = nullptr;
    for (const CollectionDef& collection : info.collections) {
        if (collection.name == "tasks") tasksInfo = &collection;
        if (collection.name == "milestones") milestones = &collection;
        if (collection.name == "requirements") requirements = &collection;
        if (collection.name == "projects") projects = &collection;
    }
    REQUIRE(tasksInfo != nullptr);
    CHECK_FALSE(tasksInfo->configError);
    CHECK(tasksInfo->idPrefix == "T");
    REQUIRE(milestones != nullptr);
    CHECK_FALSE(milestones->configError);
    CHECK(milestones->idPrefix == "M");
    REQUIRE(requirements != nullptr);
    CHECK_FALSE(requirements->configError);
    // 种子的需求按文件夹分层编号：REQ 加各级文件夹加三位序号。任务和里程碑照旧是前缀加四位序号。
    CHECK(requirements->idPrefix == "REQ");
    CHECK(requirements->idWidth == 3);
    CHECK(requirements->idFromFolder);
    CHECK(tasksInfo->idWidth == 4);
    CHECK_FALSE(tasksInfo->idFromFolder);
    CHECK(requirements->defaultView == "tree");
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
    // 没有它，字段上的 done、dropped、trace 都不算数。
    const std::string seeded[] = {"task", "requirement", "project", "milestone"};
    for (const std::string& name : seeded) {
        INFO(name);
        // 按值返回的 TypeDef 先接住再取指针：从临时值里取的指针，这条语句一结束就失效了。
        const std::optional<TypeDef> seededType = library.type(name, false);
        REQUIRE(seededType.has_value());
        const FieldValue* semantics = seededType->extensions.find("semantics");
        REQUIRE(semantics != nullptr);
        CHECK(semantics->text == "trace/v1");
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
    // 任务用单个引用指向需求，和里程碑一样。
    const FieldDef* requirement = type->field("requirement");
    REQUIRE(requirement != nullptr);
    CHECK(requirement->type == FieldType::Ref);
    CHECK(requirement->of == std::vector<std::string>{"requirement"});
    // 这项工作计入哪个项目。三处项目引用各自独立，引擎不比较它们。
    const FieldDef* taskProject = type->field("project");
    REQUIRE(taskProject != nullptr);
    CHECK(taskProject->type == FieldType::Ref);
    CHECK(taskProject->of == std::vector<std::string>{"project"});
    // 追溯的声明：任务落实它指向的需求，等它依赖的任务；项目只是一条有向的关系，不下判断。
    // 它们只影响界面上的判断，种子写对了，所以类型上没有警告。
    CHECK(type->field("requirement")->trace == std::optional<Trace>(Trace::Derive));
    CHECK(type->field("depends")->trace == std::optional<Trace>(Trace::Depends));
    CHECK(taskProject->trace == std::nullopt);
    // 进展和阻塞只认 done：任务只有“已完成”算做完。
    CHECK(type->field("state")->done == std::vector<std::string>{"done"});
    // 新建的提示写在字段上：任务的标题缺值时先占位，建好之后焦点落在它上面。
    REQUIRE(type->field("title")->placeholder.has_value());
    CHECK(type->field("title")->placeholder->resolve("en") == std::optional<std::string>("Untitled"));
    CHECK(type->field("title")->focus);
    CHECK_FALSE(type->field("title")->ask);

    const std::optional<TypeDef> milestoneType = library.type("milestone", false);
    REQUIRE(milestoneType.has_value());
    CHECK(milestoneType->valid());
    CHECK(milestoneType->field("updated") == nullptr);
    CHECK(milestoneType->issues.empty());
    // 里程碑多半是在任务里就地新建的：标题和目标日期都要问。
    CHECK(milestoneType->field("title")->ask);
    CHECK(milestoneType->field("title")->focus);
    REQUIRE(milestoneType->field("title")->placeholder.has_value());
    CHECK(milestoneType->field("due")->ask);
    REQUIRE(milestoneType->field("project") != nullptr);
    CHECK(milestoneType->field("project")->of == std::vector<std::string>{"project"});

    // 需求：状态只管需求自己的生命周期，五个取值；目标版本就是里程碑；优先级在新建的表单里问，
    // 不然在任务里就地新建需求时没有要问的字段。
    const std::optional<TypeDef> requirementType = library.type("requirement", false);
    REQUIRE(requirementType.has_value());
    CHECK(requirementType->valid());
    CHECK(requirementType->issues.empty());
    CHECK(requirementType->field("updated") == nullptr);
    CHECK(requirementType->sections == std::vector<std::string>{"背景与目标", "验收标准", "评审记录"});
    const FieldDef* state = requirementType->field("state");
    REQUIRE(state != nullptr);
    CHECK(state->values == std::vector<std::string>{"draft", "reviewing", "accepted", "released", "rejected"});
    CHECK(requirementType->field("priority")->ask);
    // “不做”的需求不算做完：已上线才是。它算作废：不参与任何判断。
    CHECK(requirementType->field("state")->done == std::vector<std::string>{"released"});
    CHECK(requirementType->field("state")->dropped == std::vector<std::string>{"rejected"});
    REQUIRE(requirementType->field("milestone") != nullptr);
    CHECK(requirementType->field("milestone")->of == std::vector<std::string>{"milestone"});
    REQUIRE(requirementType->field("project") != nullptr);
    CHECK(requirementType->field("project")->of == std::vector<std::string>{"project"});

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
    CHECK(projectTitle->ask);
    CHECK(projectTitle->focus);
    CHECK_FALSE(projectTitle->placeholder.has_value());
    const FieldDef* health = projectType->field("health");
    REQUIRE(health != nullptr);
    CHECK(health->type == FieldType::Enum);
    CHECK_FALSE(health->default_.has_value());
    // 生命周期靠显式角色认：项目里是 state，不是位置靠前的枚举都算。
    const FieldDef* lifecycle = projectType->lifecycleField();
    REQUIRE(lifecycle != nullptr);
    CHECK(lifecycle->name == "state");
    CHECK(lifecycle->done == std::vector<std::string>{"completed"});
    // 健康度没有角色，也没有声明哪些取值算做完。
    CHECK(health->role == Role::None);
    CHECK(health->done == std::nullopt);
}

TEST_CASE("the DO-178C seed loads cleanly and its relations are declared") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir dir;
    // 种子拷进知识库，同 tickink init 一样是整棵目录。
    std::filesystem::copy(source / "seed-do178c", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    const LibraryInfo info = library.info(true);
    // of、trace、independent 写错都只是警告，类型和集合照样能用。所以不只要求没有错误，还要求一条警告都没有。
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

    // 生命周期字段不用声明：写了 dropped 的那个枚举字段就是。工作型类型各有 done；记录型没有 done，但带 dropped 的作废出口。
    // 准则的满足与否只由判断算，里程碑也不再有人工的“已到达”取值。
    struct Status {
        const char* type;
        const char* field;
        std::vector<std::string> done;
        std::vector<std::string> dropped;
    };
    const Status statuses[] = {
        {"plan", "state", {"approved"}, {"superseded"}},
        {"standard", "state", {"approved"}, {"superseded"}},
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
        {"load", "state", {}, {}},
    };
    for (const Status& status : statuses) {
        INFO(status.type);
        const std::optional<TypeDef> type = library.type(status.type, false);
        REQUIRE(type.has_value());
        const FieldDef* lifecycle = type->lifecycleField();
        REQUIRE(lifecycle != nullptr);
        CHECK(lifecycle->name == status.field);
        CHECK(lifecycle->done == (status.done.empty() ? std::nullopt : std::optional(status.done)));
        CHECK(lifecycle->dropped == (status.dropped.empty() ? std::nullopt : std::optional(status.dropped)));
    }
    // 结论并进了进展：记录的判定字段在自己的 done 里写上 pass 算做完，不再是另一种角色，也不是生命周期字段。
    // 生命周期字段不用声明：这两个类型里写 dropped 的就是状态字段。
    for (const auto& [name, fieldName] : {std::pair{"test_result", "verdict"}, std::pair{"review", "result"}}) {
        INFO(name);
        const std::optional<TypeDef> type = library.type(name, false);
        REQUIRE(type.has_value());
        const FieldDef* verdict = type->field(fieldName);
        REQUIRE(verdict != nullptr);
        CHECK(verdict->done == std::vector<std::string>{"pass"});
        CHECK_FALSE(verdict->dropped.has_value());
        const std::vector<const FieldDef*> progress = type->progressFields();
        REQUIRE(progress.size() == 1);
        CHECK(progress.front()->name == verdict->name);
        CHECK(type->lifecycleField()->name == "state");
    }
    // 没有生命周期的类型只有系统需求和目标：它们的状态不归这个库管，也没有可退役的记录。
    for (const char* name : {"sysreq", "objective"}) {
        INFO(name);
        CHECK(library.type(name, false)->lifecycleField() == nullptr);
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
        CHECK(field.trace == std::optional<Trace>(Trace::Derive));
    }

    // 评审记录指向可以被评审的九种类型，独立性提醒比的是评审人和被评审那一篇的作者。被指向的每个类型都得有
    // author 字段，少一个就是一条警告，上面已经要求一条都没有。
    const FieldDef target = fieldOf("review", "target");
    CHECK(target.of == std::vector<std::string>{"hlr",         "llr",          "component", "code_unit",
                                                "test_case",   "test_procedure", "test_result", "plan",
                                                "standard"});
    CHECK(target.trace == std::optional<Trace>(Trace::Derive));
    REQUIRE(target.independent.has_value());
    CHECK(target.independent->by == "reviewer");
    CHECK(target.independent->from == "author");
    for (const std::string& name : target.of) CHECK(fieldOf(name.c_str(), "author").type == FieldType::Strings);

    // 问题报告作用在它指向的那一篇上：affects 的方向和 derive 相反，被指向的那一头看得到还有几篇没做完。
    const FieldDef affects = fieldOf("problem_report", "affects");
    CHECK(affects.of == std::vector<std::string>{"sysreq",    "hlr",         "llr",        "component",
                                                 "code_unit", "test_case",   "test_procedure", "plan",
                                                 "standard"});
    CHECK(affects.trace == std::optional<Trace>(Trace::Affects));

    // 目标的证据有两处：评审记录和测试用例。
    CHECK(fieldOf("review", "objectives").trace == std::optional<Trace>(Trace::Derive));
    CHECK(fieldOf("test_case", "objectives").trace == std::optional<Trace>(Trace::Derive));

    // 里程碑、准则、任务是后加的三个类型：库就是项目，里程碑不挂在项目下。
    // 准则满足与否只按条件算；它另有只有 dropped 的生命周期，退役了留档但不进检查单。
    const std::optional<TypeDef> criterion = library.type("criterion", false);
    REQUIRE(criterion.has_value());
    const FieldDef* criterionState = criterion->lifecycleField();
    REQUIRE(criterionState != nullptr);
    CHECK_FALSE(criterionState->done.has_value());
    CHECK(criterionState->dropped == std::vector<std::string>{"retired"});
    // 判断是一句写在字符串字段上的话，字段上标 judgment: true：引擎只当字符串存、原样透传标记，求值在呈现的语义层里。
    const FieldDef judgmentField = fieldOf("criterion", "condition");
    CHECK(judgmentField.type == FieldType::String);
    CHECK_FALSE(judgmentField.required);
    const FieldValue* judgment = judgmentField.extensions.find("judgment");
    REQUIRE(judgment != nullptr);
    CHECK(judgment->text == "true");
    // 准则属于哪个里程碑：必填；不写 trace，没有准则的里程碑不是“未覆盖”。
    const FieldDef owner = fieldOf("criterion", "milestone");
    CHECK(owner.type == FieldType::Ref);
    CHECK(owner.of == std::vector<std::string>{"milestone"});
    CHECK(owner.required);
    CHECK(owner.trace == std::nullopt);
    // 任务属于哪个里程碑，落在哪些数据项上。数据项只是归属：不写 trace，也不写 affects——
    // 需求上挂着没做完的任务是常态，不该篇篇都提醒“还有几篇任务没做完”。
    CHECK(fieldOf("task", "milestone").of == std::vector<std::string>{"milestone"});
    const FieldDef items = fieldOf("task", "items");
    CHECK(items.type == FieldType::Refs);
    CHECK(items.of == std::vector<std::string>{"hlr",            "llr",            "component",    "code_unit",
                                               "test_case",      "test_procedure", "test_result",  "review",
                                               "problem_report", "plan",           "standard"});
    CHECK(items.trace == std::nullopt);
    // 任务带依赖：阻塞和依赖成环的判断要有关系可写，示例准则里也有一条看它。
    CHECK(fieldOf("task", "depends").trace == std::optional<Trace>(Trace::Depends));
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
        const FieldValue* semantics = enabledType->extensions.find("semantics");
        REQUIRE(semantics != nullptr);
        CHECK(semantics->text == "trace/v1");
    }

    SECTION("the judgments come out of the declared relations") {
        // 一条链的头两环，外加五件要被看出来的事：没人落实的系统需求、评审人就是作者的评审、打开的问题报告，
        // 以及两件要被放过的事：撤销的高层需求、判定不成立的问题报告。
        dir.write("lib/sysreqs/SYSREQ-001.md", document("sysreq", "已落实的系统需求"));
        dir.write("lib/sysreqs/SYSREQ-002.md", document("sysreq", "没人落实的需求"));
        dir.write("lib/hlrs/HLR-001.md",
                  document("hlr", "高层需求", "state: approved\nsource: [SYSREQ-001]\nauthor: zhangsan\n"));
        // 撤销的：它指向 SYSREQ-002，但不作数；也没有评审记录指向它，它自己也不算未覆盖。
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

        // 整条关系：被指向的是 001 和 002。002 只被撤销的高层需求指着——作废的不算，002 仍没有被指向。
        const RelationTrace allocated = library.relation("hlr", "source", std::nullopt, false, true);
        REQUIRE(allocated.groups.size() == 2);
        REQUIRE(allocated.unreferenced.size() == 1);
        CHECK(allocated.unreferenced.front() == "SYSREQ-002");

        // 覆盖只有这一个意思，不看 trace 和 evidence：评审记录指着谁，谁就是被指向的；撤销的高层需求自己是作废的，不进清单。
        const RelationTrace reviewed = library.relation("review", "target", std::nullopt, false, true);
        CHECK(reviewed.unreferenced.empty());

        // 筛选和整条关系对得上：带上 unreferenced 条件的列表里只有它。
        Query query;
        query.collection = "sysreqs";
        Condition condition;
        condition.op = Condition::Op::Unreferenced;
        condition.field = "hlr.source";
        condition.values.push_back("1");
        query.conditions.push_back(std::move(condition));
        const Page<std::shared_ptr<const DocSummary>> page = library.query(query, true);
        REQUIRE(page.items.size() == 1);
        CHECK(page.items.front()->id == "SYSREQ-002");

        // 高层需求那一篇的追溯。评审记录一组两篇、通过一篇，重合一篇：RVW-001 的评审人 zhangsan 也是作者。
        const DocumentTrace trace = library.trace("HLR-001", 50, true);
        const TraceGroup* reviews = groupOf(trace, TraceGroup::Side::Downstream, "target");
        REQUIRE(reviews != nullptr);
        CHECK(reviews->total == 2);
        REQUIRE(reviews->overlap.has_value());
        CHECK(*reviews->overlap == 1);
        REQUIRE(reviews->lifecycleDistribution.has_value());
        CHECK(reviews->lifecycleDistribution->field == "state");
        // 进展由引擎按写了 done 的枚举字段各给一份：评审记录只有结论写了自己的一份，两篇里通过一篇。
        REQUIRE(reviews->progress.size() == 1);
        CHECK(reviews->progress[0].field == "result");
        CHECK(reviews->progress[0].done == 1);
        CHECK(reviews->progress[0].total == 2);
        // 有有效的评审记录指着它：不是未覆盖。
        CHECK_FALSE(reviews->uncovered);
        // 问题报告一组两篇：一篇打开一篇判定不成立。“还有几篇没做完”是引擎数好挂在组上的：作废的那篇不算还没做完。
        const TraceGroup* reports = groupOf(trace, TraceGroup::Side::Downstream, "affects");
        REQUIRE(reports != nullptr);
        CHECK(reports->total == 2);
        CHECK(reports->nonDropped == 1);
        REQUIRE(reports->lifecycleDistribution.has_value());
        CHECK(countOf(*reports->lifecycleDistribution, "open") == 1);
        CHECK(countOf(*reports->lifecycleDistribution, "rejected") == 1);
        REQUIRE(reports->pending.has_value());
        CHECK(*reports->pending == 1);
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

TEST_CASE("the sample milestones and criteria are a starting point that loads cleanly") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir dir;
    // 同 tickink init 一样是整棵目录：示例文档也在种子里，一起拷进库。
    std::filesystem::copy(source / "seed-do178c", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    CHECK(library.info(true).issues.empty());

    // 六个里程碑、二十条准则，编号是前缀加三位序号，连着排下来（没有缺号，也没有重复）。titles 只收编号正常的文档。
    const std::vector<DocRef> milestones = library.titles("milestones", true);
    const std::vector<DocRef> criteria = library.titles("criteria", true);
    REQUIRE(milestones.size() == 6);
    REQUIRE(criteria.size() == 20);
    const auto padded = [](std::size_t n) {
        const std::string digits = std::to_string(n);
        return std::string(3 - digits.size(), '0') + digits;
    };
    for (std::size_t i = 0; i < milestones.size(); ++i) CHECK(milestones[i].id == "MS-" + padded(i + 1));
    for (std::size_t i = 0; i < criteria.size(); ++i) CHECK(criteria[i].id == "CRT-" + padded(i + 1));

    // 每篇示例都没有问题：必填的都在，引用都指得到（没有 DOC_REF_NOT_FOUND）。判断句这里只看切不切得开：和类型声明
    // 对不对得上由呈现的语义层查（前端的种子测试和差分测试），引擎把它当字符串存。正文的第一行是那句标记，说明它是起点。
    const std::string marker = "> 这是种子给的起点，按本项目的情况增删、改写。";
    const auto sample = [&](const DocRef& ref) {
        INFO(ref.id);
        // readDocument 按值返回，正文和摘要都是这个返回值自己的成员。先把整个返回值接住，再读它：
        // 从临时的返回值里取视图或指针，这条语句一结束它就销毁了，编译器不报，运行时读到的是释放了的内存。
        const Library::DocumentContent content = library.readDocument(ref.id, true);
        CHECK(content.data->issues.empty());
        CHECK(content.data->editability == DocEditability::Editable);
        // 正文从结束分隔线的下一行起，开头有一个空行。
        std::string_view rest = content.body;
        while (rest.starts_with('\n')) rest.remove_prefix(1);
        CHECK(rest.starts_with(marker));
    };
    for (const DocRef& ref : milestones) sample(ref);
    for (const DocRef& ref : criteria) sample(ref);

    // 二十条准则两个量词、三种形状都有：all 19、any 1；<字段> in <取值> 12、has <字段> 3、has <类型>.<字段> 5，
    // 其中带 where 的 4 条、带范围的 1 条。种子不用 if。
    std::size_t any = 0;
    std::size_t field = 0;
    std::size_t link = 0;
    std::size_t incoming = 0;
    std::size_t where = 0;
    std::size_t scoped = 0;
    for (const DocRef& ref : criteria) {
        INFO(ref.id);
        // document() 按值返回摘要，field() 给的指针指着摘要自己的字段。同上面：先接住摘要，再用那个指针。
        const std::shared_ptr<const DocSummary> doc = library.document(ref.id, true);
        const FieldValue* condition = doc->field("condition");
        REQUIRE(condition != nullptr);
        CHECK(condition->kind == FieldValue::Kind::String);
        const std::optional<JudgmentTarget> target = parseJudgmentTarget(condition->text);
        REQUIRE(target.has_value());
        CHECK_FALSE(target->ifAny);
        scoped += target->scope.empty() ? 0 : 1;
        any += target->quantifier == Quantifier::Any ? 1 : 0;
        switch (target->shape) {
            case JudgmentShape::Field: ++field; break;
            case JudgmentShape::Link: ++link; break;
            case JudgmentShape::Incoming: ++incoming; break;
        }
        where += target->whereField.empty() ? 0 : 1;
    }
    CHECK(any == 1);
    CHECK(field == 12);
    CHECK(link == 3);
    CHECK(incoming == 5);
    CHECK(where == 4);
    CHECK(scoped == 1);

    // 准则分给六个里程碑：2、2、2、4、7、3。满足与否由呈现的语义层按句子算（前端有差分测试对着引擎采的黄金），
    // 引擎只给结构：组头的篇数、第一页和分布照旧；判断字段是一个标了 judgment 的字符串字段，行和组上不再有求值这一项。
    const std::size_t expected[] = {2, 2, 2, 4, 7, 3};
    for (std::size_t i = 0; i < milestones.size(); ++i) {
        INFO(milestones[i].id);
        const DocumentTrace trace = library.trace(milestones[i].id, 50, true);
        // 准则那一组按持有方的类型认：任务那一组的字段也叫 milestone，只按字段名会找错。
        const TraceGroup* owned = groupFrom(trace, TraceGroup::Side::Downstream, "criterion", "milestone");
        REQUIRE(owned != nullptr);
        CHECK(owned->total == expected[i]);
        CHECK(owned->nonDropped == expected[i]);
        REQUIRE(owned->items.size() == expected[i]);
        for (const TraceRow& row : owned->items) {
            INFO(row.id);
            CHECK_FALSE(row.judgment.has_value());
        }
        CHECK_FALSE(owned->judged.has_value());
        // 准则有生命周期字段（全有效），没有哪个枚举字段写 done：生命周期分布有，进展是空的。
        REQUIRE(owned->lifecycleDistribution.has_value());
        CHECK(owned->lifecycleDistribution->field == "state");
        CHECK(owned->progress.empty());
        const TraceGroup* tasks = groupFrom(trace, TraceGroup::Side::Downstream, "task", "milestone");
        REQUIRE(tasks != nullptr);
        CHECK(tasks->total == 0);
        CHECK_FALSE(tasks->judged.has_value());
    }

    // 整条关系：二十条准则都指得到，没有没写里程碑的，没有断链。六个里程碑都有准则指着，没有被指向的清单是空的。
    const RelationTrace related = library.relation("criterion", "milestone", std::nullopt, false, true);
    REQUIRE(related.groups.size() == 6);
    for (std::size_t i = 0; i < related.groups.size(); ++i) {
        INFO(related.groups[i].id);
        CHECK(related.groups[i].id == milestones[i].id);
        CHECK(related.groups[i].holders.size() == expected[i]);
    }
    CHECK(related.unset.empty());
    CHECK(related.unreferenced.empty());
    CHECK(related.missing.empty());
    // 引擎不下判断：没有求值这一项。
    CHECK_FALSE(related.unmet.has_value());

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
    CHECK_FALSE(head->judged.has_value());
}
