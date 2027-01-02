#include "tickink/host/http.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "tickink/host/serialize.hpp"
#include "tickink/library/projection.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/lang.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/types.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/process.hpp"

namespace tickink::host {

namespace {


void requireUtf8(const std::string& text, const std::string& name) {
    if (!isValidUtf8(text)) {
        throwError(errors::kBadRequest, "'" + name + "' is not valid UTF-8", {{"param", name}});
    }
}

std::string requireParam(const httplib::Request& req, const char* name) {
    const std::string value = req.get_param_value(name);
    if (value.empty()) throwError(errors::kBadRequest, std::string("'") + name + "' is required", {{"param", name}});
    requireUtf8(value, name);
    return value;
}

nlohmann::json parseJsonBody(const httplib::Request& req) {
    if (req.body.empty()) return nlohmann::json::object();
    try {
        return nlohmann::json::parse(req.body);
    } catch (const nlohmann::json::exception& e) {
        throwError(errors::kBadRequest, std::string("the request body is not valid JSON: ") + e.what());
    }
}

// JSON 里的字符串列表（值本身）。每一项先查编码：错误对象要原样带得上它们。
std::vector<std::string> stringListValue(const nlohmann::json& value, const char* key) {
    std::vector<std::string> out;
    if (value.is_null()) return out;
    if (!value.is_array()) {
        throwError(errors::kBadRequest, std::string("'") + key + "' must be a list of strings", {{"param", key}});
    }
    for (const nlohmann::json& item : value) {
        if (!item.is_string()) {
            throwError(errors::kBadRequest, std::string("'") + key + "' must be a list of strings", {{"param", key}});
        }
        std::string text = item.get<std::string>();
        requireUtf8(text, key);
        out.push_back(std::move(text));
    }
    return out;
}

// JSON 的值 → 库边界上的字段值。和字段类型无关：数字和布尔保留它们的文本形态，写进文件时由编码器决定要不要加引号。
FieldValue jsonToValue(const nlohmann::json& value, const std::string& field) {
    switch (value.type()) {
        case nlohmann::json::value_t::string:
            return FieldValue::makeString(value.get<std::string>());
        case nlohmann::json::value_t::boolean:
            return FieldValue::makeBoolean(value.get<bool>());
        case nlohmann::json::value_t::number_integer:
        case nlohmann::json::value_t::number_unsigned:
        case nlohmann::json::value_t::number_float:
            // 最短往返表示：1.0 会写成 1。
            return FieldValue::makeNumber(value.dump());
        case nlohmann::json::value_t::array: {
            FieldValue::Sequence items;
            for (const nlohmann::json& item : value) {
                if (!item.is_string()) {
                    throwError(errors::kBadRequest, "'" + field + "' must be a list of strings", {{"field", field}});
                }
                items.push_back(FieldValue::makeString(item.get<std::string>()));
            }
            return FieldValue::makeSequence(std::move(items));
        }
        default:
            throwError(errors::kBadRequest, "'" + field + "' must be a string, a number, a boolean or a list",
                       {{"field", field}});
    }
}

// fields 里的 null 表示删除这个键。allowNull 为假时（新建）拒绝。
std::vector<std::pair<std::string, std::optional<FieldValue>>> parseFields(const nlohmann::json& fields,
                                                                           bool allowNull) {
    std::vector<std::pair<std::string, std::optional<FieldValue>>> out;
    for (auto entry = fields.begin(); entry != fields.end(); ++entry) {
        if (entry.key().empty()) throwError(errors::kBadRequest, "a field name must not be empty", {{"param", "fields"}});
        if (entry.value().is_null()) {
            if (!allowNull) {
                throwError(errors::kBadRequest, "'" + entry.key() + "' cannot be null", {{"field", entry.key()}});
            }
            out.emplace_back(entry.key(), std::nullopt);
            continue;
        }
        out.emplace_back(entry.key(), jsonToValue(entry.value(), entry.key()));
    }
    return out;
}

// 一篇文档的形状。GET /api/doc 带正文和原始文件；新建和保存的响应不带（withText 为假）：
// 前端只从里面取 rev、issues 和托管字段，正文是它自己刚发出去的，不必每次保存再传一遍。
nlohmann::json documentToJson(const Library::DocumentContent& content, std::string_view lang, bool withText) {
    nlohmann::json out = toJson(*content.data, lang);
    if (!withText) return out;
    // 文件不是合法的 UTF-8 时放不进 JSON，这两项就给空值；问题已经在 issues 里报了。
    const bool encodable = isValidUtf8(content.raw);
    out["body"] = encodable ? nlohmann::json(content.body) : nlohmann::json(nullptr);
    out["raw"] = encodable ? nlohmann::json(content.raw) : nlohmann::json(nullptr);
    return out;
}

void handleCreate(const httplib::Request& req, httplib::Response& res, Library& library) {
    const nlohmann::json body = parseJsonBody(req);
    if (!body.is_object()) throwError(errors::kBadRequest, "the request body must be a JSON object");
    // fields 可以不写，写成 null 也当没写；别的形状是请求写错了。
    const auto fieldsJson = body.find("fields");
    if (fieldsJson != body.end() && !fieldsJson->is_null() && !fieldsJson->is_object()) {
        throwError(errors::kBadRequest, "'fields' must be an object", {{"param", "fields"}});
    }
    const auto fields = parseFields(fieldsJson != body.end() ? *fieldsJson : nlohmann::json::object(), false);

    // 正文可以不带：不带时取类型的 bodyTemplate。带了就整篇用它，草稿保存下来的正文走这条路。
    std::optional<std::string> text;
    if (const auto given = body.find("body"); given != body.end() && !given->is_null()) {
        if (!given->is_string()) throwError(errors::kBadRequest, "'body' must be a string", {{"param", "body"}});
        text = given->get<std::string>();
    }

    const std::string folder = req.get_param_value("folder");
    if (!folder.empty()) requireUtf8(folder, "folder");

    const Library::DocumentContent created = library.create(requireParam(req, "name"), folder, fields, text);
    sendJson(res, 201, documentToJson(created, normalizeLanguage(req.get_param_value("lang")), false));
}

// 新建一层子文件夹。参数都在查询串里，请求体不读。已经在了的文件夹也返回 201。
void handleCreateFolder(const httplib::Request& req, httplib::Response& res, Library& library) {
    const std::string created = library.createFolder(requireParam(req, "name"), requireParam(req, "folder"));
    sendJson(res, 201, nlohmann::json({{"path", created}}));
}

// JSON 递归转成库边界上的值：views 这种嵌套的结构整段交给库。数字和布尔保留它们的文本形态。
FieldValue jsonToConfig(const nlohmann::ordered_json& value) {
    if (value.is_object()) {
        FieldValue::Mapping entries;
        for (auto entry = value.begin(); entry != value.end(); ++entry) {
            entries.emplace_back(entry.key(), jsonToConfig(entry.value()));
        }
        return FieldValue::makeMapping(std::move(entries));
    }
    if (value.is_array()) {
        FieldValue::Sequence items;
        for (const nlohmann::ordered_json& item : value) items.push_back(jsonToConfig(item));
        return FieldValue::makeSequence(std::move(items));
    }
    if (value.is_null()) return FieldValue();
    if (value.is_string()) return FieldValue::makeString(value.get<std::string>());
    if (value.is_boolean()) return FieldValue::makeBoolean(value.get<bool>());
    return FieldValue::makeNumber(value.dump());
}

// 新建集合。views 归呈现管，由请求原样带进来：这里用保序的 JSON 读，写出来的文件里键的顺序和请求一致。
void handleCreateCollection(const httplib::Request& req, httplib::Response& res, Library& library) {
    const nlohmann::ordered_json body = nlohmann::ordered_json::parse(req.body, nullptr, false);
    if (body.is_discarded() || !body.is_object()) {
        throwError(errors::kBadRequest, "the request body must be a JSON object");
    }
    const auto requiredString = [&](const char* key) {
        const auto found = body.find(key);
        if (found == body.end() || !found->is_string()) {
            throwError(errors::kBadRequest, std::string("'") + key + "' must be a string", {{"param", key}});
        }
        return found->get<std::string>();
    };
    const auto optionalString = [&](const char* key) {
        const auto found = body.find(key);
        if (found == body.end() || found->is_null()) return std::string();
        if (!found->is_string()) {
            throwError(errors::kBadRequest, std::string("'") + key + "' must be a string", {{"param", key}});
        }
        return found->get<std::string>();
    };

    Library::NewCollection spec;
    spec.name = requiredString("name");
    spec.typeName = requiredString("type");
    spec.idPrefix = requiredString("idPrefix");
    spec.defaultView = optionalString("defaultView");
    if (const auto width = body.find("idWidth"); width != body.end() && !width->is_null()) {
        if (!width->is_number_integer()) throwError(errors::kBadRequest, "'idWidth' must be an integer", {{"param", "idWidth"}});
        spec.idWidth = width->get<int>();
    }
    // 库只记编号带不带文件夹。格式在这里对一遍：写错了不让它悄悄变成不带。
    if (const auto format = body.find("idFormat"); format != body.end() && !format->is_null()) {
        std::vector<std::string> parts;
        if (format->is_array()) {
            for (const nlohmann::ordered_json& part : *format) {
                if (!part.is_string()) throwError(errors::kBadRequest, "'idFormat' must be a list of strings", {{"param", "idFormat"}});
                parts.push_back(part.get<std::string>());
            }
        }
        if (parts == std::vector<std::string>{"prefix", "folder", "number"}) spec.idFromFolder = true;
        else if (parts != std::vector<std::string>{"prefix", "number"}) {
            throwError(errors::kBadRequest, "'idFormat' must be [prefix, number] or [prefix, folder, number]",
                       {{"param", "idFormat"}});
        }
    }
    const auto views = body.find("views");
    if (views == body.end()) throwError(errors::kBadRequest, "'views' is required", {{"param", "views"}});
    spec.views = jsonToConfig(*views);

    const std::string name = library.createCollection(spec);
    sendJson(res, 201, nlohmann::json({{"name", name}}));
}

void handlePatch(const httplib::Request& req, httplib::Response& res, Library& library) {
    const std::string id = requireParam(req, "id");
    const nlohmann::json body = parseJsonBody(req);
    if (!body.is_object()) throwError(errors::kBadRequest, "the request body must be a JSON object");

    const auto rev = body.find("rev");
    if (rev == body.end() || !rev->is_string() || rev->get<std::string>().empty()) {
        throwError(errors::kBadRequest, "'rev' is required", {{"param", "rev"}});
    }

    Library::DocEdit edit;
    const auto fields = body.find("fields");
    edit.hasFields = fields != body.end() && !fields->is_null();
    if (edit.hasFields) {
        if (!fields->is_object()) throwError(errors::kBadRequest, "'fields' must be an object", {{"param", "fields"}});
        edit.fields = parseFields(*fields, true);
    }
    const auto text = body.find("body");
    if (text != body.end() && !text->is_null()) {
        if (!text->is_string()) throwError(errors::kBadRequest, "'body' must be a string", {{"param", "body"}});
        edit.body = text->get<std::string>();
    }

    const Library::DocumentContent saved = library.patch(id, edit, rev->get<std::string>());
    sendJson(res, 200, documentToJson(saved, normalizeLanguage(req.get_param_value("lang")), false));
}

void handleDelete(const httplib::Request& req, httplib::Response& res, Library& library) {
    library.remove(requireParam(req, "id"), requireParam(req, "rev"));
    res.status = 204;
}

// 挪动一篇文档。参数都在查询串里，请求体不读：和保存一样带 rev，但什么都不改写。
// folder 不写就是集合根。响应和保存的同形：挪完的这一篇，不带正文。
void handleMove(const httplib::Request& req, httplib::Response& res, Library& library) {
    const std::string folder = req.get_param_value("folder");
    if (!folder.empty()) requireUtf8(folder, "folder");
    const Library::DocumentContent moved = library.move(requireParam(req, "id"), folder, requireParam(req, "rev"));
    sendJson(res, 200, documentToJson(moved, normalizeLanguage(req.get_param_value("lang")), false));
}

// 上传附件：请求体是文件内容，doc 决定存到哪个目录，name 是原文件名。
// 成功返回可以直接写进正文的根相对路径。
void handleUpload(const httplib::Request& req, httplib::Response& res, Library& library) {
    const std::string doc = requireParam(req, "doc");
    const std::string name = requireParam(req, "name");
    if (req.body.empty()) throwError(errors::kBadRequest, "the request body is empty", {{"param", "body"}});
    const std::string path = library.uploadAttachment(doc, name, req.body);
    sendJson(res, 201, nlohmann::json({{"path", path}}));
}

// 呈现清单是宿主的信息：插件在启动时扫描一次，运行期间不变，所以不需要 refresh。
nlohmann::json presentationsToJson(const PluginSet& plugins, std::string_view lang) {
    nlohmann::json list = nlohmann::json::array();
    for (const Plugin& plugin : plugins.plugins) {
        list.push_back({
            {"name", plugin.name},
            {"version", plugin.version},
            {"label", plugin.label.resolve(lang).value_or(plugin.name)},
            {"prefix", plugin.prefix},
            {"views", plugin.views},
            {"default", plugin.isDefault},
        });
    }
    nlohmann::json warnings = nlohmann::json::array();
    for (const std::string& warning : plugins.warnings) warnings.push_back(warning);
    return {
        {"engine", {{"version", kTickinkVersion}, {"apiVersion", kApiVersion}}},
        {"presentations", std::move(list)},
        {"warnings", std::move(warnings)},
    };
}

void handleRender(const httplib::Request& req, httplib::Response& res, Library& library) {
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(req.body);
    } catch (const nlohmann::json::exception& e) {
        throwError(errors::kBadRequest, std::string("the request body is not valid JSON: ") + e.what());
    }
    if (!body.is_object() || !body.contains("id") || !body["id"].is_string()) {
        throwError(errors::kBadRequest, "the request body needs a document 'id'", {{"param", "id"}});
    }
    std::optional<std::string> markdown;
    if (const auto text = body.find("markdown"); text != body.end() && !text->is_null()) {
        if (!text->is_string()) throwError(errors::kBadRequest, "'markdown' must be a string", {{"param", "markdown"}});
        markdown = text->get<std::string>();
    }

    const Rendered rendered = library.render(body["id"].get<std::string>(), markdown);

    nlohmann::json warnings = nlohmann::json::array();
    for (const RenderWarning& warning : rendered.warnings) {
        warnings.push_back({{"code", warning.code}, {"target", warning.target}});
    }
    sendJson(res, 200, nlohmann::json({{"html", rendered.html}, {"warnings", std::move(warnings)}}));
}

// POST /api/query 的请求体 → Query。扁平的、字段固定的结构：不认识的键是请求写错了，拼错的键悄悄被忽略的话，
// 查出来的东西就不是调用方要的。值的形状不对在这里报 BAD_REQUEST；类型、集合、字段、关系存不存在、参数组合
// 是不是一种形状，由引擎报。
Query parseQuery(const nlohmann::json& body) {
    if (!body.is_object()) throwError(errors::kBadRequest, "the request body must be a JSON object");

    const auto bad = [](const char* key, std::string message) {
        throwError(errors::kBadRequest, std::move(message), {{"param", key}});
    };
    // 一个键只能是一种形状：给了就不能是别的类型；null 当没给。
    const auto textOf = [&](const nlohmann::json& object, const char* key) -> std::optional<std::string> {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_string()) bad(key, std::string("'") + key + "' must be a string");
        std::string value = found->get<std::string>();
        requireUtf8(value, key);
        return value;
    };
    const auto listOf = [&](const nlohmann::json& object, const char* key) -> std::optional<std::vector<std::string>> {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_array()) bad(key, std::string("'") + key + "' must be a list of strings");
        return stringListValue(*found, key);
    };
    const auto flagOf = [&](const nlohmann::json& object, const char* key) -> std::optional<bool> {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_boolean()) bad(key, std::string("'") + key + "' must be a boolean");
        return found->get<bool>();
    };
    // 整数：下限由调用方给（追溯的每组行数可以是 0），上限照旧。
    const auto intOf = [&](const nlohmann::json& object, const char* key, int lowest) -> std::optional<int> {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_number_integer()) bad(key, std::string("'") + key + "' must be an integer");
        const long long value = found->get<long long>();
        if (value < lowest || value > kMaxPageSize) {
            bad(key, std::string("'") + key + "' must be an integer from " + std::to_string(lowest) + " to " +
                         std::to_string(kMaxPageSize));
        }
        return static_cast<int>(value);
    };
    const auto onlyKeys = [&](const nlohmann::json& object, std::initializer_list<const char*> allowed) {
        for (auto entry = object.begin(); entry != object.end(); ++entry) {
            requireUtf8(entry.key(), "key");
            const bool known = std::any_of(allowed.begin(), allowed.end(),
                                           [&](const char* key) { return entry.key() == key; });
            if (!known) bad("body", "unknown key '" + entry.key() + "'");
        }
    };

    Query query;
    onlyKeys(body, {"scope", "q",       "tag", "conditions", "ids",     "hasIssues", "folder", "expand",
                    "groupBy", "fields", "sort", "page",      "pageSize", "since",     "by"});

    // 范围：collection、type、types、all 四选一。
    const auto scope = body.find("scope");
    if (scope == body.end() || scope->is_null()) bad("scope", "'scope' is required");
    if (!scope->is_object()) bad("scope", "'scope' must be an object");
    onlyKeys(*scope, {"collection", "type", "types", "all"});
    int chosen = 0;
    if (const auto collection = textOf(*scope, "collection")) {
        query.scope = Scope::collection(*collection);
        ++chosen;
    }
    if (const auto type = textOf(*scope, "type")) {
        query.scope = Scope::type(*type);
        ++chosen;
    }
    if (const auto types = listOf(*scope, "types")) {
        if (types->empty()) bad("scope", "'types' must name at least one type");
        query.scope = Scope::types(*types);
        ++chosen;
    }
    if (const auto all = scope->find("all"); all != scope->end() && !all->is_null()) {
        if (!all->is_boolean() || !all->get<bool>()) bad("scope", "'all' is true or absent");
        query.scope = Scope::all();
        ++chosen;
    }
    if (chosen != 1) bad("scope", "the scope names exactly one of collection, type, types or all");

    if (const auto q = textOf(body, "q")) query.keyword = *q;
    if (const auto folder = textOf(body, "folder")) query.folder = *folder;
    if (const auto tags = listOf(body, "tag")) query.tags = std::move(*tags);
    if (const auto flag = flagOf(body, "hasIssues")) query.hasIssues = *flag;
    // 键在不在是查询的一部分。ids 带了键就必须是列表，null 也不当没传：否则调用方一个空值笔误就会把整个范围列出来。
    if (const auto ids = body.find("ids"); ids != body.end()) {
        if (!ids->is_array()) bad("ids", "'ids' must be a list of strings");
        query.ids = stringListValue(*ids, "ids");
    }
    if (const auto since = textOf(body, "since")) query.since = *since;
    if (const auto by = textOf(body, "by")) query.by = *by;
    // groupBy 有值就是分组：空数组是默认的维度。
    if (const auto groupBy = listOf(body, "groupBy")) query.groupBy = std::move(*groupBy);
    if (const auto page = intOf(body, "page", 1)) query.page = *page;
    if (const auto pageSize = intOf(body, "pageSize", 0)) query.pageSize = *pageSize;

    // 行带哪些列：一个词，或者每个类型各选一些字段的对象。
    if (const auto fields = body.find("fields"); fields != body.end() && !fields->is_null()) {
        if (fields->is_string()) {
            const std::string& name = fields->get_ref<const std::string&>();
            if (name == "all") query.fields = Fields::All;
            else if (name == "compact") query.fields = Fields::Compact;
            else if (name == "ids") query.fields = Fields::Ids;
            else if (name == "titles") query.fields = Fields::Titles;
            else bad("fields", "'fields' is all, compact, ids, titles or an object");
        } else if (fields->is_object()) {
            query.fields = Fields::Map;
            for (auto entry = fields->begin(); entry != fields->end(); ++entry) {
                requireUtf8(entry.key(), "fields");
                if (!entry.value().is_array()) bad("fields", "'fields' values must be lists of strings");
                query.fieldsByType.emplace(entry.key(), stringListValue(entry.value(), "fields"));
            }
        } else {
            bad("fields", "'fields' is a string or an object");
        }
    }

    // sort：-updated 表示降序。
    if (const auto sort = listOf(body, "sort")) {
        for (const std::string& key : *sort) {
            SortKey order;
            order.descending = !key.empty() && key.front() == '-';
            order.field = order.descending ? key.substr(1) : key;
            if (order.field.empty()) bad("sort", "'sort' needs a field name");
            query.sort.push_back(std::move(order));
        }
    }

    if (const auto conditions = body.find("conditions"); conditions != body.end() && !conditions->is_null()) {
        if (!conditions->is_array()) bad("conditions", "'conditions' must be a list");
        for (const nlohmann::json& item : *conditions) {
            if (!item.is_object()) bad("conditions", "a condition must be an object");
            onlyKeys(item, {"op", "field", "values", "from", "to"});
            const auto opName = textOf(item, "op");
            if (!opName) bad("conditions", "a condition needs a string 'op'");
            Condition condition;
            // 只认通用的几种结构条件：按判断的条件由调用方先算成 ids，不走这里。
            if (*opName == "in") condition.op = Condition::Op::In;
            else if (*opName == "has") condition.op = Condition::Op::Contains;
            else if (*opName == "unset") condition.op = Condition::Op::Unset;
            else if (*opName == "other") condition.op = Condition::Op::Other;
            else if (*opName == "range") condition.op = Condition::Op::Range;
            else if (*opName == "under") condition.op = Condition::Op::Under;
            else bad("conditions", "unknown condition op '" + *opName + "'");
            const auto field = textOf(item, "field");
            if (!field) bad("conditions", "a condition needs a string 'field'");
            condition.field = *field;
            if (const auto values = listOf(item, "values")) condition.values = std::move(*values);
            if (const auto from = textOf(item, "from")) condition.from = *from;
            if (const auto to = textOf(item, "to")) condition.to = *to;
            query.conditions.push_back(std::move(condition));
        }
    }

    if (const auto expand = body.find("expand"); expand != body.end() && !expand->is_null()) {
        if (!expand->is_array()) bad("expand", "'expand' must be a list");
        for (const nlohmann::json& item : *expand) {
            if (!item.is_object()) bad("expand", "an expansion must be an object");
            onlyKeys(item, {"relation", "direction", "target", "by", "missingOnly"});
            Expand entry;
            const auto relation = textOf(item, "relation");
            if (!relation) bad("expand", "an expansion needs a string 'relation'");
            entry.relation = *relation;
            if (const auto direction = textOf(item, "direction")) {
                if (*direction == "forward") entry.direction = Expand::Direction::Forward;
                else if (*direction == "reverse") entry.direction = Expand::Direction::Reverse;
                else if (*direction == "both") entry.direction = Expand::Direction::Both;
                else bad("direction", "'direction' is forward, reverse or both");
            }
            if (const auto target = listOf(item, "target")) entry.target = std::move(*target);
            if (const auto by = textOf(item, "by")) entry.by = *by;
            if (const auto missingOnly = flagOf(item, "missingOnly")) entry.missingOnly = *missingOnly;
            query.expand.push_back(std::move(entry));
        }
    }
    return query;
}

// POST /api/query：所有的文档集读。参数的形状由引擎认（列表、聚合、追溯、整条关系、投影、标题清单），
// 响应是那一支领域类型自己的 JSON。重扫最多一次：范围不对时由它报错，之后的求值走节流。
void handleQuery(const httplib::Request& req, httplib::Response& res, Library& library) {
    const Query query = parseQuery(parseJsonBody(req));
    const QueryResult result = library.run(query, req.get_param_value("refresh") == "1");
    // 投影有几 MB、十几万个键，直接写正文比先建树再 dump 快好几倍。
    if (const Projection* projected = std::get_if<Projection>(&result)) {
        sendJsonText(res, 200, projectionToJsonText(*projected));
        return;
    }
    sendJson(res, 200, toJson(result, normalizeLanguage(req.get_param_value("lang"))));
}

}  // namespace

void handlePresentations(const httplib::Request& req, httplib::Response& res, const PluginSet& plugins) {
    const std::string lang = normalizeLanguage(req.get_param_value("lang"));
    sendJson(res, 200, presentationsToJson(plugins, lang));
}

int httpStatusFor(std::string_view errorCode) {
    using namespace errors;
    if (errorCode == kRequestRejected) return 403;
    if (errorCode == kNotFound || errorCode == kTypeNotFound || errorCode == kCollectionNotFound ||
        errorCode == kDocNotFound) {
        return 404;
    }
    if (errorCode == kPayloadTooLarge) return 413;
    if (errorCode == kFileTypeNotAllowed) return 415;
    if (errorCode == kDocInvalid || errorCode == kEncodingError || errorCode == kRenderError) return 422;
    // 配置有错误、文档只读、rev 不一致、新建集合撞了别人的前缀：请求本身没问题，是现在的状态不让写。
    if (errorCode == kConfigInvalid || errorCode == kCollectionPrefixTaken || errorCode == kDocNotEditable ||
        errorCode == kRevConflict) {
        return 409;
    }
    if (errorCode == kInternal || errorCode == kWriteFailed) return 500;
    // kBadRequest 和 kPathInvalid。
    return 400;
}

void sendJsonText(httplib::Response& res, int status, std::string body) {
    res.status = status;
    res.set_header("Cache-Control", "no-store");
    res.set_content(std::move(body), "application/json; charset=utf-8");
}

void sendJson(httplib::Response& res, int status, const nlohmann::json& body) {
    // 文件和请求里的字节在进 JSON 之前各自校验过，这里只是兜底：真漏了一个放不进 JSON 的字符，
    // 把请求报成失败比换成替换字符糟得多。
    sendJsonText(res, status, body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void sendError(httplib::Response& res, int status, std::string_view code, std::string message) {
    sendJson(res, status,
             nlohmann::json({{"code", code}, {"message", std::move(message)}, {"params", nlohmann::json::object()},
                             {"details", nlohmann::json::array()}}));
}

void sendError(httplib::Response& res, const tickink::Error& error) {
    nlohmann::json params = nlohmann::json::object();
    for (const Issue::Param& param : error.params) params[param.first] = param.second;
    nlohmann::json details = nlohmann::json::array();
    for (const Issue& issue : error.details) details.push_back(toJson(issue));

    sendJson(res, httpStatusFor(error.code),
             nlohmann::json(
                 {
                     {"code", error.code},
                     {"message", error.message},
                     {"params", std::move(params)},
                     {"details", std::move(details)},
                 }));
}

void handleApi(const httplib::Request& req, httplib::Response& res, Library& library) {
    try {
        if (req.method == "POST" && req.path == "/api/render") {
            handleRender(req, res, library);
            return;
        }
        if (req.method == "POST" && req.path == "/api/collection/docs") {
            handleCreate(req, res, library);
            return;
        }
        if (req.method == "POST" && req.path == "/api/collection/folders") {
            handleCreateFolder(req, res, library);
            return;
        }
        if (req.method == "POST" && req.path == "/api/collections") {
            handleCreateCollection(req, res, library);
            return;
        }
        if (req.method == "POST" && req.path == "/api/files") {
            handleUpload(req, res, library);
            return;
        }
        // 文档集的读只有一个端点：列表、聚合、追溯、整条关系、投影、标题清单都是一条 Query 的形状。
        if (req.method == "POST" && req.path == "/api/query") {
            handleQuery(req, res, library);
            return;
        }
        if (req.method == "PATCH" && req.path == "/api/doc") {
            handlePatch(req, res, library);
            return;
        }
        if (req.method == "POST" && req.path == "/api/doc/move") {
            handleMove(req, res, library);
            return;
        }
        if (req.method == "DELETE" && req.path == "/api/doc") {
            handleDelete(req, res, library);
            return;
        }

        const std::string lang = normalizeLanguage(req.get_param_value("lang"));
        const bool refresh = req.get_param_value("refresh") == "1";
        const std::string& path = req.path;

        if (path == "/api/ping") {
            sendJson(res, 200, nlohmann::json({
                                   {"api", kApiVersion},
                                   {"version", kTickinkVersion},
                                   {"pid", platform::currentProcess().pid},
                               }));
        } else if (path == "/api/library") {
            sendJson(res, 200, toJson(library.info(refresh), lang));
        } else if (path == "/api/types") {
            nlohmann::json out = nlohmann::json::array();
            for (const TypeDef& type : library.types(refresh)) out.push_back(toJson(type, lang));
            // 类型清单每次打开页面、每次换轮都要取，内容却几乎不变：按正文的哈希给校验器，浏览器带着旧的标签
            // 来问就只回 304，正文不重发。清单取决于类型文件和语言，正文一样就是一样，不必另找版本号。
            const std::string text = out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            const std::string etag = '"' + std::to_string(hashContent(text)) + '"';
            // 不走 sendJsonText：它给的 no-store 会让浏览器连缓存都不存，而这里要的正是存下来下次只协商。
            if (etagMatches(req.get_header_value("If-None-Match"), etag)) {
                res.status = 304;
            } else {
                res.status = 200;
                res.set_content(std::move(text), "application/json; charset=utf-8");
            }
            res.set_header("Cache-Control", "no-cache");
            res.set_header("ETag", etag);
        } else if (path == "/api/collection") {
            sendJson(res, 200, toJson(library.collection(requireParam(req, "name"), refresh), lang));
        } else if (path == "/api/doc") {
            const Library::DocumentContent content = library.readDocument(requireParam(req, "id"), refresh);
            sendJson(res, 200, documentToJson(content, lang, true));
        } else {
            throwError(errors::kNotFound, "there is no such endpoint: " + path);
        }
    } catch (const tickink::Error& e) {
        sendError(res, e);
    } catch (const nlohmann::json::exception& e) {
        // 请求体的 JSON 解析出错，在各处理函数里就报成 BAD_REQUEST 了。走到这里的 json 异常只能出在
        // 构造响应的时候，是引擎的问题，不能说成请求不合法。
        sendError(res, 500, errors::kInternal, e.what());
    } catch (const std::exception& e) {
        // 库不该抛别的异常；真抛了就按内部错误报，别让进程倒在一次请求上。
        sendError(res, 500, errors::kInternal, e.what());
    }
}

}  // namespace tickink::host
