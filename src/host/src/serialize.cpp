#include "tickink/host/serialize.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <utility>
#include <vector>

#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink::host {

namespace {

const char* editabilityText(DocEditability value) {
    switch (value) {
        case DocEditability::Editable: return "editable";
        case DocEditability::ReadOnly: return "readonly";
        case DocEditability::ConfigError: return "configError";
    }
    return "readonly";
}

nlohmann::json paramsToJson(const std::vector<Issue::Param>& params) {
    nlohmann::json out = nlohmann::json::object();
    for (const Issue::Param& param : params) out[param.first] = param.second;
    return out;
}

// extensions 恒为对象：没有扩展键时是 {}，前端不用判空。值是干净的 FieldValue，不混进行号。
nlohmann::json extensionsJson(const FieldValue& extensions) {
    nlohmann::json out = nlohmann::json::object();
    if (extensions.isMapping()) {
        for (const auto& entry : extensions.mapping) out[entry.first] = toJson(entry.second);
    }
    return out;
}

// extensionLines 同样恒为对象：键是扩展键的名字，值是它在类型文件里的行号（从 1 数），语义报问题要落到那一行。
nlohmann::json extensionLinesJson(const std::map<std::string, int>& lines) {
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [key, line] : lines) out[key] = line;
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

// 一句判断的求值。met 显式分成三个值写，不指望 nlohmann 认得 std::optional：它认不认取决于版本和编译器。
nlohmann::json judgmentJson(const JudgmentResult& judgment) {
    nlohmann::json out = {
        {"met", judgment.met ? nlohmann::json(*judgment.met) : nlohmann::json(nullptr)},
        {"total", judgment.total},
        {"hit", judgment.hit},
    };
    // 句子和类型声明对不上时另带原因；其余判不了（没写值、切不出、锚点解析不出来）不带。
    if (judgment.problem) out["problem"] = judgmentProblemName(*judgment.problem);
    return out;
}

// 一篇的到了没到：到了没有，和指着它的准则里满足、判不了的篇数。
nlohmann::json reachedJson(const ReachedResult& reached) {
    return {{"reached", reached.reached}, {"total", reached.total}, {"met", reached.met}, {"unjudged", reached.unjudged}};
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
                       : group.kind == TraceGroup::Kind::Links  ? "links"
                                                                : "children";
    nlohmann::json out = {
        {"key", group.key},
        {"side", side},
        {"kind", kind},
        {"holderType", group.holderType},
        {"field", group.field},
        {"targetTypes", group.targetTypes},
        {"collections", group.collections},
        {"inbound", std::move(inbound)},
        {"ids", group.ids ? nlohmann::json(*group.ids) : nlohmann::json(nullptr)},
        {"total", group.total},
        {"nonDropped", group.nonDropped},
        {"items", std::move(items)},
        {"lifecycleDistribution", toJson(group.lifecycleDistribution)},
        {"missing", group.missing},
    };
    nlohmann::json missingInfo = nlohmann::json::array();
    for (const TraceGroup::MissingInfo& entry : group.missingInfo) {
        missingInfo.push_back({{"ref", entry.ref}, {"reason", entry.reason}, {"target", entry.target}});
    }
    out["missingInfo"] = std::move(missingInfo);
    // 只在环上时才带：没有这一项就是不在环上。
    if (group.cycle) out["cycle"] = toJson(*group.cycle);
    // 只在字段声明了 independent 时才带：没有这一项就是不判。
    if (group.overlap) out["overlap"] = *group.overlap;
    // 只在带 judgment 字段的类型按条件取的入向组上才有。
    if (group.judged) {
        out["judged"] = {{"met", group.judged->met}, {"unmet", group.judged->unmet}, {"unjudged", group.judged->unjudged}};
    }
    // 和 judged 一起给，这一篇作废时不带。
    if (group.reached) out["reached"] = reachedJson(*group.reached);
    // 下面几样是引擎算好的判断，界面只读。进展按列的类型里每个写了 done 的枚举字段各一份；
    // 阻塞和还没做完只在判了的时候带。这一篇作废时都是零值。
    nlohmann::json progress = nlohmann::json::array();
    for (const TraceGroup::Progress& entry : group.progress) {
        progress.push_back({{"field", entry.field}, {"done", entry.done}, {"total", entry.total}});
    }
    out["progress"] = std::move(progress);
    out["uncovered"] = group.uncovered;
    out["unsourced"] = group.unsourced;
    if (group.blocked) out["blocked"] = *group.blocked;
    if (group.pending) out["pending"] = *group.pending;
    return out;
}

nlohmann::json toJson(const TraceRow& row) {
    nlohmann::json out = {
        {"id", row.id},
        {"number", row.number},
        {"canHaveChildren", row.canHaveChildren},
        {"childFolder", row.childFolder},
        {"title", row.title},
        {"type", row.type},
        {"collection", row.collection},
        {"folder", row.folder},
        {"lifecycle", row.lifecycle},
        {"dropped", row.dropped},
        {"hasErrors", row.hasErrors},
        {"expandable", row.expandable},
    };
    if (row.value) out["value"] = *row.value;
    // 只在类型有且只有一个 judgment 字段的文档上才有。没有这一项就是不下判断。
    if (row.judgment) out["judgment"] = judgmentJson(*row.judgment);
    // 只在这一篇是准则指着的目标、而且它不作废时才有。
    if (row.reached) out["reached"] = reachedJson(*row.reached);
    return out;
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
        {"targetTypes", trace.targetTypes},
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
    for (const RelationTrace::Missing& entry : trace.missing) {
        missing.push_back({{"id", entry.id}, {"ref", entry.ref}, {"reason", entry.reason}, {"target", entry.target}});
    }
    nlohmann::json cycles = nlohmann::json::array();
    for (const TraceCycle& cycle : trace.cycles) cycles.push_back(toJson(cycle));

    nlohmann::json out = {
        {"relation", std::move(relation)},
        {"groups", std::move(groups)},
        {"unset", trace.unset},
        {"unreferenced", trace.unreferenced},
        {"missing", std::move(missing)},
        {"cycles", std::move(cycles)},
    };
    // 只在关系写在带 judgment 字段的类型上时才有。
    if (trace.unmet) out["unmet"] = *trace.unmet;
    if (trace.unreached) out["unreached"] = *trace.unreached;
    return out;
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

nlohmann::json toJson(const FieldValue& value) {
    switch (value.kind) {
        case FieldValue::Kind::Null: return nullptr;
        case FieldValue::Kind::String: return value.text;
        case FieldValue::Kind::Number: {
            if (const std::optional<Number> number = parseNumber(value.text)) {
                return number->integer ? nlohmann::json(number->asInteger) : nlohmann::json(number->asReal);
            }
            return value.text;
        }
        case FieldValue::Kind::Boolean: return value.text == "true";
        case FieldValue::Kind::Sequence: {
            nlohmann::json out = nlohmann::json::array();
            for (const FieldValue& item : value.sequence) out.push_back(toJson(item));
            return out;
        }
        case FieldValue::Kind::Mapping: {
            nlohmann::json out = nlohmann::json::object();
            for (const auto& entry : value.mapping) out[entry.first] = toJson(entry.second);
            return out;
        }
    }
    return nullptr;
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
        if (field.default_) entry["default"] = toJson(*field.default_);
        if (!field.of.empty()) entry["of"] = field.of;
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
        // 追溯的声明只送写了的；role 不是声明，是引擎从 done 和 dropped 推出来的生命周期字段，界面靠它认状态。
        // 判断是读的时候现算、挂在组和行上的，这里的几样只用来配色和认字段。
        if (field.trace) entry["trace"] = traceName(*field.trace);
        if (field.role != Role::None) entry["role"] = roleName(field.role);
        if (field.done) entry["done"] = *field.done;
        if (field.dropped) entry["dropped"] = *field.dropped;
        if (field.independent) {
            entry["independent"] = nlohmann::json{{"by", field.independent->by}, {"from", field.independent->from}};
        }
        // symmetric 恒有：false 就是没写。extensions 和 extensionLines 恒为对象，空时是 {}，前端不用判空。
        entry["symmetric"] = field.symmetric;
        entry["extensions"] = extensionsJson(field.extensions);
        entry["extensionLines"] = extensionLinesJson(field.extensionLines);
        fields.push_back(std::move(entry));
    }

    // file 是类型文件相对库根的路径：语义层报类型声明上的问题时拿它配 extensionLines 的行号，不用自己猜路径。
    nlohmann::json out = {
        {"name", type.name},
        {"label", type.labelFor(lang)},
        {"valid", type.valid()},
        {"file", type.file},
        {"fields", std::move(fields)},
        {"issues", issuesToJson(type.issues)},
    };
    if (type.attachments) out["attachments"] = *type.attachments;
    if (type.bodyTemplate) out["bodyTemplate"] = *type.bodyTemplate;
    if (!type.sections.empty()) out["sections"] = type.sections;
    // 一级键的透传同样恒为对象，和字段上的一样。
    out["extensions"] = extensionsJson(type.extensions);
    out["extensionLines"] = extensionLinesJson(type.extensionLines);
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

nlohmann::json toJson(const DocSummary& doc, std::string_view /*lang*/) {
    nlohmann::json fields = nlohmann::json::object();
    for (const auto& entry : doc.fields) fields[entry.first] = toJson(entry.second);

    nlohmann::json tags = nlohmann::json::array();
    for (const std::string& tag : doc.tags) tags.push_back(tag);

    nlohmann::json out = {
        {"id", doc.id},
        {"number", doc.number},
        {"canHaveChildren", doc.canHaveChildren},
        {"childFolder", doc.childFolder},
        {"parentNumber", doc.parentNumber},
        {"rev", doc.rev},
        {"collection", doc.collection},
        {"folder", doc.folder},
        {"path", doc.path},
        {"type", doc.typeName},
        {"title", doc.title},
        {"tags", std::move(tags)},
        {"fields", std::move(fields)},
        {"editability", editabilityText(doc.editability)},
        {"hasErrors", doc.hasErrors()},
        {"issues", issuesToJson(doc.issues)},
    };
    // 两样现算的求值，只在列表的每一行上才有（query 给当前页填的）；别的入口不带这一项。
    if (doc.judgment) out["judgment"] = judgmentJson(*doc.judgment);
    if (doc.reached) out["reached"] = reachedJson(*doc.reached);
    return out;
}

namespace {

// 直接往 JSON 正文里写的笔。字符串的转义和 nlohmann 的 dump 一致：引号、反斜杠和控制字符转义，其余照抄；
// 非法 UTF-8 换成替换字符，和 sendJson 兜底的规则相同。数字借 nlohmann 写出同样的文字。
class JsonWriter {
public:
    void raw(std::string_view text) { out_.append(text); }

    void string(std::string_view text) {
        if (!isValidUtf8(text)) {
            // dump 的结果自带两头的引号。
            out_.append(nlohmann::json(std::string(text)).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
            return;
        }
        out_.push_back('"');
        for (const char ch : text) {
            const auto byte = static_cast<unsigned char>(ch);
            switch (byte) {
                case '"': out_.append("\\\""); break;
                case '\\': out_.append("\\\\"); break;
                case '\b': out_.append("\\b"); break;
                case '\f': out_.append("\\f"); break;
                case '\n': out_.append("\\n"); break;
                case '\r': out_.append("\\r"); break;
                case '\t': out_.append("\\t"); break;
                default:
                    if (byte < 0x20) {
                        static const char* kHex = "0123456789abcdef";
                        out_.append("\\u00");
                        out_.push_back(kHex[byte >> 4]);
                        out_.push_back(kHex[byte & 15]);
                    } else {
                        out_.push_back(ch);
                    }
            }
        }
        out_.push_back('"');
    }

    // 和 toJson(const FieldValue&) 同一个形状。
    void value(const FieldValue& field) {
        switch (field.kind) {
            case FieldValue::Kind::Null: raw("null"); break;
            case FieldValue::Kind::String: string(field.text); break;
            case FieldValue::Kind::Number: {
                if (const std::optional<Number> number = parseNumber(field.text)) {
                    raw(number->integer ? nlohmann::json(number->asInteger).dump() : nlohmann::json(number->asReal).dump());
                } else {
                    string(field.text);
                }
                break;
            }
            case FieldValue::Kind::Boolean: raw(field.text == "true" ? "true" : "false"); break;
            case FieldValue::Kind::Sequence: {
                raw("[");
                bool first = true;
                for (const FieldValue& item : field.sequence) {
                    if (!first) raw(",");
                    first = false;
                    value(item);
                }
                raw("]");
                break;
            }
            case FieldValue::Kind::Mapping: {
                raw("{");
                bool first = true;
                for (const auto& entry : field.mapping) {
                    if (!first) raw(",");
                    first = false;
                    string(entry.first);
                    raw(":");
                    value(entry.second);
                }
                raw("}");
                break;
            }
        }
    }

    std::string take() { return std::move(out_); }

private:
    std::string out_;
};

// 键按字典序写，和先建 nlohmann 的树再 dump 出来的一样（它的对象是有序的 map）：同一份投影两种写法逐字节相同。
template <typename Entry>
std::vector<const Entry*> sortedByKey(const std::vector<Entry>& entries) {
    std::vector<const Entry*> out;
    out.reserve(entries.size());
    for (const Entry& entry : entries) out.push_back(&entry);
    std::sort(out.begin(), out.end(), [](const Entry* a, const Entry* b) { return a->first < b->first; });
    return out;
}

}  // namespace

std::string projectionToJsonText(const Projection& projection) {
    JsonWriter out;
    out.raw(R"({"docs":[)");
    bool firstDoc = true;
    for (const ProjectionDoc& doc : projection.docs) {
        if (!firstDoc) out.raw(",");
        firstDoc = false;
        out.raw(R"({"collection":)");
        out.string(doc.collection);
        // fieldLines 只在文件里有这个键时才有。
        out.raw(R"(,"fieldLines":{)");
        bool first = true;
        for (const auto* entry : sortedByKey(doc.fieldLines)) {
            if (!first) out.raw(",");
            first = false;
            out.string(entry->first);
            out.raw(":");
            out.raw(std::to_string(entry->second));
        }
        // fields 只含请求的字段，键不省略：没写的值就是 null。
        out.raw(R"(},"fields":{)");
        first = true;
        for (const auto* entry : sortedByKey(doc.fields)) {
            if (!first) out.raw(",");
            first = false;
            out.string(entry->first);
            out.raw(":");
            out.value(entry->second);
        }
        out.raw(R"(},"id":)");
        out.string(doc.id);
        out.raw(R"(,"number":)");
        out.string(doc.number);
        out.raw(R"(,"path":)");
        out.string(doc.path);
        out.raw(R"(,"type":)");
        out.string(doc.type);
        out.raw("}");
    }
    out.raw(R"(],"relations":[)");
    bool firstRelation = true;
    for (const ProjectionRelation& relation : projection.relations) {
        if (!firstRelation) out.raw(",");
        firstRelation = false;
        out.raw(R"({"edges":[)");
        bool first = true;
        for (const auto& [holder, target] : relation.edges) {
            if (!first) out.raw(",");
            first = false;
            out.raw("[");
            out.string(holder);
            out.raw(",");
            out.string(target);
            out.raw("]");
        }
        out.raw(R"(],"relation":)");
        out.string(relation.relation);
        out.raw("}");
    }
    out.raw("]}");
    return out.take();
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

namespace {

// 候选的一项：写进句子里的那段文字和它的显示名。
nlohmann::json optionList(const std::vector<JudgmentOption>& list) {
    nlohmann::json out = nlohmann::json::array();
    for (const JudgmentOption& item : list) out.push_back({{"value", item.value}, {"label", item.label}});
    return out;
}

// 一个枚举字段和它的取值。
nlohmann::json fieldList(const std::vector<JudgmentFieldOption>& list) {
    nlohmann::json out = nlohmann::json::array();
    for (const JudgmentFieldOption& item : list) {
        out.push_back({{"value", item.value}, {"label", item.label}, {"values", optionList(item.values)}});
        // 声明了 done 才带：控件拿它当默认勾选的取值。
        if (!item.done.empty()) out.back()["done"] = item.done;
    }
    return out;
}

// 一个引用和它能配的 where 字段。
nlohmann::json linkList(const std::vector<JudgmentLinkOption>& list) {
    nlohmann::json out = nlohmann::json::array();
    for (const JudgmentLinkOption& item : list) {
        out.push_back({{"value", item.value}, {"label", item.label}, {"wheres", fieldList(item.wheres)}});
    }
    return out;
}

}  // namespace

nlohmann::json toJson(const std::vector<JudgmentTypeOption>& options) {
    nlohmann::json out = nlohmann::json::array();
    for (const JudgmentTypeOption& option : options) {
        nlohmann::json item = {
            {"value", option.value},
            {"label", option.label},
            {"enums", fieldList(option.enums)},
            {"links", linkList(option.links)},
            {"incoming", linkList(option.incoming)},
        };
        // 有合法的锚点时才带：前端据此出范围那个下拉，没有这一项就是只能选全库。
        if (!option.scopes.empty()) item["scopes"] = optionList(option.scopes);
        out.push_back(std::move(item));
    }
    return out;
}

}  // namespace tickink::host
