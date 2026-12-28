#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/judgment.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

// 一篇的到了没到：指向它的准则——带 judgment 字段的类型的文档——里不作废的，全部满足、而且至少有一条，才算到了。
// 没到的原因从三个数里读：一条都没有（total 是 0）、几条判不了（unjudged）、几条不满足（total 减去另外两个）。
// 引擎按此刻的库算，不写进文件；作废的目标不下判断，接口上不出这一项。
struct ReachedResult {
    bool reached = false;
    std::size_t total = 0;     // 指向它的、不作废的准则
    std::size_t met = 0;       // 其中满足的
    std::size_t unjudged = 0;  // 其中判不了的；其余是不满足的
};

// 追溯里的一行。紧凑的：只有编号、标题、类型、集合、子文件夹、状态和有没有错误，不是整篇摘要。
// 展开一个节点是又一次单篇追溯，所以要画的只有这些。
struct TraceRow {
    DocId id;          // 句柄，展开和打开都用它
    std::string number;  // 人读的编号；没有时为空
    bool canHaveChildren = false;
    std::string childFolder;
    std::string title;
    std::string type;
    std::string collection;
    std::string folder;  // 相对集合根；在集合根目录时为空
    // 生命周期字段（推导出来的那一个）在这一篇上的取值；类型没有、或者这一篇没有值时为空。
    std::string lifecycle;
    // 这一篇自己的生命周期取值是否在 dropped 里。引擎算好，界面不必再拿字符串比一遍。
    bool dropped = false;
    // 调用方在按编号取行时显式指定了 by 才有：那个枚举字段在这一篇上的取值，没值、不是枚举字段时为空。
    std::optional<std::string> value;
    bool hasErrors = false;
    // 这一篇自己还有没有组可展开：有引用字段、有谁指向它的类型，或者带编号（有子项那一组）。
    // 组只取决于类型和编号，引擎顺手算出来，界面不必为了知道能不能展开先取一次。
    bool expandable = false;
    // 这一篇的类型有且只有一个 judgment 字段时才有求值。类型里没有这个字段（或声明了多个）时接口上不出 judgment 这一项。
    std::optional<JudgmentResult> judgment;
    // 这一篇是准则指着的目标时才有（比如被准则指着的里程碑），这一篇作废时没有：没有这一项就是不下判断。
    std::optional<ReachedResult> reached;
};

// 依赖成环：沿这条关系走能回到出发的那一篇。按强连通分量找，一个分量报一条：初等环的数目可以是指数级的。
struct TraceCycle {
    // 环上的文档，沿依赖顺序，从入口那一篇起，各出现一次。
    std::vector<std::string> members;
    // 闭合的走法：从入口出发、经过每一篇、回到入口。分量不是一条简单的环时，中间的文档会重复出现。
    std::vector<std::string> path;
    // 入口那一篇写这个字段的位置，报问题时用。
    std::string file;
    int line = 0;
};

// 一篇文档的追溯里的一组：一条关系加一串文档。读的时候现算，不建索引。
struct TraceGroup {
    enum class Side : std::uint8_t { Upstream, Downstream, Related };
    // 关系由引用字段表达，由文件夹里的层级表达，还是由正文里的链接表达。
    // 正文链接不落在字段上、不看 of、跨类型跨集合：上游一组是这一篇正文链到谁，下游一组是谁从正文链到它。
    // 它只是提及和跳转，不参与任何判断，所以没有分布、进展和求值，ids 和 inbound 也是空的。
    enum class Kind : std::uint8_t { Field, Parent, Children, Links };

    // 按条件取的那一头：到哪个集合里、按哪个类型的哪个字段找指向这一篇的文档。
    struct Inbound {
        std::string collection;
        std::string holderType;
        std::string field;  // 子项那一组没有字段，为空
    };

    // 按条件取的入向组里，列的文档各自的条件算出来是满足、不满足、判不了的篇数。只数不作废的，三者之和是 nonDropped。
    struct Judged {
        std::size_t met = 0;
        std::size_t unmet = 0;
        std::size_t unjudged = 0;
    };

    std::string key;  // 这一篇之内唯一
    Side side = Side::Upstream;
    Kind kind = Kind::Field;
    std::string holderType;  // 关系写在哪个类型上；文件夹里的上级和子项是这一篇自己的类型
    std::string field;       // 关系落在哪个字段上；上级和子项为空
    // 列的文档的类型：分布、进展、阻塞看它。引用字段的 of 可以写好几个类型，所以是一个列表；不止一个时
    // 列的文档类型混杂，没有单一的类型可读，不下判断。入向的组列的都是持有方，只有一个。
    std::vector<std::string> targetTypes;
    // 按编号取：这一篇的字段里写着哪些编号，要列的就是它们，顺序照字段里的；找不到的在 missing 里。
    // 上游、文件夹里的上级和相关自己这一头是这一种。
    std::optional<std::vector<std::string>> ids;
    // 按编号取的编号到哪些集合里找：目标类型的各个集合。没写 of 的字段、上级只认这一篇自己所在的集合。
    std::vector<std::string> collections;
    // 按条件取：下游、子项和相关的对面那一头。相关的两头都写了时，ids 和 inbound 同时有。
    std::vector<Inbound> inbound;
    std::size_t total = 0;  // 不含找不到的编号
    // 其中不作废的篇数。作废的文档照实列在组里，但不参与任何判断：进展、没做完这些的分母是它。
    std::size_t nonDropped = 0;
    std::vector<TraceRow> items;  // 第一页
    // 生命周期字段的分布，统计全部列出的文档（含作废）：取值按声明顺序，没出现的也在。
    std::optional<FieldFacet> lifecycleDistribution;
    // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
    std::vector<std::string> missing;
    // 和 missing 一一对应的原因：deleted、typeMismatch、ambiguous、notFound、malformed；目标是文档时可带句柄。
    struct MissingInfo {
        std::string ref;
        std::string reason;
        std::string target;
    };
    std::vector<MissingInfo> missingInfo;
    // trace: depends 的上游：这一篇在环上时，它所在的那个环。
    std::optional<TraceCycle> cycle;
    // 字段声明了 independent 时才有：这一组里，持有方的 by 和被指向方的 from 有一样值的篇数。
    // 读的时候按此刻的文件算，不写进文件，也不挂成文档的问题：它取决于两篇文档，重扫的快路只重建改过的那一篇。
    std::optional<std::size_t> overlap;
    // 只在列的是带 judgment 字段的类型的文档、按条件取的入向组上才有：下游，和只读了对面那一头的相关。
    // 上游、两头都写了的相关、上级和子项没有。
    std::optional<Judged> judged;
    // 和 judged 同时出现：列的就是指着这一篇的准则，它们都满足了这一篇才算到了（见 ReachedResult）。
    // 这一篇自己作废时不带：作废的文档不参与任何判断。
    std::optional<ReachedResult> reached;

    // 下面几样判断都由引擎读的时候现算，界面只读、不再按声明自己推。都只看列出来的文档，作废的不算；
    // 这一篇自己作废时一律不给（进展是空的，其余是零值）。
    // 进展：列的文档的类型里每个写了 done 的枚举字段各一份，按声明的顺序。done 是取值在 done 里的篇数，
    // total 是不作废的篇数。列的文档来自好几个类型时没有单一的类型可读，是空的。
    struct Progress {
        std::string field;
        std::size_t done = 0;
        std::size_t total = 0;
    };
    std::vector<Progress> progress;
    // trace: derive 的下游一个不作废的持有方都没有：没有任务落实的需求。只在 derive 的下游字段组上判。
    bool uncovered = false;
    // trace: derive 的上游是空的：这一篇没有写它的来处。字段里写了编号但都找不到的是断链，是文档问题，不算。
    bool unsourced = false;
    // trace: depends 的上游里没到 done 的篇数，比如依赖里有一篇还在做。列的类型的生命周期字段写了 done 才判。
    std::optional<std::size_t> blocked;
    // trace: affects 的下游里没到 done 的篇数，比如指向这一篇的问题报告还有没关闭的。同上。
    std::optional<std::size_t> pending;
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

// 整条关系：谁指向谁。给追溯视图、矩阵视图和没被指向、没挂来处的摘要一次取全。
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
    std::optional<Trace> trace;

    std::vector<Group> groups;  // 按被指向的文档排
    std::vector<DocId> unset;   // 字段没设置的文档，按编号排
    // 被指向的类型里没有任何未作废的文档沿这条关系指向它的，按编号排：没有任务落实的需求。
    // 覆盖只有这一个意思，不看 trace：矩阵顶上的数、筛选和导出都读它。文件夹里的层级不下判断，是空的。
    std::vector<DocId> unreferenced;
    std::vector<Missing> missing;
    // 只在 depends 关系、调用方要环的时候有。
    std::vector<TraceCycle> cycles;
    // 只在关系写在带 judgment 字段的类型上时才有：持有方里判断不满足的那些，作废的不算，按编号排。
    // 文件夹里的层级不落在字段上，没有这一项。
    std::optional<std::vector<DocId>> unmet;
    // 同样只在这种关系上才有：被指向的文档里没到的——指着它的准则没有全部满足，或者一条都没有——不作废的，
    // 按编号排。给列表上的“没到”筛选用。
    std::optional<std::vector<DocId>> unreached;
};

// 整条关系里，文件夹里的层级也当成一条关系来取：子项放在和上级同名的文件夹里，读成上级 → 子项。
// 它不落在任何字段上，所以用一个字段名里用不了的记号；单篇追溯里子项那一组的键（down:@children）也是它。
inline constexpr char kChildrenRelation[] = "@children";

// 正文里的标准 Markdown 链接也当成一条关系来取：它不需要在类型里声明，所有类型天然都有。同样用一个字段名里用不了的
// 记号；单篇追溯里那两组的键（up:@links、down:@links）也是它。
inline constexpr char kLinksRelation[] = "@links";

}  // namespace tickink
