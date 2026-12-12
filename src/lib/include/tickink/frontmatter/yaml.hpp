#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/value.hpp"

namespace tickink::frontmatter {

// 解析一个配置文件（类型定义、集合配置）。语法错误变成一条带行号的 Issue，错误码用 syntaxCode。
// 解析不了时返回空值，这时文件里已有的问题都记在 issues 里。
ConfigValue parseConfig(std::string_view text, const std::string& file, std::string_view syntaxCode,
                        std::vector<Issue>& issues);

}  // namespace tickink::frontmatter
