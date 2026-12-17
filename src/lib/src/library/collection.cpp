#include "tickink/library/collection.hpp"

#include "tickink/frontmatter/yaml.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/scalar.hpp"

namespace tickink {

bool isIdPrefix(std::string_view text) {
    return text.size() <= kMaxIdPrefixLength && isPrefixPart(text);
}

bool isIdWidth(std::int64_t width) {
    return width >= 1 && width <= kMaxIdWidth;
}

bool isRegisteredStorage(std::string_view name) {
    return name == "folder";
}

CollectionConfig loadCollection(std::string_view text, std::string_view file) {
    CollectionConfig config;

    std::vector<Issue> issues;
    const ConfigValue root = frontmatter::parseConfig(text, std::string(file), issue_code::kCollectionYamlSyntax,
                                                      issue_code::kCollectionEncoding, issues);
    if (!root.isMapping()) {
        if (issues.empty()) {
            issues.push_back(
                Issue::error(issue_code::kCollectionNotMapping, std::string(file), 1, "collection.yaml must be a mapping"));
        }
        config.issues = std::move(issues);
        return config;
    }

    if (const ConfigValue* value = root.find("type"); value && !value->isNullish()) {
        if (value->isScalar()) {
            config.typeName = value->text;
        } else {
            issues.push_back(Issue::error(issue_code::kCollectionTypeMissing, std::string(file),
                                          Issue::toLine(value->line), "'type' must be the name of a type"));
        }
    } else {
        issues.push_back(Issue::error(issue_code::kCollectionTypeMissing, std::string(file), 1,
                                      "collection.yaml has no 'type'"));
    }

    if (const ConfigValue* value = root.find("idPrefix"); value && !value->isNullish()) {
        if (value->isScalar() && isIdPrefix(value->text)) {
            config.idPrefix = value->text;
        } else {
            issues.push_back(Issue::error(issue_code::kCollectionPrefixInvalid, std::string(file),
                                          Issue::toLine(value->line),
                                          "'idPrefix' must be 1 to 32 characters: an uppercase letter, then uppercase "
                                          "letters, digits or hyphens")
                                 .with("prefix", value->isScalar() ? value->text : std::string()));
        }
    } else {
        issues.push_back(Issue::error(issue_code::kCollectionPrefixMissing, std::string(file), 1,
                                      "collection.yaml has no 'idPrefix'"));
    }

    if (const ConfigValue* value = root.find("idFormat"); value && !value->isNullish()) {
        // 只有两种写法：前缀加序号，或者中间再夹上所在的文件夹。
        if (value->isScalar() && value->text == kIdFormatFolder) {
            config.idFromFolder = true;
        } else if (!value->isScalar() || value->text != kIdFormatPlain) {
            issues.push_back(Issue::error(issue_code::kCollectionFormatInvalid, std::string(file),
                                          Issue::toLine(value->line), "'idFormat' must be one of the two accepted shapes")
                                 .with("value", value->isScalar() ? value->text : std::string()));
        }
    }

    if (const ConfigValue* value = root.find("idWidth"); value && !value->isNullish()) {
        // 只认不加引号的整数：带引号的是字符串，和别的配置项一样不当数字用。
        bool valid = false;
        std::int64_t width = 0;
        if (value->isScalar() && value->style == ScalarStyle::Plain && classifyScalar(value->text) == ScalarType::Integer) {
            const std::optional<Number> parsed = parseNumber(value->text);
            valid = parsed && parsed->integer && isIdWidth(parsed->asInteger);
            if (valid) width = parsed->asInteger;
        }
        if (valid) {
            config.idWidth = static_cast<int>(width);
        } else {
            issues.push_back(Issue::error(issue_code::kCollectionWidthInvalid, std::string(file), Issue::toLine(value->line),
                                          "'idWidth' must be an integer from 1 to " + std::to_string(kMaxIdWidth))
                                 .with("value", value->isScalar() ? value->text : std::string()));
        }
    }

    config.storage = "folder";
    if (const ConfigValue* value = root.find("storage"); value && !value->isNullish()) {
        if (value->isScalar()) config.storage = value->text;
        if (!isRegisteredStorage(config.storage)) {
            issues.push_back(Issue::error(issue_code::kCollectionStorageUnknown, std::string(file),
                                          Issue::toLine(value->line), "unknown storage backend")
                                 .with("storage", config.storage));
        }
    }

    if (const ConfigValue* value = root.find("render"); value && value->isMapping()) {
        if (const ConfigValue* flag = value->find("rawHtml"); flag && !flag->isNullish()) {
            const std::optional<bool> parsed = flag->isScalar() ? parseBoolean(flag->text) : std::nullopt;
            if (parsed) {
                config.rawHtml = *parsed;
            } else {
                issues.push_back(Issue::error(issue_code::kCollectionRenderInvalid, std::string(file),
                                              Issue::toLine(flag->line), "'rawHtml' must be true or false"));
            }
        }
    }

    if (const ConfigValue* value = root.find("defaultView"); value && value->isScalar()) {
        config.defaultView = value->text;
    }
    if (const ConfigValue* value = root.find("views")) config.views = *value;

    config.issues = std::move(issues);
    return config;
}

}  // namespace tickink
