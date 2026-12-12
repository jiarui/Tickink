#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/library/collection.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// 一次重扫得到的完整快照。换掉整个快照就等于换掉索引。
struct LibraryState {
    std::map<std::string, TypeDef> types;
    std::map<std::string, CollectionDef> collections;
    std::vector<Issue> configIssues;  // 类型和集合配置的问题
    std::vector<std::shared_ptr<const DocumentData>> docs;  // 按集合名、id 排好序
    std::unordered_map<std::string, std::size_t> byId;      // id → docs 的下标
    std::unordered_map<std::string, std::size_t> byPath;    // 相对路径 → docs 的下标
    // 每个编号在全库出现了几次。校验 ref 和判断撞号都用它；写路径校验候选文档时也读它。
    std::unordered_map<std::string, int> numberCount;

    const CollectionDef* collection(const std::string& name) const;
    const TypeDef* type(const std::string& name) const;
};

// 扫描过程中攒下来的中间结果，交给 finalizeState 收尾。
struct PendingDoc {
    std::string path;
    std::string collection;
    std::uint64_t rev = 0;
    std::shared_ptr<const frontmatter::Parsed> parsed;
};

struct Collected {
    std::map<std::string, TypeDef> types;
    std::map<std::string, CollectionConfig> configs;
    std::vector<Issue> issues;
};

// 扫描收尾：集合之间以及集合和类型之间的交叉检查，给文档定 id、做校验、建索引。
void finalizeState(LibraryState& state, Collected collected, std::vector<PendingDoc> docs);

// 校验一篇文档的内容：结构问题、type、tags、字段、title、editable。索引和写路径共用这一份。
// 调用方给好 path、collection、frontmatter；编号和 id 的检查不在这里，它们取决于文件名。
// 会清空并重填 doc.issues、tags、title、typeName、configError、editable。
void validateDocument(DocumentData& doc, const CollectionDef& collection, const TypeDef* type,
                      const std::unordered_map<std::string, int>& numberCount);

// 一篇文档能引用哪些附件目录：知识库根的 files/，加上它所属类型声明的目录。
std::vector<std::string> attachmentDirectories(const LibraryState& state, const DocumentData& doc);

// 全库的附件目录：知识库根的 files/，加上每个类型声明的目录。
std::vector<std::string> allAttachmentDirectories(const LibraryState& state);

}  // namespace tickink
