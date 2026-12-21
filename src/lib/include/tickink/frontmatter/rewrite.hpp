#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/frontmatter/value.hpp"

namespace tickink::frontmatter {

// 一个键的变更。value 为空表示删除这个键。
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

// 把一份配置写成块式的 YAML，给整份写出的配置文件用（键块改写用的是 encodeValue 的行内写法）。
// 只展开两层：顶层的映射逐行写“键: 值”，值是映射列表的写成“- ”开头的列表项，再往里的（叶子上的列表和映射）
// 写在行内，和种子文件的写法一致。每一行以换行结尾。写出来的东西 parseConfig 读得回来。
std::string encodeBlock(const ConfigValue& value, std::size_t indent);

// 一个标量在 YAML 里的写法。单行；需要转义时用双引号。
std::string encodeScalar(std::string_view text, ScalarStyle preferred = ScalarStyle::Plain);

// 两个值是否相等。忽略写法（引号风格、行号），只比内容。
bool sameValue(const ConfigValue& a, const ConfigValue& b);

}  // namespace tickink::frontmatter
