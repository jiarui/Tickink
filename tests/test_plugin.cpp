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

    // 种子拷进知识库：类型和集合都要没有错误。
    std::filesystem::create_directories(dir.file("lib/types"));
    std::filesystem::create_directories(dir.file("lib/tasks"));
    std::filesystem::copy_file(source / "seed/types/task.yaml", dir.file("lib/types/task.yaml"));
    std::filesystem::copy_file(source / "seed/tasks/collection.yaml", dir.file("lib/tasks/collection.yaml"));

    Library library(dir.file("lib"));
    const LibraryInfo info = library.info(true);
    CHECK(info.issues.empty());
    REQUIRE(info.collections.size() == 1);
    CHECK(info.collections[0].name == "tasks");
    CHECK_FALSE(info.collections[0].configError);
    CHECK(info.collections[0].idPrefix == "T");

    const std::optional<TypeDef> type = library.type("task", false);
    REQUIRE(type.has_value());
    CHECK(type->valid());
    REQUIRE(type->bodyTemplate.has_value());
    CHECK(type->field("title") != nullptr);
    CHECK(type->field("title")->required);
    CHECK(type->field("updated") != nullptr);
    CHECK(type->field("updated")->managed == Managed::Updated);
}
