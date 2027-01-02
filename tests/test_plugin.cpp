#include <catch2/catch_test_macros.hpp>

#include "support/queries.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/host/cli.hpp"
#include "tickink/host/http.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/library/library.hpp"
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

// 清单里两套种子的目录名。默认那一套在清单里的键和目录名不一样，init 点名时用键。
constexpr std::string_view seedDirs[] = {"seed", "seed-do178c"};

// 一个目录下全部普通文件的相对路径，斜杠分隔，排好序。点开头的目录是引擎自己的状态，不算。
std::vector<std::string> filesUnder(const std::filesystem::path& root) {
    std::vector<std::string> out;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) continue;
        std::string relative = entry.path().lexically_relative(root).generic_string();
        if (relative.starts_with('.')) continue;
        out.push_back(std::move(relative));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string readAll(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// 一套种子拷进一个库之后，在真实的引擎里要干净地加载：没有问题，没有集合配置错误，每个类型都有效，
// 每篇示例都没有问题而且能编辑（种子可以不带示例）。只看引擎自己校验得出的东西（结构、引用、必填、加载器认不认），
// 不看种子里写了什么：字段、取值、声明和有几篇，归前端的种子测试和种子自己。
void expectSeedLoadsCleanly(const std::filesystem::path& lib) {
    Library library(lib);
    const LibraryInfo info = library.info(true);
    CHECK(info.issues.empty());
    for (const CollectionDef& collection : info.collections) {
        INFO(collection.name);
        CHECK_FALSE(collection.configError);
    }
    for (const TypeDef& type : library.types(false)) {
        INFO(type.name);
        CHECK(type.valid());
        CHECK(type.issues.empty());
    }
    for (const CollectionDef& collection : info.collections) {
        for (const DocRef& ref : test::titles(library, collection.name, false)) {
            INFO(ref.id);
            // readDocument 按值返回，正文和摘要都是这个返回值自己的成员，先接住再读。
            const Library::DocumentContent content = library.readDocument(ref.id, false);
            CHECK(content.data->issues.empty());
            CHECK(content.data->editability == DocEditability::Editable);
        }
    }
}

}  // namespace

// 这个文件只测真实的插件：清单能加载，两套种子在真实的引擎里能干净地加载，init 原样拷贝一套种子。
// 种子里写了什么不在这里断言：引擎不解释那些声明，断言它们只是把种子的数据抄进测试，种子一改测试就得
// 跟着改，却什么也没多保证。写得对不对归两处：声明和示例准则的判断句在前端的种子测试里用语义层读一遍，
// 透传和追溯的机制在别的测试文件里用合成的类型测。

TEST_CASE("the tracker plugin's manifest loads and lists both seed sets") {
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
    // 清单里列着两套：默认的那一套和 DO-178C 的那一套。
    REQUIRE(tracker->seeds.size() == 2);
    CHECK(tracker->seed(host::kDefaultSeed) == dir.file("plugins/tracker/seed"));
    CHECK(tracker->seed("do178c") == dir.file("plugins/tracker/seed-do178c"));
}

TEST_CASE("both seed sets load cleanly in a real library") {
    const std::filesystem::path source = sourcePlugin();
    for (const std::string_view name : seedDirs) {
        INFO(name);
        test::TempDir dir;
        // 和 tickink init 一样是整棵目录拷进去：类型、集合和示例文档一起。
        std::filesystem::copy(source / std::string(name), dir.file("lib"), std::filesystem::copy_options::recursive);
        expectSeedLoadsCleanly(dir.file("lib"));
    }
}

TEST_CASE("tickink init --seed copies exactly that seed set, file for file") {
    const std::filesystem::path source = sourcePlugin();
    test::TempDir install;
    stagePlugin(install);
    for (const std::string_view name : seedDirs) {
        INFO(name);
        const std::filesystem::path lib = install.file("lib-" + std::string(name));
        const std::filesystem::path seed = source / std::string(name);
        // 默认那一套不点名，和用户平常的 init 一样；另一套按清单里的键点名。
        std::vector<std::string> args{"init", platform::pathToUtf8(lib)};
        if (name != "seed") {
            args.emplace_back("--seed");
            args.emplace_back("do178c");
        }
        // runCli 的第二个参数是 exe 所在的目录：指到临时目录，插件就从它的 plugins/ 里加载。
        CHECK(host::runCli(args, install.path) == 0);

        // 拷出来的库就是那套种子本身：相对路径一个不多一个不少，内容逐字节相同。这一句同时说明另一套
        // 独有的文件不在，种子里新加、改名、删掉的文件也不用在这里登记。
        const std::vector<std::string> expected = filesUnder(seed);
        REQUIRE_FALSE(expected.empty());
        CHECK(filesUnder(lib) == expected);
        for (const std::string& relative : expected) {
            INFO(relative);
            CHECK(readAll(lib / relative) == readAll(seed / relative));
        }
        expectSeedLoadsCleanly(lib);
    }
}
