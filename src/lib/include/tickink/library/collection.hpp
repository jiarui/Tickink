#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/value.hpp"
#include "tickink/model/issue.hpp"

namespace tickink {

// 编号由哪几块拼成。只有两种写法，段与段之间用连字符：文件夹名、文件名的解析和子项文件夹的命名都认连字符。
inline constexpr std::string_view kIdFormatPlain = "{prefix}-{number}";
inline constexpr std::string_view kIdFormatFolder = "{prefix}-{folder}-{number}";

inline constexpr std::size_t kMaxIdPrefixLength = 32;
inline constexpr int kDefaultIdWidth = 4;
inline constexpr int kMaxIdWidth = 12;

// collection.yaml 的内容，只经过“这一个文件自己”能做的检查。
// 和别的集合、和类型文件有关的检查在扫描收尾时做。
struct CollectionConfig {
    std::string typeName;
    std::string idPrefix;  // 格式合法时非空
    int idWidth = kDefaultIdWidth;      // 序号至少几位，新建时也补到这么多位
    bool idFromFolder = false;          // 编号带上所在的文件夹：idFormat 里夹了 {folder}
    std::string storage;
    std::string defaultView;
    ConfigValue views;  // 整段归呈现管，库只保证它是合法的 YAML
    bool rawHtml = false;
    std::vector<Issue> issues;
};

CollectionConfig loadCollection(std::string_view text, std::string_view file);

// 编号前缀：1 到 32 个字符，写法同编号的前缀部分（大写字母开头，连字符分段，每段不空）。
bool isIdPrefix(std::string_view text);

// idWidth 的合法范围。
bool isIdWidth(std::int64_t width);

// 已注册的存储后端。第一版只有文件夹。
bool isRegisteredStorage(std::string_view name);

}  // namespace tickink
