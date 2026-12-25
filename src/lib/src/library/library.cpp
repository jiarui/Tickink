#include "tickink/library/library.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <system_error>
#include <utility>

#include "tickink/library/judgment.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

namespace tickink {

namespace {

std::string_view parentDir(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}

// 带协议的地址，以及 //host/path 这种协议相对的写法。
bool hasScheme(std::string_view target) {
    if (target.size() >= 2 && target[0] == '/' && target[1] == '/') return true;
    if (target.empty()) return false;
    const auto alpha = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    if (!alpha(target.front())) return false;
    std::size_t i = 0;
    while (i < target.size() && (std::isalnum(static_cast<unsigned char>(target[i])) != 0 || target[i] == '+' ||
                                 target[i] == '-' || target[i] == '.')) {
        ++i;
    }
    return i < target.size() && target[i] == ':';
}

std::string percentEncodePath(std::string_view path) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(path.size());
    for (const char ch : path) {
        const auto c = static_cast<unsigned char>(ch);
        const bool safe = std::isalnum(c) != 0 || c == '-' || c == '.' || c == '_' || c == '~' || c == '/';
        if (safe) {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

// 全库的附件目录见 validate.cpp 的 allAttachmentDirectories。

// 解析正文里的链接目标。判断一个目标是不是内部文档、是不是附件目录下的文件，都要全库索引。
render::LinkTarget resolveTarget(const LibraryState& state, const DocumentData& doc, std::string_view target,
                                 std::vector<RenderWarning>& warnings) {
    const std::size_t cut = target.find_first_of("#?");
    const std::string_view written = cut == std::string_view::npos ? target : target.substr(0, cut);
    const std::string_view suffix = cut == std::string_view::npos ? std::string_view() : target.substr(cut);

    render::LinkTarget out;

    const auto unavailable = [&] {
        out.kind = render::LinkTarget::Kind::Unavailable;
        out.href = std::string(target);
        warnings.push_back(RenderWarning{std::string(issue_code::kLinkUnavailable), std::string(target)});
        return out;
    };

    // 1. 带协议的，当作绝对地址。
    if (hasScheme(target)) {
        out.href = std::string(target);
        return out;
    }

    // 地址里的百分号编码先还原：%20 是空格在地址里的写法，解析文件名之前要变回去。
    // 解不出合法 UTF-8 的地址指向不了一个文件，按不可用处理。
    const std::optional<std::string> decoded = percentDecode(written);
    if (!decoded) return unavailable();
    const std::string_view path = *decoded;

    const auto document = [&](std::string id) {
        out.kind = render::LinkTarget::Kind::Document;
        out.docId = std::move(id);
        out.href = std::string(target);
        if (!suffix.empty() && suffix.front() == '#') out.anchor = std::string(suffix.substr(1));
        return out;
    };

    // 2. 形如“编号.md”，而且这个编号在全库唯一地指着一篇活文档。这一步按身份键找，不管文档在哪个集合。
    // 扩展名不分大小写，和扫描认文档是同一条规则；墓碑、撞号都不算找到，落到后面的路径解析。
    if (path.find('/') == std::string_view::npos) {
        if (const std::optional<std::string_view> number = documentStem(path)) {
            const RefResolution resolved = resolveRef(*state.skeleton, *number, {});
            if (resolved.state == RefState::Valid && resolved.doc < state.docs.size()) {
                return document(state.docs[resolved.doc]->id);
            }
        }
    }

    // 3 和 4. 以 / 开头的相对知识库根，其余相对当前文件所在目录。走出知识库的直接算不可用。
    std::string resolved;
    if (!resolveRelative(parentDir(doc.path), path, resolved)) return unavailable();

    for (const std::string& dir : attachmentDirectories(state, doc)) {
        if (isUnderDirectory(resolved, dir)) {
            out.kind = render::LinkTarget::Kind::Attachment;
            out.href = "/raw/" + percentEncodePath(resolved) + std::string(suffix);
            return out;
        }
    }

    const auto byPath = state.skeleton->byPath.find(resolved);
    if (byPath != state.skeleton->byPath.end()) return document(state.docs[byPath->second]->id);

    return unavailable();
}

}  // namespace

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
    return out;
}

std::vector<TypeDef> Library::types(bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    std::vector<TypeDef> out;
    for (const auto& entry : state->skeleton->types) out.push_back(entry.second);
    return out;
}

std::vector<JudgmentTypeOption> Library::judgmentOptions(bool refresh, std::string_view lang,
                                                     const std::optional<std::string>& holder) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return tickink::judgmentOptions(*state->skeleton, lang, holder);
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
    render::LinkResolver resolve = [&](std::string_view target) {
        return resolveTarget(*state, doc, target, out.warnings);
    };
    const CollectionDef* collection = state->collection(doc.collection);
    out.html = render::renderMarkdown(text, collection != nullptr && collection->rawHtml, resolve);
    return out;
}

std::vector<std::shared_ptr<const DocSummary>> Library::backlinks(const DocId& id) {
    // 第一版返回空数组，为笔记呈现的双链面板预留。
    const std::shared_ptr<const LibraryState> state = fresh(false);
    if (state->skeleton->byId.count(id) == 0) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    return {};
}

std::filesystem::path Library::attachmentPath(const std::string& requested) {
    // 先查编码：后面的错误对象要原样带上这个路径，它自己得放得进 JSON。
    if (!isValidUtf8(requested)) throwError(errors::kPathInvalid, "the attachment path is not valid UTF-8");
    // 文本层面：不是绝对路径，没有 ..，没有冒号，没有 Windows 的设备名和保留写法。
    const std::optional<std::string> rel = normalizeConfigPath(requested);
    if (!rel) throwError(errors::kPathInvalid, "invalid attachment path", {{"path", requested}});

    // 只提供附件目录下的文件。
    const std::shared_ptr<const LibraryState> state = fresh(false);
    const std::vector<std::string> directories = allAttachmentDirectories(*state);
    bool allowed = false;
    for (const std::string& dir : directories) {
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
    // 两边都取真实路径再比，文件系统不分大小写时写法上的差异才不会误伤。
    for (const std::string& dir : directories) {
        const std::filesystem::path realDir = platform::canonicalPath(root_ / platform::utf8ToPath(dir), ec);
        if (ec) continue;
        const std::filesystem::path within = real.lexically_relative(realDir);
        if (!within.empty() && *within.begin() != "..") return real;
    }
    throwError(errors::kPathInvalid, "attachment resolves outside the attachment directories", {{"path", requested}});
}

std::vector<NodeTrace> Library::traces(const TraceRequest& request, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state).traces(request);
}

DocumentTrace Library::trace(const DocId& id, int pageSize, bool refresh, TraceGrouping grouping) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state).trace(id, pageSize, grouping);
}

RelationTrace Library::relation(const std::string& typeName, const std::string& fieldName,
                                const std::optional<std::string>& by, bool withCycles, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state).relation(typeName, fieldName, by, withCycles);
}

std::vector<TraceRow> Library::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by,
                                         bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    return TraceService(state).traceRows(ids, by);
}

}  // namespace tickink
