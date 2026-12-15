#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tickink/frontmatter/document.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/value.hpp"
#include "tickink/render/render.hpp"

namespace tickink {

// 库接口的主版本。呈现插件的 requiresApi 要和它一致。
inline constexpr int kApiVersion = 1;

// rev：文件内容的 64 位哈希，只用来发现改动。
std::uint64_t hashContent(std::string_view text);
std::string revToString(std::uint64_t rev);

// 索引里的一篇文档：id、位置和解析过的 frontmatter。正文不留在内存里。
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
    std::string storage;
    std::string defaultView;
    ConfigValue views;
    bool rawHtml = false;
    std::vector<Issue> issues;  // 这个集合自己的配置问题
    bool configError = false;
    std::size_t docCount = 0;
    std::vector<FolderInfo> folders;
};

struct LibraryInfo {
    std::string path;  // 知识库的绝对路径
    std::string name;  // 目录名
    std::vector<Issue> issues;  // 类型和集合配置的问题
    std::vector<CollectionDef> collections;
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

// 一个知识库。不含 HTTP：宿主调用它，它不调用宿主。
//
// 公开方法都可以从多个线程调用。没有文件监听，靠按需重扫：读请求最多每 2 秒扫一次，
// refresh 为 true 时强制重扫。重扫在状态锁之外做，只在替换索引时短暂加锁。
class Library {
public:
    // 尽力而为的失败往这里记一条：本地副本写不进去时用。默认什么也不做。
    using Logger = std::function<void(std::string_view)>;

    struct DocumentContent {
        std::shared_ptr<const DocumentData> data;
        // 文档所属的类型。读的时候顺手带上，宿主序列化时就不必再问库一次（那会触发重扫）。
        std::optional<TypeDef> type;
        std::string body;
        std::string raw;
    };

    // 一次保存要改的东西。body 为空表示不改正文；fields 里的空值表示删除这个键。
    struct DocEdit {
        std::optional<std::string> body;
        std::vector<std::pair<std::string, std::optional<ConfigValue>>> fields;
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
    Page<std::shared_ptr<const DocumentData>> query(const Query& query, bool refresh);
    // 聚合：每个维度用“除它自己以外的其余条件”计数，已选中的值也算进计数。
    Facets facets(const Query& query, bool refresh);
    // 文档不存在时抛 DOC_NOT_FOUND。
    std::shared_ptr<const DocumentData> document(const DocId& id, bool refresh);
    // 读磁盘上此刻的正文和原始文件。
    DocumentContent readDocument(const DocId& id, bool refresh);
    // 渲染。markdown 为空时渲染磁盘上的正文。链接目标在渲染时解析：判断它是不是内部文档需要全库索引。
    Rendered render(const DocId& id, const std::optional<std::string>& markdown);
    // 链接到这篇文档的文档。第一版是空的，为笔记呈现预留。
    std::vector<std::shared_ptr<const DocumentData>> backlinks(const DocId& id);

    // 新建：分配编号、写字段默认值和类型的 bodyTemplate，用独占创建落盘。
    // folder 相对集合根，空表示集合根。字段名不合法、值不合类型、必填字段缺失都会抛错，文件不建。
    // fields 里的空值和 PATCH 一样表示“没有这个键”，在新建时没有意义，会被拒绝。
    DocumentContent create(const std::string& collection, const std::string& folder,
                           const std::vector<std::pair<std::string, std::optional<ConfigValue>>>& fields);
    // 保存：字段和正文在同一次写入里落盘，字段由引擎做键块改写。
    // rev 和磁盘上的内容不一致时抛 REV_CONFLICT（带当前的 rev），文件不动。
    DocumentContent patch(const DocId& id, const DocEdit& edit, const std::string& rev);
    // 删除：带 rev，删除前留一份副本。文档已经不在索引里时抛 DOC_NOT_FOUND；
    // 文件在读取之后、删除之前被别人删掉不算错误。
    void remove(const DocId& id, const std::string& rev);

    // 上传附件：目录由文档所属类型决定（attachments 或知识库根的 files/），文件名清洗、
    // 重名加序号、不覆盖落盘。扩展名不在白名单抛 FILE_TYPE_NOT_ALLOWED，超过 20 MB
    // 抛 PAYLOAD_TOO_LARGE。返回可以写进正文的根相对路径，如 /files/截图.png。
    std::string uploadAttachment(const DocId& id, std::string_view name, std::string_view data);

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
};

}  // namespace tickink
