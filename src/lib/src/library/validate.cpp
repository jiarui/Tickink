#include "tickink/library/validate.hpp"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "tickink/library/convert.hpp"
#include "tickink/library/loader.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/library/trace.hpp"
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

// 这个字段的 of 自己有没有问题（不是类型名、指向的类型不存在）。有的话类型上已经报过，按 of 校验引用时不再重复报。
bool ofIsReported(const TypeDef& type, std::string_view field) {
    return std::any_of(type.issues.begin(), type.issues.end(), [&](const Issue& issue) {
        if (issue.code != issue_code::kTypeFieldOfInvalid) return false;
        return std::any_of(issue.params.begin(), issue.params.end(), [&](const Issue::Param& param) {
            return param.first == "field" && param.second == field;
        });
    });
}

// 一个字段的 of 写的几个类型名，拼成一段给问题和接口用。
std::string joinTypes(const std::vector<std::string>& types) {
    std::string out;
    for (const std::string& type : types) out += out.empty() ? type : ", " + type;
    return out;
}

// 一条条件的对象的原文：没做完是类型名，其余是“类型.字段”。
std::string objectOf(const JudgmentTarget& target) {
    return target.field.empty() ? target.type : target.type + "." + target.field;
}

// 判断的对象或作用域对不上时，问题的英文技术信息。穷尽所有原因，不写 default：加原因时编译期逼着补这一句。
std::string conditionDetail(JudgmentProblem problem, const JudgmentTarget& target) {
    const std::string object = objectOf(target);
    switch (problem) {
        case JudgmentProblem::Type: return "judgment names a type that does not exist: " + object;
        case JudgmentProblem::Field: {
            return "judgment names a field that is not a reference field of type " + target.type + ": " + target.field;
        }
        case JudgmentProblem::Done: {
            return "judgment judges undone on a type whose lifecycle field declares no done: " + target.type;
        }
        case JudgmentProblem::Verdict: {
            return "judgment judges unpassed on a type without a verdict field declaring passed: " + target.type;
        }
        case JudgmentProblem::Dropped: {
            return "judgment judges unpassed on a type whose lifecycle field declares no dropped: " + target.type;
        }
        case JudgmentProblem::Derive: {
            return "judgment judges uncovered on a relation that is not trace: derive: " + object;
        }
        case JudgmentProblem::Evidence: {
            return "judgment judges uncovered on a relation whose evidence declaration is invalid: " + object;
        }
        case JudgmentProblem::Depends: {
            return "judgment judges a cycle on a relation that is not trace: depends: " + object;
        }
        case JudgmentProblem::SelfType: {
            return "judgment judges a cycle on a relation that cannot lead back to its own type: " + object;
        }
        case JudgmentProblem::Independent: {
            return "judgment judges overlap on a relation without independent: " + object;
        }
        case JudgmentProblem::ScopeAnchor: {
            return "judgment limits its scope by a field that is not a reference or enum field of the holder type: " +
                   target.scope;
        }
        case JudgmentProblem::ScopeField: {
            return "judgment limits its scope by " + target.scope +
                   ", but a candidate type has no field of that name and kind that connects to the anchor: " + object;
        }
    }
    return "judgment target is invalid: " + object;
}

// 按类型校验字段。调用处已经保证类型有效、文档的结构没有问题。
void validateFields(DocumentData& doc, const TypeDef& type, const LibrarySkeleton& skeleton) {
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

        // 引用：按身份键全库查一次。编号不存在、已删除、撞号、类型不符都只是警告，不算错误。
        if (field.type == FieldType::Ref || field.type == FieldType::Refs) {
            const std::vector<std::string> refs =
                field.type == FieldType::Ref ? std::vector<std::string>{value.text} : *value.stringList();
            const std::vector<std::string> expectedTypes = expectedTypesOf(type, field);
            const std::string expected = joinTypes(expectedTypes);
            for (const std::string& ref : refs) {
                const RefResolution resolved = resolveRef(skeleton, ref, expectedTypes);
                switch (resolved.state) {
                    case RefState::Valid:
                        break;
                    case RefState::TypeMismatch:
                        issues.push_back(Issue::warning(issue_code::kDocRefTypeMismatch, doc.path, line,
                                                        "referenced document is of type " + resolved.actualType +
                                                            ", not one of: " + expected)
                                             .with("field", field.name)
                                             .with("ref", ref)
                                             .with("of", expected)
                                             .with("actual", resolved.actualType));
                        break;
                    case RefState::Deleted:
                        issues.push_back(Issue::warning(issue_code::kDocRefDeleted, doc.path, line,
                                                        "referenced document was deleted: " + ref)
                                             .with("field", field.name)
                                             .with("ref", ref));
                        break;
                    case RefState::Ambiguous:
                        issues.push_back(Issue::warning(issue_code::kDocRefAmbiguous, doc.path, line,
                                                        "referenced number is used by more than one document: " + ref)
                                             .with("field", field.name)
                                             .with("ref", ref));
                        break;
                    case RefState::Malformed:
                        issues.push_back(Issue::warning(issue_code::kDocRefInvalid, doc.path, line,
                                                        "reference is not a document number: " + ref)
                                             .with("field", field.name)
                                             .with("ref", ref));
                        break;
                    case RefState::NotFound:
                        issues.push_back(Issue::warning(issue_code::kDocRefNotFound, doc.path, line,
                                                        "referenced document does not exist: " + ref)
                                             .with("field", field.name)
                                             .with("ref", ref));
                        break;
                }
            }
        }

        // 条件：形状对不对 conformsToType 上面已经判过，这里看对象和作用域在全库里对不对。对不上是警告，不挡保存：
        // 改对它多半要到别的类型文件里去（补 done、补 independent、改 trace、补归属字段），挡住的话这一篇别的字段也改不了。
        if (field.type == FieldType::Judgment) {
            const std::optional<JudgmentTarget> target = parseJudgmentTarget(value.text);
            if (target) {
                if (const std::optional<JudgmentProblem> problem = conditionProblem(skeleton, type.name, *target)) {
                    Issue warning = Issue::warning(issue_code::kDocConditionInvalid, doc.path, line,
                                                   conditionDetail(*problem, *target))
                                        .with("field", field.name)
                                        .with("value", value.text)
                                        .with("reason", judgmentProblemName(*problem))
                                        .with("object", objectOf(*target));
                    // 限定了范围的另带锚点的名字：文案里要点明是哪个字段限定不了范围。
                    if (!target->scope.empty()) warning.with("scope", target->scope);
                    issues.push_back(std::move(warning));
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

// 以本集合的编号命名、却没有对应文档的文件夹（编号重复也算：分不清是哪一篇）。
// 一篇文档的子项放在和它同名的文件夹里，那一篇不在了，里面的子项就没有上级。
// 数按去掉前导零的序号算，所以文件夹名和文档编号的补零位数不同也算对上。
void missingParents(const std::vector<FolderInfo>& folders, const CollectionDef& def,
                    const std::unordered_map<std::string, int>& identityCount, std::vector<Issue>& out) {
    for (const FolderInfo& folder : folders) {
        const std::size_t slash = folder.path.rfind('/');
        const std::string name = slash == std::string::npos ? folder.path : folder.path.substr(slash + 1);
        const std::optional<DocNumber> number = parseDocNumber(name);
        // 序号够位数才算本集合的编号：位数不够的只是碰巧像编号的分组文件夹。
        if (number && def.ownsPrefix(number->prefix) && number->digits.size() >= static_cast<std::size_t>(def.idWidth)) {
            const auto counted = identityCount.find(numberKey(*number));
            if (counted == identityCount.end() || counted->second != 1) {
                out.push_back(Issue::warning(issue_code::kDocParentMissing, def.name + "/" + folder.path, 1,
                                             "the folder is named after a document that does not exist: " + name)
                                  .with("folder", folder.path)
                                  .with("parent", name));
            }
        }
        missingParents(folder.children, def, identityCount, out);
    }
}

// type 键存在时必须是标量，并且和所在集合的类型同名。没写 type 不算不一致。
bool typeMatchesCollection(const frontmatter::Parsed& parsed, const CollectionDef& collection) {
    const frontmatter::KeyBlock* block = parsed.find("type");
    return block == nullptr || (block->value.isScalar() && block->value.text == collection.typeName);
}

}  // namespace

std::string_view refStateName(RefState state) {
    switch (state) {
        case RefState::Valid: return "valid";
        case RefState::TypeMismatch: return "typeMismatch";
        case RefState::Deleted: return "deleted";
        case RefState::NotFound: return "notFound";
        case RefState::Ambiguous: return "ambiguous";
        case RefState::Malformed: return "malformed";
    }
    return "notFound";
}

std::vector<std::string> expectedTypesOf(const TypeDef& holder, const FieldDef& field) {
    if ((field.type == FieldType::Ref || field.type == FieldType::Refs) && !field.of.empty() &&
        !ofIsReported(holder, field.name)) {
        return field.of;
    }
    return {holder.name};
}

RefResolution resolveRef(const LibrarySkeleton& skeleton, std::string_view ref, const std::vector<std::string>& expected) {
    RefResolution out;
    const std::optional<DocNumber> number = parseDocNumber(ref);
    if (!number) {
        out.state = RefState::Malformed;
        return out;
    }
    const std::string key = numberKey(*number);
    const auto counted = skeleton.identityCount.find(key);
    if (counted != skeleton.identityCount.end() && counted->second > 1) {
        out.state = RefState::Ambiguous;
        return out;
    }
    if (skeleton.liveIdentities.contains(key)) {
        if (const auto live = skeleton.byIdentity.find(key); live != skeleton.byIdentity.end()) out.doc = live->second;
        const auto type = skeleton.identityTypes.find(key);
        out.actualType = type != skeleton.identityTypes.end() ? type->second : std::string();
        const bool matches = expected.empty() ||
                             std::find(expected.begin(), expected.end(), out.actualType) != expected.end();
        out.state = matches ? RefState::Valid : RefState::TypeMismatch;
        return out;
    }
    if (skeleton.tombstones.contains(key)) {
        out.state = RefState::Deleted;
        return out;
    }
    out.state = RefState::NotFound;
    return out;
}

DocEditability editabilityOf(const frontmatter::Parsed& parsed, const CollectionDef& collection) {
    if (collection.configError) return DocEditability::ConfigError;
    if (!parsed.split.ok || parsed.broken() || !typeMatchesCollection(parsed, collection)) {
        return DocEditability::ReadOnly;
    }
    return DocEditability::Editable;
}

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
                      const LibrarySkeleton& skeleton) {
    doc.typeName = collection.typeName;
    doc.issues = doc.frontmatter->issues;
    doc.tags.clear();
    doc.title.clear();

    bool broken = doc.frontmatter->broken();
    if (!broken) {
        const frontmatter::KeyBlock* block = doc.find("type");
        if (!typeMatchesCollection(*doc.frontmatter, collection)) {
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
    if (!broken && !collection.configError && type != nullptr) validateFields(doc, *type, skeleton);

    if (const frontmatter::KeyBlock* block = doc.find("title"); block != nullptr && block->value.isScalar()) {
        doc.title = block->value.text;
    }
    doc.editability = editabilityOf(*doc.frontmatter, collection);

    std::sort(doc.issues.begin(), doc.issues.end(), docIssueLess);
}

std::shared_ptr<const DocumentData> buildDocument(const LibrarySkeleton& skeleton, PendingDoc pending) {
    auto doc = std::make_shared<DocumentData>();
    doc->path = std::move(pending.path);
    doc->collection = std::move(pending.collection);
    doc->rev = revToString(pending.rev);
    doc->frontmatter = std::move(pending.parsed);
    doc->bodyRefs = std::move(pending.bodyRefs);

    // 文档只会从集合的目录里收上来，它的集合一定在。
    const CollectionDef& collection = *skeleton.collection(doc->collection);

    // 子文件夹：相对集合根的路径。
    const std::string_view parent = parentDir(doc->path);
    doc->folder = parent.size() > collection.name.size()
                      ? std::string(parent.substr(collection.name.size() + 1))
                      : std::string();

    validateDocument(*doc, collection, skeleton.type(collection.typeName), skeleton);

    // 编号和身份：取决于文件名，validateDocument 不管这一层。进得了索引的都是文档文件，取不出干只是兜底。
    const std::string stem(documentStem(doc->path).value_or(std::string_view(doc->path)));
    const std::optional<DocNumber> number = parseDocNumber(stem);
    std::string id = number ? stem : std::string();
    if (!number) {
        doc->issues.push_back(Issue::error(issue_code::kDocIdInvalid, doc->path, 0,
                                            "file name is not a document number")
                                  .with("name", stem + ".md"));
    } else if (!collection.idPrefix.empty() && !collection.ownsPrefix(number->prefix)) {
        doc->issues.push_back(Issue::error(issue_code::kDocPrefixMismatch, doc->path, 0,
                                           "the prefix in the file name is not one of the collection's")
                                  .with("expected", collection.idPrefix)
                                  .with("actual", number->prefix));
        id.clear();
    } else if (number->digits.size() < static_cast<std::size_t>(collection.idWidth)) {
        // 序号不够集合要求的位数：同一个数换一种补零写法就是另一篇文档，不认。
        doc->issues.push_back(Issue::error(issue_code::kDocIdInvalid, doc->path, 0,
                                           "the number is shorter than the collection's idWidth")
                                  .with("name", stem + ".md")
                                  .with("width", std::to_string(collection.idWidth)));
        id.clear();
    } else if (const auto counted = skeleton.identityCount.find(numberKey(*number));
               counted != skeleton.identityCount.end() && counted->second > 1) {
        doc->issues.push_back(
            Issue::error(issue_code::kDocIdDuplicate, doc->path, 0, "another document has the same number")
                .with("id", stem));
        id.clear();
    } else if (const auto tomb = skeleton.tombstones.find(numberKey(*number)); tomb != skeleton.tombstones.end()) {
        // 有墓碑的号：只有内容和删除时一模一样（从备份或版本管理里找回原件）才认作复活。
        // 同名新建、改过的副本都不能悄悄接管旧引用，要到应用外改名或显式恢复身份。
        if (tomb->second.empty() || tomb->second != doc->rev) {
            doc->issues.push_back(Issue::error(issue_code::kDocIdRetired, doc->path, 0,
                                               "this number was retired; the file does not match the deleted document")
                                      .with("id", stem));
            id.clear();
        }
    }
    doc->number = id;
    doc->identity = id.empty() ? std::string() : numberKey(*number);
    doc->id = id.empty() ? pathDocId(doc->path) : id;
    // 所在文件夹的最后一段是本集合的编号（序号够位数）：那一篇就是上级，界面直接用它，不再自己解析文件夹名。
    doc->parentNumber.clear();
    if (!doc->folder.empty()) {
        const std::size_t slash = doc->folder.rfind('/');
        const std::string name = slash == std::string::npos ? doc->folder : doc->folder.substr(slash + 1);
        if (const std::optional<DocNumber> parentNumber = parseDocNumber(name)) {
            if (collection.ownsPrefix(parentNumber->prefix) &&
                parentNumber->digits.size() >= static_cast<std::size_t>(collection.idWidth)) {
                doc->parentNumber = name;
            }
        }
    }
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
    shape.tombstones = collected.tombstones;
    shape.reservedPrefixes = collected.reservedPrefixes;

    // ref 和 refs 的 of 指向哪些类型。只是警告：它只影响界面上的补全，写错了不该让集合变只读。
    for (auto& entry : shape.types) {
        TypeDef& type = entry.second;
        for (const FieldDef& field : type.fields) {
            if (field.of.empty()) continue;
            std::string detail;
            if (field.type != FieldType::Ref && field.type != FieldType::Refs) {
                detail = "'of' is only meaningful on ref and refs fields";
            } else {
                // 几个类型名里有一个不对，整份 of 当作没写：留着一半的话，界面会在它认得的那几个类型里给补全，
                // 用户看不出还有几个是写错的。
                for (const std::string& target : field.of) {
                    if (target.empty() || !isIdentifier(target)) {
                        detail = "'of' must be a list of type names";
                        break;
                    }
                    if (shape.types.count(target) == 0) {
                        detail = "'of' names a type that does not exist: " + target;
                        break;
                    }
                }
            }
            if (detail.empty()) continue;
            type.issues.push_back(Issue::warning(issue_code::kTypeFieldOfInvalid, type.file, field.ofLine, std::move(detail))
                                      .with("field", field.name)
                                      .with("of", joinTypes(field.of)));
        }
    }

    // independent 的两个字段名：by 得是本类型的 string 或 strings 字段，from 得是被指向的每一个类型的。
    // 被指向的类型要等所有类型读齐了才找得到，所以也留到这里判。of 指向的类型不存在时那一条上面已经报过，
    // 这里不再报一遍。
    const auto isText = [](const TypeDef& type, const std::string& name) {
        const FieldDef* field = type.field(name);
        return field != nullptr && (field->type == FieldType::String || field->type == FieldType::Strings);
    };
    for (auto& entry : shape.types) {
        TypeDef& type = entry.second;
        for (FieldDef& field : type.fields) {
            if (!field.independent) continue;
            // 没写 of 的引用指向自己的类型。of 指向的类型不存在时上面已经为 of 报过，这里不再报一遍。
            std::vector<std::string> targets = field.of.empty() ? std::vector<std::string>{type.name} : field.of;
            if (std::any_of(targets.begin(), targets.end(),
                            [&](const std::string& target) { return shape.types.count(target) == 0; })) {
                continue;
            }
            std::string detail;
            std::string which;
            if (!isText(type, field.independent->by)) {
                detail = "'by' must be a string or strings field of the same type";
                which = field.independent->by;
            } else {
                for (const std::string& target : targets) {
                    if (isText(shape.types.at(target), field.independent->from)) continue;
                    detail = "'from' must be a string or strings field of every pointed-to type";
                    which = field.independent->from;
                    break;
                }
            }
            if (detail.empty()) continue;
            // 当作没写：留着一半的话，追溯会拿一个不存在的字段去比，次次都是零重合，像是很独立。
            field.independent.reset();
            type.issues
                .push_back(Issue::warning(issue_code::kTypeFieldIndependentInvalid, type.file, field.independentLine,
                                          std::move(detail))
                               .with("field", field.name)
                               .with("independent", which));
        }
    }

    // 集合：引用的类型在不在、好不好；前缀在全库是否唯一、是否和别的集合重叠。撞了的集合每一个都算配置错误。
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
        def.idWidth = config.idWidth;
        def.idFromFolder = config.idFromFolder;
        def.storage = config.storage;
        def.defaultView = config.defaultView;
        def.views = fieldValueOf(config.views);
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
        // 编号带文件夹的集合，它的前缀底下全是它的地盘：别的集合的前缀落在这底下，两边会建出同一个编号。
        // 两个集合都报：说不清该改哪一个。
        if (!def.idPrefix.empty()) {
            std::string under, above;
            for (const auto& other : collected.configs) {
                if (other.first == name || other.second.idPrefix.empty()) continue;
                const std::string& theirs = other.second.idPrefix;
                if (def.idFromFolder && theirs.size() > def.idPrefix.size() && theirs.starts_with(def.idPrefix) &&
                    theirs[def.idPrefix.size()] == '-') {
                    under += under.empty() ? other.first : ", " + other.first;
                }
                if (other.second.idFromFolder && def.idPrefix.size() > theirs.size() && def.idPrefix.starts_with(theirs) &&
                    def.idPrefix[theirs.size()] == '-') {
                    above += above.empty() ? other.first : ", " + other.first;
                }
            }
            if (!under.empty() || !above.empty()) {
                def.issues.push_back(Issue::error(issue_code::kCollectionPrefixOverlap, def.file, 1,
                                                  "idPrefix overlaps the prefix of a collection whose numbers include "
                                                  "the folder")
                                     .with("prefix", def.idPrefix)
                                     .with("other", !under.empty() ? under : above));
            }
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

    // 身份键先数一遍。只数结构上能当编号用的：前缀属于所在集合、序号够位数；
    // 位数不够的坏文件不参与，免得同一个数的合法写法也被拖成“重复”。
    // 比较和查引用都按去掉前导零的身份键，位数不同的补零写法是同一个编号。
    std::unordered_map<std::string, int> identityCount;
    std::unordered_map<std::string, std::string> identityTypes;
    std::unordered_map<std::string, std::string> keyRevs;
    for (const PendingDoc& pending : docs) {
        const std::string stem(documentStem(pending.path).value_or(std::string_view(pending.path)));
        const std::optional<DocNumber> number = parseDocNumber(stem);
        if (!number) continue;
        const CollectionDef* def = shape.collection(pending.collection);
        if (def == nullptr || def->idPrefix.empty() || !def->ownsPrefix(number->prefix) ||
            number->digits.size() < static_cast<std::size_t>(def->idWidth)) {
            continue;
        }
        const std::string key = numberKey(*number);
        ++identityCount[key];
        identityTypes[key] = def->typeName;
        keyRevs[key] = revToString(pending.rev);
    }
    shape.identityCount = identityCount;
    shape.identityTypes = identityTypes;
    for (const auto& [key, count] : identityCount) {
        if (count != 1) continue;
        const auto tomb = shape.tombstones.find(key);
        if (tomb != shape.tombstones.end() && (tomb->second.empty() || tomb->second != keyRevs[key])) continue;
        shape.liveIdentities.insert(key);
    }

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
        // 挂在集合上，同时进汇总：check 和首页都看得到。只是警告，集合不因此只读。
        std::vector<Issue> missing;
        missingParents(def.folders, def, shape.identityCount, missing);
        for (Issue& issue : missing) {
            def.issues.push_back(issue);
            shape.configIssues.push_back(std::move(issue));
        }
    }
    for (const auto& entry : counts) shape.collections.at(entry.first).docCount = entry.second;

    // 索引：按集合名、id 排好序，之后所有查询都从这个顺序出发。
    std::sort(state.docs.begin(), state.docs.end(), [](const auto& a, const auto& b) {
        if (a->collection != b->collection) return a->collection < b->collection;
        return a->sortKey < b->sortKey;
    });
    shape.byId.reserve(state.docs.size());
    shape.byIdentity.reserve(state.docs.size());
    shape.byPath.reserve(state.docs.size());
    for (std::size_t i = 0; i < state.docs.size(); ++i) {
        shape.byId.emplace(state.docs[i]->id, i);
        if (!state.docs[i]->identity.empty()) shape.byIdentity.emplace(state.docs[i]->identity, i);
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

std::pair<std::size_t, std::size_t> LibraryState::collectionRange(const std::string& name) const {
    const auto begin = std::lower_bound(
        docs.begin(), docs.end(), name,
        [](const std::shared_ptr<const DocumentData>& doc, const std::string& key) { return doc->collection < key; });
    const auto end = std::upper_bound(
        begin, docs.end(), name,
        [](const std::string& key, const std::shared_ptr<const DocumentData>& doc) { return key < doc->collection; });
    return {static_cast<std::size_t>(begin - docs.begin()), static_cast<std::size_t>(end - docs.begin())};
}

EnumCount::EnumCount(const FieldDef& field) : field_(field) {}

void EnumCount::add(const DocumentData& doc) {
    const frontmatter::KeyBlock* block = doc.find(field_.name);
    if (block == nullptr || block->value.isNullish()) {
        ++unset_;
    } else if (block->value.isScalar()) {
        ++counts_[block->value.text];
    }
}

FieldFacet EnumCount::finish() {
    FieldFacet facet;
    facet.field = field_.name;
    facet.values.reserve(field_.values.size());
    for (const std::string& value : field_.values) {
        const auto found = counts_.find(value);
        facet.values.push_back(FacetValue{value, found != counts_.end() ? found->second : 0});
    }
    // 取值表之外也记下来（手写进去的非法取值），排在最后，筛出来才好修。
    for (const auto& entry : counts_) {
        if (field_.valueIndex(entry.first) < 0) facet.values.push_back(FacetValue{entry.first, entry.second});
    }
    facet.unset = unset_;
    return facet;
}

}  // namespace tickink
