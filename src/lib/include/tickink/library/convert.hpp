#pragma once

#include "tickink/frontmatter/value.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

// YAML 里的值转成库边界上的值：不带引号风格和行号，标量的类型按 YAML 核心 schema 定，
// 加引号的标量始终是字符串。配置和类型默认值用它。
FieldValue fieldValueOf(const ConfigValue& value);

// 文档字段的取值：先按字段类型归类，规则和接口返回的形状一致。值不合字段类型时退回通用规则，
// 界面上才看得到文件里现在写的是什么。
FieldValue fieldValueOf(const ConfigValue& value, const FieldDef& field);

// 库边界上的值转回 YAML：一律按不加引号的标量构造，改写时已有键的引号风格由键块决定，
// 新键该加引号的由编码器判断。行号对写入没有意义。
ConfigValue configValueOf(const FieldValue& value);

}  // namespace tickink
