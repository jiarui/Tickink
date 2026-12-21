#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tickink/library/collection.hpp"
#include "tickink/library/document.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// 快照的骨架：只取决于文件名和配置的那部分。已有的文档改了内容时它不变，新旧快照共用一份，
// 换的只有 docs 里那几篇，所以它建好之后不再改。
struct LibrarySkeleton {
    std::map<std::string, TypeDef> types;
    std::map<std::string, CollectionDef> collections;
    std::vector<Issue> configIssues;  // 类型和集合配置的问题
    std::unordered_map<std::string, std::size_t> byId;      // id → docs 的下标
    std::unordered_map<std::string, std::size_t> byPath;    // 相对路径 → docs 的下标
    // 能当 id 用的编号在全库出现了几次（前缀属于所在集合、序号够位数）：按原文查。校验 ref 用它，id 是不透明字符串。
    std::unordered_map<std::string, int> numberCount;
    // 同一批编号按“前缀加去掉前导零的序号”再数一遍：判撞号和“缺上级”用它，位数不同的补零写法算同一个编号。
    std::unordered_map<std::string, int> numberKeys;
    // 同一批编号各自在哪一种类型的集合里：校验引用的 of 用它，编号对、类型不对时给警告。
    std::unordered_map<std::string, std::string> numberTypes;

    const CollectionDef* collection(const std::string& name) const;
    const TypeDef* type(const std::string& name) const;
};

// 一次重扫得到的完整快照。换掉整个快照就等于换掉索引。
struct LibraryState {
    std::shared_ptr<const LibrarySkeleton> skeleton;
    std::vector<std::shared_ptr<const DocumentData>> docs;  // 按集合名、id 排好序

    const CollectionDef* collection(const std::string& name) const { return skeleton->collection(name); }
    const TypeDef* type(const std::string& name) const { return skeleton->type(name); }

    // 一个集合的文档在 docs 里是连续的一段：按集合名、id 排好序的结果。返回 [起, 止)。
    std::pair<std::size_t, std::size_t> collectionRange(const std::string& name) const;
};

// 枚举字段的计数：逐篇交给 add，最后取出分布。取值按声明顺序，没出现的也在，计数是 0；取值表之外的
// （手写进去的非法取值）排在最后；没有值的算进 unset。写成了列表或映射的值两边都不算。
class EnumCount {
public:
    explicit EnumCount(const FieldDef& field);
    void add(const DocumentData& doc);
    FieldFacet finish();

private:
    const FieldDef& field_;
    std::map<std::string, std::size_t> counts_;
    std::size_t unset_ = 0;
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

// 从一篇文档的解析结果建出索引里的条目：定 id、按类型校验、算比较键。
// 结果只取决于这个文件的内容和路径、它所在集合的配置、类型的定义和全库的编号计数，和别的文档的内容无关。
// 所以只改了一篇的时候，重扫和写路径都用它单独重建这一篇，不必重建整个快照。
// 传进来的骨架要有齐的 types、collections、numberCount。
std::shared_ptr<const DocumentData> buildDocument(const LibrarySkeleton& skeleton, PendingDoc pending);

// 扫描收尾：集合之间以及集合和类型之间的交叉检查，给文档定 id、做校验、建索引。
void finalizeState(LibraryState& state, Collected collected, std::vector<PendingDoc> docs);

// 文档在应用里能不能改：集合配置有错误是 ConfigError；frontmatter 结构损坏、type 和集合不一致是 ReadOnly；
// 其余都能改（字段、文件名的问题在应用里处理）。扫描、写路径和界面共用这一条结论。
DocEditability editabilityOf(const frontmatter::Parsed& parsed, const CollectionDef& collection);

// 校验一篇文档的内容：结构问题、type、tags、字段、title、editability。索引和写路径共用这一份。
// 调用方给好 path、collection、frontmatter；编号和 id 的检查不在这里，它们取决于文件名。
// 会清空并重填 doc.issues、tags、title、typeName、editability。
// numberCount 和 numberTypes 是全库的编号计数和编号所在的类型，引用字段的警告靠它们。
void validateDocument(DocumentData& doc, const CollectionDef& collection, const TypeDef* type,
                      const std::unordered_map<std::string, int>& numberCount,
                      const std::unordered_map<std::string, std::string>& numberTypes);

// 一篇文档能引用哪些附件目录：知识库根的 files/，加上它所属类型声明的目录。
std::vector<std::string> attachmentDirectories(const LibraryState& state, const DocumentData& doc);

// 全库的附件目录：知识库根的 files/，加上每个类型声明的目录。
std::vector<std::string> allAttachmentDirectories(const LibraryState& state);

}  // namespace tickink
