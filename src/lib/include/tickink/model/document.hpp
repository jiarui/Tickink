#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace tickink {

// 文档 id 是不透明字符串：接口、类型名和前端状态都不解析它的结构。
using DocId = std::string;

// 编号：前缀加序号，如 T-0003。编号规则只约束文件名和编号分配。
struct DocNumber {
    std::string prefix;
    std::string digits;
};

// 符合编号规则时返回它：前缀 1 到 4 个字符，大写字母开头，其余是大写字母或数字；序号至少四位。
std::optional<DocNumber> parseDocNumber(std::string_view text);

// 编号不可用的文档用路径型 id：“~” 加相对知识库根的路径。
bool isPathDocId(std::string_view id);
std::string pathDocId(std::string_view relPath);

// 编号按“前缀加序号数值”比较，不按字符串，否则 T-10000 会排在 T-9999 前面。
// 编号排在路径型 id 之前，路径型 id 之间按码位比较。
int compareDocIds(std::string_view a, std::string_view b);

}  // namespace tickink
