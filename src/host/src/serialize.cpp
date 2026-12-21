#include "tickink/host/serialize.hpp"

#include <functional>
#include <utility>

#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/types.hpp"

namespace tickink::host {

namespace {

nlohmann::json paramsToJson(const std::vector<Issue::Param>& params) {
    nlohmann::json out = nlohmann::json::object();
    for (const Issue::Param& param : params) out[param.first] = param.second;
    return out;
}

    nlohmann::json issuesToJson(const std::vector<Issue>& issues) {
        nlohmann::json out = nlohmann::json::array();
        for (const Issue& issue : issues) out.push_back(toJson(issue));
        return out;
    }

    // 依赖成环：环上的文档，和从入口出发回到入口的那条走法。
    nlohmann::json toJson(const TraceCycle& cycle) {
        return {{"members", cycle.members}, {"path", cycle.path}};
    }

    // 一个枚举字段的分布。没有时是 null。
    nlohmann::json toJson(const std::optional<FieldFacet>& facet) {
        if (!facet) return nullptr;
        nlohmann::json values = nlohmann::json::array();
        for (const FacetValue& value : facet->values) values.push_back({{"value", value.value}, {"count", value.count}});
    return {{"field", facet->field}, {"values", std::move(values)}, {"unset", facet->unset}};
}

}  // namespace

// 追溯里的一组：一篇的追溯和一批节点的追溯共用。
nlohmann::json toJson(const TraceGroup& group) {
    nlohmann::json items = nlohmann::json::array();
    for (const TraceRow& row : group.items) items.push_back(toJson(row));
    nlohmann::json inbound = nlohmann::json::array();
    for (const TraceGroup::Inbound& entry : group.inbound) {
        inbound.push_back({{"collection", entry.collection}, {"type", entry.holderType}, {"field", entry.field}});
    }
    const char* side = group.side == TraceGroup::Side::Upstream     ? "upstream"
                       : group.side == TraceGroup::Side::Downstream ? "downstream"
                                                                    : "related";
    const char* kind = group.kind == TraceGroup::Kind::Field    ? "field"
                       : group.kind == TraceGroup::Kind::Parent ? "parent"
                                                                : "children";
    nlohmann::json out = {
        {"key", group.key},
        {"side", side},
        {"kind", kind},
        {"holderType", group.holderType},
        {"field", group.field},
        {"targetType", group.targetType},
        {"collections", group.collections},
        {"inbound", std::move(inbound)},
        {"ids", group.ids ? nlohmann::json(*group.ids) : nlohmann::json(nullptr)},
        {"total", group.total},
        {"items", std::move(items)},
        {"distribution", toJson(group.distribution)},
        {"missing", group.missing},
    };
    // 只在环上时才带：没有这一项就是不在环上。
    if (group.cycle) out["cycle"] = toJson(*group.cycle);
    return out;
}

nlohmann::json toJson(const TraceRow& row) {
    return {
        {"id", row.id},
        {"title", row.title},
        {"type", row.type},
        {"collection", row.collection},
        {"folder", row.folder},
        {"state", row.state},
        {"hasErrors", row.hasErrors},
        {"expandable", row.expandable},
    };
}

nlohmann::json toJson(const std::vector<TraceRow>& rows) {
    nlohmann::json items = nlohmann::json::array();
    for (const TraceRow& row : rows) items.push_back(toJson(row));
    return {{"items", std::move(items)}};
}

nlohmann::json toJson(const DocumentTrace& trace) {
    nlohmann::json groups = nlohmann::json::array();
    for (const TraceGroup& group : trace.groups) groups.push_back(toJson(group));
    return {{"groups", std::move(groups)}};
}

nlohmann::json toJson(const std::vector<NodeTrace>& traces) {
    nlohmann::json items = nlohmann::json::array();
    for (const NodeTrace& trace : traces) {
        nlohmann::json groups = nlohmann::json::array();
        for (const TraceGroup& group : trace.trace.groups) groups.push_back(toJson(group));
        items.push_back({{"id", trace.id}, {"groups", std::move(groups)}});
    }
    return {{"items", std::move(items)}};
}

nlohmann::json toJson(const RelationTrace& trace) {
    nlohmann::json relation = {
        {"type", trace.type},
        {"field", trace.field},
        {"list", trace.list},
        {"targetType", trace.targetType},
    };
    if (trace.trace) relation["trace"] = traceName(*trace.trace);

    nlohmann::json groups = nlohmann::json::array();
    for (const RelationTrace::Group& group : trace.groups) {
        nlohmann::json out = {{"id", group.id}, {"total", group.total}, {"holders", group.holders}};
        // 只在要了分布时才有。
        if (group.distribution) out["distribution"] = toJson(group.distribution);
        groups.push_back(std::move(out));
    }
    nlohmann::json missing = nlohmann::json::array();
    for (const RelationTrace::Missing& entry : trace.missing) missing.push_back({{"id", entry.id}, {"ref", entry.ref}});
    nlohmann::json cycles = nlohmann::json::array();
    for (const TraceCycle& cycle : trace.cycles) cycles.push_back(toJson(cycle));

    return {
        {"relation", std::move(relation)},
        {"groups", std::move(groups)},
        {"unset", trace.unset},
        {"uncovered", trace.uncovered},
        {"missing", std::move(missing)},
        {"cycles", std::move(cycles)},
    };
}

nlohmann::json toJson(const Issue& issue) {
    return {
        {"severity", issue.isError() ? "error" : "warning"},
        {"file", issue.file},
        {"line", issue.line},
        {"code", issue.code},
        {"params", paramsToJson(issue.params)},
        {"detail", issue.detail},
    };
}

nlohmann::json toJson(const ConfigValue& value) {
    switch (value.kind) {
        case ConfigValue::Kind::Null: return nullptr;
        case ConfigValue::Kind::Sequence: {
            nlohmann::json out = nlohmann::json::array();
            for (const ConfigValue& item : value.sequence) out.push_back(toJson(item));
            return out;
        }
        case ConfigValue::Kind::Mapping: {
            nlohmann::json out = nlohmann::json::object();
            for (const auto& entry : value.mapping) out[entry.first] = toJson(entry.second);
            return out;
        }
        case ConfigValue::Kind::Scalar: break;
    }

    // 块标量（| 和 >）写出来就是一段文字，不看它像不像数字。
    if (value.style != ScalarStyle::Plain) return value.text;
    switch (classifyScalar(value.text)) {
        case ScalarType::Null: return nullptr;
        case ScalarType::Boolean: return *parseBoolean(value.text);
        case ScalarType::Integer: return parseNumber(value.text)->asInteger;
        case ScalarType::Float: return parseNumber(value.text)->asReal;
        case ScalarType::String: break;
    }
    return value.text;
}

nlohmann::json fieldToJson(const ConfigValue& value, const FieldDef& field) {
    std::optional<std::vector<std::string>> list;
    // strings 在文件里写成单个值时也归成数组：前端只认一种形状。
    if (field.type == FieldType::Refs) list = value.stringList();
    if (field.type == FieldType::Strings) list = value.stringItems();
    if (list) {
        nlohmann::json out = nlohmann::json::array();
        for (const std::string& item : *list) out.push_back(item);
        return out;
    }
    // 数字和布尔按数值给，其余都是字符串：日期、时间、枚举取值、编号在文件里本来就是文本。
    if (value.isScalar() && !value.isNullish()) {
        if (field.type == FieldType::Number) {
            if (auto number = parseNumber(value.text)) {
                return number->integer ? nlohmann::json(number->asInteger) : nlohmann::json(number->asReal);
            }
        }
        if (field.type == FieldType::Boolean) {
            if (auto flag = parseBoolean(value.text)) return *flag;
        }
        return value.text;
    }
    return toJson(value);
}

nlohmann::json toJson(const TypeDef& type, std::string_view lang) {
    nlohmann::json fields = nlohmann::json::array();
    for (const FieldDef& field : type.fields) {
        nlohmann::json labels = nlohmann::json::object();
        for (const std::string& value : field.values) labels[value] = field.valueLabel(value, lang);

        nlohmann::json entry = {
            {"name", field.name},
            {"type", fieldName(field.type)},
            {"required", field.required},
            {"label", field.labelFor(lang)},
        };
        if (field.default_) entry["default"] = fieldToJson(*field.default_, field);
        if (field.of) entry["of"] = *field.of;
        if (!field.values.empty()) entry["values"] = field.values;
        if (!labels.empty()) entry["labels"] = std::move(labels);
        switch (field.managed) {
            case Managed::Created: entry["managed"] = "created"; break;
            case Managed::Updated: entry["managed"] = "updated"; break;
            case Managed::None: break;
        }
        // 新建的三个提示只送写了的：前端没读到，就是不问、不占位、不聚焦。占位值按界面语言解析，
        // 这个语言没有文本时干脆不送，让新建的表单去问，而不是送去一个空值。
        if (field.ask) entry["ask"] = true;
        if (field.focus) entry["focus"] = true;
        if (field.placeholder) {
            if (const std::optional<std::string> text = field.placeholder->resolve(lang)) entry["placeholder"] = *text;
        }
        // 追溯的两个声明同样只送写了的：判断是界面按它们算的，没读到就是不下判断。
        if (field.trace) entry["trace"] = traceName(*field.trace);
        if (field.done) entry["done"] = *field.done;
        fields.push_back(std::move(entry));
    }

    nlohmann::json out = {
        {"name", type.name},
        {"label", type.labelFor(lang)},
        {"valid", type.valid()},
        {"fields", std::move(fields)},
        {"issues", issuesToJson(type.issues)},
    };
    if (type.attachments) out["attachments"] = *type.attachments;
    if (type.bodyTemplate) out["bodyTemplate"] = *type.bodyTemplate;
    if (!type.sections.empty()) out["sections"] = type.sections;
    return out;
}

nlohmann::json toJson(const CollectionDef& collection, std::string_view /*lang*/) {
    std::function<nlohmann::json(const std::vector<FolderInfo>&)> folders = [&](const auto& items) {
        nlohmann::json out = nlohmann::json::array();
        for (const FolderInfo& item : items) {
            out.push_back({{"path", item.path}, {"docCount", item.docCount}, {"children", folders(item.children)}});
        }
        return out;
    };

    return {
        {"name", collection.name},
        {"type", collection.typeName},
        {"idPrefix", collection.idPrefix},
        {"idWidth", collection.idWidth},
        // 编号由哪几块拼成。库只记“带不带文件夹”，这里按配置里的写法回出去。
        {"idFormat",
         collection.idFromFolder ? nlohmann::json::array({"prefix", "folder", "number"})
                                 : nlohmann::json::array({"prefix", "number"})},
        {"storage", collection.storage},
        {"defaultView", collection.defaultView},
        {"views", toJson(collection.views)},
        {"render", {{"rawHtml", collection.rawHtml}}},
        {"configError", collection.configError},
        {"docCount", collection.docCount},
        {"folders", folders(collection.folders)},
        {"issues", issuesToJson(collection.issues)},
    };
}

nlohmann::json toJson(const DocumentData& doc, const TypeDef* type, std::string_view lang) {
    (void)lang;
    nlohmann::json fields = nlohmann::json::object();
    if (doc.frontmatter != nullptr) {
        for (const frontmatter::KeyBlock& block : doc.frontmatter->blocks) {
            if (block.key == "tags" || block.key == "type") continue;
            const FieldDef* field = type != nullptr ? type->field(block.key) : nullptr;
            // 重复的键只给第一个。
            if (fields.contains(block.key)) continue;
            fields[block.key] = field != nullptr ? fieldToJson(block.value, *field) : toJson(block.value);
        }
    }

    nlohmann::json tags = nlohmann::json::array();
    for (const std::string& tag : doc.tags) tags.push_back(tag);

    return {
        {"id", doc.id},
        {"rev", doc.rev},
        {"collection", doc.collection},
        {"folder", doc.folder},
        {"path", doc.path},
        {"type", doc.typeName},
        {"title", doc.title},
        {"tags", std::move(tags)},
        {"fields", std::move(fields)},
        {"editable", doc.editable},
        {"configError", doc.configError},
        {"hasErrors", doc.hasErrors()},
        {"issues", issuesToJson(doc.issues)},
    };
}

nlohmann::json toJson(const LibraryInfo& library, std::string_view lang) {
    nlohmann::json collections = nlohmann::json::array();
    for (const CollectionDef& collection : library.collections) collections.push_back(toJson(collection, lang));
    return {
        {"path", library.path},
        {"name", library.name},
        {"collections", std::move(collections)},
        {"issues", issuesToJson(library.issues)},
    };
}

}  // namespace tickink::host
