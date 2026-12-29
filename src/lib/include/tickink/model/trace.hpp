#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// 追溯里的一行。紧凑的：只有编号、标题、类型、集合、子文件夹、状态和有没有错误，不是整篇摘要。
// 展开一个节点是又一次单篇追溯，所以要画的只有这些。
// 行上不带任何判断（作废不作废、满足不满足）：那些由界面按类型声明从投影里算，引擎只给结构。
struct TraceRow {
    DocId id;          // 句柄，展开和打开都用它
    std::string number;  // 人读的编号；没有时为空
    bool canHaveChildren = false;
    std::string childFolder;
    std::string title;
    std::string type;
    std::string collection;
    std::string folder;  // 相对集合根；在集合根目录时为空
    // 调用方在按编号取行时显式指定了 by 才有：那个枚举字段在这一篇上的取值，没值、不是枚举字段时为空。
    // 界面要知道一行的状态就把它写成生命周期字段，不必让引擎认识哪一个字段是状态。
    std::optional<std::string> value;
    bool hasErrors = false;
    // 这一篇自己还有没有组可展开：有引用字段、有谁指向它的类型、带编号（有子项那一组），或者正文里有链接。
    // 组只取决于类型、编号和它自己的正文，引擎顺手算出来，界面不必为了知道能不能展开先取一次。
    bool expandable = false;
};

// 一篇文档的追溯里的一组：一条关系加一串文档。读的时候现算，不建索引。
// 只有原始的邻接和成员：谁指向这一篇、这一篇指向谁、哪些编号找不到。进展、覆盖、成环这些结论不在这里。
struct TraceGroup {
    enum class Side : std::uint8_t { Upstream, Downstream, Related };
    // 关系由引用字段表达，由文件夹里的层级表达，还是由正文里的链接表达。
    // 正文链接不落在字段上、不看 of、跨类型跨集合：上游一组是这一篇正文链到谁，下游一组是谁从正文链到它。
    // 它只是提及和跳转，所以 ids 和 inbound 是空的，列的文档涉及哪些类型只作参考。
    enum class Kind : std::uint8_t { Field, Parent, Children, Links };

    // 按条件取的那一头：到哪个集合里、按哪个类型的哪个字段找指向这一篇的文档。
    struct Inbound {
        std::string collection;
        std::string holderType;
        std::string field;  // 子项那一组没有字段，为空
    };

    std::string key;  // 这一篇之内唯一
    Side side = Side::Upstream;
    Kind kind = Kind::Field;
    std::string holderType;  // 关系写在哪个类型上；文件夹里的上级和子项是这一篇自己的类型
    std::string field;       // 关系落在哪个字段上；上级和子项为空
    // 列的文档的类型。引用字段的 of 可以写好几个类型，所以是一个列表；上游字段组写了 of 是它们，入向的组列的
    // 都是持有方，只有一个。正文链接那组是列出来的文档实际涉及的类型，去重，只作参考。
    std::vector<std::string> targetTypes;
    // 按编号取：这一篇的字段里写着哪些编号，要列的就是它们，顺序照字段里的；找不到的在 missing 里。
    // 上游、文件夹里的上级和相关自己这一头是这一种。正文链接写的是路径不是编号，没有这一项。
    std::optional<std::vector<std::string>> ids;
    // 按编号取的编号到哪些集合里找：目标类型的各个集合。没写 of 的字段、上级只认这一篇自己所在的集合。
    std::vector<std::string> collections;
    // 按条件取：下游、子项和相关的对面那一头。相关的两头都写了时，ids 和 inbound 同时有。
    std::vector<Inbound> inbound;
    std::size_t total = 0;  // 不含找不到的编号
    std::vector<TraceRow> items;  // 第一页
    // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级、正文里打不开的链接。
    std::vector<std::string> missing;
    // 和 missing 一一对应的原因：deleted、typeMismatch、ambiguous、notFound、malformed；目标是文档时可带句柄。
    struct MissingInfo {
        std::string ref;
        std::string reason;
        std::string target;
    };
    std::vector<MissingInfo> missingInfo;
};

struct DocumentTrace {
    std::vector<TraceGroup> groups;  // 上游、下游、相关，各按声明的顺序
};

// 按条件取的组（下游、子项和相关对面那一头）怎么分：文档下的面板读持有方的每个集合各一组，
// 集合上的追溯视图读一条关系一组、入向的各项都列出来。规则只有一份，差别只在这里。
enum class TraceGrouping : std::uint8_t { PerCollection, PerRelation };

// 一个节点的一篇追溯。一批节点一起要时每个各有一条，顺序照请求。
struct NodeTrace {
    DocId id;
    DocumentTrace trace;
};

// 一次追溯请求：哪些节点、怎么分组、第一页多大。pageSize 为 0 是不带行，只要组头。
struct TraceRequest {
    std::vector<DocId> ids;
    TraceGrouping grouping = TraceGrouping::PerCollection;
    int pageSize = 0;
};

// 整条关系：谁指向谁。给追溯视图、矩阵视图一次取全。只有原始邻接：被指向的文档和指向它的持有方，
// 加上指向了找不到的编号的。没有没设置的清单、没有被指向的清单、没有环，那些由界面在投影上算。
struct RelationTrace {
    struct Group {
        DocId id;  // 被指向的文档
        std::size_t total = 0;
        std::vector<DocId> holders;  // 持有方的编号，按编号排：原始关联，不作废的和作废的都在
        // by 指定的枚举字段在持有方里的分布。
        std::optional<FieldFacet> distribution;
    };
    // 引用指向的编号找不到。正文链接解析不到时也用它：id 是写这个链接的文档，ref 是正文里写的地址，
    // reason 是 notFound、deleted 或 ambiguous，target 为空。
    struct Missing {
        DocId id;   // 持有方
        std::string ref;  // 它指向的编号
        std::string reason;  // typeMismatch、deleted、notFound、ambiguous、malformed
        std::string target;  // 类型不符时那份文档的句柄，供界面点开；其余为空
    };

    std::string type;   // 关系写在哪个类型上
    std::string field;
    bool list = false;  // refs 是列表，ref 是单个
    std::vector<std::string> targetTypes;  // 指向哪些类型：写了 of 是它们，没写是它自己的类型

    std::vector<Group> groups;  // 按被指向的文档排
    std::vector<Missing> missing;
};

// 整条关系里，文件夹里的层级也当成一条关系来取：子项放在和上级同名的文件夹里，读成上级 → 子项。
// 它不落在任何字段上，所以用一个字段名里用不了的记号；单篇追溯里子项那一组的键（down:@children）也是它。
inline constexpr char kChildrenRelation[] = "@children";

// 正文里的标准 Markdown 链接也当成一条关系来取：它不需要在类型里声明，所有类型天然都有。同样用一个字段名里用不了的
// 记号；单篇追溯里那两组的键（up:@links、down:@links）也是它。
inline constexpr char kLinksRelation[] = "@links";

}  // namespace tickink
