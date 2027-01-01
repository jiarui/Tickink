#include "tickink/library/library.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <optional>
#include <string>
#include <unordered_set>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "tickink/frontmatter/rewrite.hpp"
#include "tickink/library/collection.hpp"
#include "tickink/library/convert.hpp"
#include "tickink/library/links.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/tombstone.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"
#include "tickink/render/render.hpp"

namespace tickink {

namespace {

constexpr auto kBackupWindow = std::chrono::minutes(10);
constexpr std::size_t kMaxBackups = 20;
constexpr int kCreateAttempts = 5;

std::string parentOf(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

// UTC 的 YYYY-MM-DDTHH:MM:SSZ，托管字段用。
std::string utcNow() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return buffer;
}

// 数一段文本里的 CRLF 和裸 LF，用来判断主导行尾。
void countEol(std::string_view text, std::size_t& crlf, std::size_t& lf) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\n') continue;
        if (i > 0 && text[i - 1] == '\r') {
            ++crlf;
        } else {
            ++lf;
        }
    }
}

// 正文里没有换行时判不出来，看整篇文件：文件是 CRLF 的，正文里新增的换行也用 CRLF。
bool dominantCrlf(std::string_view body, std::string_view whole) {
    std::size_t crlf = 0;
    std::size_t lf = 0;
    countEol(body, crlf, lf);
    if (crlf + lf == 0) countEol(whole, crlf, lf);
    return crlf > lf;
}

// 把行尾统一成 crlf 或 lf。已经是目标形式的换行不动，孤立的 \r 原样保留。
std::string normalizeEol(std::string_view text, bool crlf) {
    std::string out;
    out.reserve(text.size() + text.size() / 32);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;  // CRLF 里的 CR
        if (text[i] == '\n' && crlf) out.push_back('\r');
        out.push_back(text[i]);
    }
    return out;
}

// 十进制字符串比较：先比位数，再逐位比。不转整数，序号再长也不会溢出。
int compareDecimal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    if (a == b) return 0;
    return a < b ? -1 : 1;
}

std::string incrementDecimal(std::string digits) {
    if (digits.empty()) return "1";
    int carry = 1;
    for (std::size_t i = digits.size(); i > 0 && carry != 0; --i) {
        const int value = (digits[i - 1] - '0') + carry;
        digits[i - 1] = static_cast<char>('0' + value % 10);
        carry = value / 10;
    }
    if (carry != 0) digits.insert(digits.begin(), '1');
    return digits;
}

// 只折 ASCII 的大小写。非 ASCII 字母在各平台上等不等价没有定论，按原样比。
std::string asciiLower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// 按文件夹拼出来的前缀部分的上限。文件夹一层层接下去没有尽头，编号要进文件名和子项文件夹的名字。
constexpr std::size_t kMaxFolderPrefix = 88;

// 进了编号的文件夹只能叫普通的名字：1 到 32 个大写字母或数字，不带连字符。带连字符的名字留给子项文件夹。
bool isPlainFolderName(std::string_view name) {
    const auto allowed = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    return !name.empty() && name.size() <= kMaxIdPrefixLength && std::all_of(name.begin(), name.end(), allowed);
}

// 新文档编号的前缀部分。编号不带文件夹的集合就是 idPrefix。带文件夹的集合把各级文件夹接在 idPrefix 后面，
// 序号按拼出来的前缀各自往下数。路径里最后一段本身是一个完整编号时（子项文件夹，名字就是上级的编号），
// 从它接下去：上级的编号里已经带着集合的前缀，子项的编号就成了“上级的编号加一级序号”。
std::string idPrefixFor(const CollectionDef& collection, std::string_view folder) {
    std::string prefix = collection.idPrefix;
    if (!collection.idFromFolder || folder.empty()) return prefix;

    std::vector<std::string_view> segments;
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = folder.find('/', start);
        segments.push_back(folder.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start));
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }

    std::size_t plain = 0;
    for (std::size_t i = segments.size(); i > 0; --i) {
        const std::optional<DocNumber> number = parseDocNumber(segments[i - 1]);
        if (number && collection.ownsPrefix(number->prefix) &&
            number->digits.size() >= static_cast<std::size_t>(collection.idWidth)) {
            prefix.assign(segments[i - 1]);
            plain = i;
            break;
        }
    }
    for (std::size_t i = plain; i < segments.size(); ++i) {
        if (!isPlainFolderName(segments[i])) {
            throwError(errors::kPathInvalid,
                       "the folder name becomes part of the document number, so it may only use uppercase letters and digits",
                       {{"folder", std::string(folder)}});
        }
        prefix += '-';
        prefix += segments[i];
    }
    if (prefix.size() > kMaxFolderPrefix) {
        throwError(errors::kPathInvalid, "the document number would be too long: the folders are nested too deeply",
                   {{"folder", std::string(folder)}});
    }
    return prefix;
}

// 这个前缀下所有指向编号的引用：frontmatter 的 ref/refs 和正文里的“编号.md”链接。
// 指向不存在编号的也收进来：悬空的引用把那个号钉住，新文档不准拿走它，这样旧引用永远不会悄悄改指。
std::unordered_set<std::string> pinnedIdentityKeys(const LibraryState& state, std::string_view prefix) {
    std::unordered_set<std::string> out;
    const auto pin = [&](std::string_view token) {
        const std::optional<DocNumber> number = parseDocNumber(token);
        if (!number || number->prefix != prefix) return;
        out.insert(numberKey(*number));
    };
    for (const auto& doc : state.docs) {
        const TypeDef* type = state.skeleton->type(doc->typeName);
        if (type != nullptr) {
            for (const FieldDef& field : type->fields) {
                if (field.type != FieldType::Ref && field.type != FieldType::Refs) continue;
                const frontmatter::KeyBlock* block = doc->find(field.name);
                if (block == nullptr || block->value.isNullish()) continue;
                if (block->value.isScalar()) {
                    pin(block->value.text);
                } else if (const auto list = block->value.stringList()) {
                    for (const std::string& token : *list) pin(token);
                }
            }
        }
        // 正文里的“编号.md”链接也占号。按解析链接的同一处认定：代码段里的不算链接，引用式链接里的才算。
        for (const std::string& target : *doc->bodyLinks) {
            if (const std::optional<std::string> number = linkedDocumentNumber(target)) pin(*number);
        }
    }
    return out;
}

// 这个前缀下的下一个编号。地板取真正存在或发出过的号（活文档、子项文件夹、墓碑）的最大值再加一，
// 然后逐号跳过被悬空引用钉住的号。悬空引用不抬地板：一个手滑写的 T-9999 不能把下一号顶成 T-10000。
// 名字是本集合编号的文件夹也算占着号：一篇文档的子项放在和它同名的文件夹里，文档删掉之后这一号
// 不能再分给别人，否则新文档会认领旧文件夹里的子项。文件夹树只列有文档的文件夹，空的不算。
std::string nextNumber(const LibraryState& state, const CollectionDef& collection, std::string_view prefix) {
    std::string largest;
    const auto take = [&](std::string_view name) {
        const std::optional<DocNumber> number = parseDocNumber(name);
        if (!number || number->prefix != prefix) return;
        const std::string normalized = significantDigits(*number);
        if (largest.empty() || compareDecimal(normalized, largest) > 0) largest = normalized;
    };
    for (const auto& doc : state.docs) {
        if (doc->collection != collection.name) continue;
        if (const std::optional<std::string_view> stem = documentStem(doc->path)) take(*stem);
    }
    const auto takeFolders = [&](const auto& self, const std::vector<FolderInfo>& folders) -> void {
        for (const FolderInfo& folder : folders) {
            const std::size_t slash = folder.path.rfind('/');
            take(slash == std::string::npos ? std::string_view(folder.path)
                                            : std::string_view(folder.path).substr(slash + 1));
            self(self, folder.children);
        }
    };
    takeFolders(takeFolders, collection.folders);
    for (const auto& [key, hash] : state.skeleton->tombstones) {
        (void)hash;
        const std::size_t hashAt = key.rfind('#');
        if (hashAt == std::string::npos || key.substr(0, hashAt) != prefix) continue;
        const std::string digits = key.substr(hashAt + 1);
        if (largest.empty() || compareDecimal(digits, largest) > 0) largest = digits;
    }
    const std::unordered_set<std::string> pinned = pinnedIdentityKeys(state, prefix);
    std::string next = incrementDecimal(largest);
    for (;;) {
        const std::string key = std::string(prefix) + "#" + significantDigits(DocNumber{std::string(prefix), next});
        if (!pinned.contains(key)) break;
        next = incrementDecimal(next);
    }
    const std::size_t width = (std::max)(static_cast<std::size_t>(collection.idWidth), next.size());
    if (next.size() < width) next.insert(0, width - next.size(), '0');
    return std::string(prefix) + "-" + next;
}

ConfigValue textValue(std::string text) {
    return ConfigValue::makeScalar(std::move(text), ScalarStyle::Plain, -1);
}

const FieldValue* findValue(const std::vector<std::pair<std::string, std::optional<FieldValue>>>& fields,
                            std::string_view name) {
    for (const auto& entry : fields) {
        if (entry.first == name) return entry.second ? &*entry.second : nullptr;
    }
    return nullptr;
}

// 新建文档的全文：type 第一，其余按类型里的声明顺序，最后是 tags。
std::string composeNewDocument(const CollectionDef& collection, const TypeDef& type,
                               const std::vector<std::pair<std::string, std::optional<FieldValue>>>& fields,
                               const std::string& now, const std::optional<std::string>& body) {
    std::string out = "---\n";
    out += "type: ";
    out += frontmatter::encodeScalar(collection.typeName);
    out.push_back('\n');

    for (const FieldDef& field : type.fields) {
        ConfigValue value;
        bool has = false;
        if (field.managed != Managed::None) {
            value = textValue(now);
            has = true;
        } else if (const FieldValue* provided = findValue(fields, field.name)) {
            value = configValueOf(*provided);
            has = true;
        } else if (field.default_) {
            value = configValueOf(*field.default_);
            has = true;
        }
        if (!has) continue;
        out += field.name;
        out += ": ";
        out += frontmatter::encodeValue(value);
        out.push_back('\n');
    }

    // tags 是系统键，类型通常不声明它。
    if (type.field("tags") == nullptr) {
        if (const FieldValue* tags = findValue(fields, "tags")) {
            out += "tags: ";
            out += frontmatter::encodeValue(configValueOf(*tags));
            out.push_back('\n');
        }
    }

    out += "---\n";
    // 正文给了就整篇用它：新文件一律 LF，浏览器却可能送来 CRLF。没给才用类型的模板。
    if (body) out += normalizeEol(*body, false);
    else if (type.bodyTemplate) out += *type.bodyTemplate;
    return out;
}

// 一个错误在比较时的身份：码加字段（或键、取值）。行号不算，改一行不该让错误“变成新的”。
std::string errorKey(const Issue& issue) {
    std::string key = issue.code;
    for (const Issue::Param& param : issue.params) {
        if (param.first != "field" && param.first != "key" && param.first != "value") continue;
        key.push_back('\x1f');
        key += param.first;
        key.push_back('=');
        key += param.second;
    }
    return key;
}

std::vector<std::string> errorKeys(const std::vector<Issue>& issues) {
    std::vector<std::string> out;
    for (const Issue& issue : issues) {
        if (issue.isError()) out.push_back(errorKey(issue));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string fieldOf(const Issue& issue) {
    for (const Issue::Param& param : issue.params) {
        if (param.first == "field") return param.second;
    }
    return std::string();
}

std::vector<Issue> errorsOf(const std::vector<Issue>& issues) {
    std::vector<Issue> out;
    for (const Issue& issue : issues) {
        if (issue.isError()) out.push_back(issue);
    }
    return out;
}

// 文件此刻的 rev 和期望的不一样时返回它，一样返回空。读不出来按文档不存在报，和保存开头那次核对一样。
// 落盘之前用它再核对一次：读出来、核对、改写、校验、留副本都要时间，外部程序可能就在这段时间里写了它。
std::optional<std::string> changedOnDisk(const std::filesystem::path& file, const std::string& rev, const DocId& id) {
    std::string text;
    if (std::error_code ec = platform::readFile(file, text); ec) {
        throwError(errors::kDocNotFound, "cannot read document: " + errorText(ec), {{"id", id}});
    }
    const std::string current = revToString(hashContent(text));
    return current == rev ? std::nullopt : std::optional<std::string>(current);
}

// 候选全文解析并校验。结构坏掉说明引擎自己写出了读不回来的东西，是内部错误。
std::shared_ptr<DocumentData> checkCandidate(const std::string& text, const std::string& path,
                                             const CollectionDef& collection, const TypeDef* type,
                                             const LibraryState& state) {
    auto doc = std::make_shared<DocumentData>();
    doc->path = path;
    doc->collection = collection.name;
    doc->frontmatter = std::make_shared<const frontmatter::Parsed>(frontmatter::parseFrontmatter(text, path));
    if (!doc->frontmatter->split.ok || doc->frontmatter->broken()) {
        throwError(errors::kInternal, "the engine produced a frontmatter it cannot read back: " + path);
    }
    validateDocument(*doc, collection, type, *state.skeleton);
    return doc;
}

}  // namespace

Library::DocumentContent Library::create(
    const std::string& collectionName, const std::string& folder,
    const std::vector<std::pair<std::string, std::optional<FieldValue>>>& fields,
    const std::optional<std::string>& body) {
    if (body && !isValidUtf8(*body)) {
        throwError(errors::kEncodingError, "the body is not valid UTF-8");
    }

    std::lock_guard<std::mutex> writeLock(writeMutex_);

    for (int attempt = 0; attempt < kCreateAttempts; ++attempt) {
        // 每轮都重扫：别的进程可能刚刚建出了同名文件。
        const std::shared_ptr<const LibraryState> state = fresh(true);
        const CollectionDef* collection = state->collection(collectionName);
        if (collection == nullptr) {
            throwError(errors::kCollectionNotFound, "collection does not exist: " + collectionName,
                       {{"collection", collectionName}});
        }
        if (collection->configError) {
            throwError(errors::kConfigInvalid, "the collection has configuration errors, it is read-only",
                       {{"collection", collectionName}});
        }
        const TypeDef* type = state->type(collection->typeName);
        if (type == nullptr || !type->valid()) {
            throwError(errors::kConfigInvalid, "the collection's type is missing or invalid",
                       {{"collection", collectionName}, {"type", collection->typeName}});
        }

        const std::string dir = resolveFolder(*collection, folder);
        for (const std::string& attachments : allAttachmentDirectories(*state)) {
            if (isUnderDirectory(dir, attachments)) {
                throwError(errors::kPathInvalid, "documents cannot be created in an attachment directory",
                           {{"folder", folder}});
            }
        }

        for (const auto& entry : fields) {
            if (entry.first == "type") {
                throwError(errors::kBadRequest, "cannot set 'type' when creating a document",
                           {{"field", entry.first}});
            }
            if (!entry.second || entry.second->isNull()) {
                throwError(errors::kBadRequest, "a field cannot be null when creating a document",
                           {{"field", entry.first}});
            }
            if (entry.first == "tags" || type->field(entry.first) != nullptr) continue;
            throwError(errors::kBadRequest, "unknown field: " + entry.first, {{"field", entry.first}});
        }

        // 编号的前缀按目标文件夹算：编号带文件夹的集合，前缀里接着各级文件夹，子项从上级的编号往下接。
        const std::string relative =
            dir.size() > collection->name.size() + 1 ? dir.substr(collection->name.size() + 1) : std::string();
        const std::string number = nextNumber(*state, *collection, idPrefixFor(*collection, relative));
        const std::string path = dir + "/" + number + ".md";
        const std::string text = composeNewDocument(*collection, *type, fields, utcNow(), body);

        const std::shared_ptr<DocumentData> candidate = checkCandidate(text, path, *collection, type, *state);
        if (!errorKeys(candidate->issues).empty()) {
            throwError(errors::kDocInvalid, "the new document would not be valid", {}, errorsOf(candidate->issues));
        }

        if (std::error_code ec = platform::createNewFile(absolutePath(path), text); ec) {
            if (platform::isFileExistsError(ec)) {
                // 外部刚建出了这个编号：作废缓存，下一轮重新分配。
                forget(path);
                continue;
            }
            throwError(errors::kWriteFailed, "cannot create the document: " + errorText(ec), {{"path", path}});
        }

        const std::shared_ptr<const LibraryState> after = fresh(true);
        const auto found = after->skeleton->byPath.find(path);
        if (found == after->skeleton->byPath.end()) {
            throwError(errors::kInternal, "the new document did not appear: " + path);
        }
        return readDocument(after->docs[found->second]->id, false);
    }

    throwError(errors::kInternal, "cannot allocate a free document number after " + std::to_string(kCreateAttempts) +
                                      " attempts");
}

std::string Library::resolveFolder(const CollectionDef& collection, const std::string& folder,
                                   const std::string& reported) const {
    if (folder.empty()) return collection.name;
    const std::string shown = reported.empty() ? folder : reported;
    const std::optional<std::string> relative = normalizeConfigPath(folder);
    if (!relative || relative->empty()) {
        throwError(errors::kPathInvalid, "invalid folder", {{"folder", shown}});
    }
    const std::string target = collection.name + "/" + *relative;
    std::error_code ec;
    if (!std::filesystem::is_directory(absolutePath(target), ec) || ec) {
        throwError(errors::kPathInvalid, "the folder does not exist", {{"folder", shown}});
    }

    // 沿途任何一级子目录本身是集合，都不行：编号按外层集合分配，文件却会落进里层集合的地盘。
    std::string prefix = collection.name;
    std::size_t start = 0;
    while (start < relative->size()) {
        const std::size_t slash = relative->find('/', start);
        prefix.push_back('/');
        prefix.append(*relative, start, slash == std::string::npos ? std::string::npos : slash - start);
        std::error_code existsEc;
        if (std::filesystem::exists(absolutePath(prefix) / "collection.yaml", existsEc) && !existsEc) {
            throwError(errors::kPathInvalid, "the folder is inside another collection", {{"folder", shown}});
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }

    // 目录联接和符号链接可能把目标指到集合外面：按真实路径再确认一次。
    const std::filesystem::path realTarget = platform::canonicalPath(absolutePath(target), ec);
    if (ec) throwError(errors::kPathInvalid, "the folder does not exist", {{"folder", shown}});
    const std::filesystem::path realCollection = platform::canonicalPath(absolutePath(collection.name), ec);
    if (ec) {
        throwError(errors::kPathInvalid, "the collection directory is not accessible",
                   {{"collection", collection.name}});
    }
    const std::filesystem::path inside = realTarget.lexically_relative(realCollection);
    if (inside.empty() || *inside.begin() == "..") {
        throwError(errors::kPathInvalid, "the folder resolves outside the collection", {{"folder", shown}});
    }
    return target;
}

std::string Library::ensureFolder(const LibraryState& state, const CollectionDef& collection,
                                  const std::string& folder) {
    // 逐段过一遍：越出集合、不可移植的名字（Windows 不认的字符、设备名、结尾的点）在这里就拒掉。
    const std::optional<std::string> relative = normalizeConfigPath(folder);
    if (!relative || relative->empty()) {
        throwError(errors::kPathInvalid, "invalid folder", {{"folder", folder}});
    }
    // 点开头的目录扫描时跳过：建得出来，放进去的文档却从库里消失。
    for (std::size_t start = 0; start < relative->size();) {
        const std::size_t slash = relative->find('/', start);
        if ((*relative)[start] == '.') {
            throwError(errors::kPathInvalid, "folders starting with a dot are skipped by the scan", {{"folder", folder}});
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    const std::size_t slash = relative->rfind('/');
    const std::string name = slash == std::string::npos ? *relative : relative->substr(slash + 1);
    const std::string parent = resolveFolder(
        collection, slash == std::string::npos ? std::string() : relative->substr(0, slash), folder);
    const std::string target = parent + "/" + name;
    for (const std::string& attachments : allAttachmentDirectories(state)) {
        if (isUnderDirectory(target, attachments)) {
            throwError(errors::kPathInvalid, "folders cannot be created in an attachment directory",
                       {{"folder", folder}});
        }
    }

    // 父目录里挨个看一遍，不靠文件系统：Windows 上只差大小写的名字是同一个目录，Linux 上却能并存，
    // 这样的库挪到 Windows 就乱套。目标已经在而且是目录，按成功返回：调用方不必先查再建，
    // 也不怕手里的文件夹树是两秒前的旧数据。
    std::error_code ec;
    bool present = false;
    for (std::filesystem::directory_iterator it(absolutePath(parent), ec), end; !ec && it != end; it.increment(ec)) {
        const std::optional<std::string> existing = platform::tryPathToUtf8(it->path().filename());
        if (!existing || asciiLower(*existing) != asciiLower(name)) continue;
        if (*existing != name || !it->is_directory(ec) || ec) {
            throwError(errors::kPathInvalid, "a file or folder of this name already exists, perhaps in another case",
                       {{"folder", folder}});
        }
        present = true;
    }
    if (ec) throwError(errors::kWriteFailed, "cannot read the folder: " + errorText(ec), {{"path", parent}});
    // 目标已经在而且自己带着 collection.yaml：它是另一个集合，文档放进去会按那边的编号规则判错。
    std::error_code nestedEc;
    if (present && std::filesystem::exists(absolutePath(target) / "collection.yaml", nestedEc) && !nestedEc) {
        throwError(errors::kPathInvalid, "the folder is another collection", {{"folder", folder}});
    }
    if (!present && !std::filesystem::create_directory(absolutePath(target), ec)) {
        // 返回 false 而没有错误码，是别的进程刚刚建出了同一个目录：也算建成了。
        if (ec) throwError(errors::kWriteFailed, "cannot create the folder: " + errorText(ec), {{"path", target}});
    }
    return *relative;
}

std::string Library::createFolder(const std::string& collectionName, const std::string& folder) {
    std::lock_guard<std::mutex> writeLock(writeMutex_);
    // 先重扫：集合的配置和目录都以磁盘上的现状为准。
    const std::shared_ptr<const LibraryState> state = fresh(true);
    const CollectionDef* collection = state->collection(collectionName);
    if (collection == nullptr) {
        throwError(errors::kCollectionNotFound, "collection does not exist: " + collectionName,
                   {{"collection", collectionName}});
    }
    if (collection->configError) {
        throwError(errors::kConfigInvalid, "the collection has configuration errors, it is read-only",
                   {{"collection", collectionName}});
    }
    return ensureFolder(*state, *collection, folder);
}

namespace {

// 新建集合写出的 collection.yaml。键的顺序固定：库管的几项在前，呈现管的 views 在最后。
// 库管的几项逐行手写：idWidth 要写成一个不加引号的整数，encodeScalar 会把长得像数字的文字加上引号。
std::string composeCollectionYaml(const Library::NewCollection& spec) {
    std::string out;
    out += "type: ";
    out += frontmatter::encodeScalar(spec.typeName);
    out += "\nidPrefix: ";
    out += frontmatter::encodeScalar(spec.idPrefix);
    // 编号格式照实写出来，读的人一眼看得出编号长什么样。
    out += "\nidFormat: ";
    out += frontmatter::encodeScalar(spec.idFromFolder ? std::string(kIdFormatFolder) : std::string(kIdFormatPlain));
    out.push_back('\n');
    // 位数是默认的 4 时不写。
    if (spec.idWidth != kDefaultIdWidth) {
        out += "idWidth: ";
        out += std::to_string(spec.idWidth);
        out.push_back('\n');
    }
    if (!spec.defaultView.empty()) {
        out += "defaultView: ";
        out += frontmatter::encodeScalar(spec.defaultView);
        out.push_back('\n');
    }
    // views 是映射的列表时逐项展开，别的形状（空列表、标量的列表）写在行内。
    const ConfigValue views = configValueOf(spec.views);
    const bool records = !views.sequence.empty() &&
                         std::all_of(views.sequence.begin(), views.sequence.end(),
                                     [](const ConfigValue& item) { return item.isMapping(); });
    if (records) {
        out += "views:\n";
        out += frontmatter::encodeBlock(views, 2);
    } else {
        out += "views: ";
        out += frontmatter::encodeValue(views);
        out.push_back('\n');
    }
    return out;
}

// 这个前缀能不能给新集合用：和现有的相同不行；新集合的编号带文件夹时，它的前缀底下不能挂着别的前缀，
// 它自己的前缀落在别人底下也不行。两种情况两边都会建出同一个编号。
bool prefixTaken(std::string_view existing, bool existingFromFolder, std::string_view prefix, bool fromFolder) {
    if (existing.empty()) return false;
    if (existing == prefix) return true;
    const auto under = [](std::string_view upper, std::string_view lower) {
        return lower.size() > upper.size() && lower.starts_with(upper) && lower[upper.size()] == '-';
    };
    return (fromFolder && under(prefix, existing)) || (existingFromFolder && under(existing, prefix));
}

bool prefixTaken(const CollectionDef& other, std::string_view prefix, bool fromFolder) {
    return prefixTaken(other.idPrefix, other.idFromFolder, prefix, fromFolder);
}

}  // namespace

std::string Library::createCollection(const NewCollection& spec) {
    std::lock_guard<std::mutex> writeLock(writeMutex_);
    // 以磁盘上的现状为准：别的工具可能刚刚建出了同名的东西。
    const std::shared_ptr<const LibraryState> state = fresh(true);

    // 名字是知识库根下一层的文件夹：一个可移植的名字，不带路径，也不抢占引擎自己用的目录。
    const std::optional<std::string> name = normalizeConfigPath(spec.name);
    if (!name || name->empty() || name->find('/') != std::string::npos || name->front() == '.' ||
        asciiLower(*name) == "types" || asciiLower(*name) == "files" || asciiLower(*name) == "tombstones") {
        throwError(errors::kBadRequest, "the collection name must be one folder name under the library root",
                   {{"name", spec.name}});
    }
    // 已经有同名的文件或文件夹就不建。Windows 上只差大小写的名字是同一个，按不分大小写比。
    bool taken = false;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec)) {
        const std::optional<std::string> existing = platform::tryPathToUtf8(it->path().filename());
        if (existing && asciiLower(*existing) == asciiLower(*name)) taken = true;
    }
    if (ec) throwError(errors::kWriteFailed, "cannot read the library root: " + errorText(ec));
    if (taken) throwError(errors::kBadRequest, "a file or folder of this name already exists", {{"name", *name}});

    const TypeDef* type = state->type(spec.typeName);
    if (type == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + spec.typeName, {{"type", spec.typeName}});
    }
    if (!type->valid()) {
        throwError(errors::kConfigInvalid, "the type has errors", {{"type", spec.typeName}, {"typeFile", type->file}});
    }
    if (!isIdPrefix(spec.idPrefix)) {
        throwError(errors::kBadRequest, "'idPrefix' is not a valid prefix", {{"prefix", spec.idPrefix}});
    }
    if (!isIdWidth(spec.idWidth)) {
        throwError(errors::kBadRequest, "'idWidth' must be an integer from 1 to " + std::to_string(kMaxIdWidth),
                   {{"width", std::to_string(spec.idWidth)}});
    }
    if (spec.views.kind != FieldValue::Kind::Sequence || spec.views.sequence.empty()) {
        throwError(errors::kBadRequest, "'views' must be a non-empty list", {{"param", "views"}});
    }
    for (const auto& entry : state->skeleton->collections) {
        if (prefixTaken(entry.second, spec.idPrefix, spec.idFromFolder)) {
            throwError(errors::kCollectionPrefixTaken,
                       "the id prefix is already used by collection '" + entry.second.name + "'",
                       {{"prefix", spec.idPrefix}, {"collection", entry.second.name}});
        }
    }
    for (const auto& [used, usedFromFolder] : state->skeleton->reservedPrefixes) {
        if (prefixTaken(used, usedFromFolder, spec.idPrefix, spec.idFromFolder)) {
            throwError(errors::kCollectionPrefixTaken,
                       "the id prefix was used before and cannot be reused",
                       {{"prefix", spec.idPrefix}, {"collection", "tombstones"}});
        }
    }

    const std::string file = *name + "/collection.yaml";
    const std::string text = composeCollectionYaml(spec);
    // 写出来的东西先自己读一遍：库管的键不能有问题，views 要原样读得回来。
    const CollectionConfig written = loadCollection(text, file);
    const ConfigValue* views = written.views.isSequence() || written.views.isMapping() ? &written.views : nullptr;
    const ConfigValue expectedViews = configValueOf(spec.views);
    if (!written.issues.empty() || views == nullptr || !frontmatter::sameValue(*views, expectedViews)) {
        throwError(errors::kInternal, "the engine wrote a collection.yaml it cannot read back: " + file);
    }

    if (!std::filesystem::create_directory(absolutePath(*name), ec) || ec) {
        throwError(errors::kWriteFailed, "cannot create the collection folder: " + errorText(ec), {{"path", *name}});
    }
    if (std::error_code writeEc = platform::createNewFile(absolutePath(file), text); writeEc) {
        // 没写成就不留一个空文件夹。它刚建出来，里面什么都没有，remove 删得掉。
        std::error_code removeEc;
        std::filesystem::remove(absolutePath(*name), removeEc);
        throwError(errors::kWriteFailed, "cannot write the collection file: " + errorText(writeEc), {{"path", file}});
    }
    // 前缀保留标记：删掉整个集合并清空墓碑之后，这个前缀也不能再发给另一个集合。
    std::error_code dirEc;
    std::filesystem::create_directories(absolutePath(std::string(kTombstonePrefixesDir)), dirEc);
    const std::string marker = prefixMarkerFile(spec.idPrefix);
    if (std::error_code markerEc = platform::writeFileAtomic(absolutePath(marker), prefixMarkerContent(spec.idFromFolder));
        dirEc || markerEc) {
        // 标记写不进就当作没建过：留一个没有保留记录的集合并不能守住前缀。
        std::error_code cleanup;
        std::filesystem::remove(absolutePath(file), cleanup);
        std::filesystem::remove(absolutePath(*name), cleanup);
        throwError(errors::kWriteFailed, "cannot reserve the id prefix: " + errorText(dirEc ? dirEc : markerEc),
                   {{"path", marker}});
    }
    // 紧跟着的请求多半就是打开这个集合：现在重扫一次，不等下一个请求。
    fresh(true);
    return *name;
}

Library::DocumentContent Library::patch(const DocId& id, const DocEdit& edit, const std::string& rev) {
    if (!edit.body && !edit.hasFields) {
        throwError(errors::kBadRequest, "a patch needs 'body' or 'fields'");
    }
    if (edit.body && !isValidUtf8(*edit.body)) {
        throwError(errors::kEncodingError, "the body is not valid UTF-8");
    }

    std::lock_guard<std::mutex> writeLock(writeMutex_);

    // 快照按节流取，最多是两秒前的：外部刚建出来或者挪过来的文档可能还不在里面，找不到再强制重扫。
    // rev 是和磁盘上刚读到的内容比的，不靠重扫来保证。
    std::shared_ptr<const LibraryState> state = fresh(false);
    if (!state->skeleton->byId.contains(id)) state = fresh(true);
    const auto found = state->skeleton->byId.find(id);
    if (found == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const std::shared_ptr<const DocumentData> doc = state->docs[found->second];
    const CollectionDef* collection = state->collection(doc->collection);
    if (collection == nullptr) throwError(errors::kInternal, "the document's collection is gone: " + id);
    if (collection->configError) {
        throwError(errors::kConfigInvalid, "the collection has configuration errors, it is read-only",
                   {{"collection", collection->name}});
    }
    const TypeDef* type = state->type(collection->typeName);
    if (type == nullptr) {
        throwError(errors::kConfigInvalid, "the collection's type is missing", {{"type", collection->typeName}});
    }

    // 改写基于磁盘上刚读到的内容，不基于内存里的缓存。
    std::string text;
    if (std::error_code ec = platform::readFile(absolutePath(doc->path), text); ec) {
        throwError(errors::kDocNotFound, "cannot read document: " + errorText(ec), {{"id", id}});
    }
    const std::string currentRev = revToString(hashContent(text));
    if (currentRev != rev) {
        throwError(errors::kRevConflict, "the document changed on disk", {{"id", id}, {"rev", currentRev}});
    }

    const frontmatter::Parsed parsed = frontmatter::parseFrontmatter(text, doc->path);
    // 只读判断和扫描共用 editabilityOf：集合配置错误上面已经挡掉，这里只认结构损坏和 type 不一致。
    if (editabilityOf(parsed, *collection) != DocEditability::Editable) {
        throwError(errors::kDocNotEditable, "this document cannot be edited in the app", {{"id", id}});
    }

    std::vector<frontmatter::Change> changes;
    std::vector<std::string> changedKeys;
    for (const auto& entry : edit.fields) {
        if (entry.first == "type") {
            throwError(errors::kBadRequest, "'type' cannot be changed", {{"field", entry.first}});
        }
        if (entry.first != "tags") {
            const FieldDef* field = type->field(entry.first);
            if (field == nullptr) {
                throwError(errors::kBadRequest, "unknown field: " + entry.first, {{"field", entry.first}});
            }
            // 托管字段由引擎接管：请求里给了也不改它的值。
            if (field->managed != Managed::None) continue;
        }
        if (std::find(changedKeys.begin(), changedKeys.end(), entry.first) != changedKeys.end()) continue;
        std::optional<ConfigValue> value;
        if (entry.second) value = configValueOf(*entry.second);
        changes.push_back(frontmatter::Change{entry.first, std::move(value)});
        changedKeys.push_back(entry.first);
    }

    const std::string_view oldBody(text.data() + parsed.split.bodyStart, text.size() - parsed.split.bodyStart);
    // 正文按这个文件的主导行尾写：浏览器把 textarea 的行尾统一成 LF，CRLF 文件不回写的话，
    // 界面上改一个字就是整篇 diff。归一要在“正文有没有变”的比较之前做，否则每次都认为变了。
    // 内容没变（比的是归一后的形式）就按原字节写回：混合行尾的正文只改字段的保存不动它。
    std::optional<std::string> body;
    if (edit.body) {
        if (normalizeEol(*edit.body, false) == normalizeEol(oldBody, false)) {
            body = std::string(oldBody);
        } else {
            body = normalizeEol(*edit.body, dominantCrlf(oldBody, text));
        }
    }
    const bool bodyChanged = body && *body != oldBody;

    std::string base = text;
    if (body) {
        base.assign(text, 0, parsed.split.bodyStart);
        base.append(*body);
    }

    // 先按请求里的字段试改一次：什么都没变就不写盘，也不动 updated。
    const frontmatter::Edited preview = frontmatter::rewrite(base, parsed, changes);
    if (!preview.changed && !bodyChanged) return readDocument(id, false);

    const std::string now = utcNow();
    for (const FieldDef& field : type->fields) {
        if (field.managed == Managed::Created && parsed.find(field.name) == nullptr) {
            changes.push_back(frontmatter::Change{field.name, textValue(now)});
        }
    }
    for (const FieldDef& field : type->fields) {
        if (field.managed == Managed::Updated) changes.push_back(frontmatter::Change{field.name, textValue(now)});
    }

    const frontmatter::Edited edited = frontmatter::rewrite(base, parsed, changes);
    const std::shared_ptr<DocumentData> candidate = checkCandidate(edited.text, doc->path, *collection, type, *state);

    // 原文档按同一套规则校验一次，用来比较“有没有改出新错误”。
    auto original = std::make_shared<DocumentData>();
    original->path = doc->path;
    original->collection = doc->collection;
    original->frontmatter = std::make_shared<const frontmatter::Parsed>(parsed);
    validateDocument(*original, *collection, type, *state->skeleton);

    const std::vector<std::string> before = errorKeys(original->issues);
    const std::vector<std::string> after = errorKeys(candidate->issues);
    bool dirty = !std::includes(before.begin(), before.end(), after.begin(), after.end());
    for (const Issue& issue : candidate->issues) {
        if (!issue.isError()) continue;
        const std::string field = fieldOf(issue);
        if (!field.empty() && std::find(changedKeys.begin(), changedKeys.end(), field) != changedKeys.end()) {
            dirty = true;
        }
    }
    if (dirty) {
        throwError(errors::kDocInvalid, "the document would not be valid after this change", {},
                   errorsOf(candidate->issues));
    }

    backupBeforeChange(doc->path, text, false);
    // 核对 rev 和落盘不是原子的。留完副本再核对一次，窗口就缩到只剩落盘本身；这期间被外部写过就保留磁盘上的版本。
    // 这次没存成，10 分钟的副本窗口不算用过：用户随后选择覆盖时，磁盘上现在这一版要先留一份。
    if (const std::optional<std::string> current = changedOnDisk(absolutePath(doc->path), rev, id)) {
        lastBackup_.erase(doc->path);
        throwError(errors::kRevConflict, "the document changed on disk", {{"id", id}, {"rev", *current}});
    }
    // 找回原件（内容对得上墓碑）之后第一次在应用里保存：把墓碑撤掉，身份就此恢复永久有效。
    // 不撤的话改完内容哈希就对不上了，下一篇扫描会把它当成同名新建的冲突。
    bool buried = false;
    if (!doc->identity.empty()) {
        if (const auto tomb = state->skeleton->tombstones.find(doc->identity);
            tomb != state->skeleton->tombstones.end() && tomb->second == revToString(hashContent(text))) {
            const std::string tombRel = std::string(kTombstoneDir) + "/" + tombstoneFileName(doc->identity);
            const std::error_code removeEc = platform::removeFile(absolutePath(tombRel));
            if (removeEc && removeEc != std::errc::no_such_file_or_directory) {
                throwError(errors::kWriteFailed, "cannot lift the tombstone: " + errorText(removeEc), {{"id", id}});
            }
            forget(tombRel);
            buried = true;
        }
    }
    if (std::error_code ec = platform::writeFileAtomic(absolutePath(doc->path), edited.text); ec) {
        throwError(errors::kWriteFailed, "cannot write the document: " + errorText(ec), {{"id", id}});
    }

    // 落盘之后不重扫：这一篇已经换进快照，紧跟着的读请求就看得到它，下一次重扫看到的也是文件没变。
    // 返回值用刚校验过的候选；文件名没变，旧文档上那些和文件内容无关的字段可以直接沿用。
    if (buried || !applyWritten(*doc, edited.text, candidate->frontmatter)) {
        forget(doc->path);
        std::lock_guard<std::mutex> lock(mutex_);
        scannedAt_ = std::chrono::steady_clock::time_point{};
    }
    candidate->id = doc->id;
    candidate->identity = doc->identity;
    candidate->number = doc->number;
    candidate->folder = doc->folder;
    candidate->parentNumber = doc->parentNumber;
    candidate->sortKey = doc->sortKey;
    candidate->collection = doc->collection;
    candidate->rev = revToString(hashContent(edited.text));
    if (candidate->frontmatter->split.ok) {
        const CollectionDef* ownCollection = state->collection(doc->collection);
        candidate->bodyLinks = std::make_shared<const std::vector<std::string>>(render::extractMarkdownLinks(
            std::string_view(edited.text).substr(candidate->frontmatter->split.bodyStart),
            ownCollection != nullptr && ownCollection->rawHtml));
    }

    DocumentContent out;
    out.data = summarizeDocument(*candidate, type);
    out.body = body ? *body : std::string(oldBody);
    out.raw = std::move(edited.text);
    return out;
}

void Library::remove(const DocId& id, const std::string& rev) {
    std::lock_guard<std::mutex> writeLock(writeMutex_);

    const std::shared_ptr<const LibraryState> state = fresh(true);
    const auto found = state->skeleton->byId.find(id);
    if (found == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const std::shared_ptr<const DocumentData> doc = state->docs[found->second];

    std::string text;
    if (std::error_code ec = platform::readFile(absolutePath(doc->path), text); ec) {
        throwError(errors::kDocNotFound, "cannot read document: " + errorText(ec), {{"id", id}});
    }
    const std::string currentRev = revToString(hashContent(text));
    if (currentRev != rev) {
        throwError(errors::kRevConflict, "the document changed on disk", {{"id", id}, {"rev", currentRev}});
    }

    backupBeforeChange(doc->path, text, true);
    // 和保存一样：留副本要时间，删除之前再核对一次，这期间被外部改过就先不删。
    if (const std::optional<std::string> current = changedOnDisk(absolutePath(doc->path), rev, id)) {
        throwError(errors::kRevConflict, "the document changed on disk", {{"id", id}, {"rev", *current}});
    }
    // 先写墓碑再删文件：中途崩溃时两个都在盘上，内容哈希对得上按原件复活，重启后的状态一致。
    // 墓碑写不进去就中止删除：没有墓碑的删除会破坏“引擎删除过的号不再重发”的承诺。
    if (!doc->identity.empty()) {
        const std::string fileName = tombstoneFileName(doc->identity);
        std::error_code dirEc;
        std::filesystem::create_directories(absolutePath(std::string(kTombstoneDir)), dirEc);
        const std::string tombPath = std::string(kTombstoneDir) + "/" + fileName;
        if (std::error_code writeEc =
                dirEc ? dirEc : platform::writeFileAtomic(absolutePath(tombPath), tombstoneContent(revToString(hashContent(text))));
            writeEc) {
            throwError(errors::kWriteFailed, "cannot write the tombstone: " + errorText(writeEc), {{"id", id}});
        }
        forget(tombPath);
    }
    const std::error_code ec = platform::removeFile(absolutePath(doc->path));
    if (ec && ec != std::errc::no_such_file_or_directory) {
        throwError(errors::kWriteFailed, "cannot delete the document: " + errorText(ec), {{"id", id}});
    }
    forget(doc->path);
    fresh(true);
}

Library::DocumentContent Library::move(const DocId& id, const std::string& folder, const std::string& rev) {
    std::lock_guard<std::mutex> writeLock(writeMutex_);

    // 先重扫：文档在哪个文件夹、目标文件夹在不在，都以磁盘上的现状为准。
    const std::shared_ptr<const LibraryState> state = fresh(true);
    const auto found = state->skeleton->byId.find(id);
    if (found == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const std::shared_ptr<const DocumentData> doc = state->docs[found->second];
    // 路径型句柄就是文档的路径：挪了句柄就变了，正开着它的界面会对不上。
    if (doc->number.empty()) {
        throwError(errors::kDocNotEditable, "a document without a usable number cannot be moved, its handle is its path",
                   {{"id", id}});
    }
    const CollectionDef* collection = state->collection(doc->collection);
    if (collection == nullptr) throwError(errors::kInternal, "the document's collection is gone: " + id);
    if (collection->configError) {
        throwError(errors::kConfigInvalid, "the collection has configuration errors, it is read-only",
                   {{"collection", collection->name}});
    }
    const TypeDef* type = state->type(collection->typeName);
    if (type == nullptr) {
        throwError(errors::kConfigInvalid, "the collection's type is missing", {{"type", collection->typeName}});
    }

    // 挪动不改内容，rev 照样核：写请求都带读到的 rev，和别的写路径一个规矩。
    std::string text;
    if (std::error_code ec = platform::readFile(absolutePath(doc->path), text); ec) {
        throwError(errors::kDocNotFound, "cannot read document: " + errorText(ec), {{"id", id}});
    }
    const std::string currentRev = revToString(hashContent(text));
    if (currentRev != rev) {
        throwError(errors::kRevConflict, "the document changed on disk", {{"id", id}, {"rev", currentRev}});
    }

    // 目标文件夹相对集合根，空是集合根。父目录必须在，最后一段不在就建一层。
    const std::string target = folder.empty() ? std::string() : ensureFolder(*state, *collection, folder);
    if (target == doc->folder) {
        DocumentContent out;
        out.data = summarizeDocument(*doc, type);
        return out;
    }
    // 子项所在的文件夹就是“所在文件夹加编号”（summarizeDocument 里同一个式子）。放进去等于自己成为自己的上级。
    const std::string own = doc->folder.empty() ? doc->number : doc->folder + "/" + doc->number;
    if (target == own || target.starts_with(own + "/")) {
        throwError(errors::kPathInvalid, "a document cannot be moved into its own sub-folder", {{"id", id}, {"folder", folder}});
    }

    const std::filesystem::path from = absolutePath(doc->path);
    const std::string fileName = doc->path.substr(doc->path.rfind('/') + 1);
    const std::string targetDir = collection->name + (target.empty() ? "" : "/" + target);
    const std::filesystem::path to = absolutePath(targetDir) / platform::utf8ToPath(fileName);
    const std::filesystem::path ownFrom = absolutePath(collection->name + "/" + own);
    const std::filesystem::path ownTo = absolutePath(targetDir) / platform::utf8ToPath(doc->number);
    std::error_code ec;
    // 还没有子项文件夹是常态，不算读不出。
    const bool hasChildren = std::filesystem::is_directory(ownFrom, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        throwError(errors::kWriteFailed, "cannot read the sub-folder: " + errorText(ec), {{"path", own}});
    }

    // 先挪文件再挪子文件夹：文件小、最容易成。子文件夹挪不动（同步软件占着里面的文件）就把文件挪回去，
    // 不留“文档在这里、子项在那里”的两半。
    if (std::error_code moveEc = platform::renameNoReplace(from, to)) {
        throwError(errors::kWriteFailed, "cannot move the document: " + errorText(moveEc), {{"id", id}});
    }
    if (hasChildren) {
        if (std::error_code subEc = platform::renameNoReplace(ownFrom, ownTo)) {
            const std::error_code backEc = platform::renameNoReplace(to, from);
            if (backEc && logger_) {
                logger_("tickink: moved " + doc->path + " but could not move its sub-folder nor move it back: " +
                        errorText(backEc));
            }
            throwError(errors::kWriteFailed,
                       "cannot move the sub-folder: " + errorText(subEc) +
                           (backEc ? "; the document is now at " + platform::pathToUtf8(to) : ""),
                       {{"id", id}});
        }
    }

    // 位置变了，骨架里路径到下标的索引要重建，和删除一样全量重扫。
    forget(doc->path);
    const std::shared_ptr<const LibraryState> moved = fresh(true);
    const auto after = moved->skeleton->byId.find(id);
    if (after != moved->skeleton->byId.end()) {
        DocumentContent out;
        out.data = summarizeDocument(*moved->docs[after->second], type);
        return out;
    }

    // 新快照里找不到它：目标文件夹扫描时不看（上面的校验都该拦住，这里是兜底），挪回去再报错。
    std::error_code backEc;
    if (hasChildren) backEc = platform::renameNoReplace(ownTo, ownFrom);
    if (!backEc) backEc = platform::renameNoReplace(to, from);
    if (backEc && logger_) {
        logger_("tickink: moved " + doc->path + " to a folder the scan skips, and could not move it back: " +
                errorText(backEc));
    }
    fresh(true);
    throwError(errors::kWriteFailed,
               "the target folder is not part of the library" + (backEc ? std::string("; the document is now at ") +
                                                                        platform::pathToUtf8(to)
                                                                    : std::string()),
               {{"id", id}, {"folder", folder}});
}

void Library::backupBeforeChange(const std::string& relPath, std::string_view content, bool deleting) {
    const auto now = std::chrono::steady_clock::now();
    if (!deleting) {
        // 同一篇文档 10 分钟内只留一份覆盖前的副本。删除前的副本每次都留。
        const auto last = lastBackup_.find(relPath);
        if (last != lastBackup_.end() && now - last->second < kBackupWindow) return;
    }

    const std::filesystem::path dir =
        root_ / ".tickink" / "backup" / platform::utf8ToPath(parentOf(relPath));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        if (logger_) logger_("tickink: cannot create the backup directory: " + errorText(ec));
        return;
    }

    const std::string hash = revToString(hashContent(content)).substr(0, 12);
    // 副本的名字按编号起，不带文档原来的扩展名：.MD 的文档也落在 T-0001.<哈希>.md 上，清理时按同一个前缀找。
    const std::string stem(documentStem(relPath).value_or(std::string_view(relPath)));
    const std::filesystem::path target = dir / platform::utf8ToPath(stem + "." + hash + ".md");
    if (!std::filesystem::exists(target, ec)) {
        if (std::error_code write = platform::writeFileAtomic(target, content); write) {
            if (logger_) logger_("tickink: cannot back up " + relPath + ": " + errorText(write));
            return;
        }
    }
    lastBackup_[relPath] = now;
    pruneBackups(relPath);
}

void Library::pruneBackups(const std::string& relPath) {
    const std::filesystem::path dir =
        root_ / ".tickink" / "backup" / platform::utf8ToPath(parentOf(relPath));
    const std::string prefix = std::string(documentStem(relPath).value_or(std::string_view(relPath))) + ".";

    struct Entry {
        std::filesystem::file_time_type time;
        std::filesystem::path path;
    };
    std::vector<Entry> entries;

    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec) return;
    for (const std::filesystem::directory_entry& entry : it) {
        const std::string name = platform::pathToUtf8(entry.path().filename());
        if (name.size() != prefix.size() + 12 + 3) continue;
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        if (name.compare(name.size() - 3, 3, ".md") != 0) continue;
        bool hex = true;
        for (std::size_t i = prefix.size(); i < prefix.size() + 12; ++i) {
            const char c = name[i];
            if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) hex = false;
        }
        if (!hex) continue;
        std::error_code timeEc;
        const std::filesystem::file_time_type time = entry.last_write_time(timeEc);
        if (timeEc) continue;
        entries.push_back(Entry{time, entry.path()});
    }
    if (entries.size() <= kMaxBackups) return;

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.time < b.time; });
    for (std::size_t i = 0; i + kMaxBackups < entries.size(); ++i) {
        std::error_code removeEc;
        std::filesystem::remove(entries[i].path, removeEc);
    }
}

}  // namespace tickink
