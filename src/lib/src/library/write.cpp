#include "tickink/library/library.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "tickink/frontmatter/rewrite.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

namespace tickink {

namespace {

constexpr auto kBackupWindow = std::chrono::minutes(10);
constexpr std::size_t kMaxBackups = 20;
constexpr int kCreateAttempts = 5;

std::string parentOf(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

std::string_view fileNameOf(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// 文件名去掉 .md。调用处已经保证它是文档。
std::string stemOfPath(std::string_view path) {
    std::string_view name = fileNameOf(path);
    if (name.size() > 3 && name.compare(name.size() - 3, 3, ".md") == 0) name.remove_suffix(3);
    return std::string(name);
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

std::string stripLeadingZeros(std::string_view digits) {
    const std::size_t first = digits.find_first_not_of('0');
    return first == std::string_view::npos ? std::string("0") : std::string(digits.substr(first));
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

// 集合里的下一个编号：已有最大序号加一，至少补到四位。
std::string nextNumber(const LibraryState& state, const CollectionDef& collection) {
    std::string largest;
    for (const auto& doc : state.docs) {
        if (doc->collection != collection.name) continue;
        const std::optional<DocNumber> number = parseDocNumber(stemOfPath(doc->path));
        if (!number || number->prefix != collection.idPrefix) continue;
        const std::string normalized = stripLeadingZeros(number->digits);
        if (largest.empty() || compareDecimal(normalized, largest) > 0) largest = normalized;
    }
    const std::size_t width = (std::max)(std::size_t{4}, largest.size());
    std::string next = incrementDecimal(largest);
    if (next.size() < width) next.insert(0, width - next.size(), '0');
    return collection.idPrefix + "-" + next;
}

ConfigValue textValue(std::string text) {
    return ConfigValue::makeScalar(std::move(text), ScalarStyle::Plain, -1);
}

const ConfigValue* findValue(const std::vector<std::pair<std::string, std::optional<ConfigValue>>>& fields,
                             std::string_view name) {
    for (const auto& entry : fields) {
        if (entry.first == name) return entry.second ? &*entry.second : nullptr;
    }
    return nullptr;
}

// 新建文档的全文：type 第一，其余按类型里的声明顺序，最后是 tags。
std::string composeNewDocument(const CollectionDef& collection, const TypeDef& type,
                               const std::vector<std::pair<std::string, std::optional<ConfigValue>>>& fields,
                               const std::string& now) {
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
        } else if (const ConfigValue* provided = findValue(fields, field.name)) {
            value = *provided;
            has = true;
        } else if (field.default_) {
            value = *field.default_;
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
        if (const ConfigValue* tags = findValue(fields, "tags")) {
            out += "tags: ";
            out += frontmatter::encodeValue(*tags);
            out.push_back('\n');
        }
    }

    out += "---\n";
    if (type.bodyTemplate) out += *type.bodyTemplate;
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
    validateDocument(*doc, collection, type, state.skeleton->numberCount);
    return doc;
}

}  // namespace

Library::DocumentContent Library::create(
    const std::string& collectionName, const std::string& folder,
    const std::vector<std::pair<std::string, std::optional<ConfigValue>>>& fields) {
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

        std::string dir = collection->name;
        if (!folder.empty()) {
            const std::optional<std::string> relative = normalizeConfigPath(folder);
            if (!relative || relative->empty()) {
                throwError(errors::kPathInvalid, "invalid folder", {{"folder", folder}});
            }
            const std::string target = collection->name + "/" + *relative;
            std::error_code ec;
            if (!std::filesystem::is_directory(absolutePath(target), ec) || ec) {
                throwError(errors::kPathInvalid, "the folder does not exist", {{"folder", folder}});
            }

            // 沿途任何一级子目录本身是集合，都不行：编号按外层集合分配，文件却会落进里层集合的地盘。
            std::string prefix = collection->name;
            std::size_t start = 0;
            while (start < relative->size()) {
                const std::size_t slash = relative->find('/', start);
                prefix.push_back('/');
                prefix.append(*relative, start, slash == std::string::npos ? std::string::npos : slash - start);
                std::error_code existsEc;
                if (std::filesystem::exists(absolutePath(prefix) / "collection.yaml", existsEc) && !existsEc) {
                    throwError(errors::kPathInvalid, "the folder is inside another collection", {{"folder", folder}});
                }
                if (slash == std::string::npos) break;
                start = slash + 1;
            }

            // 目录联接和符号链接可能把目标指到集合外面：按真实路径再确认一次。
            const std::filesystem::path realTarget = platform::canonicalPath(absolutePath(target), ec);
            if (ec) throwError(errors::kPathInvalid, "the folder does not exist", {{"folder", folder}});
            const std::filesystem::path realCollection = platform::canonicalPath(absolutePath(collection->name), ec);
            if (ec) {
                throwError(errors::kPathInvalid, "the collection directory is not accessible",
                           {{"collection", collection->name}});
            }
            const std::filesystem::path inside = realTarget.lexically_relative(realCollection);
            if (inside.empty() || *inside.begin() == "..") {
                throwError(errors::kPathInvalid, "the folder resolves outside the collection", {{"folder", folder}});
            }
            dir = target;
        }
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
            if (!entry.second || entry.second->isNullish()) {
                throwError(errors::kBadRequest, "a field cannot be null when creating a document",
                           {{"field", entry.first}});
            }
            if (entry.first == "tags" || type->field(entry.first) != nullptr) continue;
            throwError(errors::kBadRequest, "unknown field: " + entry.first, {{"field", entry.first}});
        }

        const std::string number = nextNumber(*state, *collection);
        const std::string path = dir + "/" + number + ".md";
        const std::string text = composeNewDocument(*collection, *type, fields, utcNow());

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
    if (!parsed.split.ok || parsed.broken()) {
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
        changes.push_back(frontmatter::Change{entry.first, entry.second});
        changedKeys.push_back(entry.first);
    }

    const std::string_view oldBody(text.data() + parsed.split.bodyStart, text.size() - parsed.split.bodyStart);
    // 正文按这个文件的主导行尾写：浏览器把 textarea 的行尾统一成 LF，CRLF 文件不回写的话，
    // 界面上改一个字就是整篇 diff。归一要在“正文有没有变”的比较之前做，否则每次都认为变了。
    std::optional<std::string> body;
    if (edit.body) body = normalizeEol(*edit.body, dominantCrlf(oldBody, text));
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
    validateDocument(*original, *collection, type, state->skeleton->numberCount);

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
    if (std::error_code ec = platform::writeFileAtomic(absolutePath(doc->path), edited.text); ec) {
        throwError(errors::kWriteFailed, "cannot write the document: " + errorText(ec), {{"id", id}});
    }

    // 落盘之后不重扫：这一篇已经换进快照，紧跟着的读请求就看得到它，下一次重扫看到的也是文件没变。
    // 返回值用刚校验过的候选；文件名没变，旧文档上那些和文件内容无关的字段可以直接沿用。
    if (!applyWritten(*doc, edited.text, candidate->frontmatter)) {
        forget(doc->path);
        std::lock_guard<std::mutex> lock(mutex_);
        scannedAt_ = std::chrono::steady_clock::time_point{};
    }
    candidate->id = doc->id;
    candidate->number = doc->number;
    candidate->folder = doc->folder;
    candidate->sortKey = doc->sortKey;
    candidate->collection = doc->collection;
    candidate->rev = revToString(hashContent(edited.text));

    DocumentContent out;
    out.data = std::move(candidate);
    out.type = *type;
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
    const std::error_code ec = platform::removeFile(absolutePath(doc->path));
    if (ec && ec != std::errc::no_such_file_or_directory) {
        throwError(errors::kWriteFailed, "cannot delete the document: " + errorText(ec), {{"id", id}});
    }
    forget(doc->path);
    fresh(true);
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
    const std::filesystem::path target =
        dir / platform::utf8ToPath(stemOfPath(relPath) + "." + hash + ".md");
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
    const std::string prefix = stemOfPath(relPath) + ".";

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
