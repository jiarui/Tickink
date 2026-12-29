#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tickink {

// 引擎发现的一个问题，带着它在哪个文件哪一行。
struct Issue {
    enum class Severity : std::uint8_t { Error, Warning };
    using Param = std::pair<std::string, std::string>;

    Severity severity = Severity::Error;
    std::string file;   // 相对知识库根，斜杠分隔
    int line = 0;       // 从 1 数，0 表示没有行号
    std::string code;   // 见下面的 issue_code
    std::vector<Param> params;  // 文案里要填的参数
    std::string detail;         // 英文的技术信息，不翻译，原样显示

    bool isError() const { return severity == Severity::Error; }

    static Issue error(std::string_view code, std::string file, int line, std::string detail = {});
    static Issue warning(std::string_view code, std::string file, int line, std::string detail = {});

    Issue& with(std::string_view key, std::string_view value) {
        params.emplace_back(key, value);
        return *this;
    }

    // 行号从 0 数的内部值转成对外的行号（从 1 数）。
    static int toLine(int zeroBased) { return zeroBased < 0 ? 0 : zeroBased + 1; }
};

// 错误码。每个码对应前端消息表里的一条文案。
namespace issue_code {

// 类型定义文件
inline constexpr std::string_view kTypeNameInvalid = "TYPE_NAME_INVALID";
inline constexpr std::string_view kTypeYamlSyntax = "TYPE_YAML_SYNTAX";
inline constexpr std::string_view kTypeNotMapping = "TYPE_NOT_MAPPING";
inline constexpr std::string_view kTypeUnreadable = "TYPE_UNREADABLE";
inline constexpr std::string_view kTypeEncoding = "TYPE_ENCODING";
inline constexpr std::string_view kTypeLabelInvalid = "TYPE_LABEL_INVALID";
inline constexpr std::string_view kTypeBodyTemplateInvalid = "TYPE_BODY_TEMPLATE_INVALID";
inline constexpr std::string_view kTypeSectionsInvalid = "TYPE_SECTIONS_INVALID";
inline constexpr std::string_view kTypeAttachmentsInvalid = "TYPE_ATTACHMENTS_INVALID";
inline constexpr std::string_view kTypeFieldsInvalid = "TYPE_FIELDS_INVALID";
inline constexpr std::string_view kTypeFieldInvalid = "TYPE_FIELD_INVALID";
inline constexpr std::string_view kTypeFieldNameInvalid = "TYPE_FIELD_NAME_INVALID";
inline constexpr std::string_view kTypeFieldTypeUnknown = "TYPE_FIELD_TYPE_UNKNOWN";
inline constexpr std::string_view kTypeFieldDefaultInvalid = "TYPE_FIELD_DEFAULT_INVALID";
inline constexpr std::string_view kTypeFieldOfInvalid = "TYPE_FIELD_OF_INVALID";
// 写在引用字段上的 symmetric 不是布尔，或者写在了别的字段上：引擎只认这一种关系声明，写错的那个当作 false，只是警告。
// 其余的关系和语义声明（trace、done、dropped、independent、judgment、ask 这些）引擎不解释，原样透传给界面，
// 由界面报它们的问题；这里的清单里没有它们的码。
inline constexpr std::string_view kTypeFieldSymmetricInvalid = "TYPE_FIELD_SYMMETRIC_INVALID";
inline constexpr std::string_view kTypeEnumNoValues = "TYPE_ENUM_NO_VALUES";
inline constexpr std::string_view kTypeEnumDuplicateValue = "TYPE_ENUM_DUPLICATE_VALUE";
inline constexpr std::string_view kTypeEnumValueInvalid = "TYPE_ENUM_VALUE_INVALID";
inline constexpr std::string_view kTypeEnumValueAmbiguous = "TYPE_ENUM_VALUE_AMBIGUOUS";
inline constexpr std::string_view kTypeEnumDefaultNotInValues = "TYPE_ENUM_DEFAULT_NOT_IN_VALUES";
inline constexpr std::string_view kTypeLabelsInvalid = "TYPE_LABELS_INVALID";
inline constexpr std::string_view kTypeManagedInvalid = "TYPE_MANAGED_INVALID";
inline constexpr std::string_view kTypeManagedNotDatetime = "TYPE_MANAGED_NOT_DATETIME";
inline constexpr std::string_view kTypeManagedRequired = "TYPE_MANAGED_REQUIRED";

// 集合配置
inline constexpr std::string_view kCollectionYamlSyntax = "COLLECTION_YAML_SYNTAX";
inline constexpr std::string_view kCollectionNotMapping = "COLLECTION_NOT_MAPPING";
inline constexpr std::string_view kCollectionUnreadable = "COLLECTION_UNREADABLE";
inline constexpr std::string_view kCollectionEncoding = "COLLECTION_ENCODING";
inline constexpr std::string_view kCollectionAtRoot = "COLLECTION_AT_ROOT";
inline constexpr std::string_view kCollectionTypeMissing = "COLLECTION_TYPE_MISSING";
inline constexpr std::string_view kCollectionTypeNotFound = "COLLECTION_TYPE_NOT_FOUND";
inline constexpr std::string_view kCollectionTypeInvalid = "COLLECTION_TYPE_INVALID";
inline constexpr std::string_view kCollectionPrefixMissing = "COLLECTION_PREFIX_MISSING";
inline constexpr std::string_view kCollectionPrefixInvalid = "COLLECTION_PREFIX_INVALID";
inline constexpr std::string_view kCollectionPrefixDuplicate = "COLLECTION_PREFIX_DUPLICATE";
// 编号带文件夹的集合，它的前缀底下不能再挂别的前缀，否则两边会建出同一个编号。
inline constexpr std::string_view kCollectionPrefixOverlap = "COLLECTION_PREFIX_OVERLAP";
inline constexpr std::string_view kCollectionFormatInvalid = "COLLECTION_FORMAT_INVALID";
inline constexpr std::string_view kCollectionWidthInvalid = "COLLECTION_WIDTH_INVALID";
inline constexpr std::string_view kCollectionStorageUnknown = "COLLECTION_STORAGE_UNKNOWN";
inline constexpr std::string_view kCollectionRenderInvalid = "COLLECTION_RENDER_INVALID";

// 文档：结构问题。引擎没法安全地按键块改写，这类文档在应用里只读。
inline constexpr std::string_view kDocReadFailed = "DOC_READ_FAILED";
inline constexpr std::string_view kDocEncoding = "DOC_ENCODING";
inline constexpr std::string_view kDocFrontmatterMissing = "DOC_FRONTMATTER_MISSING";
inline constexpr std::string_view kDocFrontmatterUnterminated = "DOC_FRONTMATTER_UNTERMINATED";
inline constexpr std::string_view kDocFrontmatterEmpty = "DOC_FRONTMATTER_EMPTY";
inline constexpr std::string_view kDocFrontmatterBroken = "DOC_FRONTMATTER_BROKEN";
inline constexpr std::string_view kDocFrontmatterNotMapping = "DOC_FRONTMATTER_NOT_MAPPING";
inline constexpr std::string_view kDocFrontmatterNotBlock = "DOC_FRONTMATTER_NOT_BLOCK";
inline constexpr std::string_view kDocKeyNotScalar = "DOC_KEY_NOT_SCALAR";
inline constexpr std::string_view kDocKeyDuplicate = "DOC_KEY_DUPLICATE";
inline constexpr std::string_view kDocYamlTag = "DOC_YAML_TAG";
inline constexpr std::string_view kDocTypeMismatch = "DOC_TYPE_MISMATCH";

// 文档：内容问题，可以在属性面板里改；编号问题要到应用外改名。
inline constexpr std::string_view kDocFieldRequired = "DOC_FIELD_REQUIRED";
inline constexpr std::string_view kDocFieldInvalid = "DOC_FIELD_INVALID";
inline constexpr std::string_view kDocIdInvalid = "DOC_ID_INVALID";
inline constexpr std::string_view kDocPrefixMismatch = "DOC_PREFIX_MISMATCH";
inline constexpr std::string_view kDocIdDuplicate = "DOC_ID_DUPLICATE";
inline constexpr std::string_view kDocRefNotFound = "DOC_REF_NOT_FOUND";
// 引用指向的编号有墓碑：文档被引擎删除过，不是写错了号。只是警告。
inline constexpr std::string_view kDocRefDeleted = "DOC_REF_DELETED";
// 引用指向的编号同时被两篇以上文档占用，没法唯一确定指向谁。只是警告。
inline constexpr std::string_view kDocRefAmbiguous = "DOC_REF_AMBIGUOUS";
// 引用值连编号的形状都不是（比如写了句柄、单词）。只是警告。
inline constexpr std::string_view kDocRefInvalid = "DOC_REF_INVALID";
// 字段写了 of（或者没写、默认指向自己的类型），引用的编号也存在，但那一篇是别的类型的文档。只是警告。
inline constexpr std::string_view kDocRefTypeMismatch = "DOC_REF_TYPE_MISMATCH";
// 文件名上的编号有墓碑，但文件内容和删除时不一样：像是同名新建的，不接管旧身份，要到应用外改名或显式恢复身份。
inline constexpr std::string_view kDocIdRetired = "DOC_ID_RETIRED";
inline constexpr std::string_view kDocKeyUndeclared = "DOC_KEY_UNDECLARED";
// 以文档的编号命名的文件夹（那一篇的子项放在里面），却没有这一篇文档。只是警告，挂在集合上。
inline constexpr std::string_view kDocParentMissing = "DOC_PARENT_MISSING";

// 渲染时的警告
inline constexpr std::string_view kLinkUnavailable = "LINK_UNAVAILABLE";

}  // namespace issue_code

// 这个错误码属于“结构问题”：有它的文档在应用里只读，要到应用外修。
bool isStructuralIssue(std::string_view code);

}  // namespace tickink
