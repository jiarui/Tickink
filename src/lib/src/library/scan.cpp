#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "tickink/library/loader.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/tombstone.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"
#include "tickink/render/render.hpp"

namespace tickink {

namespace {

constexpr auto kRescanInterval = std::chrono::seconds(2);
// 修改时间可能被同步工具截断到秒。这个窗口内改过的文件，下次扫描要读内容比对。
constexpr auto kRecentWindow = std::chrono::seconds(2);

// 文件级缓存：只存“只取决于文件内容（文档另加所在集合的渲染开关）”的解析结果。
// 和别的文件有关的校验（引用的类型、编号是否重复）在给文档建索引条目时做，不缓存在这里。
struct CachedFile {
    platform::FileStat stat;
    std::uint64_t rev = 0;
    bool recent = false;  // 上次扫描时修改时间还在窗口内，下次要比对内容
    std::shared_ptr<const frontmatter::Parsed> parsed;
    // 正文链接取决于内容和提取时的 rawHtml：两者都没变重扫才不重跑 md4c，rawHtml 变了链接要按新开关重抽。
    bool rawHtml = false;
    std::shared_ptr<const std::vector<std::string>> bodyLinks = noBodyLinks();
    // 类型文件和 collection.yaml 的解析结果放在指针后面。这一种条目是文档、类型、集合配置和墓碑共用的，
    // 内嵌的话每一篇文档的条目都要替用不上的那几百字节空占着，一万篇就是好几兆。指针为空就是“不是这一种文件”。
    std::unique_ptr<const TypeDef> type;
    std::unique_ptr<const CollectionConfig> collection;
    std::string tombstoneHash;  // 墓碑文件的 rev= 后面的哈希；内容不对时为空，但文件仍然占着这个身份
};

std::string joinRel(std::string_view dir, std::string_view name) {
    if (dir.empty()) return std::string(name);
    std::string out(dir);
    out.push_back('/');
    out.append(name);
    return out;
}

// 扩展名不分大小写：从别的系统同步来的 .YAML 也要认。文档文件的认定走 documentStem。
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
    // 这一轮重新解析过类型文件或者 collection.yaml。配置一变，所有文档都要重新校验。
    bool configChanged = false;
    // 这一轮重新读过内容的文档在 docs 里的下标：新增的和改动过的都在里面。
    std::vector<std::size_t> modified{};
};

// 修改时间离现在不到窗口的长度。这样的文件下次重扫要读内容比对：同步工具可能把修改时间截断到秒。
bool isRecent(std::filesystem::file_time_type now, std::filesystem::file_time_type modified) {
    const auto age = now - modified;
    return age >= std::filesystem::file_time_type::duration::zero() ? age < kRecentWindow : -age < kRecentWindow;
}

std::string readText(const ScanContext& ctx, const std::string& rel, std::error_code& ec) {
    std::string bytes;
    ec = platform::readFile(ctx.root / platform::utf8ToPath(rel), bytes);
    return bytes;
}

// 文件没变、提取用的渲染开关也没变：把旧条目挪进新缓存并返回它。变了，或者没见过，返回空。
CachedFile* reuse(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat,
                  std::optional<bool> rawHtml = std::nullopt) {
    const auto it = ctx.previous.find(rel);
    if (it == ctx.previous.end()) return nullptr;

    CachedFile& old = it->second;
    bool same = old.stat.size == stat.size && old.stat.modified == stat.modified &&
                (!rawHtml.has_value() || old.rawHtml == *rawHtml);
    if (same && old.recent) {
        // 两次改动落在同一个修改时间戳里时，靠内容哈希分出来。
        std::string bytes;
        if (platform::readFile(ctx.root / platform::utf8ToPath(rel), bytes) != std::error_code{} ||
            hashContent(bytes) != old.rev) {
            same = false;
        }
    }
    if (!same) return nullptr;

    CachedFile& moved = ctx.next[rel];
    moved = std::move(old);
    moved.recent = isRecent(ctx.now, stat.modified);
    ++ctx.reused;
    return &moved;
}

// 一个新增或者改动过的文件进了缓存。
void remember(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat, CachedFile file) {
    file.stat = stat;
    file.recent = isRecent(ctx.now, stat.modified);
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

// rawHtml 是所在集合的渲染选项：抽链接和渲染必须用同一组解析开关，抽出来的才是预览里能点开的那些。
CachedFile parseDocument(const ScanContext& ctx, const std::string& rel, bool rawHtml) {
    CachedFile file;
    file.rawHtml = rawHtml;
    auto parsed = std::make_shared<frontmatter::Parsed>();
    std::error_code ec;
    const std::string bytes = readText(ctx, rel, ec);
    if (ec) {
        parsed->issues.push_back(Issue::error(issue_code::kDocReadFailed, rel, 0, "cannot read file: " + ec.message()));
    } else {
        file.rev = hashContent(bytes);
        *parsed = frontmatter::parseFrontmatter(bytes, rel);
        if (parsed->split.ok) {
            file.bodyLinks = std::make_shared<const std::vector<std::string>>(
                render::extractMarkdownLinks(std::string_view(bytes).substr(parsed->split.bodyStart), rawHtml));
        }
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
        file.type = std::make_unique<TypeDef>(std::move(type));
    } else {
        // 和文档一样记下内容哈希：最近窗口内的重扫靠它认出“没变”，否则类型文件刚写完的那两秒里每次重扫都要
        // 重新解析它、再把整个索引重建一遍。
        file.rev = hashContent(bytes);
        file.type = std::make_unique<TypeDef>(loadType(name, bytes, rel));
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
        file.collection = std::make_unique<CollectionConfig>(std::move(config));
    } else {
        file.rev = hashContent(bytes);
        file.collection = std::make_unique<CollectionConfig>(loadCollection(bytes, rel));
    }
    return file;
}

// 取一个配置文件：没变就用缓存，变了重新解析。
CachedFile* config(ScanContext& ctx, const std::string& rel, const platform::FileStat& stat,
                   const std::function<CachedFile()>& parse) {
    if (CachedFile* cached = reuse(ctx, rel, stat)) return cached;
    CachedFile file = parse();
    remember(ctx, rel, stat, std::move(file));
    ctx.configChanged = true;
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

// 读墓碑目录：一个墓碑文件对应一个身份键，文件名就是键，内容记着删除时的内容哈希。
// 前缀保留标记单独一个子目录，只取文件名，不看内容。
void scanTombstones(ScanContext& ctx) {
    const std::filesystem::path dir = ctx.root / "tombstones";
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (!ec) {
        for (const std::filesystem::directory_entry& entry : it) {
            std::error_code entryEc;
            const std::string name = utf8Name(entry.path());
            if (name.empty() || name.front() == '.' || !hasExtension(entry.path(), ".tomb")) continue;
            if (entry.is_symlink(entryEc) || entryEc || !entry.is_regular_file(entryEc) || entryEc) continue;
            const std::string key = tombstoneKeyOfFile(name);
            if (key.empty()) continue;
            const std::string rel = joinRel("tombstones", name);
            const platform::FileStat stat = statOf(entry, entryEc);
            CachedFile* file = reuse(ctx, rel, stat);
            if (file == nullptr) {
                CachedFile fresh;
                std::error_code readEc;
                const std::string bytes = readText(ctx, rel, readEc);
                if (!readEc) {
                    fresh.rev = hashContent(bytes);
                    if (const std::optional<std::string> hash = parseTombstoneContent(bytes)) fresh.tombstoneHash = *hash;
                }
                remember(ctx, rel, stat, std::move(fresh));
                file = &ctx.next[rel];
            }
            ctx.collected.tombstones[key] = file->tombstoneHash;
        }
    }

    const std::filesystem::path prefixDir = ctx.root / "tombstones" / "prefixes";
    std::error_code prefixEc;
    std::filesystem::directory_iterator prefixes(prefixDir, std::filesystem::directory_options::skip_permission_denied,
                                                 prefixEc);
    if (!prefixEc) {
        for (const std::filesystem::directory_entry& entry : prefixes) {
            std::error_code one;
            const std::string name = utf8Name(entry.path());
            if (name.empty() || name.front() == '.' || !hasExtension(entry.path(), ".tomb")) continue;
            if (entry.is_symlink(one) || one || !entry.is_regular_file(one) || one) continue;
            const std::string prefix = platform::pathToUtf8(entry.path().stem());
            if (!isIdPrefix(prefix)) continue;
            std::string content;
            bool fromFolder = false;
            if (std::error_code read = platform::readFile(entry.path(), content); !read) {
                if (const std::optional<bool> parsed = parsePrefixMarkerContent(content)) fromFolder = *parsed;
            }
            ctx.collected.reservedPrefixes[prefix] = fromFolder;
        }
    }
    // 有墓碑的编号前缀也算用过的：原集合整个被删掉时前缀目录里可能没有标记，墓碑本身也能证明它用过。
    for (const auto& [key, hash] : ctx.collected.tombstones) {
        (void)hash;
        const std::size_t hashAt = key.rfind('#');
        if (hashAt != std::string::npos && isIdPrefix(key.substr(0, hashAt))) {
            const std::string prefix = key.substr(0, hashAt);
            if (!ctx.collected.reservedPrefixes.contains(prefix)) ctx.collected.reservedPrefixes[prefix] = true;
        }
    }
}

// 走一遍目录。collection 是当前所在的集合名，空指针表示不在任何集合里。
void walk(ScanContext& ctx, const std::filesystem::path& dir, const std::string& relDir,
          const std::string* collection) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) return;

    // 先看这个目录是不是一个集合，再处理里面的文件，免得受目录项顺序影响。名字在第一遍就从路径转成 UTF-8
    // 存下来，第二遍直接用：重扫时每个目录项要转一次，转完就扔再转一次是白做。
    struct Entry {
        std::filesystem::directory_entry entry;
        std::string name;
    };
    std::vector<Entry> entries;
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
        entries.push_back(Entry{entry, name});
    }

    std::string ownCollection;
    const std::string* here = collection;
    if (configFile) {
        if (relDir.empty()) {
            // 知识库根本身不能是集合：集合的名字是它相对根的路径。
            ctx.collected.issues.push_back(Issue::error(issue_code::kCollectionAtRoot, "collection.yaml", 1,
                                                        "collection.yaml must live in a subfolder of the library"));
            ctx.changed = true;
            ctx.configChanged = true;
        } else {
            std::error_code entryEc;
            const std::string rel = joinRel(relDir, "collection.yaml");
            CachedFile* file = config(ctx, rel, statOf(*configFile, entryEc), [&] { return parseCollection(ctx, rel); });
            ctx.collected.configs[relDir] = *file->collection;
            ownCollection = relDir;
            here = &ownCollection;
        }
    }

    for (const Entry& held : entries) {
        const std::filesystem::directory_entry& entry = held.entry;
        const std::string& name = held.name;
        std::error_code entryEc;
        if (name == "collection.yaml") continue;

        if (entry.is_directory(entryEc) && !entryEc) {
            if (relDir.empty() && name == "types") {
                scanTypes(ctx, entry.path());
                continue;
            }
            if (relDir.empty() && name == "tombstones") continue;  // 墓碑不是文档，扫描前面单独读过
            walk(ctx, entry.path(), joinRel(relDir, name), here);
            continue;
        }
        if (!documentStem(name).has_value() || here == nullptr) continue;
        if (!entry.is_regular_file(entryEc) || entryEc) continue;

        const std::string rel = joinRel(relDir, name);
        const platform::FileStat stat = statOf(entry, entryEc);
        // 走到这里一定在某个集合里，它的配置在读这个目录的文档之前就读好了。
        const bool rawHtml = ctx.collected.configs[*here].rawHtml;
        CachedFile* file = reuse(ctx, rel, stat, rawHtml);
        if (file == nullptr) {
            remember(ctx, rel, stat, parseDocument(ctx, rel, rawHtml));
            file = &ctx.next[rel];
            ctx.modified.push_back(ctx.docs.size());
        }

        PendingDoc doc;
        doc.path = rel;
        doc.collection = *here;
        doc.rev = file->rev;
        doc.parsed = file->parsed;
        doc.bodyLinks = file->bodyLinks;
        ctx.docs.push_back(std::move(doc));
    }
}

// 这一轮只有已有的文档改了内容：把它们换进上一份快照，不重建索引。
// id、比较键、按 id 和按路径查的下标、子文件夹的计数、编号计数都只取决于文件名和配置：
// 文件没有增删、配置没有变，它们就都没变，要换的只有 docs 里那几篇，位置也不动。
// 条件不满足时返回空，调用处照常全量重建。换成了就把换进来的路径记进 swapped，调用处据此记投影版本。
std::shared_ptr<LibraryState> replaceModified(const std::shared_ptr<const LibraryState>& previous,
                                              const ScanContext& ctx, std::vector<std::string>& swapped) {
    if (!previous || ctx.configChanged || previous->docs.size() != ctx.docs.size()) return nullptr;
    // 上一轮的每个缓存条目要么原样沿用，要么是改了内容、又被重新读过的文档：数目对不上就是有文件没了。
    if (ctx.reused + ctx.modified.size() != ctx.previous.size()) return nullptr;

    // 先都建好、核对过再动快照：中途发现不合条件就放弃，这一轮的解析结果还要留给全量重建用。
    std::vector<std::pair<std::size_t, std::shared_ptr<const DocumentData>>> rebuilt;
    for (std::size_t index : ctx.modified) {
        const PendingDoc& pending = ctx.docs[index];
        const auto found = previous->skeleton->byPath.find(pending.path);
        if (found == previous->skeleton->byPath.end()) return nullptr;  // 新增的文档
        // 有墓碑的编号，身份有效与否取决于内容哈希对不对得上：改内容可能把复活变成冲突，不能走快路。
        const std::string stem(documentStem(pending.path).value_or(std::string_view(pending.path)));
        if (const std::optional<DocNumber> number = parseDocNumber(stem)) {
            if (previous->skeleton->tombstones.contains(numberKey(*number))) return nullptr;
        }
        std::shared_ptr<const DocumentData> doc = buildDocument(*previous->skeleton, pending);
        // 换进原来的位置。比较键只取决于文件名和配置，这里只是核对。
        if (doc->sortKey != previous->docs[found->second]->sortKey) return nullptr;
        rebuilt.emplace_back(found->second, std::move(doc));
    }
    if (rebuilt.empty()) return nullptr;
    swapped.reserve(rebuilt.size());
    for (std::size_t index : ctx.modified) swapped.push_back(ctx.docs[index].path);

    // 换进来的几篇里有一篇的正文链接变了，全库的图就变了：换一个新的代号。按值比，不按指针：重读过的文件
    // 即使内容没变，链接表也是另一个对象。要在挪动之前比：挪完 rebuilt 里的指针就是空的了。
    const bool linksChanged = std::any_of(rebuilt.cbegin(), rebuilt.cend(), [&](const auto& entry) {
        return *entry.second->bodyLinks != *previous->docs[entry.first]->bodyLinks;
    });

    // 骨架原样共用，复制的只有 docs 这个指针向量：骨架里的每一样都只随文件名和配置变，换入碰不到它。
    auto state = std::make_shared<LibraryState>(*previous);
    for (auto& [slot, doc] : rebuilt) state->docs[slot] = std::move(doc);
    if (linksChanged) {
        state->linksStamp = std::make_shared<int>(0);
    }
    return state;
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


std::shared_ptr<const LibraryState> Library::scan(const std::shared_ptr<const LibraryState>& previous) {
    // 调用处已经拿着 scanMutex_。遍历目录和比较修改时间只读文件系统，不碰状态锁。
    std::unordered_map<std::string, CachedFile> next;
    ScanContext ctx{root_, cache_->files, next, std::filesystem::file_time_type::clock::now(), {}, {}};

    scanTombstones(ctx);
    walk(ctx, root_, std::string(), nullptr);

    // 墓碑变了和配置变了一样，会改变文档的身份和引用解析，必须重建骨架。
    if (previous &&
        (previous->skeleton->tombstones != ctx.collected.tombstones ||
         previous->skeleton->reservedPrefixes != ctx.collected.reservedPrefixes)) {
        ctx.changed = true;
        ctx.configChanged = true;
    }

    // 上一轮缓存的文件没有全部出现在这一轮里：有文件被删掉或者挪走了。
    if (ctx.reused != ctx.previous.size()) ctx.changed = true;

    cache_->files = std::move(next);
    // 什么都没变：索引原样沿用。重建索引的代价和文件数成正比，而重扫大多发生在这种时候。
    // 文档数也要对得上：删除时缓存条目已经作废、文件也已不在目录里，单看 reused 和 previous.size()
    // 会得出“没变”，于是沿用了还带着已删文档的旧索引。
    if (!ctx.changed && previous && previous->docs.size() == ctx.docs.size()) return previous;

    // 只有已有的文档改了内容：换进上一份快照，不重建索引。版本号和日志都在发布之前记好：读请求拿到哪份快照，
    // 问的就是到哪个版本为止的变化，中间有人再保存也不会错位。
    std::vector<std::string> swapped;
    if (std::shared_ptr<LibraryState> state = replaceModified(previous, ctx, swapped)) {
        state->projectionVersion = projectionLog_.changed(std::move(swapped)).token;
        return state;
    }

    auto state = std::make_shared<LibraryState>();
    finalizeState(*state, std::move(ctx.collected), std::move(ctx.docs));
    // 全量重建出来的快照和之前的没有任何关系，正文链接的图一律重算，投影也只能整份重取。
    state->linksStamp = std::make_shared<int>(0);
    state->projectionVersion = projectionLog_.rebuilt().token;
    return state;
}

std::shared_ptr<const LibraryState> Library::fresh(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ && now - scannedAt_ < kRescanInterval) return state_;
    }

    std::lock_guard<std::mutex> scanLock(scanMutex_);
    std::shared_ptr<const LibraryState> previous;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // 排队等锁的时候，别人可能刚扫完。
        if (!force && state_ && std::chrono::steady_clock::now() - scannedAt_ < kRescanInterval) return state_;
        // 拿着重扫锁的人才发布快照，锁内取到的一定是最新的那份。这次重扫要是什么都没发现，就沿用它的索引。
        previous = state_;
    }

    auto state = scan(previous);
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = state;
    scannedAt_ = std::chrono::steady_clock::now();
    return state;
}

bool Library::applyWritten(const DocumentData& old, std::string_view text,
                           std::shared_ptr<const frontmatter::Parsed> parsed) {
    // 缓存条目要记下文件现在的样子，下一次重扫照着它判断“没变”。
    std::error_code ec;
    platform::FileStat stat;
    stat.modified = std::filesystem::last_write_time(absolutePath(old.path), ec);
    if (ec) return false;
    stat.size = std::filesystem::file_size(absolutePath(old.path), ec);
    if (ec) return false;

    // 全程拿着重扫锁：在它之前开始的重扫已经发布完，之后才开始的重扫看到的是新条目，快照不会倒回去。
    std::lock_guard<std::mutex> scanLock(scanMutex_);
    std::shared_ptr<const LibraryState> state;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // 以现在的快照为准，不以这次保存开头取到的那份为准：中间可能有重扫发布过。
        state = state_;
    }
    const auto found = state->skeleton->byId.find(old.id);
    if (found == state->skeleton->byId.end() || state->docs[found->second]->path != old.path) return false;
    // 改动会改变文档内容哈希：原来有墓碑的编号可能从“复活”变成“冲突”或反过来，必须整库重扫。
    if (!old.identity.empty() && state->skeleton->tombstones.contains(old.identity)) return false;

    PendingDoc pending;
    pending.path = old.path;
    pending.collection = old.collection;
    pending.rev = hashContent(text);
    pending.parsed = std::move(parsed);
    const CollectionDef* collection = state->collection(old.collection);
    const bool rawHtml = collection != nullptr && collection->rawHtml;
    if (pending.parsed->split.ok) {
        pending.bodyLinks = std::make_shared<const std::vector<std::string>>(
            render::extractMarkdownLinks(text.substr(pending.parsed->split.bodyStart), rawHtml));
    }
    std::shared_ptr<const DocumentData> doc = buildDocument(*state->skeleton, pending);
    // 换进原来的位置。比较键只取决于文件名和配置，这次保存都没动它们，这里只是核对。
    if (doc->sortKey != state->docs[found->second]->sortKey) return false;

    // 骨架原样共用，新快照只换这一篇。
    auto next = std::make_shared<LibraryState>(*state);
    next->docs[found->second] = doc;
    // 保存的正文里链接变了（或者增删了），图要重算；只改字段、只改正文里没有链接的文字时沿用旧的代号。
    if (*doc->bodyLinks != *state->docs[found->second]->bodyLinks) next->linksStamp = std::make_shared<int>(0);
    next->projectionVersion = projectionLog_.changed({old.path}).token;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = next;
    }
    // 缓存条目也要带上正文链接：下一次重扫文件没变时沿用这个条目，图上的正文链接边才不会在保存之后消失。
    CachedFile entry;
    entry.stat = stat;
    entry.rev = pending.rev;
    entry.recent = isRecent(std::filesystem::file_time_type::clock::now(), stat.modified);
    entry.parsed = doc->frontmatter;
    entry.rawHtml = rawHtml;
    entry.bodyLinks = doc->bodyLinks;
    cache_->files[old.path] = std::move(entry);
    return true;
}

}  // namespace tickink
