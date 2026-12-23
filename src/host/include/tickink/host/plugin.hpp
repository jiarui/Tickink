#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "tickink/model/lang.hpp"

namespace tickink::host {

// 不带 --seed 的 init 拷的那一套种子的名字。
inline constexpr char kDefaultSeed[] = "default";

// 一个呈现插件，也就是 exe 旁边 plugins/<名称>/ 的内容。宿主对它只做三件事：
// 读 manifest.json，把 web/ 当静态文件提供，init 时拷贝种子。
struct Plugin {
    std::string name;
    std::string version;
    LocalizedText label;
    std::string prefix;  // web/ 的挂载前缀，以 / 开头，结尾没有 /
    std::vector<std::string> views;  // 清单里认领的视图类型名
    bool isDefault = false;
    std::filesystem::path dir;
    std::filesystem::path web;  // web/
    // 种子集：名字到目录，按名字排。清单里只写一个目录名时，它就是 default 那一套；没有种子的插件这里是空的。
    // 一个呈现可以有好多套：同一种视图配不同的一组类型和集合，init 时按名字选一套。
    std::vector<std::pair<std::string, std::filesystem::path>> seeds;

    // 名字叫 set 的那一套的目录；没有这一套时是空路径。
    std::filesystem::path seed(std::string_view set) const;
};

struct PluginSet {
    std::vector<Plugin> plugins;  // 按名字排序
    std::vector<std::string> warnings;  // 被跳过的插件和原因，不影响其他插件
    // 视图类型认领表：带前缀的视图类型名 → 提供它的呈现。不带前缀的类型名归默认呈现。
    std::unordered_map<std::string, std::string> viewOwner;

    const Plugin* byName(std::string_view name) const;
    const Plugin* byPrefix(std::string_view prefix) const;
    const Plugin* defaultPlugin() const;
};

// 扫描一个 plugins/ 目录。目录不存在时返回空集，引擎照常启动。
// 单个插件的清单有问题：跳过它，记一条警告。插件之间冲突：记进 errors，调用处不该继续启动。
PluginSet loadPlugins(const std::filesystem::path& dir, std::vector<std::string>& errors);

}  // namespace tickink::host
