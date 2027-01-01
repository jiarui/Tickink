#include "tickink/library/links.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <utility>

#include "tickink/library/document.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/utf8.hpp"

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

// 去掉全部 ASCII 空白和控制字符后的目标。浏览器认协议之前会把地址里的这些字符剥掉，
// md4c 又把实体还原成字符递过来，所以判断协议要在剥过的形式上做：java&#9;script: 到了浏览器就是 javascript:。
std::string strippedForScheme(std::string_view target) {
    std::string out;
    out.reserve(target.size());
    for (const char c : target) {
        if (static_cast<unsigned char>(c) < 0x21) continue;
        out.push_back(c);
    }
    return out;
}

// 剥过的目标是不是 javascript、vbscript 这两个协议。能在打开它的页面里执行脚本的只有它们，
// 其余的（data:、mailto:、自定义协议）没有这个能力，照旧放行。
bool runsScriptInPage(std::string_view stripped) {
    if (!hasScheme(stripped)) return false;
    std::string scheme(stripped.substr(0, stripped.find(':')));
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return scheme == "javascript" || scheme == "vbscript";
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

// 还原过百分号编码、去掉了 # 和 ? 后面的部分之后，路径形如“编号.md”且主干是合法编号时给出编号。
// 不带斜杠才算：带路径的相对链接（../req/REQ-001.md）走的是按路径找，不按编号找。
std::optional<std::string_view> numberStemOf(std::string_view decodedPath) {
    if (decodedPath.find('/') != std::string_view::npos) return std::nullopt;
    const std::optional<std::string_view> stem = documentStem(decodedPath);
    if (!stem || !parseDocNumber(*stem)) return std::nullopt;
    return stem;
}

}  // namespace

std::optional<std::string> linkedDocumentNumber(std::string_view target) {
    const std::size_t cut = target.find_first_of("#?");
    const std::string_view written = cut == std::string_view::npos ? target : target.substr(0, cut);
    const std::optional<std::string> decoded = percentDecode(written);
    if (!decoded) return std::nullopt;
    const std::optional<std::string_view> stem = numberStemOf(*decoded);
    if (!stem) return std::nullopt;
    return std::string(*stem);
}

LinkResolution resolveLink(const LibraryState& state, const DocumentData& doc, std::string_view target) {
    const std::size_t cut = target.find_first_of("#?");
    const std::string_view written = cut == std::string_view::npos ? target : target.substr(0, cut);
    const std::string_view suffix = cut == std::string_view::npos ? std::string_view() : target.substr(cut);

    LinkResolution out;

    const auto unavailable = [&](std::string reason) {
        out = LinkResolution{};
        out.kind = render::LinkTarget::Kind::Unavailable;
        out.href = std::string(target);
        out.reason = std::move(reason);
        return out;
    };
    const auto document = [&](std::size_t index) {
        out.kind = render::LinkTarget::Kind::Document;
        out.doc = index;
        out.docId = state.docs[index]->id;
        out.href = std::string(target);
        // 查询串在锚点前面（?tab=1#sec）时 # 不在 suffix 开头，锚点仍要取 # 后面的那一段。
        const std::size_t hash = suffix.find('#');
        if (hash != std::string_view::npos) out.anchor = std::string(suffix.substr(hash + 1));
        return out;
    };

    // 0. 只写了 #锚点：这一篇自己的页内跳转。
    if (written.empty() && !target.empty() && target.front() == '#') {
        const auto self = state.skeleton->byId.find(doc.id);
        if (self == state.skeleton->byId.end()) return unavailable("notFound");
        LinkResolution found = document(self->second);
        found.pureAnchor = true;
        return found;
    }

    // 1. 带协议的，当作绝对地址。会在页面里执行脚本的协议（javascript、vbscript）拦下，按不可用处理，
    // 而且 href 一个字节也不给：渲染的结果在插进页面前不一定有消毒，引擎自己的输出就得是安全的。
    if (runsScriptInPage(strippedForScheme(target))) {
        out.kind = render::LinkTarget::Kind::Unavailable;
        out.reason = "notFound";
        return out;
    }
    if (hasScheme(target)) {
        out.href = std::string(target);
        return out;
    }

    // 地址里的百分号编码先还原：%20 是空格在地址里的写法，解析文件名之前要变回去。
    // 解不出合法 UTF-8 的地址指向不了一个文件，按不可用处理。
    const std::optional<std::string> decoded = percentDecode(written);
    if (!decoded) return unavailable("notFound");
    const std::string_view path = *decoded;

    // 2. 形如“编号.md”，而且这个编号在全库唯一地指着一篇活文档。这一步按身份键找，不管文档在哪个集合。
    // 扩展名不分大小写，和扫描认文档是同一条规则；墓碑、撞号都不算找到，落到后面的路径解析。
    // 写的是“编号.md”却没找到时，原因沿用引用解析的结论（已删除、撞号）；按路径找的统一是找不到。
    std::string reason = "notFound";
    if (const std::optional<std::string_view> number = numberStemOf(path)) {
        const RefResolution resolved = resolveRef(*state.skeleton, *number, {});
        if (resolved.state == RefState::Valid && resolved.doc < state.docs.size()) return document(resolved.doc);
        if (resolved.state == RefState::Deleted) reason = "deleted";
        else if (resolved.state == RefState::Ambiguous) reason = "ambiguous";
    }

    // 3 和 4. 以 / 开头的相对知识库根，其余相对当前文件所在目录。走出知识库的直接算不可用。
    std::string resolved;
    if (!resolveRelative(parentDir(doc.path), path, resolved)) return unavailable(reason);

    for (const std::string& dir : attachmentDirectories(state, doc)) {
        if (isUnderDirectory(resolved, dir)) {
            out.kind = render::LinkTarget::Kind::Attachment;
            out.href = "/raw/" + percentEncodePath(resolved) + std::string(suffix);
            return out;
        }
    }

    const auto byPath = state.skeleton->byPath.find(resolved);
    if (byPath != state.skeleton->byPath.end()) return document(byPath->second);

    return unavailable(reason);
}

LinkGraph linkGraphOf(const LibraryState& state, const std::string& typeName) {
    LinkGraph out;
    out.outgoing.resize(state.docs.size());
    out.incoming.resize(state.docs.size());
    out.missing.resize(state.docs.size());
    for (std::size_t i = 0; i < state.docs.size(); ++i) {
        const DocumentData& doc = *state.docs[i];
        if (!typeName.empty() && doc.typeName != typeName) continue;
        if (doc.bodyLinks->empty()) continue;
        for (const std::string& target : *doc.bodyLinks) {
            const LinkResolution found = resolveLink(state, doc, target);
            if (found.kind == render::LinkTarget::Kind::Document) {
                if (found.pureAnchor) continue;
                std::vector<std::size_t>& targets = out.outgoing[i];
                if (std::find(targets.begin(), targets.end(), found.doc) != targets.end()) continue;
                targets.push_back(found.doc);
                out.incoming[found.doc].push_back(i);
            } else if (found.kind == render::LinkTarget::Kind::Unavailable) {
                out.missing[i].push_back(LinkGraph::Missing{target, found.reason});
            }
        }
    }
    return out;
}

std::shared_ptr<const LinkGraph> LinkGraphCache::get(const std::shared_ptr<const LibraryState>& state) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    // 没有代号的快照每次都重建：说不出它的链接和上一份是不是一样的，宁可贵一点也不给错的图。
    const std::shared_ptr<const void> stamp = state->linksStamp;
    if (!stamp || cachedFor_.lock() != stamp || graph_ == nullptr) {
        graph_ = std::make_shared<const LinkGraph>(linkGraphOf(*state));
        cachedFor_ = stamp;
        ++builds_;
    }
    return graph_;
}

std::size_t LinkGraphCache::builds() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return builds_;
}

}  // namespace tickink
