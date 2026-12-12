#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/value.hpp"

namespace tickink::frontmatter {

// 一个顶层键和它的块。切分规则见设计文档 4.3。行号都相对 frontmatter 的第一行，从 0 数。
struct KeyBlock {
    std::string key;
    ConfigValue value;
    int keyLine = 0;    // 键所在的行。报行号用这个
    int firstLine = 0;  // 块的第一行：紧贴在键上方的空行和注释行也归它。第一个键的块从键本身开始
    int lastLine = 0;   // 块的结束行，不含：下一个键上方的空行和注释行不在这里面
};

// 整个文件切成 frontmatter 和正文。偏移量都是相对文件开头的字节数，BOM 算在内。
struct Split {
    bool bom = false;
    bool crlf = false;  // 主导行尾是 CRLF
    bool ok = false;    // 找到了完整的 frontmatter
    std::size_t contentStart = 0;  // 开头分隔线之后
    std::size_t contentEnd = 0;    // 结束分隔线的行首
    std::size_t bodyStart = 0;     // 结束分隔线之后
    int contentFirstLine = 0;      // frontmatter 第一行在文件里的行号，从 0 数
    std::vector<Issue> issues;
};

struct Parsed {
    Split split;
    std::vector<KeyBlock> blocks;  // 文件里的顺序，重复的键各占一块；find() 取第一个
    std::vector<Issue> issues;     // 结构问题
    int lineCount = 0;             // frontmatter 一共有几行
    // 这块 frontmatter 是不是走了快速路径。只用来诊断和测试，结果两条路径没有差别。
    bool fastPath = false;

    const KeyBlock* find(std::string_view key) const;

    // 有结构问题，也就是设计文档 5.3 表里的第三类：引擎没法安全地按键块改写，文档在应用里只读。
    bool broken() const;
};

Split splitFile(std::string_view text, const std::string& file);

// 解析 frontmatter。正文不解析，这里也不返回它。
// 形状简单的 frontmatter（每行一个“键: 值”，值是不加引号的文字或者一个列表）走快速路径，其余交给 yaml-cpp。
Parsed parseFrontmatter(std::string_view text, const std::string& file);

// 永远走 yaml-cpp。测试拿它和快速路径对照；引擎自己不用它。
Parsed parseFrontmatterSlow(std::string_view text, const std::string& file);

}  // namespace tickink::frontmatter
