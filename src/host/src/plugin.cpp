#include "tickink/host/plugin.hpp"

#include <algorithm>
#include <fstream>
#include <optional>
#include <system_error>

#include <nlohmann/json.hpp>

#include "tickink/library/library.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/path.hpp"

namespace tickink::host {

namespace {

constexpr const char* kManifest = "manifest.json";

// 目录名转成 UTF-8。转不出来的（Windows 上是落单的代理项，POSIX 上是不是合法 UTF-8 的字节）用占位符：
// 名字要进警告文案和接口的 JSON，带不了这种字符。占位符过不了呈现名的检查，这个插件会被跳过并给出警告。
std::string displayName(const std::filesystem::path& dir) {
    const auto name = platform::tryPathToUtf8(dir.filename());
    return name && isValidUtf8(*name) ? std::move(*name) : std::string("?");
}

// 和内置命令同名的呈现没法用 `tickink <呈现> browser` 启动。
bool isReservedName(std::string_view name) {
    return name == "init" || name == "browser" || name == "check" || name == "export" || name == "help" ||
           name == "version";
}

// 小写字母开头，其余是小写字母、数字或连字符。
bool isLowerName(std::string_view name) {
    const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    if (name.empty() || !lower(name.front())) return false;
    return std::all_of(name.begin(), name.end(), [&](char c) { return lower(c) || (c >= '0' && c <= '9') || c == '-'; });
}

bool isPluginName(std::string_view name) {
    return isLowerName(name) && !isReservedName(name);
}

// 不带前缀的视图类型名，或者“呈现名.视图名”。
bool isViewName(std::string_view name) {
    const auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    };
    const auto allowed = [&](char c) { return alnum(c) || c == '.'; };
    if (name.empty() || !std::all_of(name.begin(), name.end(), allowed)) return false;
    const std::size_t dot = name.find('.');
    if (dot == std::string_view::npos) return true;  // 不带前缀的类型名
    // “呈现名.视图名”：呈现名就是插件名，视图名不能是空的，也不能再带点。
    const std::string_view owner = name.substr(0, dot);
    const std::string_view view = name.substr(dot + 1);
    return isPluginName(owner) && !view.empty() && view.find('.') == std::string_view::npos;
}

// 以 / 开头，结尾没有 /，每一段都不能是空的，也不能占用 /api 和 /raw。
bool isPrefix(std::string_view prefix) {
    if (prefix.size() < 2 || prefix.front() != '/' || prefix.back() == '/') return false;
    std::size_t start = 1;
    while (start <= prefix.size()) {
        const std::size_t slash = prefix.find('/', start);
        const std::string_view segment =
            prefix.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        const auto safe = [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                   c == '_' || c == '.' || c == '~';
        };
        if (segment.empty() || !std::all_of(segment.begin(), segment.end(), safe)) return false;
        if (start == 1 && (segment == "api" || segment == "raw")) return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

// a 按路径段是 b 的前缀（/tracker 是 /tracker/extra 的前缀，/tracker 不是 /tracker2 的前缀）。
bool isUnderPrefix(std::string_view a, std::string_view b) {
    return b.size() > a.size() && b.compare(0, a.size(), a) == 0 && b[a.size()] == '/';
}

std::optional<LocalizedText> readLabel(const nlohmann::json& manifest) {
    const auto it = manifest.find("label");
    if (it == manifest.end()) return std::nullopt;

    LocalizedText text;
    if (it->is_string()) {
        text.plain = it->get<std::string>();
        return text;
    }
    if (!it->is_object()) return std::nullopt;
    for (auto entry = it->begin(); entry != it->end(); ++entry) {
        if (!entry.value().is_string()) return std::nullopt;
        text.entries.emplace_back(entry.key(), entry.value().get<std::string>());
    }
    return text;
}

// 读一个插件的清单。有问题时返回空，reason 说明原因。
std::optional<Plugin> loadPlugin(const std::filesystem::path& dir, std::string& reason) {
    std::error_code ec;
    const std::string name = displayName(dir);

    const std::filesystem::path manifestPath = dir / kManifest;
    if (!std::filesystem::is_regular_file(manifestPath, ec)) {
        reason = "no " + std::string(kManifest);
        return std::nullopt;
    }

    std::ifstream in(manifestPath, std::ios::binary);
    if (!in) {
        reason = "cannot read " + std::string(kManifest);
        return std::nullopt;
    }
    nlohmann::json manifest;
    try {
        in >> manifest;
    } catch (const nlohmann::json::exception& e) {
        reason = std::string(kManifest) + " is not valid JSON: " + e.what();
        return std::nullopt;
    }

    const auto fail = [&](std::string message) {
        reason = std::move(message);
        return std::nullopt;
    };
    if (!manifest.is_object()) return fail(std::string(kManifest) + " must be a JSON object");

    // requiresApi 和库接口的主版本不一致：跳过。这条警告的措辞和其他的不一样，单独说清楚。
    const auto api = manifest.find("requiresApi");
    if (api == manifest.end() || !api->is_number_integer() || api->get<int>() != kApiVersion) {
        const std::string found = api != manifest.end() && api->is_number_integer() ? std::to_string(api->get<int>())
                                                                                     : std::string("none");
        return fail("requiresApi is " + found + ", but this engine provides " + std::to_string(kApiVersion));
    }

    Plugin plugin;
    plugin.dir = dir;
    if (!isPluginName(name)) return fail("directory name '" + name + "' is not a valid presentation name");
    const auto nameField = manifest.find("name");
    if (nameField == manifest.end() || !nameField->is_string() || nameField->get<std::string>() != name) {
        return fail(std::string("'name' must match the directory name '") + name + "'");
    }
    plugin.name = name;

    const auto version = manifest.find("version");
    if (version == manifest.end() || !version->is_string()) return fail("'version' must be a string");
    plugin.version = version->get<std::string>();

    const auto prefix = manifest.find("prefix");
    if (prefix == manifest.end() || !prefix->is_string() || !isPrefix(prefix->get<std::string>())) {
        return fail("'prefix' must be a path like /tasks; '/api' and '/raw' are reserved");
    }
    plugin.prefix = prefix->get<std::string>();

    if (const auto label = readLabel(manifest)) {
        plugin.label = std::move(*label);
    } else {
        return fail("'label' must be a string or a {language: text} object");
    }

    const auto views = manifest.find("views");
    if (views != manifest.end()) {
        if (!views->is_array()) return fail("'views' must be an array of view type names");
        for (const nlohmann::json& view : *views) {
            if (!view.is_string() || !isViewName(view.get<std::string>())) {
                return fail("'views' has an invalid view type name");
            }
            if (std::find(plugin.views.begin(), plugin.views.end(), view.get<std::string>()) != plugin.views.end()) {
                return fail("'views' lists '" + view.get<std::string>() + "' twice");
            }
            plugin.views.push_back(view.get<std::string>());
        }
    }

    const auto isDefault = manifest.find("default");
    if (isDefault != manifest.end()) {
        if (!isDefault->is_boolean()) return fail("'default' must be true or false");
        plugin.isDefault = isDefault->get<bool>();
    }

    plugin.web = dir / "web";
    if (!std::filesystem::is_directory(plugin.web, ec)) return fail("the web/ directory is missing");

    // 种子：写一个目录名就是默认的那一套；也可以按名字给好几套，init 时用 --seed 选。
    const auto seed = manifest.find("seed");
    if (seed != manifest.end()) {
        const auto add = [&](const std::string& name, const nlohmann::json& directory) {
            if (!directory.is_string()) {
                reason = "'seed' must map a set name to a directory name";
                return false;
            }
            const std::optional<std::string> relative = normalizeConfigPath(directory.get<std::string>());
            if (!relative) {
                reason = "'seed' must be a relative path inside the plugin directory";
                return false;
            }
            plugin.seeds.emplace_back(name, dir / platform::utf8ToPath(*relative));
            return true;
        };
        if (seed->is_string()) {
            if (!add(kDefaultSeed, *seed)) return std::nullopt;
        } else if (seed->is_object()) {
            // 不带 --seed 的 init 要知道拷哪一套，所以 default 这一套不能少。
            bool hasDefault = false;
            for (auto entry = seed->begin(); entry != seed->end(); ++entry) {
                if (!isLowerName(entry.key())) return fail("seed set '" + entry.key() + "' is not a lowercase name");
                if (!add(entry.key(), entry.value())) return std::nullopt;
                hasDefault = hasDefault || entry.key() == kDefaultSeed;
            }
            if (!hasDefault) return fail("the seed sets must include one named '" + std::string(kDefaultSeed) + "'");
            std::sort(plugin.seeds.begin(), plugin.seeds.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
        } else {
            return fail("'seed' must be a directory name or an object of {set name: directory}");
        }
    }
    return plugin;
}

}  // namespace

std::filesystem::path Plugin::seed(std::string_view set) const {
    for (const auto& [called, directory] : seeds) {
        if (called == set) return directory;
    }
    return {};
}

const Plugin* PluginSet::byName(std::string_view name) const {
    for (const Plugin& plugin : plugins) {
        if (plugin.name == name) return &plugin;
    }
    return nullptr;
}

const Plugin* PluginSet::byPrefix(std::string_view prefix) const {
    for (const Plugin& plugin : plugins) {
        if (plugin.prefix == prefix) return &plugin;
    }
    return nullptr;
}

const Plugin* PluginSet::defaultPlugin() const {
    for (const Plugin& plugin : plugins) {
        if (plugin.isDefault) return &plugin;
    }
    return nullptr;
}

PluginSet loadPlugins(const std::filesystem::path& dir, std::vector<std::string>& errors) {
    PluginSet out;

    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;

    std::vector<std::filesystem::path> entries;
    for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) && !ec) entries.push_back(it->path());
    }

    // 按名字排序，报错的顺序才稳定。
    std::sort(entries.begin(), entries.end());
    for (const std::filesystem::path& path : entries) {
        std::string reason;
        std::optional<Plugin> plugin = loadPlugin(path, reason);
        if (plugin) {
            out.plugins.push_back(std::move(*plugin));
        } else {
            out.warnings.push_back("skipped presentation '" + displayName(path) + "': " + reason);
        }
    }

    // 插件之间的冲突是加载期错误。
    for (std::size_t i = 0; i < out.plugins.size(); ++i) {
        const Plugin& plugin = out.plugins[i];
        for (std::size_t j = 0; j < i; ++j) {
            const std::string& other = out.plugins[j].prefix;
            if (other == plugin.prefix) {
                errors.push_back("presentations '" + out.plugins[j].name + "' and '" + plugin.name +
                                 "' use the same prefix '" + plugin.prefix + "'");
            } else if (isUnderPrefix(other, plugin.prefix) || isUnderPrefix(plugin.prefix, other)) {
                // 前缀按注册顺序匹配，/tracker 会把 /tracker/extra 的请求也接走。
                errors.push_back("the prefix of presentation '" + plugin.name + "' ('" + plugin.prefix +
                                 "') overlaps the prefix of '" + out.plugins[j].name + "' ('" + other + "')");
            }
        }

        for (const std::string& view : plugin.views) {
            const std::size_t dot = view.find('.');
            const std::string qualified = dot == std::string::npos ? plugin.name + "." + view : view;
            const std::string owner = dot == std::string::npos ? plugin.name : view.substr(0, dot);

            if (dot == std::string::npos && !plugin.isDefault) {
                // 不带前缀的类型名归默认呈现。
                errors.push_back("presentation '" + plugin.name + "' claims the unprefixed view type '" + view +
                                 "', but it is not the default presentation");
            } else if (owner != plugin.name) {
                errors.push_back("presentation '" + plugin.name + "' claims view type '" + view +
                                 "', which belongs to presentation '" + owner + "'");
            }

            if (dot == std::string::npos) out.viewOwner.emplace(view, plugin.name);  // 不带前缀的名字也归它
            const auto inserted = out.viewOwner.emplace(qualified, plugin.name);
            if (!inserted.second) {
                errors.push_back("presentations '" + inserted.first->second + "' and '" + plugin.name +
                                 "' both claim view type '" + qualified + "'");
            }
        }
    }

    std::size_t defaults = 0;
    for (const Plugin& plugin : out.plugins) defaults += plugin.isDefault ? 1 : 0;
    if (!out.plugins.empty() && defaults != 1) {
        errors.push_back("exactly one presentation must have \"default\": true; found " + std::to_string(defaults));
    }
    return out;
}

}  // namespace tickink::host
