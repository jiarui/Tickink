#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/types.hpp"
#include "tickink/platform/path.hpp"

using namespace tickink;

namespace {

std::filesystem::path sourcePlugin() {
    return platform::utf8ToPath(TICKINK_SOURCE_PLUGINS_DIR);
}

}  // namespace

TEST_CASE("the tracker plugin's manifest and seed load cleanly") {
    const std::filesystem::path source = sourcePlugin();
    REQUIRE(std::filesystem::is_directory(source));

    test::TempDir dir;
    // 用真实的 manifest 和种子；web/ 只补一个占位文件，加载时要求它存在。
    std::filesystem::create_directories(dir.file("plugins/tracker/web"));
    std::filesystem::copy_file(source / "manifest.json", dir.file("plugins/tracker/manifest.json"));
    std::filesystem::copy(source / "seed", dir.file("plugins/tracker/seed"), std::filesystem::copy_options::recursive);
    dir.write("plugins/tracker/web/index.html", "<!doctype html>");
    // 版本不在源码的清单里：暂存插件时 CMake 把 @TICKINK_VERSION@ 换成 project() 的版本，这里照做。
    std::string manifest = dir.read("plugins/tracker/manifest.json");
    const std::string placeholder = "@TICKINK_VERSION@";
    const std::size_t at = manifest.find(placeholder);
    REQUIRE(at != std::string::npos);
    manifest.replace(at, placeholder.size(), host::kTickinkVersion);
    dir.write("plugins/tracker/manifest.json", manifest);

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
    // 清单里只写一个目录名：它就是 default 那一套，下一轮加第二套时这里和暂存脚本一起改。
    REQUIRE(tracker->seeds.size() == 1);
    CHECK(tracker->seed(host::kDefaultSeed) == dir.file("plugins/tracker/seed"));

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
    // “不做”的需求不算做完：已上线才是。
    CHECK(requirementType->field("state")->done == std::vector<std::string>{"released"});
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
    // 分布和看板的分组看类型里第一个枚举字段：项目里那是状态，不是健康度。
    const auto firstEnum = std::find_if(projectType->fields.begin(), projectType->fields.end(),
                                        [](const FieldDef& field) { return field.type == FieldType::Enum; });
    REQUIRE(firstEnum != projectType->fields.end());
    CHECK(firstEnum->name == "state");
    CHECK(firstEnum->done == std::vector<std::string>{"completed"});
    // 健康度不是第一个枚举字段，也没有声明哪些取值算做完。
    CHECK(health->done == std::nullopt);
}
