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
    DocId id;              // 句柄：有可用编号时就是编号，否则是路径型句柄
    std::string identity;  // 身份键（前缀加去掉前导零的序号）；没有可用身份时为空
    std::string number;    // 文件名里的编号；不符合编号规则、撞号或撞墓碑时为空
    std::string path;     // 相对知识库根，斜杠分隔
    std::string collection;
    std::string folder;   // 相对集合根；在集合根目录时为空
    std::string parentNumber;  // 文件夹以本集合某一篇的编号命名时，那一串编号；没有时为空
    std::string typeName;
    std::string rev;
    // 排序用的比较键，加载时算好：按字节比较它的结果，和按“前缀加序号数值”比较 id 相同。
    // 现算的话，每比较一次都要重新解析两个编号。
    std::string sortKey;
    std::shared_ptr<const frontmatter::Parsed> frontmatter;
    std::vector<Issue> issues;
    DocEditability editability = DocEditability::Editable;
    std::string title;
    std::vector<std::string> tags;
    // 正文里标准 Markdown 链接的目标，按出现的顺序，实体已经还原。分配编号时钉住悬空编号的链接从它来；
    //   图上的正文链接边也在读的时候从它解析。正文不留在内存里，所以扫描时顺手抽出来跟着索引走。
    //   和解析缓存共用同一份：重扫什么都没变时只是复制一个指针，不必每篇都把整张表抄一遍。永远有东西，
    //   没有链接时指向 noBodyLinks()，读的地方不用判空。
    std::shared_ptr<const std::vector<std::string>> bodyLinks;

    const frontmatter::KeyBlock* find(std::string_view key) const;
    bool hasErrors() const;
};

// 没有正文链接的文档共用的一份空表，不必每篇各建一个。
std::shared_ptr<const std::vector<std::string>> noBodyLinks();

// 把索引条目转成库边界上的摘要：字段按类型转成 FieldValue，解析结果不出这一层。
// type 为空表示类型加载不出来，字段只能按通用规则给。返回可写的：列表的每一行在它上面再补两样现算的求值。
std::shared_ptr<DocSummary> summarizeDocument(const DocumentData& doc, const TypeDef* type);

}  // namespace tickink
