#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/frontmatter/value.hpp"

namespace tickink::frontmatter {

// 解析一个配置文件（类型定义、集合配置）。语法错误变成一条带行号的 Issue，错误码用 syntaxCode；
// 展开的节点数有上限（别名嵌套会成倍放大），超了也按 syntaxCode 报。
// 标量或键不是合法的 UTF-8 时按 encodingCode 报，行号是它所在的那一行。带 BOM 的 UTF-16 由解析器转码，不算。
// 解析不了时返回空值，这时文件里已有的问题都记在 issues 里。
ConfigValue parseConfig(std::string_view text, const std::string& file, std::string_view syntaxCode,
                        std::string_view encodingCode, std::vector<Issue>& issues);

}  // namespace tickink::frontmatter
