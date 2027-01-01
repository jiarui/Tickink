#include "tickink/library/library.hpp"

#include <algorithm>
#include <optional>
#include <system_error>
#include <utility>

#include "tickink/library/links.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

namespace tickink {

std::uint64_t hashContent(std::string_view text) {
    // FNV-1a。只用来发现改动，不是加密用途。
    std::uint64_t hash = 1469598103934665603ull;
    for (const char ch : text) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string revToString(std::uint64_t rev) {
    static const char* kHex = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kHex[rev & 0xF];
        rev >>= 4;
    }
    return out;
}

LibraryInfo Library::info(bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    LibraryInfo out;
    out.path = rootDisplay_;
    out.name = rootName_;
    out.issues = state->skeleton->configIssues;
    for (const auto& entry : state->skeleton->collections) out.collections.push_back(entry.second);
    // 有错误、只有警告的文档各几篇，从这份快照现算：按集合的区间各扫一遍，每篇只看一眼它的问题表。
    for (const CollectionDef& collection : out.collections) {
        DocIssueCounts& counts = out.docIssues[collection.name];
        const auto [begin, end] = state->collectionRange(collection.name);
        for (std::size_t i = begin; i < end; ++i) {
            switch (issueLevelOf(*state->docs[i])) {
                case DocIssueLevel::Error: ++counts.errors; break;
                case DocIssueLevel::Warning: ++counts.warnings; break;
                case DocIssueLevel::None: break;
            }
        }
    }
    return out;
}

std::vector<TypeDef> Library::types(bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    std::vector<TypeDef> out;
    for (const auto& entry : state->skeleton->types) out.push_back(entry.second);
    return out;
}

std::optional<TypeDef> Library::type(const std::string& name, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    if (const TypeDef* found = state->type(name)) return *found;
    return std::nullopt;
}

CollectionDef Library::collection(const std::string& name, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const CollectionDef* found = state->collection(name);
    if (found == nullptr) {
        throwError(errors::kCollectionNotFound, "collection does not exist: " + name, {{"collection", name}});
    }
    return *found;
}

std::shared_ptr<const DocSummary> Library::document(const DocId& id, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const auto it = state->skeleton->byId.find(id);
    if (it == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const DocumentData& data = *state->docs[it->second];
    return summarizeDocument(data, state->type(data.typeName));
}

Library::DocumentContent Library::readDocument(const DocId& id, bool refresh) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        const std::shared_ptr<const LibraryState> state = fresh(refresh || attempt > 0);
        const auto it = state->skeleton->byId.find(id);
        if (it == state->skeleton->byId.end()) {
            throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
        }
        const std::shared_ptr<const DocumentData> data = state->docs[it->second];

        DocumentContent out;
        if (std::error_code ec = platform::readFile(root_ / platform::utf8ToPath(data->path), out.raw); ec) {
            throwError(errors::kDocNotFound, "cannot read document: " + errorText(ec), {{"id", id}});
        }
        if (revToString(hashContent(out.raw)) != data->rev) continue;  // 读的时候它又被改了：重扫一次再读

        out.data = summarizeDocument(*data, state->type(data->typeName));
        const frontmatter::Split& split = data->frontmatter->split;
        out.body = split.ok ? out.raw.substr(split.bodyStart) : std::string();
        return out;
    }
    throwError(errors::kInternal, "document keeps changing while it is being read: " + id);
}

Rendered Library::render(const DocId& id, const std::optional<std::string>& markdown) {
    const std::shared_ptr<const LibraryState> state = fresh(false);
    const auto it = state->skeleton->byId.find(id);
    if (it == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const DocumentData& doc = *state->docs[it->second];

    std::string text = markdown ? *markdown : readDocument(id, false).body;
    if (!isValidUtf8(text)) throwError(errors::kEncodingError, "markdown is not valid UTF-8");

    Rendered out;
    // 解析只认事实；解析不到的在这里才变成附在响应上的警告。图上建边用的是同一个解析，两边不会对不上。
    render::LinkResolver resolve = [&](std::string_view target) {
        const LinkResolution found = resolveLink(*state, doc, target);
        render::LinkTarget link;
        link.kind = found.kind;
        link.href = found.href;
        link.docId = found.docId;
        link.anchor = found.anchor;
        if (found.kind == render::LinkTarget::Kind::Unavailable) {
            out.warnings.push_back(RenderWarning{std::string(issue_code::kLinkUnavailable), std::string(target)});
        }
        return link;
    };
    const CollectionDef* collection = state->collection(doc.collection);
    out.html = render::renderMarkdown(text, collection != nullptr && collection->rawHtml, resolve);
    return out;
}

std::size_t Library::linkGraphBuilds() const { return linksCache_.builds(); }

std::vector<std::shared_ptr<const DocSummary>> Library::backlinks(const DocId& id, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const auto it = state->skeleton->byId.find(id);
    if (it == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    // 谁从正文链到这一篇，要看全库的正文：图按快照缓存，同一份快照只建一遍；来源不限类型和集合。
    const std::shared_ptr<const LinkGraph> links = linksCache_.get(state);
    std::vector<std::shared_ptr<const DocSummary>> out;
    const std::vector<std::size_t>& sources = links->incoming[it->second];
    // 图里的入向按快照顺序存；接口对外按 sortKey（前缀加补零序号）排，跨集合的来源也按编号先后列。
    std::vector<std::size_t> ordered = sources;
    std::sort(ordered.begin(), ordered.end(), [&](std::size_t a, std::size_t b) {
        return state->docs[a]->sortKey < state->docs[b]->sortKey;
    });
    out.reserve(ordered.size());
    for (const std::size_t i : ordered) {
        const DocumentData& source = *state->docs[i];
        out.push_back(summarizeDocument(source, state->type(source.typeName)));
    }
    return out;
}

std::filesystem::path Library::attachmentPath(const std::string& requested) {
    // 先查编码：后面的错误对象要原样带上这个路径，它自己得放得进 JSON。
    if (!isValidUtf8(requested)) throwError(errors::kPathInvalid, "the attachment path is not valid UTF-8");
    // 文本层面：不是绝对路径，没有 ..，没有冒号，没有 Windows 的设备名和保留写法。
    const std::optional<std::string> rel = normalizeConfigPath(requested);
    if (!rel) throwError(errors::kPathInvalid, "invalid attachment path", {{"path", requested}});

    // 只提供附件目录下的文件。
    const std::shared_ptr<const LibraryState> state = fresh(false);
    bool allowed = false;
    for (const std::string& dir : state->skeleton->attachmentDirs) {
        if (isUnderDirectory(*rel, dir)) allowed = true;
    }
    if (!allowed) throwError(errors::kPathInvalid, "attachment is outside the attachment directories", {{"path", requested}});

    // 真实路径：解析符号链接、目录联接和 8.3 短名之后，必须还在知识库里。
    std::error_code ec;
    const std::filesystem::path real = platform::canonicalPath(root_ / platform::utf8ToPath(*rel), ec);
    if (ec) throwError(errors::kNotFound, "attachment does not exist", {{"path", requested}});
    const std::filesystem::path inside = real.lexically_relative(root_);
    if (inside.empty() || *inside.begin() == "..") {
        throwError(errors::kPathInvalid, "attachment resolves outside the library", {{"path", requested}});
    }
    if (!std::filesystem::is_regular_file(real, ec) || ec) {
        throwError(errors::kNotFound, "attachment is not a regular file", {{"path", requested}});
    }
    // 落点还得在某个附件目录里：附件目录里的符号链接和目录联接不能把请求带到库内别的地方。
    // 两边都按当前文件系统取真实路径再比，文件系统不分大小写时写法上的差异才不会误伤。目录的真实路径不缓存
    // 在快照里：上传会在运行期创建目录，目录也可能被删掉或换成链接，每次请求现算才和磁盘对得上。
    for (const std::string& dir : state->skeleton->attachmentDirs) {
        std::error_code dirEc;
        const std::filesystem::path realDir = platform::canonicalPath(root_ / platform::utf8ToPath(dir), dirEc);
        if (dirEc || !std::filesystem::is_directory(realDir, dirEc) || dirEc) continue;
        const std::filesystem::path within = real.lexically_relative(realDir);
        if (!within.empty() && *within.begin() != "..") return real;
    }
    throwError(errors::kPathInvalid, "attachment resolves outside the attachment directories", {{"path", requested}});
}

// 追溯的三个入口都把正文链接图的缓存交给 TraceService：同一份快照上的请求共用一份图，用到时才建。
std::vector<NodeTrace> Library::traces(const TraceRequest& request, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state, &linksCache_).traces(request);
}

DocumentTrace Library::trace(const DocId& id, int pageSize, bool refresh, TraceGrouping grouping) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state, &linksCache_).trace(id, pageSize, grouping);
}

RelationTrace Library::relation(const std::string& typeName, const std::string& fieldName,
                                const std::optional<std::string>& by, bool refresh, bool missingOnly) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state, &linksCache_).relation(typeName, fieldName, by, missingOnly);
}

std::vector<TraceRow> Library::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by,
                                         bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state).traceRows(ids, by);
}

}  // namespace tickink
