#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

// 索引里的一篇文档：id、位置和解析过的 frontmatter。正文不留在内存里。
// 它带着比较键和解析结果，只在引擎内部和快照测试里用；库的边界返回 DocSummary。
struct DocumentData {
    DocId id;
    std::string number;   // 文件名里的编号；不符合编号规则时为空
    std::string path;     // 相对知识库根，斜杠分隔
    std::string collection;
    std::string folder;   // 相对集合根；在集合根目录时为空
    std::string typeName;
    std::string rev;
    // 排序用的比较键，加载时算好：按字节比较它的结果，和按“前缀加序号数值”比较 id 相同。
    // 现算的话，每比较一次都要重新解析两个编号。
    std::string sortKey;
    std::shared_ptr<const frontmatter::Parsed> frontmatter;
    std::vector<Issue> issues;
    bool configError = false;  // 所在集合的配置有错误
    bool editable = true;      // 能不能在应用里改
    std::string title;
    std::vector<std::string> tags;

    const frontmatter::KeyBlock* find(std::string_view key) const;
    bool hasErrors() const;
};

// 把索引条目转成库边界上的摘要：字段按类型转成 FieldValue，解析结果不出这一层。
// type 为空表示类型加载不出来，字段只能按通用规则给。
std::shared_ptr<const DocSummary> summarizeDocument(const DocumentData& doc, const TypeDef* type);

}  // namespace tickink
