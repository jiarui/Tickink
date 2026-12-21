#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/value.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// 库内部用的加载和校验函数。声明在头文件里是为了能单独测试。

// 解析并校验一个类型定义文件。name 是文件名去掉 .yaml，file 是相对知识库根的路径。
// 有错误的类型照样返回，问题记在 TypeDef::issues 里。
TypeDef loadType(std::string_view name, std::string_view text, std::string_view file);

// 一个值合不合字段类型。枚举要带上字段定义，用来查取值表。
bool conformsToType(const ConfigValue& value, FieldType type, const FieldDef& field);

}  // namespace tickink
