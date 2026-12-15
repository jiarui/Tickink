#include "tickink/library/validate.hpp"

#include <algorithm>
#include <optional>
#include <utility>

#include "tickink/library/loader.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"

namespace tickink {

namespace {

// 比较键里序号补齐到的位数。
constexpr std::size_t kSortDigits = 24;

bool issueLess(const Issue& a, const Issue& b) {
    if (a.file != b.file) return a.file < b.file;
    if (a.line != b.line) return a.line < b.line;
    return a.code < b.code;
}

// 同一行上错误排在警告前面。
bool docIssueLess(const Issue& a, const Issue& b) {
    if (a.line != b.line) return a.line < b.line;
    if (a.severity != b.severity) return a.severity == Issue::Severity::Error;
    return a.code < b.code;
}

bool hasError(const std::vector<Issue>& issues) {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.isError(); });
}

std::string_view parentDir(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}

// 文件名去掉 .md。调用处已经保证它以 .md 结尾。
std::string_view stemOf(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    const std::size_t start = slash == std::string_view::npos ? 0 : slash + 1;
    return path.substr(start, path.size() - start - 3);
}

// 键块在文件里的行号，从 1 数。报到键所在的行。
int lineOf(const frontmatter::Parsed& parsed, const frontmatter::KeyBlock& block) {
    return parsed.split.contentFirstLine + block.keyLine + 1;
}

// 标签：不含空白、逗号和控制字符的非空字符串，保留大小写。写成单个值时算一个标签，不按逗号拆分。
// 同一篇里重复写的只算第一个：筛选片上的数字要和筛出来的篇数对得上。
std::vector<std::string> readTags(DocumentData& doc, std::vector<Issue>& issues) {
    const frontmatter::KeyBlock* block = doc.find("tags");
    if (block == nullptr) return {};

    std::vector<std::string> tags;
    // tags:（空值）和 tags: "" 都是“没有标签”，不是写错。
    if (block->value.isNullish() || (block->value.isScalar() && block->value.text.empty())) return {};
    if (block->value.isScalar()) {
        tags.push_back(block->value.text);
    } else if (auto list = block->value.stringList()) {
        tags = std::move(*list);
    } else {
        issues.push_back(Issue::error(issue_code::kDocFieldInvalid, doc.path, lineOf(*doc.frontmatter, *block),
                                      "'tags' must be a string or a list of strings")
                             .with("field", "tags"));
        return {};
    }
    for (const std::string& tag : tags) {
        // 空格、制表符和逗号会让标签在别的工具里拆开；其余的空白和控制字符是 YAML 写不出来的字符。
        if (tag.empty() || tag.find_first_of(" \t,") != std::string::npos || hasUnprintableChar(tag)) {
            issues.push_back(Issue::error(issue_code::kDocFieldInvalid, doc.path, lineOf(*doc.frontmatter, *block),
                                          "tags must be non-empty and contain no whitespace, commas or control characters")
                                 .with("field", "tags")
                                 .with("value", tag));
        }
    }

    std::vector<std::string> unique;
    for (std::string& tag : tags) {
        if (std::find(unique.begin(), unique.end(), tag) == unique.end()) unique.push_back(std::move(tag));
    }
    return unique;
}

// 按类型校验字段。调用处已经保证类型有效、文档的结构没有问题。
void validateFields(DocumentData& doc, const TypeDef& type,
                    const std::unordered_map<std::string, int>& numberCount) {
    std::vector<Issue>& issues = doc.issues;

    for (const FieldDef& field : type.fields) {
        const frontmatter::KeyBlock* block = doc.find(field.name);
        if (block == nullptr) {
            // 托管字段由引擎在写入时补回，缺了不算错。
            if (field.required && field.managed == Managed::None) {
                issues.push_back(Issue::error(issue_code::kDocFieldRequired, doc.path, 0,
                                              "required field is missing: " + field.name)
                                     .with("field", field.name));
            }
            continue;
        }

        const ConfigValue& value = block->value;
        const int line = lineOf(*doc.frontmatter, *block);
        if (!conformsToType(value, field.type, field)) {
            issues.push_back(Issue::error(issue_code::kDocFieldInvalid, doc.path, line,
                                          "value does not fit field type " + std::string(fieldName(field.type)))
                                 .with("field", field.name)
                                 .with("type", fieldName(field.type)));
            continue;
        }

        // 引用：编号不存在只是警告，不算错误。
        if (field.type == FieldType::Ref || field.type == FieldType::Refs) {
            const std::vector<std::string> refs =
                field.type == FieldType::Ref ? std::vector<std::string>{value.text} : *value.stringList();
            for (const std::string& ref : refs) {
                const auto it = numberCount.find(ref);
                if (it == numberCount.end() || it->second != 1) {
                    issues.push_back(Issue::warning(issue_code::kDocRefNotFound, doc.path, line,
                                                    "referenced document does not exist: " + ref)
                                         .with("field", field.name)
                                         .with("ref", ref));
                }
            }
        }
    }

    // 类型没声明的键原样保留，只提醒一下。
    for (const frontmatter::KeyBlock& block : doc.frontmatter->blocks) {
        if (block.key == "type" || block.key == "tags" || type.field(block.key) != nullptr) continue;
        issues.push_back(Issue::warning(issue_code::kDocKeyUndeclared, doc.path, lineOf(*doc.frontmatter, block),
                                        "key is not declared by type '" + type.name + "'")
                             .with("key", block.key));
    }
}

struct FolderNode {
    std::size_t count = 0;
    std::map<std::string, FolderNode> children;
};

std::vector<FolderInfo> flattenFolders(const FolderNode& node, const std::string& prefix) {
    std::vector<FolderInfo> out;
    for (const auto& entry : node.children) {
        FolderInfo info;
        info.path = prefix.empty() ? entry.first : prefix + "/" + entry.first;
        info.docCount = entry.second.count;
        info.children = flattenFolders(entry.second, info.path);
        out.push_back(std::move(info));
    }
    return out;
}

}  // namespace

std::vector<std::string> attachmentDirectories(const LibraryState& state, const DocumentData& doc) {
    std::vector<std::string> dirs{"files"};
    if (const TypeDef* type = state.type(doc.typeName)) {
        if (type->attachments) dirs.push_back(*type->attachments);
    }
    return dirs;
}

std::vector<std::string> allAttachmentDirectories(const LibraryState& state) {
    std::vector<std::string> dirs{"files"};
    for (const auto& entry : state.skeleton->types) {
        if (!entry.second.attachments) continue;
        const std::string& dir = *entry.second.attachments;
        if (std::find(dirs.begin(), dirs.end(), dir) == dirs.end()) dirs.push_back(dir);
    }
    return dirs;
}

void validateDocument(DocumentData& doc, const CollectionDef& collection, const TypeDef* type,
                      const std::unordered_map<std::string, int>& numberCount) {
    doc.typeName = collection.typeName;
    doc.configError = collection.configError;
    doc.issues = doc.frontmatter->issues;
    doc.tags.clear();
    doc.title.clear();

    bool broken = doc.frontmatter->broken();
    if (!broken) {
        if (const frontmatter::KeyBlock* block = doc.find("type");
            block != nullptr && (!block->value.isScalar() || block->value.text != collection.typeName)) {
            doc.issues.push_back(
                Issue::error(issue_code::kDocTypeMismatch, doc.path, lineOf(*doc.frontmatter, *block),
                             "frontmatter 'type' differs from the collection's type")
                    .with("expected", collection.typeName)
                    .with("actual", block->value.isScalar() ? block->value.text : std::string()));
            // type 不对，引擎就不知道该按哪个类型改写键块：和结构损坏一样只读。
            broken = true;
        }
    }

    // 结构没坏才按类型校验。结构坏了的文档只读，校验它的字段没有意义。
    std::vector<Issue> ignored;
    doc.tags = readTags(doc, broken ? ignored : doc.issues);
    if (!broken && !collection.configError && type != nullptr) validateFields(doc, *type, numberCount);

    if (const frontmatter::KeyBlock* block = doc.find("title"); block != nullptr && block->value.isScalar()) {
        doc.title = block->value.text;
    }
    doc.editable = !broken && !collection.configError;

    std::sort(doc.issues.begin(), doc.issues.end(), docIssueLess);
}

std::shared_ptr<const DocumentData> buildDocument(const LibrarySkeleton& skeleton, PendingDoc pending) {
    auto doc = std::make_shared<DocumentData>();
    doc->path = std::move(pending.path);
    doc->collection = std::move(pending.collection);
    doc->rev = revToString(pending.rev);
    doc->frontmatter = std::move(pending.parsed);

    // 文档只会从集合的目录里收上来，它的集合一定在。
    const CollectionDef& collection = *skeleton.collection(doc->collection);

    // 子文件夹：相对集合根的路径。
    const std::string_view parent = parentDir(doc->path);
    doc->folder = parent.size() > collection.name.size()
                      ? std::string(parent.substr(collection.name.size() + 1))
                      : std::string();

    validateDocument(*doc, collection, skeleton.type(collection.typeName), skeleton.numberCount);

    // 编号和 id：取决于文件名，validateDocument 不管这一层。
    const std::string stem(stemOf(doc->path));
    const std::optional<DocNumber> number = parseDocNumber(stem);
    std::string id = number ? stem : std::string();
    if (!number) {
        doc->issues.push_back(Issue::error(issue_code::kDocIdInvalid, doc->path, 0,
                                            "file name is not a document number")
                                  .with("name", stem + ".md"));
    } else if (!collection.idPrefix.empty() && number->prefix != collection.idPrefix) {
        doc->issues.push_back(Issue::error(issue_code::kDocPrefixMismatch, doc->path, 0,
                                           "the prefix in the file name differs from the collection's idPrefix")
                                  .with("expected", collection.idPrefix)
                                  .with("actual", number->prefix));
        id.clear();
    } else if (const auto counted = skeleton.numberCount.find(stem);
               counted != skeleton.numberCount.end() && counted->second > 1) {
        doc->issues.push_back(
            Issue::error(issue_code::kDocIdDuplicate, doc->path, 0, "another document has the same number")
                .with("id", stem));
        id.clear();
    }
    doc->number = id;
    doc->id = id.empty() ? pathDocId(doc->path) : id;
    // 比较键：编号的序号补齐成等长，按字节比较就等于按“前缀加序号数值”比较；
    // 路径型 id 以 ~ 开头，比所有编号的字符都大，自然排在后面。
    doc->sortKey = doc->id;
    if (!id.empty() && number->digits.size() < kSortDigits) {
        doc->sortKey = number->prefix;
        doc->sortKey += '-';
        doc->sortKey.append(kSortDigits - number->digits.size(), '0');
        doc->sortKey += number->digits;
    }

    // id 的问题是在 validateDocument 之后放进去的，重新排一次。
    std::sort(doc->issues.begin(), doc->issues.end(), docIssueLess);
    return doc;
}

void finalizeState(LibraryState& state, Collected collected, std::vector<PendingDoc> docs) {
    // 骨架建的过程中文档就要靠它查集合、类型和编号计数，所以先单独建一份，建完了再挂到快照上。
    auto built = std::make_shared<LibrarySkeleton>();
    LibrarySkeleton& shape = *built;
    shape.types = std::move(collected.types);

    // ref 和 refs 的 of 指向哪个类型。只是警告：它只影响界面上的补全，写错了不该让集合变只读。
    for (auto& entry : shape.types) {
        TypeDef& type = entry.second;
        for (const FieldDef& field : type.fields) {
            if (!field.of) continue;
            std::string detail;
            if (field.type != FieldType::Ref && field.type != FieldType::Refs) {
                detail = "'of' is only meaningful on ref and refs fields";
            } else if (field.of->empty() || !isIdentifier(*field.of)) {
                detail = "'of' must be a type name";
            } else if (shape.types.count(*field.of) == 0) {
                detail = "'of' names a type that does not exist: " + *field.of;
            }
            if (detail.empty()) continue;
            type.issues.push_back(Issue::warning(issue_code::kTypeFieldOfInvalid, type.file, field.ofLine, std::move(detail))
                                      .with("field", field.name)
                                      .with("of", *field.of));
        }
    }

    // 集合：引用的类型在不在、好不好；前缀在全库是否唯一。撞了前缀的集合每一个都算配置错误。
    std::map<std::string, std::vector<std::string>> prefixUsers;
    for (const auto& entry : collected.configs) {
        if (!entry.second.idPrefix.empty()) prefixUsers[entry.second.idPrefix].push_back(entry.first);
    }
    for (auto& entry : collected.configs) {
        const std::string& name = entry.first;
        CollectionConfig& config = entry.second;

        CollectionDef def;
        def.name = name;
        def.file = name + "/collection.yaml";
        def.typeName = config.typeName;
        def.idPrefix = config.idPrefix;
        def.storage = config.storage;
        def.defaultView = config.defaultView;
        def.views = std::move(config.views);
        def.rawHtml = config.rawHtml;
        def.issues = std::move(config.issues);

        const TypeDef* type = shape.type(def.typeName);
        if (type == nullptr) {
            def.issues.push_back(Issue::error(issue_code::kCollectionTypeNotFound, def.file, 1,
                                              "collection refers to a type that does not exist: " + def.typeName)
                                     .with("type", def.typeName));
        } else if (!type->valid()) {
            def.issues.push_back(Issue::error(issue_code::kCollectionTypeInvalid, def.file, 1,
                                              "collection refers to a type that has errors: " + def.typeName)
                                     .with("type", def.typeName)
                                     .with("typeFile", type->file));
        }
        const std::vector<std::string>& users = prefixUsers[def.idPrefix];
        if (users.size() > 1) {
            std::string others;
            for (const std::string& user : users) {
                if (user != name) others += others.empty() ? user : ", " + user;
            }
            def.issues.push_back(Issue::error(issue_code::kCollectionPrefixDuplicate, def.file, 1,
                                              "idPrefix is also used by collection '" + others + "'")
                                     .with("prefix", def.idPrefix)
                                     .with("other", others));
        }
        std::sort(def.issues.begin(), def.issues.end(), issueLess);
        def.configError = hasError(def.issues);
        shape.collections[name] = std::move(def);
    }

    // 配置问题汇总：类型的在前，集合的在后。
    for (const auto& entry : shape.types) {
        for (const Issue& issue : entry.second.issues) collected.issues.push_back(issue);
    }
    for (const auto& entry : shape.collections) {
        for (const Issue& issue : entry.second.issues) collected.issues.push_back(issue);
    }
    shape.configIssues = std::move(collected.issues);

    // 编号先数一遍：重复的编号两篇都标成错误，各用各的路径型 id。
    std::unordered_map<std::string, int> numberCount;
    for (const PendingDoc& pending : docs) {
        const std::string stem(stemOf(pending.path));
        if (parseDocNumber(stem)) ++numberCount[stem];
    }
    shape.numberCount = numberCount;

    std::map<std::string, FolderNode> trees;

    for (PendingDoc& pending : docs) state.docs.push_back(buildDocument(shape, std::move(pending)));

    // 子文件夹树：只列出有文档的文件夹。
    std::map<std::string, std::size_t> counts;
    for (const auto& doc : state.docs) {
        ++counts[doc->collection];
        FolderNode* node = &trees[doc->collection];
        std::string_view rest = doc->folder;
        while (!rest.empty()) {
            const std::size_t slash = rest.find('/');
            const std::string part(rest.substr(0, slash == std::string_view::npos ? std::string_view::npos : slash));
            node = &node->children[part];
            rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1);
        }
        ++node->count;
    }
    for (const auto& entry : trees) {
        CollectionDef& def = shape.collections.at(entry.first);
        def.folders = flattenFolders(entry.second, std::string());
    }
    for (const auto& entry : counts) shape.collections.at(entry.first).docCount = entry.second;

    // 索引：按集合名、id 排好序，之后所有查询都从这个顺序出发。
    std::sort(state.docs.begin(), state.docs.end(), [](const auto& a, const auto& b) {
        if (a->collection != b->collection) return a->collection < b->collection;
        return a->sortKey < b->sortKey;
    });
    shape.byId.reserve(state.docs.size());
    shape.byPath.reserve(state.docs.size());
    for (std::size_t i = 0; i < state.docs.size(); ++i) {
        shape.byId.emplace(state.docs[i]->id, i);
        shape.byPath.emplace(state.docs[i]->path, i);
    }

    // 配置问题按文件和行号排好。挂到快照上之后骨架就不再改。
    std::sort(shape.configIssues.begin(), shape.configIssues.end(), issueLess);
    state.skeleton = std::move(built);
}

const CollectionDef* LibrarySkeleton::collection(const std::string& name) const {
    const auto it = collections.find(name);
    return it == collections.end() ? nullptr : &it->second;
}

const TypeDef* LibrarySkeleton::type(const std::string& name) const {
    const auto it = types.find(name);
    return it == types.end() ? nullptr : &it->second;
}

}  // namespace tickink
