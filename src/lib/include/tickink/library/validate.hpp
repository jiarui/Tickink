#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <utility>
#include <vector>

#include "tickink/frontmatter/document.hpp"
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
    std::unordered_map<std::string, std::size_t> byId;       // 句柄 → docs 的下标
    std::unordered_map<std::string, std::size_t> byIdentity; // 身份键 → docs 的下标（只放唯一有效的身份）
    std::unordered_map<std::string, std::size_t> byPath;     // 相对路径 → docs 的下标
    // 结构上能当编号用的文档（前缀属于所在集合、序号够位数）按身份键数了几次：判撞号和“缺上级”用它。
    std::unordered_map<std::string, int> identityCount;
    // 身份键 → 所在的类型；唯一有效时校验引用的类型、追溯分关系用它。
    std::unordered_map<std::string, std::string> identityTypes;
    // 能解析到活文档的身份键：结构上唯一，且没有对不上的墓碑（复活的、或从未删过的）。
    // 校验文档时 byIdentity 还没建好（docs 还没按顺序排），解析用这一份。
    std::unordered_set<std::string> liveIdentities;
    // 已删除文档留下的墓碑：身份键 → 删除时文件内容的哈希。跟着库走，跨设备、跨 git 分支都还在。
    std::map<std::string, std::string> tombstones;
    // 用过的编号前缀（建过集合、或者有墓碑的），不再发给另一个集合。值是编号带文件夹时的那一面。
    std::map<std::string, bool> reservedPrefixes;
    // 全部的附件目录和它们的真实路径。解析附件地址时每个请求都要拿真实路径比一次，目录只取决于类型的声明，
    // 所以随骨架建一次（resolveAttachmentDirs）。目录可能还不存在或者取不到真实路径，这时真实路径是空的。
    std::vector<std::pair<std::string, std::filesystem::path>> attachmentDirs;

    const CollectionDef* collection(const std::string& name) const;
    const TypeDef* type(const std::string& name) const;
};

// 一次重扫得到的完整快照。换掉整个快照就等于换掉索引。
struct LibraryState {
    std::shared_ptr<const LibrarySkeleton> skeleton;
    std::vector<std::shared_ptr<const DocumentData>> docs;  // 按集合名、id 排好序
    // 全库正文链接的代号：各篇文档的正文链接一处没变，新旧快照就共用同一个；变了才是新的。正文链接的图
    // 按它缓存（LinkGraphCache），只改字段、只改正文里没有链接的文字时保存后的那份快照不必重建图。
    // 全量重建总是换一个新的。测试直接建的快照可以留空，那样每次都当变了。
    std::shared_ptr<const void> linksStamp;
    // 这份快照在投影版本日志里的版本号（ProjectionLog）。全量重建和每次换入都是新版本，什么都没变的重扫沿用旧的。
    // 测试直接建的快照是 0。
    std::uint64_t projectionVersion = 0;

    const CollectionDef* collection(const std::string& name) const { return skeleton->collection(name); }
    const TypeDef* type(const std::string& name) const { return skeleton->type(name); }

    // 一个集合的文档在 docs 里是连续的一段：按集合名、id 排好序的结果。返回 [起, 止)。
    std::pair<std::size_t, std::size_t> collectionRange(const std::string& name) const;
};

// 一个键块在文件里的行号，从 1 数，报到键所在的行。文档问题的行号、投影带出去的字段行号都用这一条口径，
// 报到的问题才能和文件对得上。
int lineOf(const frontmatter::Parsed& parsed, const frontmatter::KeyBlock& block);

// 一个引用值的解析结果。只按身份键全库查一次；of/期望类型只决定类型相符还是不符，不决定到哪里找。
enum class RefState : std::uint8_t { Valid, TypeMismatch, Deleted, NotFound, Ambiguous, Malformed };

std::string_view refStateName(RefState state);

struct RefResolution {
    RefState state = RefState::NotFound;
    std::size_t doc = static_cast<std::size_t>(-1);  // Valid 或 TypeMismatch 时指向的文档下标
    std::string actualType;                          // 找得到文档时它的类型
};

// 解析一个引用值：规范化身份键，全库查活文档，分不清就是 ambiguous，有墓碑没有活文档就是 deleted。
RefResolution resolveRef(const LibrarySkeleton& skeleton, std::string_view ref, const std::vector<std::string>& expected);

// 字段的期望类型：of 有效时是它，没写或者写错了（类型上已经报过警告）是字段所在类型自己。
std::vector<std::string> expectedTypesOf(const TypeDef& holder, const FieldDef& field);

// 枚举字段的计数：逐篇交给 add，最后取出分布。取值按声明顺序，没出现的也在，计数是 0；取值表之外的
// （手写进去的非法取值）排在最后；没有值的算进 unset。写成了列表或映射的值两边都不算。
class EnumCount {
public:
    explicit EnumCount(const FieldDef& field);
    void add(const DocumentData& doc);
    FieldFacet finish();

private:
    const FieldDef& field_;
    // 取值表里的按取值下标计数，不建树；取值表之外的（手写进去的非法取值）通常没有几个，另记一张按码位排的表。
    std::vector<std::size_t> counts_;
    std::map<std::string, std::size_t> extra_;
    std::size_t unset_ = 0;
};

// 扫描过程中攒下来的中间结果，交给 finalizeState 收尾。
struct PendingDoc {
    std::string path;
    std::string collection;
    std::uint64_t rev = 0;
    std::shared_ptr<const frontmatter::Parsed> parsed;
    std::shared_ptr<const std::vector<std::string>> bodyLinks;
};

struct Collected {
    std::map<std::string, TypeDef> types;
    std::map<std::string, CollectionConfig> configs;
    std::map<std::string, std::string> tombstones;   // 身份键 → 删除时的内容哈希
    std::map<std::string, bool> reservedPrefixes;    // 建过集合或留下过墓碑的前缀 → 编号带不带文件夹
    std::vector<Issue> issues;
};

// 从一篇文档的解析结果建出索引里的条目：定 id、按类型校验、算比较键。
// 结果只取决于这个文件的内容和路径、它所在集合的配置、类型的定义和全库的编号计数，和别的文档的内容无关。
// 所以只改了一篇的时候，重扫和写路径都用它单独重建这一篇，不必重建整个快照。
// 传进来的骨架要有齐的 types、collections、numberCount 和 numberTypes。
std::shared_ptr<const DocumentData> buildDocument(const LibrarySkeleton& skeleton, PendingDoc pending);

// 一篇文档的问题算在哪一档：有错误的是错误，只有警告的是警告，什么都没有就不算。按它给集合里的篇数加减。
enum class DocIssueLevel : std::uint8_t { None, Warning, Error };
DocIssueLevel issueLevelOf(const DocumentData& doc);

// 骨架里的集合计数只取决于文档自己的问题：换入一篇之后把那一篇的增减补上，骨架的其余部分照旧共用。
// 返回的新骨架和旧的只差那一个集合的两个计数；换入前后的两篇属于同一个集合。
std::shared_ptr<const LibrarySkeleton> withDocIssues(const std::shared_ptr<const LibrarySkeleton>& skeleton,
                                                      const std::string& collection, const DocumentData& before,
                                                      const DocumentData& after);

// 扫描收尾：集合之间以及集合和类型之间的交叉检查，给文档定 id、做校验、建索引。
// root 是知识库根：给了就把骨架里每个附件目录的真实路径填上，不给（测试直接建快照）就只列目录的名字。
void finalizeState(LibraryState& state, Collected collected, std::vector<PendingDoc> docs,
                   const std::filesystem::path& root = {});

// 文档在应用里能不能改：集合配置有错误是 ConfigError；frontmatter 结构损坏、type 和集合不一致是 ReadOnly；
// 其余都能改（字段、文件名的问题在应用里处理）。扫描、写路径和界面共用这一条结论。
DocEditability editabilityOf(const frontmatter::Parsed& parsed, const CollectionDef& collection);

// 校验一篇文档的内容：结构问题、type、tags、字段、title、editability。索引和写路径共用这一份。
// 调用方给好 path、collection、frontmatter；编号和 id 的检查不在这里，它们取决于文件名。
// 会清空并重填 doc.issues、tags、title、typeName、editability。
// skeleton 是全库的骨架：引用字段的警告靠它的编号计数和编号所在的类型。
void validateDocument(DocumentData& doc, const CollectionDef& collection, const TypeDef* type,
                      const LibrarySkeleton& skeleton);

// 一篇文档能引用哪些附件目录：知识库根的 files/，加上它所属类型声明的目录。
std::vector<std::string> attachmentDirectories(const LibraryState& state, const DocumentData& doc);

// 全库的附件目录：知识库根的 files/，加上每个类型声明的目录。
std::vector<std::string> allAttachmentDirectories(const LibraryState& state);

// 给骨架里每个附件目录填上真实路径（解析符号链接、目录联接和短名之后的）。取不到（目录还没有、没有权限）的留空。
// 附件目录只取决于类型的声明，所以随骨架算一次就够，不必每个附件请求都解析一遍。骨架挂到快照上之后不再改，
// 所以只有 finalizeState 在它还可变的时候调它。
void resolveAttachmentDirs(LibrarySkeleton& skeleton, const std::filesystem::path& root);

}  // namespace tickink
