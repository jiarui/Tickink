#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tickink/library/links.hpp"
#include "tickink/library/projection.hpp"
#include "tickink/library/projection_log.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/value.hpp"
#include "tickink/render/render.hpp"

namespace tickink {

namespace frontmatter {
struct Parsed;
}

// 库接口的主版本。呈现插件的 requiresApi 要和它一致。
inline constexpr int kApiVersion = 5;

// 一页最多多少篇：列表、聚合和追溯共用一个上限。
inline constexpr int kMaxPageSize = 500;

// rev：文件内容的 64 位哈希，只用来发现改动。
std::uint64_t hashContent(std::string_view text);
std::string revToString(std::uint64_t rev);

// 一篇文档在应用里能不能改，不能改时是哪一类。库给出结论，写路径和界面不再按问题种类各自推。
enum class DocEditability : std::uint8_t {
    Editable,     // 能改；字段和文件名的问题都在应用里处理
    ReadOnly,     // frontmatter 结构损坏，或者 type 和集合不一致，要到应用外修
    ConfigError,  // 所在集合的配置有错误，整组只读
};

// 库边界上的一篇文档摘要：字段已经是领域值，不带解析结果、比较键和文件里的编号细节。
struct DocSummary {
    std::string id;          // 句柄：不透明的定位串，接口和前端只把它原样传回
    std::string number;      // 人读的编号；拿不到可用编号时为空
    bool canHaveChildren = false;  // 能不能有子项：子项文件夹拿它的编号命名
    std::string childFolder;       // 子项文件夹相对集合根的路径；没有时为空
    std::string parentNumber;      // 所在的文件夹以哪一篇的编号命名（那一篇是上级）；没有时为空
    std::string rev;
    std::string collection;
    std::string folder;
    std::string path;
    std::string typeName;
    std::string title;
    std::vector<std::string> tags;
    std::vector<std::pair<std::string, FieldValue>> fields;  // 保持键的顺序
    DocEditability editability = DocEditability::Editable;
    std::vector<Issue> issues;

    const FieldValue* field(std::string_view name) const;
    bool hasErrors() const;
};

// 引用字段的候选值：只有编号和标题。
struct DocRef {
    std::string id;
    std::string title;
};

struct FolderInfo {
    std::string path;  // 相对集合根
    std::size_t docCount = 0;  // 直接放在这个文件夹里的篇数
    std::vector<FolderInfo> children;
};

struct CollectionDef {
    std::string name;  // 相对知识库根的文件夹路径
    std::string file;  // collection.yaml 的路径
    std::string typeName;
    std::string idPrefix;
    int idWidth = 4;          // 序号至少几位，新建时也补到这么多位
    bool idFromFolder = false;  // 编号带上所在的文件夹（idFormat 里夹了 {folder}）
    std::string storage;
    std::string defaultView;
    FieldValue views;
    bool rawHtml = false;
    std::vector<Issue> issues;  // 这个集合自己的配置问题
    bool configError = false;
    std::size_t docCount = 0;
    std::vector<FolderInfo> folders;

    // 一个编号的前缀部分归不归这个集合。等于 idPrefix 的归它；编号带文件夹时，idPrefix 后面再接各级文件夹的也归它。
    bool ownsPrefix(std::string_view prefix) const {
        if (prefix == idPrefix) return true;
        return idFromFolder && prefix.size() > idPrefix.size() + 1 && prefix.starts_with(idPrefix) && prefix[idPrefix.size()] == '-';
    }
};

// 一个集合里有错误、只有警告的文档各几篇。顶栏的角标和首页的横幅只要“有没有、有几篇”，不必为了这个把全库的文档翻一遍；
// 清单本身在设置页里另取（hasIssues）。它是文档内容的函数，不放进骨架（骨架只随文件名和配置变，换入快照共用一份）：
// 每次读库信息时从快照的文档现算一遍，一遍扫描只要几十微秒，换入路径上也就没有任何计数要维护。
struct DocIssueCounts {
    std::size_t errors = 0;
    std::size_t warnings = 0;
};

struct LibraryInfo {
    std::string path;  // 知识库的绝对路径
    std::string name;  // 目录名
    std::vector<Issue> issues;  // 类型和集合配置的问题
    std::vector<CollectionDef> collections;
    std::map<std::string, DocIssueCounts> docIssues;  // 按集合名
};

struct RenderWarning {
    std::string code;
    std::string target;
};

struct Rendered {
    std::string html;  // 没有消毒，插进页面前要过 DOMPurify
    std::vector<RenderWarning> warnings;
};

struct LibraryState;
struct DocumentData;

// 一个知识库。不含 HTTP：宿主调用它，它不调用宿主。
//
// 公开方法都可以从多个线程调用。没有文件监听，靠按需重扫：读请求最多每 2 秒扫一次，
// refresh 为 true 时强制重扫。重扫在状态锁之外做，只在替换索引时短暂加锁。
class Library {
public:
    // 尽力而为的失败往这里记一条：本地副本写不进去时用。默认什么也不做。
    using Logger = std::function<void(std::string_view)>;

    struct DocumentContent {
        std::shared_ptr<const DocSummary> data;
        std::string body;
        std::string raw;
    };

    // 一次保存要改的东西。body 为空表示不改正文；fields 里的空值表示删除这个键。
    struct DocEdit {
        std::optional<std::string> body;
        std::vector<std::pair<std::string, std::optional<FieldValue>>> fields;
        bool hasFields = false;
    };

    // root 不是目录时抛 LIBRARY_NOT_FOUND。
    explicit Library(std::filesystem::path root, Logger logger = {});
    ~Library();
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    LibraryInfo info(bool refresh);
    std::vector<TypeDef> types(bool refresh);
    std::optional<TypeDef> type(const std::string& name, bool refresh);
    // 集合不存在时抛 COLLECTION_NOT_FOUND。
    CollectionDef collection(const std::string& name, bool refresh);
    // 条件都只是单篇文档自己的结构判断；按语义筛出来的编号集走 Query 上的 ids。
    Page<std::shared_ptr<const DocSummary>> query(const Query& query, bool refresh);
    // 聚合：每个维度用“除它自己以外的其余条件”计数，已选中的值也算进计数。
    Facets facets(const Query& query, bool refresh);
    // 一个集合里编号正常的文档，按编号排好。给界面的引用字段当候选值：一次取全，不分页。
    // 编号不可用的文档（文件名不合规、编号重复）引用不了，不在里面。集合不存在时抛 COLLECTION_NOT_FOUND。
    std::vector<DocRef> titles(const std::string& collection, bool refresh);
    // 投影：指定类型的全部文档各带请求字段的值（没写的是空值，键不省略）和键在文件里的行号，加上指定关系
    // 解析成功的原始边。调用方在这份结果上算语义结论、报文档问题，不再按字符串解析编号、也不再猜行号。
    // 类型不存在抛 TYPE_NOT_FOUND；字段不存在、关系没写全或者不是引用字段抛 BAD_REQUEST。
    Projection projection(const ProjectionRequest& request, bool refresh);
    // 文档不存在时抛 DOC_NOT_FOUND。
    std::shared_ptr<const DocSummary> document(const DocId& id, bool refresh);
    // 读磁盘上此刻的正文和原始文件。
    DocumentContent readDocument(const DocId& id, bool refresh);
    // 渲染。markdown 为空时渲染磁盘上的正文。链接目标在渲染时解析：判断它是不是内部文档需要全库索引。
    Rendered render(const DocId& id, const std::optional<std::string>& markdown);
    // 链接到这篇文档的文档：正文里用标准 Markdown 链接指着它的，不限类型和集合。文档不存在时抛 DOC_NOT_FOUND。
    std::vector<std::shared_ptr<const DocSummary>> backlinks(const DocId& id, bool refresh = false);
    // 追溯由快照上的只读视图 TraceService 现算，下面四个方法只取快照并转发。只出原始的邻接和成员：进展、覆盖、
    // 成环、判断这些结论不在引擎里算，界面拿投影自己算。
    // 一篇文档的追溯：上游、下游、相关各组，每组带篇数、第一页和找不到的编号，都在同一份快照里算出来。
    // 读的时候现算，不建索引。文档不存在时抛 DOC_NOT_FOUND，pageSize 越界抛 BAD_REQUEST。
    DocumentTrace trace(const DocId& id, int pageSize, bool refresh, TraceGrouping grouping = TraceGrouping::PerCollection);
    // 一组节点的追溯，规则同一篇的追溯，都在同一份快照里算：顺序照请求，找不到的编号不在结果里。
    // 一条关系在一个集合里只扫一遍，整批节点共用。pageSize 越界抛 BAD_REQUEST。
    std::vector<NodeTrace> traces(const TraceRequest& request, bool refresh);
    // 整条关系（一个类型的一个引用字段）：谁指向谁，按被指向的文档分组，带持有方的编号；另有指向不存在编号的引用。
    // by 是那个类型的一个枚举字段时，每组再带持有方按它的分布。没有没设置的清单、没有被指向的清单、没有环。
    // field 也可以是文件夹里的层级（kChildrenRelation）：在这个类型的每个集合里各自算，按上级分组，持有方是子项；
    // 上级不在同一个集合里的文档进 missing。
    // field 也可以是正文链接（kLinksRelation）：这个类型的文档正文里链到谁，目标不限类型和集合，按被链接的文档分组；
    // missing 是正文里解析不到内部文档的链接，id 是写它的那一篇，ref 是正文里写的地址。
    // missingOnly 为真时三种关系都只算并返回 missing，groups 是空的、不算分布：设置页查断链用，不必把整条邻接拉回来。
    // 类型不存在抛 TYPE_NOT_FOUND；字段不存在或者不是引用字段、by 不是枚举字段抛 BAD_REQUEST。
    RelationTrace relation(const std::string& type, const std::string& field, const std::optional<std::string>& by,
                           bool refresh, bool missingOnly = false);
    // 按编号取追溯里的行（和单篇追溯里的一样），顺序照请求；找不到的编号不在结果里。追溯视图展开一行时取要画的
    // 那几十行：整条关系只给编号，行另取，关系响应里就不用每一行都带一遍。
    // by 指定行上的状态取哪个枚举字段，由界面按类型声明挑（引擎不认识哪一个字段是状态）；文档的类型没有这个枚举字段时
    // 那一行没有状态。
    std::vector<TraceRow> traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by, bool refresh);

    // 新建：分配编号、写字段默认值和正文，用独占创建落盘。
    // body 给了就整篇用它做正文，没给才取类型的 bodyTemplate。正文不是合法的 UTF-8 抛 ENCODING_ERROR。
    // folder 相对集合根，空表示集合根。字段名不合法、值不合类型、必填字段缺失都会抛错，文件不建。
    // fields 里的空值和 PATCH 一样表示“没有这个键”，在新建时没有意义，会被拒绝。
    DocumentContent create(const std::string& collection, const std::string& folder,
                           const std::vector<std::pair<std::string, std::optional<FieldValue>>>& fields,
                           const std::optional<std::string>& body = std::nullopt);
    // 新建一层子文件夹，返回它相对集合根的路径。folder 的最后一段是新目录，前面的父目录必须已经存在，
    // 并通过新建文档时的那套校验。目标已经是目录时按成功返回。
    // 路径不合法抛 PATH_INVALID，建不出来抛 WRITE_FAILED。
    std::string createFolder(const std::string& collection, const std::string& folder);

    // 界面上新建一个集合要给出的东西。views 归呈现管，原样写进 collection.yaml，库只保证写得出来、读得回来。
    struct NewCollection {
        std::string name;  // 知识库根下一层的文件夹名
        std::string typeName;
        std::string idPrefix;
        int idWidth = 4;
        bool idFromFolder = false;
        std::string defaultView;
        FieldValue views;
    };
    // 新建一个集合：在知识库根下建文件夹、写 collection.yaml（LF、无 BOM、独占创建）。名字不合法或已经被占、
    // 编号方式和 views 的形状不对抛 BAD_REQUEST；类型不存在抛 TYPE_NOT_FOUND，类型有错误抛 CONFIG_INVALID，
    // 前缀和现有的集合相同或重叠抛 COLLECTION_PREFIX_TAKEN。出错时磁盘上什么都不留。返回集合名。
    std::string createCollection(const NewCollection& collection);
    // 保存：字段和正文在同一次写入里落盘，字段由引擎做键块改写。
    // rev 和磁盘上的内容不一致时抛 REV_CONFLICT（带当前的 rev），文件不动。
    DocumentContent patch(const DocId& id, const DocEdit& edit, const std::string& rev);
    // 删除：带 rev，删除前留一份副本。文档已经不在索引里时抛 DOC_NOT_FOUND；
    // 文件在读取之后、删除之前被别人删掉不算错误。
    // 故意不看可编辑性和集合的配置状态：把只读的、结构损坏的、集合配置出了错的文档删掉，正是在应用里清掉坏文档的办法。
    void remove(const DocId& id, const std::string& rev);
    // 挪动：把一篇文档放进同一集合里的另一个子文件夹。folder 相对集合根，空是集合根；父目录必须已经存在，
    // 最后一段还没有就建一层（放进另一篇的同名文件夹时多半还没有）。文档自己的同名子文件夹（它的子项）跟着走。
    // 编号、内容和 rev 都不变；rev 和磁盘上的内容不一致时抛 REV_CONFLICT（带当前的 rev），什么都不动。
    // 目标是它现在所在的文件夹时不动盘，按成功返回。
    // 没有可用编号的文档抛 DOC_NOT_EDITABLE（它的句柄就是路径，挪了句柄就变了）；
    // 目标不合法、在别的集合里、是它自己的子文件夹或在它里面抛 PATH_INVALID；挪不动抛 WRITE_FAILED，盘上的位置还原。
    DocumentContent move(const DocId& id, const std::string& folder, const std::string& rev);

    // 上传附件：目录由文档所属类型决定（attachments 或知识库根的 files/），文件名清洗、
    // 重名加序号、不覆盖落盘。扩展名不在白名单抛 FILE_TYPE_NOT_ALLOWED，超过 20 MB
    // 抛 PAYLOAD_TOO_LARGE。返回可以写进正文的根相对路径，如 /files/截图.png。
    std::string uploadAttachment(const DocId& id, std::string_view name, std::string_view data);

    // 到现在为止正文链接的图建过几次。给测试看保存之后有没有重建。
    std::size_t linkGraphBuilds() const;

    // 附件接口用的：校验一个相对知识库根的路径，返回它在磁盘上的真实路径。
    // 只放行附件目录下的普通文件，解析之后的真实路径必须还在知识库里。
    // 不合法抛 PATH_INVALID，不存在抛 NOT_FOUND。
    std::filesystem::path attachmentPath(const std::string& requested);

private:
    struct Cache;

    std::shared_ptr<const LibraryState> fresh(bool force);
    // previous 是上一份快照：这次重扫什么都没发现的话，直接沿用它。
    std::shared_ptr<const LibraryState> scan(const std::shared_ptr<const LibraryState>& previous);

    // 写路径落盘之后调用：这一篇换进快照，它的缓存条目换成刚写下的内容。重扫时间不动，
    // 紧跟着的读请求直接拿到新快照，下一次重扫看到的是文件没变。
    // 换不成时返回 false（文件的状态取不到，或者快照里已经不是写之前的那一篇），调用处退回 forget。
    bool applyWritten(const DocumentData& old, std::string_view text,
                      std::shared_ptr<const frontmatter::Parsed> parsed);

    // 把这个文件从解析缓存里去掉，下一次重扫一定重新读它。删除和换不成的保存用它：
    // 重扫靠修改时间和大小判断变化，同步盘和 FAT 的时间精度会让等长改写被漏掉。
    void forget(const std::string& relPath);
    // 覆盖或删除之前的本地副本。deleting 为真时不受 10 分钟窗口限制。失败只记日志。
    void backupBeforeChange(const std::string& relPath, std::string_view content, bool deleting);
    void pruneBackups(const std::string& relPath);

    std::filesystem::path absolutePath(const std::string& relPath) const;
    // 新建文档和新建文件夹共用：folder 必须是这个集合里一个已经存在的子文件夹，返回它在知识库里的
    // 相对目录（集合名加子文件夹）。folder 为空就是集合根。
    // reported 是报错时写进 folder 参数的值：新建文件夹时报调用方传来的整个路径，不是它的父目录。不写就是 folder。
    std::string resolveFolder(const CollectionDef& collection, const std::string& folder,
                              const std::string& reported = std::string()) const;
    // 新建文件夹和挪动文档共用：folder 相对集合根，父目录必须已经存在并通过新建文档时的那套校验，
    // 最后一段还没有就建一层，已经在了的按成功返回。返回规范化之后相对集合根的路径。
    // 路径不合法抛 PATH_INVALID，建不出来抛 WRITE_FAILED。
    std::string ensureFolder(const LibraryState& state, const CollectionDef& collection, const std::string& folder);

    std::filesystem::path root_;
    std::string rootName_;
    std::string rootDisplay_;

    std::mutex mutex_;  // 保护 state_ 和 scannedAt_
    std::shared_ptr<const LibraryState> state_;
    std::chrono::steady_clock::time_point scannedAt_;


    std::mutex scanMutex_;  // 一次只让一个线程重扫
    std::unique_ptr<Cache> cache_;

    std::mutex writeMutex_;  // 写操作串行：读盘、改写、校验、留副本、落盘是一条链
    Logger logger_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> lastBackup_;

    // 正文链接的图按快照缓存：追溯、backlinks 和 @links 关系都从它取，同一份快照只建一次。
    LinkGraphCache linksCache_;
    // 投影的版本号：快照每换入一篇或者重建一次都记一笔，投影请求带 since 时据此只回变化的部分。
    ProjectionLog projectionLog_;
};

}  // namespace tickink
