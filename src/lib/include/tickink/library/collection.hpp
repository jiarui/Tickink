#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

// collection.yaml 的内容，只经过“这一个文件自己”能做的检查。
// 和别的集合、和类型文件有关的检查在扫描收尾时做。
struct CollectionConfig {
    std::string typeName;
    std::string idPrefix;  // 格式合法时非空
    std::string storage;
    std::string defaultView;
    ConfigValue views;  // 整段归呈现管，库只保证它是合法的 YAML
    bool rawHtml = false;
    std::vector<Issue> issues;
};

CollectionConfig loadCollection(std::string_view text, std::string_view file);

// 编号前缀：1 到 4 个字符，大写字母开头，其余是大写字母或数字。
bool isIdPrefix(std::string_view text);

// 已注册的存储后端。第一版只有文件夹。
bool isRegisteredStorage(std::string_view name);

}  // namespace tickink
