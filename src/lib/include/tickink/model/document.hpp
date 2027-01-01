#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace tickink {

// 文档 id 是不透明字符串：接口、类型名和前端状态都不解析它的结构。
using DocId = std::string;

// 编号：前缀部分加序号，如 T-0003 或 REQ-SYS-SW-SECURITY-001。编号规则只约束文件名和编号分配。
struct DocNumber {
    std::string prefix;
    std::string digits;
};

// 符合编号的形状时返回它：最后一个连字符之后是序号（至少一位数字），之前是前缀部分。前缀部分大写字母开头，
// 只含大写字母、数字和连字符，连字符不结尾、不连续，所以前缀里带不带连字符都没有歧义。
// 序号够不够位数由集合的 idWidth 定，这里不管。
std::optional<DocNumber> parseDocNumber(std::string_view text);

// 编号的前缀部分合不合法：大写字母开头，只含大写字母、数字和连字符，连字符不结尾、不连续。
bool isPrefixPart(std::string_view text);

// 序号去掉前导零：001 和 0001 是同一个数。
std::string significantDigits(const DocNumber& number);

// 判重复用的键：前缀加去掉前导零的序号。位数不同的补零写法算同一个编号。
std::string numberKey(const DocNumber& number);

// 编号不可用的文档用路径型 id：“~” 加相对知识库根的路径。
bool isPathDocId(std::string_view id);
std::string pathDocId(std::string_view relPath);

// 编号按“前缀加序号数值”比较，不按字符串，否则 T-10000 会排在 T-9999 前面。
// 编号排在路径型 id 之前，路径型 id 之间按码位比较。
int compareDocIds(std::string_view a, std::string_view b);

// 引用列排序用的比较键：按 compareDocIds 的次序排好之后，按字节比较这个键的结果和它相同。排序前每一行算一次，
// 比较的时候就不用每对都把两个编号各解析一遍。
std::string docIdOrderKey(std::string_view id);

}  // namespace tickink
