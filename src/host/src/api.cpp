#include "tickink/host/http.hpp"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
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

constexpr int kDefaultPageSize = 50;
constexpr int kMaxPageSize = 500;
constexpr int kMaxPage = 1000000;

// 整数参数：不是十进制整数，或者超出范围，都是请求不对。
int integerParam(const httplib::Request& req, const char* name, int fallback, int highest) {
    if (!req.has_param(name)) return fallback;
    const std::string text = req.get_param_value(name);
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value < 1 || value > highest) {
        throwError(errors::kBadRequest, std::string("'") + name + "' must be an integer from 1 to " + std::to_string(highest),
                   {{"param", name}});
    }
    return value;
}

void requireUtf8(const std::string& text, const std::string& name) {
    if (!isValidUtf8(text)) {
        throwError(errors::kBadRequest, "'" + name + "' is not valid UTF-8", {{"param", name}});
    }
}

// 可以重复出现的 id 参数：至少一个，至多一页的上限。每个都先查编码：错误对象要原样带上它。
std::vector<DocId> repeatedIds(const httplib::Request& req) {
    std::vector<DocId> ids;
    for (const auto& [key, value] : req.params) {
        if (key != "id" || value.empty()) continue;
        requireUtf8(value, "id");
        ids.push_back(value);
    }
    if (ids.empty()) throwError(errors::kBadRequest, "'id' is required", {{"param", "id"}});
    if (ids.size() > static_cast<std::size_t>(kMaxPageSize)) {
        throwError(errors::kBadRequest,
                   std::string("'id' may be repeated at most ") + std::to_string(kMaxPageSize) + " times",
                   {{"param", "id"}});
    }
    return ids;
}

// 按条件取的组怎么分：持有方的每个集合各一组，或者一条关系一组。不写是前者。
TraceGrouping groupingParam(const httplib::Request& req) {
    const std::string text = req.get_param_value("groupBy");
    requireUtf8(text, "groupBy");
    if (text.empty() || text == "collection") return TraceGrouping::PerCollection;
    if (text == "relation") return TraceGrouping::PerRelation;
    throwError(errors::kBadRequest, "'groupBy' must be 'collection' or 'relation'", {{"param", "groupBy"}});
}

// 参数名是 in.<字段>、has.<字段>、unset.<字段>、other.<字段>、from.<字段>、to.<字段>。按判断筛选的前缀
// （unreferenced.、unsourced.、unreached.、unmet.）是界面地址栏上的写法，界面把它算成 ids 走 POST 查询，不发给引擎。
std::string_view fieldAfter(const std::string& key, const char* prefix) {
    const std::string_view view(key);
    const std::size_t length = std::char_traits<char>::length(prefix);
    if (view.size() <= length || view.compare(0, length, prefix) != 0) return std::string_view();
    return view.substr(length);
}

Condition& rangeFor(std::vector<Condition>& conditions, std::string_view field) {
    for (Condition& condition : conditions) {
        if (condition.op == Condition::Op::Range && condition.field == field) return condition;
    }
    Condition condition;
    condition.op = Condition::Op::Range;
    condition.field = std::string(field);
    return conditions.emplace_back(std::move(condition));
}

Query parseQuery(const httplib::Request& req) {
    Query query;
    query.collection = req.get_param_value("name");
    query.keyword = req.get_param_value("q");
    query.folder = req.get_param_value("folder");

    // 同一个参数可以出现多次。
    for (const auto& [key, value] : req.params) {
        // 键和值都要放得进 JSON：字段名取自键，下面的错误对象也会原样带上它们。值不对报 400；
        // 键里带着非法字节的话，错误对象自己就序列化不出来，所以先查键。
        if (!isValidUtf8(key)) throwError(errors::kBadRequest, "a query parameter name is not valid UTF-8");
        requireUtf8(value, key);
        const auto add = [&](Condition::Op op, std::string_view field) {
            // 同一个字段的同一种条件出现多次时，值累加：in.state=todo&in.state=doing 是“二选一”。
            for (Condition& existing : query.conditions) {
                if (existing.op == op && existing.field == field) {
                    existing.values.push_back(value);
                    return;
                }
            }
            Condition condition;
            condition.op = op;
            condition.field = std::string(field);
            condition.values.push_back(value);
            query.conditions.push_back(std::move(condition));
        };
        if (key == "tag") {
            query.tags.push_back(value);
        } else if (key == "sort") {
            // -updated 表示降序。
            SortKey sort;
            sort.descending = !value.empty() && value.front() == '-';
            sort.field = sort.descending ? value.substr(1) : value;
            if (sort.field.empty()) throwError(errors::kBadRequest, "'sort' needs a field name", {{"param", "sort"}});
            query.sort.push_back(std::move(sort));
        } else if (auto inField = fieldAfter(key, "in."); !inField.empty()) {
            add(Condition::Op::In, inField);
        } else if (auto hasField = fieldAfter(key, "has."); !hasField.empty()) {
            add(Condition::Op::Contains, hasField);
        } else if (auto unsetField = fieldAfter(key, "unset."); !unsetField.empty()) {
            add(Condition::Op::Unset, unsetField);
        } else if (auto otherField = fieldAfter(key, "other."); !otherField.empty()) {
            add(Condition::Op::Other, otherField);
        } else if (auto fromField = fieldAfter(key, "from."); !fromField.empty()) {
            rangeFor(query.conditions, fromField).from = value;
        } else if (auto toField = fieldAfter(key, "to."); !toField.empty()) {
            rangeFor(query.conditions, toField).to = value;
        }
    }

    query.page = integerParam(req, "page", 1, kMaxPage);
    query.pageSize = integerParam(req, "pageSize", kDefaultPageSize, kMaxPageSize);
    // 值不是 1 就当没写：GET 参数上没有“带了但为假”的写法。
    query.hasIssues = req.get_param_value("hasIssues") == "1";
    return query;
}

std::string requireParam(const httplib::Request& req, const char* name) {
    const std::string value = req.get_param_value(name);
    if (value.empty()) throwError(errors::kBadRequest, std::string("'") + name + "' is required", {{"param", name}});
    requireUtf8(value, name);
    return value;
}

nlohmann::json pageToJson(const Page<std::shared_ptr<const DocSummary>>& page, std::string_view lang) {
    nlohmann::json items = nlohmann::json::array();
    for (const auto& doc : page.items) items.push_back(toJson(*doc, lang));
    return {
        {"items", std::move(items)},
        {"total", page.total},
        {"page", page.page},
        {"pageSize", page.pageSize},
    };
}

nlohmann::json facetsToJson(const Facets& facets) {
    const auto values = [](const std::vector<FacetValue>& input) {
        nlohmann::json out = nlohmann::json::array();
        for (const FacetValue& value : input) out.push_back({{"value", value.value}, {"count", value.count}});
        return out;
    };
    nlohmann::json fields = nlohmann::json::array();
    for (const FieldFacet& facet : facets.fields) {
        fields.push_back({{"field", facet.field}, {"values", values(facet.values)}, {"unset", facet.unset}});
    }
    return {{"total", facets.total}, {"tags", values(facets.tags)}, {"fields", std::move(fields)}};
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

// POST /api/query/* 的请求体 → 查询。GET 的参数在这里换成显式的 JSON 结构，最终走同一个
// Library::query / Library::facets；字段和条件的合法性由引擎把关。ids 键“存在”与“缺省”必须分开：
// 带了键（哪怕空列表）就按它过滤，只有完全缺省才不过滤——语义筛选经常算出空集，空集一旦退化成全量，
// 整个集合会被原样列出来。
Query parseJsonQuery(const nlohmann::json& body) {
    if (!body.is_object()) throwError(errors::kBadRequest, "the request body must be a JSON object");
    Query query;

    const auto textOf = [&](const char* key) {
        const auto found = body.find(key);
        if (found == body.end() || found->is_null()) return std::string();
        if (!found->is_string()) {
            throwError(errors::kBadRequest, std::string("'") + key + "' must be a string", {{"param", key}});
        }
        std::string value = found->get<std::string>();
        requireUtf8(value, key);
        return value;
    };
    query.collection = textOf("collection");
    query.keyword = textOf("q");
    query.folder = textOf("folder");
    if (const auto tags = body.find("tag"); tags != body.end()) query.tags = stringListValue(*tags, "tag");

    // sort 和 GET 一样：-updated 表示降序。
    if (const auto sort = body.find("sort"); sort != body.end()) {
        for (const std::string& key : stringListValue(*sort, "sort")) {
            SortKey order;
            order.descending = !key.empty() && key.front() == '-';
            order.field = order.descending ? key.substr(1) : key;
            if (order.field.empty()) throwError(errors::kBadRequest, "'sort' needs a field name", {{"param", "sort"}});
            query.sort.push_back(std::move(order));
        }
    }

    if (const auto conditions = body.find("conditions"); conditions != body.end() && !conditions->is_null()) {
        if (!conditions->is_array()) {
            throwError(errors::kBadRequest, "'conditions' must be a list", {{"param", "conditions"}});
        }
        for (const nlohmann::json& item : *conditions) {
            if (!item.is_object()) {
                throwError(errors::kBadRequest, "a condition must be an object", {{"param", "conditions"}});
            }
            const auto op = item.find("op");
            if (op == item.end() || !op->is_string()) {
                throwError(errors::kBadRequest, "a condition needs a string 'op'", {{"param", "conditions"}});
            }
            const std::string opName = op->get<std::string>();
            requireUtf8(opName, "op");
            Condition condition;
            // 只认 GET 上有的那几种通用条件：按判断的条件由调用方先算成 ids，不走这里。
            if (opName == "in") condition.op = Condition::Op::In;
            else if (opName == "has") condition.op = Condition::Op::Contains;
            else if (opName == "unset") condition.op = Condition::Op::Unset;
            else if (opName == "other") condition.op = Condition::Op::Other;
            else if (opName == "range") condition.op = Condition::Op::Range;
            else throwError(errors::kBadRequest, "unknown condition op '" + opName + "'", {{"op", opName}});

            const auto field = item.find("field");
            if (field == item.end() || !field->is_string()) {
                throwError(errors::kBadRequest, "a condition needs a string 'field'", {{"op", opName}});
            }
            condition.field = field->get<std::string>();
            requireUtf8(condition.field, "field");
            if (const auto values = item.find("values"); values != item.end()) {
                condition.values = stringListValue(*values, "values");
            }
            const auto bound = [&](const char* key, std::string& into) {
                const auto found = item.find(key);
                if (found == item.end() || found->is_null()) return;
                if (!found->is_string()) {
                    throwError(errors::kBadRequest, std::string("'") + key + "' must be a string",
                               {{"field", condition.field}});
                }
                into = found->get<std::string>();
                requireUtf8(into, key);
            };
            bound("from", condition.from);
            bound("to", condition.to);
            query.conditions.push_back(std::move(condition));
        }
    }

    // 键在不在是查询的一部分。ids 带了键就必须是列表，null 也不当没传：否则调用方一个空值笔误就会把全集合列出来。
    if (const auto ids = body.find("ids"); ids != body.end()) {
        if (!ids->is_array()) {
            throwError(errors::kBadRequest, "'ids' must be a list of strings", {{"param", "ids"}});
        }
        query.ids = stringListValue(*ids, "ids");
    }
    if (const auto flag = body.find("hasIssues"); flag != body.end() && !flag->is_null()) {
        if (!flag->is_boolean()) {
            throwError(errors::kBadRequest, "'hasIssues' must be a boolean", {{"param", "hasIssues"}});
        }
        query.hasIssues = flag->get<bool>();
    }

    // 分页上限照 GET。
    const auto pageOf = [&](const char* key, int fallback, int highest) {
        const auto found = body.find(key);
        if (found == body.end() || found->is_null()) return fallback;
        if (!found->is_number_integer()) {
            throwError(errors::kBadRequest,
                       std::string("'") + key + "' must be an integer from 1 to " + std::to_string(highest),
                       {{"param", key}});
        }
        const long long value = found->get<long long>();
        if (value < 1 || value > highest) {
            throwError(errors::kBadRequest,
                       std::string("'") + key + "' must be an integer from 1 to " + std::to_string(highest),
                       {{"param", key}});
        }
        return static_cast<int>(value);
    };
    query.page = pageOf("page", 1, kMaxPage);
    query.pageSize = pageOf("pageSize", kDefaultPageSize, kMaxPageSize);
    return query;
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

// POST /api/query/docs 和 /api/query/facets：带请求体的查询。响应形状和 GET 完全一样，集合找不到的错误
// 也照 GET 由取集合那一步报。ids 是语义筛选算出来的大编号集，写在请求体里，不受 URL 长度限制。
void handleJsonQuery(const httplib::Request& req, httplib::Response& res, Library& library, bool asDocs) {
    const Query query = parseJsonQuery(parseJsonBody(req));
    // 重扫最多一次：集合找不到时它来报错。之后的两步都走节流，沿用刚扫出来的那份快照。
    library.collection(query.collection, req.get_param_value("refresh") == "1");
    if (asDocs) {
        sendJson(res, 200, pageToJson(library.query(query, false), normalizeLanguage(req.get_param_value("lang"))));
    } else {
        sendJson(res, 200, facetsToJson(library.facets(query, false)));
    }
}

// POST /api/projection：一次取齐语义层要的字段值和原始边。types 的键是类型名、值是字段名的列表，
// relations 是“类型.字段”的列表；形状不对是请求写错了，类型和字段的不对由引擎报。
void handleProjection(const httplib::Request& req, httplib::Response& res, Library& library) {
    const nlohmann::json body = parseJsonBody(req);
    if (!body.is_object()) throwError(errors::kBadRequest, "the request body must be a JSON object");

    const auto types = body.find("types");
    if (types == body.end() || types->is_null()) {
        throwError(errors::kBadRequest, "'types' is required", {{"param", "types"}});
    }
    if (!types->is_object()) {
        throwError(errors::kBadRequest, "'types' must be an object", {{"param", "types"}});
    }
    ProjectionRequest request;
    for (auto entry = types->begin(); entry != types->end(); ++entry) {
        // 键是类型名，也要放得进错误对象，先查编码。
        requireUtf8(entry.key(), "types");
        if (!entry.value().is_array()) {
            throwError(errors::kBadRequest, "'types' values must be lists of strings", {{"param", "types"}});
        }
        request.types.emplace(entry.key(), stringListValue(entry.value(), "types"));
    }

    const auto relations = body.find("relations");
    if (relations == body.end() || relations->is_null()) {
        throwError(errors::kBadRequest, "'relations' is required", {{"param", "relations"}});
    }
    request.relations = stringListValue(*relations, "relations");

    // since 是调用方手里那份的版本令牌：只认字符串，别的形状是请求写错了。形状不对的令牌由库里报错；
    // 字符串对但引擎覆盖不到（不是这段进程发的、落后太多、其间重建过）时由库里回整份。
    const auto since = body.find("since");
    if (since != body.end() && !since->is_null()) {
        if (!since->is_string()) {
            throwError(errors::kBadRequest, "'since' must be a version token from an earlier projection",
                       {{"param", "since"}});
        }
        request.since = since->get<std::string>();
    }

    const Projection projected = library.projection(request, req.get_param_value("refresh") == "1");
    sendJsonText(res, 200, projectionToJsonText(projected));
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
        // 带请求体的查询：和新建文档的 POST /api/collection/docs 不是一回事，路径也不同。
        if (req.method == "POST" && req.path == "/api/query/docs") {
            handleJsonQuery(req, res, library, true);
            return;
        }
        if (req.method == "POST" && req.path == "/api/query/facets") {
            handleJsonQuery(req, res, library, false);
            return;
        }
        if (req.method == "POST" && req.path == "/api/projection") {
            handleProjection(req, res, library);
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
        } else if (path == "/api/collection/titles") {
            // 引用字段的候选值：只有编号和标题，一次取全。
            nlohmann::json out = nlohmann::json::array();
            for (const auto& doc : library.titles(requireParam(req, "name"), refresh)) {
                out.push_back({{"id", doc.id}, {"title", doc.title}});
            }
            sendJson(res, 200, std::move(out));
        } else if (path == "/api/collection/docs" || path == "/api/collection/facets") {
            const Query query = parseQuery(req);
            // 重扫最多一次：集合找不到时它来报错。之后的两步都走节流，沿用刚扫出来的那份快照。
            library.collection(query.collection, refresh);
            if (path == "/api/collection/docs") {
                sendJson(res, 200, pageToJson(library.query(query, false), lang));
            } else {
                sendJson(res, 200, facetsToJson(library.facets(query, false)));
            }
        } else if (path == "/api/doc") {
            const Library::DocumentContent content = library.readDocument(requireParam(req, "id"), refresh);
            sendJson(res, 200, documentToJson(content, lang, true));
        } else if (path == "/api/doc/backlinks") {
            nlohmann::json out = nlohmann::json::array();
            for (const auto& doc : library.backlinks(requireParam(req, "id"), refresh)) out.push_back(toJson(*doc, lang));
            sendJson(res, 200, std::move(out));
        } else if (path == "/api/doc/trace") {
            // 一个节点一个请求：上游、下游、相关各组都在引擎里算好。行不带显示名，界面按类型自己排，所以不要语言。
            sendJson(res, 200, toJson(library.trace(requireParam(req, "id"),
                                                    integerParam(req, "pageSize", kDefaultPageSize, kMaxPageSize), refresh,
                                                    groupingParam(req))));
        } else if (path == "/api/doc/traces") {
            // 一批节点的组头：只要组，不要第一页的行。追溯视图进来时一次把根行的都要回来，才知道哪些能展开。
            // 顺序照请求，找不到的编号不在结果里。
            TraceRequest request;
            request.ids = repeatedIds(req);
            request.grouping = groupingParam(req);
            sendJson(res, 200, toJson(library.traces(request, refresh)));
        } else if (path == "/api/trace") {
            const std::string relation = requireParam(req, "relation");
            const std::size_t dot = relation.find('.');
            if (dot == std::string::npos || dot == 0 || dot + 1 == relation.size()) {
                throwError(errors::kBadRequest, "'relation' is written as <type>.<field>", {{"param", "relation"}});
            }
            const std::string by = req.get_param_value("by");
            requireUtf8(by, "by");
            // missingOnly=1：只要解析不到的，groups 是空的。设置页查断链时用，响应里不带整条邻接。
            sendJson(res, 200,
                     toJson(library.relation(relation.substr(0, dot), relation.substr(dot + 1),
                                              by.empty() ? std::nullopt : std::optional<std::string>(by), refresh,
                                              req.get_param_value("missingOnly") == "1")));
        } else if (path == "/api/trace/rows") {
            const std::vector<DocId> ids = repeatedIds(req);
            // by 指定行上的状态取哪个枚举字段。行可以跨类型，同一个字段名不会每个类型都有，所以不校验它。
            const std::string by = req.get_param_value("by");
            requireUtf8(by, "by");
            const std::optional<std::string> byField = by.empty() ? std::nullopt : std::optional<std::string>(by);
            sendJson(res, 200, toJson(library.traceRows(ids, byField, refresh)));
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
