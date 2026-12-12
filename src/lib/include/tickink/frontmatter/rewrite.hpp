#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/model/value.hpp"

namespace tickink::frontmatter {

// 一个键的变更。value 为空表示删除这个键。见设计文档 4.3、docs/m2.md 第 5 节。
struct Change {
    std::string key;
    std::optional<ConfigValue> value;
};

struct Edited {
    std::string text;      // 新全文
    bool changed = false;  // 有任何一个键真的变了
};

// 只替换被指定的键块，其余字节原样保留：BOM、行尾、未改动的块、正文都不动。
// 前置条件：parsed 是 text 的解析结果，split.ok 且 !broken；changes 的键不重复。
Edited rewrite(std::string_view text, const Parsed& parsed, const std::vector<Change>& changes);

// 把一个值写成 YAML 文本，可能占多行（多行字符串写成字面块）。
// preferred 是原值的引号风格：改写时沿用它，免得每改一次值就多一次风格 diff。
std::string encodeValue(const ConfigValue& value, ScalarStyle preferred = ScalarStyle::Plain);

// 一个标量在 YAML 里的写法。单行；需要转义时用双引号。
std::string encodeScalar(std::string_view text, ScalarStyle preferred = ScalarStyle::Plain);

// 两个值是否相等。忽略写法（引号风格、行号），只比内容。
bool sameValue(const ConfigValue& a, const ConfigValue& b);

}  // namespace tickink::frontmatter
