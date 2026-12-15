#include "tickink/library/collection.hpp"

#include "tickink/frontmatter/yaml.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/scalar.hpp"

namespace tickink {

bool isIdPrefix(std::string_view text) {
    if (text.empty() || text.size() > 4) return false;
    const auto isUpper = [](char c) { return c >= 'A' && c <= 'Z'; };
    const auto isUpperOrDigit = [isUpper](char c) { return isUpper(c) || (c >= '0' && c <= '9'); };
    if (!isUpper(text.front())) return false;
    for (const char c : text) {
        if (!isUpperOrDigit(c)) return false;
    }
    return true;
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
                                          "'idPrefix' must be 1 to 4 characters: an uppercase letter, then uppercase letters or digits")
                                 .with("prefix", value->isScalar() ? value->text : std::string()));
        }
    } else {
        issues.push_back(Issue::error(issue_code::kCollectionPrefixMissing, std::string(file), 1,
                                      "collection.yaml has no 'idPrefix'"));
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
