#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tickink::render {

// 一个链接目标解析之后的结果。
struct LinkTarget {
    enum class Kind : std::uint8_t { External, Attachment, Document, Unavailable };

    Kind kind = Kind::External;
    std::string href;   // 最终写进 HTML 的地址
    std::string docId;  // Kind::Document：目标文档的 id
    std::string anchor; // Kind::Document：# 后面的部分，没有 #；没有锚点时为空
};

// 判断一个目标是什么，要全库索引，所以由库在渲染时提供。
using LinkResolver = std::function<LinkTarget(std::string_view target)>;

// Markdown 转 HTML。自身无状态：集合的渲染选项和链接怎么解析都由调用处给。
// 结果还没有消毒，插进页面前要过 DOMPurify。
std::string renderMarkdown(std::string_view markdown, bool rawHtml, const LinkResolver& resolve);

// 正文里标准 Markdown 链接的目标，按出现的顺序，实体已经还原。不解析、不去重：代码段和行内代码里的不算链接，
// 图片、脚注引用和原始 HTML 的 <a> 也不是；这些和渲染时能点开的是同一批。rawHtml 要和渲染时给的一致。
std::vector<std::string> extractMarkdownLinks(std::string_view markdown, bool rawHtml);

}  // namespace tickink::render
