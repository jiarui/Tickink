#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("the tasks plugin's manifest and seed load cleanly") {
    const std::filesystem::path source = sourcePlugin();
    REQUIRE(std::filesystem::is_directory(source));

    test::TempDir dir;
    // 用真实的 manifest 和种子；web/ 只补一个占位文件，加载时要求它存在。
    std::filesystem::create_directories(dir.file("plugins/tasks/web"));
    std::filesystem::copy_file(source / "manifest.json", dir.file("plugins/tasks/manifest.json"));
    std::filesystem::copy(source / "seed", dir.file("plugins/tasks/seed"), std::filesystem::copy_options::recursive);
    dir.write("plugins/tasks/web/index.html", "<!doctype html>");
    // 版本不在源码的清单里：暂存插件时 CMake 把 @TICKINK_VERSION@ 换成 project() 的版本，这里照做。
    std::string manifest = dir.read("plugins/tasks/manifest.json");
    const std::string placeholder = "@TICKINK_VERSION@";
    const std::size_t at = manifest.find(placeholder);
    REQUIRE(at != std::string::npos);
    manifest.replace(at, placeholder.size(), host::kTickinkVersion);
    dir.write("plugins/tasks/manifest.json", manifest);

    std::vector<std::string> errors;
    const host::PluginSet plugins = host::loadPlugins(dir.file("plugins"), errors);
    CHECK(errors.empty());
    REQUIRE(plugins.plugins.size() == 1);

    const host::Plugin* tasks = plugins.byName("tasks");
    REQUIRE(tasks != nullptr);
    CHECK(tasks->version == host::kTickinkVersion);
    CHECK(tasks->prefix == "/tasks");
    CHECK(tasks->isDefault);
    CHECK(tasks->views == std::vector<std::string>{"table", "kanban"});
    CHECK(tasks->seed == dir.file("plugins/tasks/seed"));

    // 种子拷进知识库，和 tickink init 一样是整棵目录：类型和集合都要没有错误。
    std::filesystem::create_directories(dir.file("lib"));
    std::filesystem::copy(source / "seed", dir.file("lib"), std::filesystem::copy_options::recursive);

    Library library(dir.file("lib"));
    const LibraryInfo info = library.info(true);
    CHECK(info.issues.empty());
    REQUIRE(info.collections.size() == 2);
    const CollectionDef* tasksInfo = nullptr;
    const CollectionDef* milestones = nullptr;
    for (const CollectionDef& collection : info.collections) {
        if (collection.name == "tasks") tasksInfo = &collection;
        if (collection.name == "milestones") milestones = &collection;
    }
    REQUIRE(tasksInfo != nullptr);
    CHECK_FALSE(tasksInfo->configError);
    CHECK(tasksInfo->idPrefix == "T");
    REQUIRE(milestones != nullptr);
    CHECK_FALSE(milestones->configError);
    CHECK(milestones->idPrefix == "M");

    const std::optional<TypeDef> type = library.type("task", false);
    REQUIRE(type.has_value());
    CHECK(type->valid());
    // 种子的任务类型不带正文模板：小节由 sections 声明，编辑器里各有一栏，写了内容才写进正文。
    CHECK_FALSE(type->bodyTemplate.has_value());
    CHECK(type->sections == std::vector<std::string>{"描述", "验收标准"});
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
    CHECK(milestone->of == std::optional<std::string>("milestone"));
    const FieldDef* depends = type->field("depends");
    REQUIRE(depends != nullptr);
    CHECK(depends->type == FieldType::Refs);
    CHECK(depends->of == std::optional<std::string>("task"));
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
}
