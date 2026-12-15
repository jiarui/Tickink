#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "tickink/library/loader.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

namespace tickink {

namespace {

constexpr auto kRescanInterval = std::chrono::seconds(2);
// 修改时间可能被同步工具截断到秒。这个窗口内改过的文件，下次扫描要读内容比对。
constexpr auto kRecentWindow = std::chrono::seconds(2);

// 文件级缓存：只存“只取决于这个文件内容”的解析结果。
// 和别的文件有关的校验（引用的类型、编号是否重复）每次重扫都重做，它们很便宜。
struct CachedFile {
    platform::FileStat stat;
    std::uint64_t rev = 0;
    bool recent = false;  // 上次扫描时修改时间还在窗口内，下次要比对内容
    std::shared_ptr<const frontmatter::Parsed> parsed;
    std::optional<TypeDef> type;
    std::optional<CollectionConfig> collection;
};

std::string joinRel(std::string_view dir, std::string_view name) {
    if (dir.empty()) return std::string(name);
    std::string out(dir);
    out.push_back('/');
    out.append(name);
    return out;
}

// 扩展名不分大小写：从别的系统同步来的 .MD、.YAML 也要认。
bool hasExtension(const std::filesystem::path& path, std::string_view extension) {
    return asciiEqualIgnoreCase(platform::pathToUtf8(path.extension()), extension);
}

std::string utf8Name(const std::filesystem::path& path) {
    const auto name = platform::tryPathToUtf8(path.filename());
    // Windows 上转不成 UTF-8 的名字返回空；POSIX 上路径本来就是字节串，要另外查是不是合法的 UTF-8。
    // 两种情况都当没有这个文件：名字进不了索引，带它的路径序列化不了，整个集合的列表都会跟着出错。
    return name && isValidUtf8(*name) ? std::move(*name) : std::string();
}

struct ScanContext {
    const std::filesystem::path& root;
    std::unordered_map<std::string, CachedFile>& previous;
    std::unordered_map<std::string, CachedFile>& next;
    std::filesystem::file_time_type now;
    Collected collected;
    std::vector<PendingDoc> docs;

    // 有文件新增、改动或者消失时置位。什么都没变的话，上一份快照原样可用，不必重建索引。
    bool changed = false;
    std::size_t reused = 0;
};

std::string readText(const ScanContext& ctx, const std::string& rel, std::error_code& ec) {
    std::string bytes;
    ec = platform::readFile(ctx.root / platform::utf8ToPath(rel), bytes);
    return bytes;
}

// 文件没变：把旧条目挪进新缓存并返回它。变了，或者没见过，返回空。
CachedFile* reuse(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat) {
    const auto it = ctx.previous.find(rel);
    if (it == ctx.previous.end()) return nullptr;

    CachedFile& old = it->second;
    bool same = old.stat.size == stat.size && old.stat.modified == stat.modified;
    if (same && old.recent) {
        // 两次改动落在同一个修改时间戳里时，靠内容哈希分出来。
        std::string bytes;
        if (platform::readFile(ctx.root / platform::utf8ToPath(rel), bytes) != std::error_code{} ||
            hashContent(bytes) != old.rev) {
            same = false;
        }
    }
    if (!same) return nullptr;

    const auto age = ctx.now - stat.modified;
    const bool recent = age >= std::filesystem::file_time_type::duration::zero() ? age < kRecentWindow
                                                                                  : -age < kRecentWindow;
    CachedFile& moved = ctx.next[rel];
    moved = std::move(old);
    moved.recent = recent;
    ++ctx.reused;
    return &moved;
}

// 一个新增或者改动过的文件进了缓存。
void remember(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat, CachedFile file) {
    const auto age = ctx.now - stat.modified;
    file.stat = stat;
    file.recent =
        age >= std::filesystem::file_time_type::duration::zero() ? age < kRecentWindow : -age < kRecentWindow;
    ctx.next[rel] = std::move(file);
    ctx.changed = true;
}

platform::FileStat statOf(const std::filesystem::directory_entry& entry, std::error_code& ec) {
    platform::FileStat stat;
    stat.modified = entry.last_write_time(ec);
    if (ec) return stat;
    stat.size = entry.file_size(ec);
    return stat;
}

CachedFile parseDocument(const ScanContext& ctx, const std::string& rel) {
    CachedFile file;
    auto parsed = std::make_shared<frontmatter::Parsed>();
    std::error_code ec;
    const std::string bytes = readText(ctx, rel, ec);
    if (ec) {
        parsed->issues.push_back(Issue::error(issue_code::kDocReadFailed, rel, 0, "cannot read file: " + ec.message()));
    } else {
        file.rev = hashContent(bytes);
        *parsed = frontmatter::parseFrontmatter(bytes, rel);
    }
    file.parsed = std::move(parsed);
    return file;
}

CachedFile parseType(ScanContext& ctx, const std::string& rel, const std::string& name) {
    CachedFile file;
    std::error_code ec;
    const std::string bytes = readText(ctx, rel, ec);
    if (ec) {
        TypeDef type;
        type.name = name;
        type.file = rel;
        type.issues.push_back(Issue::error(issue_code::kTypeUnreadable, rel, 0, "cannot read file: " + errorText(ec)));
        file.type = std::move(type);
    } else {
        file.type = loadType(name, bytes, rel);
    }
    ctx.collected.types[name] = *file.type;
    return file;
}

CachedFile parseCollection(ScanContext& ctx, const std::string& rel) {
    CachedFile file;
    std::error_code ec;
    const std::string bytes = readText(ctx, rel, ec);
    if (ec) {
        CollectionConfig config;
        config.issues.push_back(
            Issue::error(issue_code::kCollectionUnreadable, rel, 0, "cannot read file: " + errorText(ec)));
        file.collection = std::move(config);
    } else {
        file.collection = loadCollection(bytes, rel);
    }
    return file;
}

// 取一个配置文件：没变就用缓存，变了重新解析。
CachedFile* config(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat,
                   const std::function<CachedFile()>& parse) {
    if (CachedFile* cached = reuse(ctx, rel, stat)) return cached;
    CachedFile file = parse();
    remember(ctx, rel, stat, std::move(file));
    return &ctx.next[rel];
}

void scanTypes(ScanContext& ctx, const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) return;

    for (const std::filesystem::directory_entry& entry : it) {
        std::error_code entryEc;
        const std::string name = utf8Name(entry.path());
        if (name.empty() || name.front() == '.' || !hasExtension(entry.path(), ".yaml")) continue;
        if (name == "collection.yaml") continue;  // 那是集合的标记，不是类型
        if (entry.is_symlink(entryEc) || entryEc || !entry.is_regular_file(entryEc) || entryEc) continue;

        const std::string rel = joinRel("types", name);
        const std::string typeName = platform::pathToUtf8(entry.path().stem());
        CachedFile* file = config(ctx, rel, statOf(entry, entryEc), [&] { return parseType(ctx, rel, typeName); });
        ctx.collected.types[typeName] = *file->type;
    }
}

// 走一遍目录。collection 是当前所在的集合名，空指针表示不在任何集合里。
void walk(ScanContext& ctx, const std::filesystem::path& dir, const std::string& relDir,
          const std::string* collection) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) return;

    // 先看这个目录是不是一个集合，再处理里面的文件，免得受目录项顺序影响。
    std::vector<std::filesystem::directory_entry> entries;
    std::optional<std::filesystem::directory_entry> configFile;
    for (const std::filesystem::directory_entry& entry : it) {
        const std::string name = utf8Name(entry.path());
        if (name.empty() || name.front() == '.') continue;
        std::error_code entryEc;
        if (entry.is_symlink(entryEc) || entryEc) continue;
        // 目录联接在 Windows 的标准库里不算符号链接，要单独认，才不会跟着它走出知识库。
        if (entry.is_directory(entryEc) && !entryEc && platform::isJunction(entry.path())) continue;

        if (name == "collection.yaml" && entry.is_regular_file(entryEc) && !entryEc) {
            configFile = entry;
        }
        entries.push_back(entry);
    }

    std::string ownCollection;
    const std::string* here = collection;
    if (configFile) {
        if (relDir.empty()) {
            // 知识库根本身不能是集合：集合的名字是它相对根的路径。
            ctx.collected.issues.push_back(Issue::error(issue_code::kCollectionAtRoot, "collection.yaml", 1,
                                                        "collection.yaml must live in a subfolder of the library"));
            ctx.changed = true;
        } else {
            std::error_code entryEc;
            const std::string rel = joinRel(relDir, "collection.yaml");
            CachedFile* file = config(ctx, rel, statOf(*configFile, entryEc), [&] { return parseCollection(ctx, rel); });
            ctx.collected.configs[relDir] = *file->collection;
            ownCollection = relDir;
            here = &ownCollection;
        }
    }

    for (const std::filesystem::directory_entry& entry : entries) {
        std::error_code entryEc;
        const std::string name = utf8Name(entry.path());
        if (name == "collection.yaml") continue;

        if (entry.is_directory(entryEc) && !entryEc) {
            if (relDir.empty() && name == "types") {
                scanTypes(ctx, entry.path());
                continue;
            }
            walk(ctx, entry.path(), joinRel(relDir, name), here);
            continue;
        }
        if (!hasExtension(entry.path(), ".md") || here == nullptr) continue;
        if (!entry.is_regular_file(entryEc) || entryEc) continue;

        const std::string rel = joinRel(relDir, name);
        const platform::FileStat stat = statOf(entry, entryEc);
        CachedFile* file = reuse(ctx, rel, stat);
        if (file == nullptr) {
            remember(ctx, rel, stat, parseDocument(ctx, rel));
            file = &ctx.next[rel];
        }

        PendingDoc doc;
        doc.path = rel;
        doc.collection = *here;
        doc.rev = file->rev;
        doc.parsed = file->parsed;
        ctx.docs.push_back(std::move(doc));
    }
}

bool issueLess(const Issue& a, const Issue& b) {
    if (a.file != b.file) return a.file < b.file;
    if (a.line != b.line) return a.line < b.line;
    return a.code < b.code;
}

}  // namespace

struct Library::Cache {
    std::unordered_map<std::string, CachedFile> files;
};

Library::~Library() = default;

void Library::forget(const std::string& relPath) {
    // 和重扫抢同一把锁：缓存表正被扫描线程读着的时候不能改它。
    std::lock_guard<std::mutex> lock(scanMutex_);
    cache_->files.erase(relPath);
}

std::filesystem::path Library::absolutePath(const std::string& relPath) const {
    return root_ / platform::utf8ToPath(relPath);
}

Library::Library(std::filesystem::path root, Logger logger) : root_(std::move(root)), logger_(std::move(logger)) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root_, ec)) {
        const std::string shown = platform::displayPath(root_);
        throwError(errors::kLibraryNotFound, "not a directory: " + shown, {{"path", shown}});
    }
    // 用真实路径做根：解析掉符号链接和短名，之后的前缀比较才靠得住。
    if (std::filesystem::path real = platform::canonicalPath(root_, ec); !ec) root_ = std::move(real);
    rootDisplay_ = platform::displayPath(root_);
    rootName_ = platform::pathToUtf8(root_.filename());
    cache_ = std::make_unique<Cache>();
    fresh(true);
}


const CollectionDef* LibraryState::collection(const std::string& name) const {
    const auto it = collections.find(name);
    return it == collections.end() ? nullptr : &it->second;
}

const TypeDef* LibraryState::type(const std::string& name) const {
    const auto it = types.find(name);
    return it == types.end() ? nullptr : &it->second;
}

std::shared_ptr<const LibraryState> Library::scan(const std::shared_ptr<const LibraryState>& previous) {
    // 调用处已经拿着 scanMutex_。遍历目录和比较修改时间只读文件系统，不碰状态锁。
    std::unordered_map<std::string, CachedFile> next;
    ScanContext ctx{root_, cache_->files, next, std::filesystem::file_time_type::clock::now(), {}, {}};

    walk(ctx, root_, std::string(), nullptr);

    // 上一轮缓存的文件没有全部出现在这一轮里：有文件被删掉或者挪走了。
    if (ctx.reused != ctx.previous.size()) ctx.changed = true;

    cache_->files = std::move(next);
    // 什么都没变：索引原样沿用。重建索引的代价和文件数成正比，而重扫大多发生在这种时候。
    // 文档数也要对得上：写路径落盘后会把那条缓存作废（forget），删除时文件已不在目录里，
    // 单看 reused 和 previous.size() 会得出“没变”，于是沿用了还带着已删文档的旧索引。
    if (!ctx.changed && previous && previous->docs.size() == ctx.docs.size()) return previous;

    auto state = std::make_shared<LibraryState>();
    finalizeState(*state, std::move(ctx.collected), std::move(ctx.docs));

    std::sort(state->configIssues.begin(), state->configIssues.end(), issueLess);
    return state;
}

std::shared_ptr<const LibraryState> Library::fresh(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ && now - scannedAt_ < kRescanInterval) return state_;
    }

    std::shared_ptr<const LibraryState> previous;
    {
        // 上一份快照留一份引用：这次重扫要是什么都没发现，就沿用它的索引。
        std::lock_guard<std::mutex> lock(mutex_);
        previous = state_;
    }

    std::lock_guard<std::mutex> scanLock(scanMutex_);
    if (!force) {
        // 排队等锁的时候，别人可能刚扫完。
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ && std::chrono::steady_clock::now() - scannedAt_ < kRescanInterval) return state_;
        previous = state_;
    }

    auto state = scan(previous);
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = state;
    scannedAt_ = std::chrono::steady_clock::now();
    return state;
}

}  // namespace tickink
