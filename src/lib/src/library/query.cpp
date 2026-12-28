#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "tickink/library/judgment.hpp"
#include "tickink/library/trace.hpp"
#include "tickink/model/document.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink {

namespace {

// string 字段和单个 ref 字段的取值超过这么多种就不进聚合：这种字段筛不动，也没必要把剩下的篇数完。
constexpr std::size_t kMaxStringFacetValues = 100;
constexpr std::size_t kMaxRefFacetValues = 200;

// 按判断的条件写的不是本集合的列：没被指向、没到写的是“类型.字段”的关系，不满足写的是“类型”。
// 它们由 judge 按全库的类型算成编号集合，conditionHolds 里到不了。
bool isJudged(Condition::Op op) {
    switch (op) {
        case Condition::Op::Unreferenced:
        case Condition::Op::Unreached:
        case Condition::Op::Unmet: return true;
        default: return false;
    }
}

struct Column {
    enum class Kind : std::uint8_t { Id, Folder, Tags, Field };
    Kind kind = Kind::Field;
    const FieldDef* field = nullptr;
};

// 一个列名：系统列 id、folder、tags 之外，必须是类型里声明的字段。
Column columnOf(std::string_view name, const TypeDef& type) {
    if (name == "id") return {Column::Kind::Id, nullptr};
    if (name == "folder") return {Column::Kind::Folder, nullptr};
    if (name == "tags") return {Column::Kind::Tags, nullptr};
    if (const FieldDef* field = type.field(name)) return {Column::Kind::Field, field};
    throwError(errors::kBadRequest, "unknown field '" + std::string(name) + "'", {{"field", std::string(name)}});
}

bool isList(const Column& column) {
    return column.kind == Column::Kind::Tags ||
           (column.kind == Column::Kind::Field &&
            (column.field->type == FieldType::Refs || column.field->type == FieldType::Strings));
}

bool isStrings(const Column& column) {
    return column.kind == Column::Kind::Field && column.field->type == FieldType::Strings;
}

// 兜底条件要知道取值表，所以只认枚举字段。
bool isEnum(const Column& column) {
    return column.kind == Column::Kind::Field && column.field->type == FieldType::Enum;
}

bool isSortable(const Column& column) {
    if (isList(column)) return false;
    return column.kind != Column::Kind::Field || column.field->type != FieldType::Refs;
}

void validateQuery(const Query& query, const TypeDef& type) {
    if (query.page < 1) throwError(errors::kBadRequest, "page must start at 1");
    if (query.pageSize < 1 || query.pageSize > kMaxPageSize) {
        throwError(errors::kBadRequest, "pageSize must be between 1 and " + std::to_string(kMaxPageSize));
    }
    for (const Condition& condition : query.conditions) {
        // 按判断的条件写的不是本集合的列，judge 按全库的类型校验。
        if (isJudged(condition.op)) continue;
        const Column column = columnOf(condition.field, type);
        bool ok = true;
        switch (condition.op) {
            case Condition::Op::Unreferenced:  // 上面已经放过，这里到不了
            case Condition::Op::Unreached:
            case Condition::Op::Unmet: break;
            case Condition::Op::Unset: ok = true; break;
            case Condition::Op::Other: ok = isEnum(column); break;
            // strings 既是列表又认 in：筛选片上多选时，命中其中任意一个就算。
            case Condition::Op::In: ok = (!isList(column) || isStrings(column)) && !condition.values.empty(); break;
            case Condition::Op::Contains: ok = isList(column) && !condition.values.empty(); break;
            case Condition::Op::Range: {
                const FieldType field = column.kind == Column::Kind::Field ? column.field->type : FieldType::String;
                bool ordered = true;
                if (field == FieldType::Number) {
                    // 两头都得是数字；两头都给了才比先后，而且按数值比：按字符串比的话 9 到 10 会被判成颠倒，
                    // 100 到 99.5 反倒通过。
                    const std::optional<Number> from = condition.from.empty() ? std::nullopt : parseNumber(condition.from);
                    const std::optional<Number> to = condition.to.empty() ? std::nullopt : parseNumber(condition.to);
                    ordered = (condition.from.empty() || from.has_value()) && (condition.to.empty() || to.has_value());
                    if (ordered && from && to) ordered = from->asReal <= to->asReal;
                } else if (!condition.from.empty() && !condition.to.empty()) {
                    // 日期和时间是定长的 ISO 写法，按字典序比较就是按时间比较。
                    ordered = condition.from <= condition.to;
                }
                ok = !isList(column) && ordered;
                if (column.kind == Column::Kind::Field) {
                    ok = ok && (field == FieldType::Date || field == FieldType::Datetime || field == FieldType::Number);
                }
                break;
            }
        }
        if (!ok) {
            throwError(errors::kBadRequest, "condition does not fit field '" + condition.field + "'");
        }
    }
    for (const SortKey& key : query.sort) {
        const Column column = columnOf(key.field, type);
        if (!isSortable(column)) {
            throwError(errors::kBadRequest, "cannot sort by '" + key.field + "'", {{"field", key.field}});
        }
    }
}

bool containsValue(const std::vector<std::string>& list, std::string_view value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

bool containsAll(const std::vector<std::string>& list, const std::vector<std::string>& wanted) {
    for (const std::string& item : wanted) {
        if (!containsValue(list, item)) return false;
    }
    return true;
}

bool conditionHolds(const DocumentData& doc, const TypeDef& type, const Column& column, const Condition& condition) {
    if (column.kind == Column::Kind::Tags) {
        switch (condition.op) {
            case Condition::Op::Unset: return doc.tags.empty();
            case Condition::Op::Other: return false;
            case Condition::Op::Contains: return containsAll(doc.tags, condition.values);
            case Condition::Op::In:
                for (const std::string& value : condition.values) {
                    if (containsValue(doc.tags, value)) return true;
                }
                return false;
            case Condition::Op::Range: return false;
            case Condition::Op::Unreferenced:
            case Condition::Op::Unreached:
            case Condition::Op::Unmet: return false;
        }
    }

    if (column.kind == Column::Kind::Id || column.kind == Column::Kind::Folder) {
        const std::string_view text = column.kind == Column::Kind::Id ? std::string_view(doc.id)
                                                                       : std::string_view(doc.folder);
        switch (condition.op) {
            case Condition::Op::In: {
                if (containsValue(condition.values, text)) return true;
                // 按编号筛（比如追溯里“在表格中查看”带着引用值）比的是身份键：位数不同的补零写法是同一个编号。
                if (column.kind == Column::Kind::Id && !doc.identity.empty()) {
                    for (const std::string& value : condition.values) {
                        if (const std::optional<DocNumber> number = parseDocNumber(value)) {
                            if (numberKey(*number) == doc.identity) return true;
                        }
                    }
                }
                return false;
            }
            case Condition::Op::Range:
                return (condition.from.empty() || text >= condition.from) &&
                       (condition.to.empty() || text <= condition.to);
            case Condition::Op::Unset:
                // folder 是相对集合根的路径，空即“在集合根”；id 每篇都有，永远不会是未设置。
                return column.kind == Column::Kind::Folder && text.empty();
            case Condition::Op::Other:
            case Condition::Op::Contains:
            case Condition::Op::Unreferenced:
            case Condition::Op::Unreached:
            case Condition::Op::Unmet: return false;
        }
    }

    const frontmatter::KeyBlock* block = doc.find(column.field->name);
    if (condition.op == Condition::Op::Unset) {
        // 引用字段上的“没设置”是无来源这个判断：作废的文档不参与判断，不算它，表格里的清单和数字才对得上。
        // strings 的空列表等于没有取值。
        const bool reference = column.field->type == FieldType::Ref || column.field->type == FieldType::Refs;
        if (reference && isDropped(&type, doc)) return false;
        // 空列表等于没有取值：strings 一直是这样，refs 的空依赖列表也是没设置，和追溯里的口径一致。
        return block == nullptr || block->value.isNullish() ||
               (isList(column) && block->value.isSequence() && block->value.sequence.empty());
    }
    if (condition.op == Condition::Op::Other) {
        // 兜底：没有值，或者值不在取值表里。看板的“其他”一栏用它，这样每个文档都落在某一栏里。
        // 写成了列表或映射的值也不是取值表里的一个，一并算进来；只对枚举字段成立，validateQuery 已经把关。
        return block == nullptr || block->value.isNullish() || !block->value.isScalar() ||
               column.field->valueIndex(block->value.text) < 0;
    }
    if (block == nullptr || block->value.isNullish()) return false;

    if (column.field->type == FieldType::Refs) {
        const std::optional<std::vector<std::string>> list = block->value.stringList();
        return list && condition.op == Condition::Op::Contains && containsAll(*list, condition.values);
    }
    if (column.field->type == FieldType::Strings) {
        // 逐项看，不把列表取出来：一万篇上每篇省两次分配。值不合法时一项也走不到，哪种条件都不成立。
        if (condition.op == Condition::Op::Contains) {
            // “含有”：列出来的人逐个找，都要在。
            for (const std::string& wanted : condition.values) {
                bool present = false;
                block->value.forEachStringItem([&](std::string_view item) {
                    present = item == wanted;
                    return !present;
                });
                if (!present) return false;
            }
            return true;
        }
        if (condition.op != Condition::Op::In) return false;
        // “其中之一”：命中一个就够了。
        bool hit = false;
        block->value.forEachStringItem([&](std::string_view item) {
            hit = containsValue(condition.values, item);
            return !hit;
        });
        return hit;
    }
    if (!block->value.isScalar()) return false;
    const std::string& text = block->value.text;

    switch (condition.op) {
        case Condition::Op::In: return containsValue(condition.values, text);
        case Condition::Op::Range:
            if (column.field->type == FieldType::Number) {
                const std::optional<Number> value = parseNumber(text);
                if (!value) return false;
                if (!condition.from.empty()) {
                    const std::optional<Number> from = parseNumber(condition.from);
                    if (!from || value->asReal < from->asReal) return false;
                }
                if (!condition.to.empty()) {
                    const std::optional<Number> to = parseNumber(condition.to);
                    if (!to || value->asReal > to->asReal) return false;
                }
                return true;
            }
            // 日期和时间是定长的 ISO 写法，按字典序比较就是按时间比较。
            return (condition.from.empty() || text >= condition.from) && (condition.to.empty() || text <= condition.to);
        case Condition::Op::Contains:
        case Condition::Op::Unset:
        case Condition::Op::Other:
        // 按判断的条件不在这里判：matches 把它交给 judge 算好的编号集合，走不到这个函数。
        case Condition::Op::Unreferenced:
        case Condition::Op::Unreached:
        case Condition::Op::Unmet: return false;
    }
    return false;
}

// 按判断的条件：先算成编号集合，再按集合筛。判断取决于别的文档，读的时候现算，同一次请求里的筛选、排序和
// 聚合共用这一份。
struct Judged {
    std::string relation;                     // 条件里写的“类型.字段”，或者 unmet 的“类型”
    std::unordered_set<std::string> ids;      // 满足判断的那些
};

// 查询里每个按判断的条件各算一份。写法、类型、字段和集合的那一头不对都是 BAD_REQUEST：它来自地址栏，
// 是请求写错了，不是库配置错了。
std::vector<Judged> judge(std::shared_ptr<const LibraryState> state, const CollectionDef& collection, const Query& query) {
    std::vector<Judged> out;
    for (const Condition& condition : query.conditions) {
        if (!isJudged(condition.op)) continue;
        // unmet 判的是这一篇自己的判断，只写类型；其余两种判的是谁沿着一条关系指向它，写“类型.字段”。
        const bool own = condition.op == Condition::Op::Unmet;
        const std::string name = own         ? "unmet"
                                 : condition.op == Condition::Op::Unreferenced ? "unreferenced"
                                                                                 : "unreached";
        const std::size_t dot = condition.field.find('.');
        if (!own && (dot == std::string::npos || dot == 0 || dot + 1 == condition.field.size())) {
            throwError(errors::kBadRequest,
                       "a " + name + " condition is written as " + name + ".<type>.<field>",
                       {{"condition", condition.field}});
        }
        if (own && dot != std::string::npos) {
            throwError(errors::kBadRequest, "an unmet condition is written as unmet.<type>",
                       {{"condition", condition.field}});
        }
        const std::string typeName = own ? condition.field : condition.field.substr(0, dot);
        const TypeDef* holder = state->skeleton->type(typeName);
        if (holder == nullptr) {
            throwError(errors::kBadRequest,
                       "unknown type '" + typeName + "' in condition '" + name + "." + condition.field + "'",
                       {{"condition", condition.field}, {"type", typeName}});
        }
        if (own) {
            // 只有带 judgment 字段的类型谈得上自己的判断；也只有它的集合筛得出“不满足”。
            if (judgmentFieldOf(holder) == nullptr) {
                throwError(errors::kBadRequest,
                           "'" + typeName + "' has no single judgment field; unmet only judges such types",
                           {{"condition", condition.field}, {"type", typeName}});
            }
            if (collection.typeName != typeName) {
                throwError(errors::kBadRequest,
                           "collection '" + collection.name + "' is of type '" + collection.typeName +
                               "', which is not what unmet." + condition.field + "' judges",
                           {{"condition", condition.field}, {"collection", collection.name}});
            }
            Judged judged;
            judged.relation = condition.field;
            for (const std::string& id : unmetOf(*state, *holder)) judged.ids.insert(id);
            out.push_back(std::move(judged));
            continue;
        }
        const std::string fieldName = condition.field.substr(dot + 1);
        const FieldDef* field = holder->field(fieldName);
        if (field == nullptr || (field->type != FieldType::Ref && field->type != FieldType::Refs)) {
            throwError(errors::kBadRequest,
                       "'" + fieldName + "' is not a reference field of type '" + typeName + "' in condition '" +
                           name + "." + condition.field + "'",
                       {{"condition", condition.field}, {"type", typeName}, {"field", fieldName}});
        }
        // 没到看的是指着它的准则；关系写在别的类型上时，指着它的不是准则，这个条件筛不出东西。
        if (condition.op == Condition::Op::Unreached && judgmentFieldOf(holder) == nullptr) {
            throwError(errors::kBadRequest,
                       "'" + condition.field + "' is not written on a type with a judgment field; unreached judges criteria",
                       {{"condition", condition.field}, {"type", typeName}, {"field", fieldName}});
        }
        // 只有被这条关系指向的那一头筛得出这几种判断：别的集合里的文档压根不在它的范围里。
        const std::vector<std::string> targets =
            field->of.empty() ? std::vector<std::string>{typeName} : field->of;
        if (std::find(targets.begin(), targets.end(), collection.typeName) == targets.end()) {
            throwError(errors::kBadRequest,
                       "collection '" + collection.name + "' is of type '" + collection.typeName +
                           "', which is not what '" + condition.field + "' points at",
                       {{"condition", condition.field}, {"collection", collection.name}});
        }
        std::vector<std::string> ids;
        switch (condition.op) {
            case Condition::Op::Unreferenced: ids = TraceService(state).unreferenced(typeName, fieldName); break;
            case Condition::Op::Unreached: ids = TraceService(state).unreached(typeName, fieldName); break;
            default: break;
        }
        Judged judged;
        judged.relation = condition.field;
        for (const std::string& id : ids) judged.ids.insert(id);
        out.push_back(std::move(judged));
    }
    return out;
}

// skip 是一个字段名：不算它上面的条件。聚合时用它把“自己这个维度”摘出去。judged 是 judge 算好的编号集合。
// idFilter 是查询里带了值的编号集，没带值时是空指针：空集也是空集，一篇都不命中，不能当成没给。
bool matches(const DocumentData& doc, const TypeDef& type, const Query& query, std::string_view skip,
             const std::vector<Judged>& judged, const std::unordered_set<std::string>* idFilter) {
    if (!query.keyword.empty() && !asciiContainsIgnoreCase(doc.title, query.keyword) &&
        !asciiContainsIgnoreCase(doc.id, query.keyword)) {
        return false;
    }
    if (!query.folder.empty() && doc.folder != query.folder) return false;
    if (skip != "tags" && !containsAll(doc.tags, query.tags)) return false;
    // 有问题就命中：错误和警告都算，和检查列出全部问题的口径一致。
    if (query.hasIssues && doc.issues.empty()) return false;
    if (idFilter != nullptr && idFilter->find(doc.id) == idFilter->end()) return false;
    for (const Condition& condition : query.conditions) {
        if (isJudged(condition.op)) continue;
        if (condition.field == skip) continue;
        if (!conditionHolds(doc, type, columnOf(condition.field, type), condition)) return false;
    }
    for (const Judged& item : judged) {
        if (item.ids.find(doc.id) == item.ids.end()) return false;
    }
    return true;
}

struct SortValue {
    bool missing = true;
    double number = 0.0;
    std::string_view text;
};

SortValue sortValue(const DocumentData& doc, const Column& column) {
    // id 列用加载时算好的比较键，它的字节顺序就是 id 的顺序。
    if (column.kind == Column::Kind::Id) return {false, 0.0, doc.sortKey};
    if (column.kind == Column::Kind::Folder) return {false, 0.0, doc.folder};
    if (column.kind != Column::Kind::Field) return {};

    const frontmatter::KeyBlock* block = doc.find(column.field->name);
    if (block == nullptr || !block->value.isScalar() || block->value.isNullish()) return {};
    if (column.field->type == FieldType::Boolean) {
        // True、TRUE 和 true 是同一种布尔写法，conformsToType 认，排序也要认。
        const std::optional<bool> flag = parseBoolean(block->value.text);
        if (!flag) return {};
        return {false, *flag ? 1.0 : 0.0, std::string_view()};
    }
    if (column.field->type == FieldType::Number) {
        const std::optional<Number> value = parseNumber(block->value.text);
        if (!value) return {};
        return {false, value->asReal, std::string_view()};
    }
    return {false, 0.0, block->value.text};
}

int compareText(std::string_view a, std::string_view b) {
    // 合法的 UTF-8 按字节比较就是按码位比较。
    return a == b ? 0 : (a < b ? -1 : 1);
}

// 两个都有值的行按这个列比。调用处已经把缺值的行挑出去了。
int compareValues(const SortValue& x, const SortValue& y, const Column& column) {
    switch (column.kind) {
        case Column::Kind::Id: return compareText(x.text, y.text);
        case Column::Kind::Folder: return compareText(x.text, y.text);
        case Column::Kind::Tags: return 0;
        case Column::Kind::Field: break;
    }

    switch (column.field->type) {
        case FieldType::Number: return x.number < y.number ? -1 : (x.number > y.number ? 1 : 0);
        case FieldType::Boolean:
            // false（0）排在 true（1）前面。
            return x.number < y.number ? -1 : (x.number > y.number ? 1 : 0);
        case FieldType::Enum: {
            // 按取值表里的顺序。
            const int ix = column.field->valueIndex(x.text);
            const int iy = column.field->valueIndex(y.text);
            return ix < iy ? -1 : (ix > iy ? 1 : 0);
        }
        case FieldType::Ref: return compareDocIds(x.text, y.text);
        default: return compareText(x.text, y.text);
    }
}

const CollectionDef& requireCollection(const LibraryState& state, const std::string& name) {
    const CollectionDef* collection = state.collection(name);
    if (collection == nullptr) {
        throwError(errors::kCollectionNotFound, "collection does not exist: " + name, {{"collection", name}});
    }
    return *collection;
}

}  // namespace

Page<std::shared_ptr<const DocSummary>> Library::query(const Query& query, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const CollectionDef& collection = requireCollection(*state, query.collection);

    // 集合的配置有错误时照样能列出文档，只是没有字段可以筛和排。
    static const TypeDef kNoType;
    const TypeDef* type = state->type(collection.typeName);
    const TypeDef& fields = type != nullptr ? *type : kNoType;
    validateQuery(query, fields);
    const std::vector<Judged> judged = judge(state, collection, query);

    // 编号集带了值就先换成集合：区间里每篇查一次，别在 matches 里线性找。空集照常过滤，一篇都不命中。
    const std::unordered_set<std::string> idSet = query.ids.has_value()
                                                     ? std::unordered_set<std::string>(query.ids->begin(), query.ids->end())
                                                     : std::unordered_set<std::string>();
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() ? &idSet : nullptr;

    const auto [begin, end] = state->collectionRange(query.collection);

    std::vector<std::shared_ptr<const DocumentData>> found;
    for (std::size_t i = begin; i < end; ++i) {
        if (matches(*state->docs[i], fields, query, std::string_view(), judged, idFilter)) found.push_back(state->docs[i]);
    }

    // 次级键固定是 id 升序，翻页才不会重复或漏行。
    std::vector<Column> columns;
    for (const SortKey& key : query.sort) columns.push_back(columnOf(key.field, fields));
    std::stable_sort(found.begin(), found.end(), [&](const auto& a, const auto& b) {
        for (std::size_t i = 0; i < columns.size(); ++i) {
            // 缺值的行排在最后，和升降无关：先比“缺不缺”，再按方向比值。
            const SortValue x = sortValue(*a, columns[i]);
            const SortValue y = sortValue(*b, columns[i]);
            if (x.missing || y.missing) {
                if (x.missing != y.missing) return y.missing;
            } else {
                int c = compareValues(x, y, columns[i]);
                if (query.sort[i].descending) c = -c;
                if (c != 0) return c < 0;
            }
        }
        return a->sortKey < b->sortKey;
    });

    Page<std::shared_ptr<const DocSummary>> page;
    page.total = found.size();
    page.page = query.page;
    page.pageSize = query.pageSize;
    const std::size_t first = static_cast<std::size_t>(query.page - 1) * static_cast<std::size_t>(query.pageSize);
    if (first < found.size()) {
        const std::size_t last = (std::min)(first + static_cast<std::size_t>(query.pageSize), found.size());
        page.items.reserve(last - first);
        // 行上的两样求值只给当前页算，读的时候现算，不进摘要的缓存：自己的判断（类型里有且只有一个 judgment 字段时），
        // 和到了没到（有带 judgment 字段的类型指着这个类型时）。整页共用一个求值器：同一句话只扫一遍。
        const bool judgedType = judgmentFieldOf(type) != nullptr;
        JudgmentEvaluator verdicts(*state);
        ReachedEvaluator reached(*state);
        for (std::size_t i = first; i < last; ++i) {
            std::shared_ptr<DocSummary> summary = summarizeDocument(*found[i], type);
            if (judgedType) summary->judgment = verdicts.evaluate(*found[i]);
            summary->reached = reached.evaluate(*found[i]);
            page.items.push_back(std::move(summary));
        }
    }
    return page;
}

Facets Library::facets(const Query& query, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const CollectionDef& collection = requireCollection(*state, query.collection);

    static const TypeDef kNoType;
    const TypeDef* type = state->type(collection.typeName);
    const TypeDef& fields = type != nullptr ? *type : kNoType;
    validateQuery(query, fields);
    const std::vector<Judged> judged = judge(state, collection, query);

    // 编号集带了值就先换成集合，理由同 query。空集照常过滤，各维度的计数都是 0。
    const std::unordered_set<std::string> idSet = query.ids.has_value()
                                                     ? std::unordered_set<std::string>(query.ids->begin(), query.ids->end())
                                                     : std::unordered_set<std::string>();
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() ? &idSet : nullptr;

    const auto [begin, end] = state->collectionRange(query.collection);

    // 除某个维度之外的其余条件。按判断的条件不是维度，每一遍都算。
    const auto count = [&](std::string_view skip, const auto& onDoc) {
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& doc = *state->docs[i];
            if (matches(doc, fields, query, skip, judged, idFilter)) onDoc(doc);
        }
    };

    Facets out;
    count(std::string_view(), [&](const DocumentData&) { ++out.total; });

    // 标签：按码位排序。
    std::map<std::string, std::size_t> tagCounts;
    count("tags", [&](const DocumentData& doc) {
        for (const std::string& tag : doc.tags) ++tagCounts[tag];
    });
    for (const auto& entry : tagCounts) out.tags.push_back(FacetValue{entry.first, entry.second});

    // 每个 enum 字段一项：这一组里各个取值的篇数，外加没设置这个键的篇数。
    for (const FieldDef& field : fields.fields) {
        if (field.type != FieldType::Enum) continue;
        EnumCount counter(field);
        count(field.name, [&](const DocumentData& doc) { counter.add(doc); });
        out.fields.push_back(counter.finish());
    }

    // 取值有限的 string 和 strings 字段（比如负责人）和单个 ref 字段（比如里程碑）也各一项，取值按码位排序。
    // 标题每篇都不一样，不聚合；refs 是列表，依赖列表做不成筛选片，也不聚合。
    // strings 的每一项各计一次，所以一篇多人的任务在每个人的计数里都算。
    for (const FieldDef& field : fields.fields) {
        const bool text =
            (field.type == FieldType::String && field.name != "title") || field.type == FieldType::Strings;
        if (!text && field.type != FieldType::Ref) continue;
        const std::size_t limit = text ? kMaxStringFacetValues : kMaxRefFacetValues;

        std::map<std::string, std::size_t> valueCounts;
        FieldFacet facet;
        facet.field = field.name;
        bool tooMany = false;
        // strings 字段查重用的，见下。
        std::vector<std::string_view> seen;
        for (std::size_t i = begin; i < end && !tooMany; ++i) {
            const DocumentData& doc = *state->docs[i];
            if (!matches(doc, fields, query, field.name, judged, idFilter)) continue;
            const frontmatter::KeyBlock* block = doc.find(field.name);
            if (block == nullptr || block->value.isNullish()) {
                ++facet.unset;
            } else if (field.type == FieldType::Strings) {
                // 这一篇的取值先收在这里查重。容量留着复用，不每篇重新分配。
                seen.clear();
                // 值不合法的文档两边都不算；空列表等于没有取值。
                if (!block->value.forEachStringItem([&](std::string_view item) {
                        seen.push_back(item);
                        return true;
                    })) {
                    continue;
                }
                if (seen.empty()) {
                    ++facet.unset;
                    continue;
                }
                for (auto item = seen.cbegin(); item != seen.cend(); ++item) {
                    // 同一篇里重复写的只算一次，筛选片上的数字才和筛出来的篇数对得上。
                    if (std::find(seen.cbegin(), item, *item) == item) ++valueCounts[std::string(*item)];
                }
                tooMany = valueCounts.size() > limit;
            } else if (block->value.isScalar()) {
                ++valueCounts[block->value.text];
                tooMany = valueCounts.size() > limit;
            }
        }
        if (tooMany) continue;
        for (const auto& entry : valueCounts) facet.values.push_back(FacetValue{entry.first, entry.second});
        out.fields.push_back(std::move(facet));
    }
    return out;
}

std::vector<DocRef> Library::titles(const std::string& name, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    requireCollection(*state, name);

    const auto [begin, end] = state->collectionRange(name);
    std::vector<DocRef> out;
    for (std::size_t i = begin; i < end; ++i) {
        if (!state->docs[i]->number.empty()) out.push_back(DocRef{state->docs[i]->id, state->docs[i]->title});
    }
    return out;
}

}  // namespace tickink
