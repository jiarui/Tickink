#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink {

namespace {

// string 字段和单个 ref 字段的取值超过这么多种就不进聚合：这种字段筛不动，也没必要把剩下的篇数完。
constexpr std::size_t kMaxStringFacetValues = 100;
constexpr std::size_t kMaxRefFacetValues = 200;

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

// 一个条件连同它查好的列和预先解析过的值。条件不随文档变，而这些在每篇文档上都要用：按名字找字段、
// 把编号规范成身份键、把区间的两头解析成数字，都只做一次，不在每篇上重做。
struct CompiledCondition {
    const Condition* condition;
    Column column;
    std::vector<std::string> idKeys;       // in.id：条件里的值规范成身份键
    std::optional<Number> from;            // 数字区间的两头
    std::optional<Number> to;
};

// 查询里和类型对过的一部分：条件都合法，列和值都查好了。
struct CompiledQuery {
    std::vector<CompiledCondition> conditions;
    std::vector<Column> sortColumns;
};

void validateCondition(const Condition& condition, const Column& column) {
    bool ok = true;
    switch (condition.op) {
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

CompiledQuery compileQuery(const Query& query, const TypeDef& type) {
    if (query.page < 1) throwError(errors::kBadRequest, "page must start at 1");
    if (query.pageSize < 1 || query.pageSize > kMaxPageSize) {
        throwError(errors::kBadRequest, "pageSize must be between 1 and " + std::to_string(kMaxPageSize));
    }
    CompiledQuery out;
    out.conditions.reserve(query.conditions.size());
    for (const Condition& condition : query.conditions) {
        CompiledCondition compiled;
        compiled.condition = &condition;
        compiled.column = columnOf(condition.field, type);
        validateCondition(condition, compiled.column);
        if (compiled.column.kind == Column::Kind::Id && condition.op == Condition::Op::In) {
            // 按编号筛（比如追溯里“在表格中查看”带着引用值）比的是身份键：位数不同的补零写法是同一个编号。
            compiled.idKeys.reserve(condition.values.size());
            for (const std::string& value : condition.values) {
                if (const std::optional<DocNumber> number = parseDocNumber(value)) compiled.idKeys.push_back(numberKey(*number));
            }
        }
        if (condition.op == Condition::Op::Range && compiled.column.kind == Column::Kind::Field &&
            compiled.column.field->type == FieldType::Number) {
            compiled.from = condition.from.empty() ? std::nullopt : parseNumber(condition.from);
            compiled.to = condition.to.empty() ? std::nullopt : parseNumber(condition.to);
        }
        out.conditions.push_back(std::move(compiled));
    }
    out.sortColumns.reserve(query.sort.size());
    for (const SortKey& key : query.sort) {
        const Column column = columnOf(key.field, type);
        if (!isSortable(column)) {
            throwError(errors::kBadRequest, "cannot sort by '" + key.field + "'", {{"field", key.field}});
        }
        out.sortColumns.push_back(column);
    }
    return out;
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

bool conditionHolds(const DocumentData& doc, const CompiledCondition& compiled) {
    const Column& column = compiled.column;
    const Condition& condition = *compiled.condition;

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
        }
    }

    if (column.kind == Column::Kind::Id || column.kind == Column::Kind::Folder) {
        const std::string_view text = column.kind == Column::Kind::Id ? std::string_view(doc.id)
                                                                       : std::string_view(doc.folder);
        switch (condition.op) {
            case Condition::Op::In:
                if (containsValue(condition.values, text)) return true;
                // 身份键在编译条件时已经算好，这里只比。
                return column.kind == Column::Kind::Id && !doc.identity.empty() &&
                       containsValue(compiled.idKeys, doc.identity);
            case Condition::Op::Range:
                return (condition.from.empty() || text >= condition.from) &&
                       (condition.to.empty() || text <= condition.to);
            case Condition::Op::Unset:
                // folder 是相对集合根的路径，空即“在集合根”；id 每篇都有，永远不会是未设置。
                return column.kind == Column::Kind::Folder && text.empty();
            case Condition::Op::Other:
            case Condition::Op::Contains: return false;
        }
    }

    const frontmatter::KeyBlock* block = doc.find(column.field->name);
    if (condition.op == Condition::Op::Unset) {
        // 纯结构的判断：只看这一篇自己的键在不在。作废不作废、“无来源”这些语义由界面在投影上算，这里不认。
        // strings 的空列表等于没有取值。
        return block == nullptr || block->value.isNullish() ||
               (isList(column) && block->value.isSequence() && block->value.sequence.empty());
    }
    if (condition.op == Condition::Op::Other) {
        // 兜底：没有值，或者值不在取值表里。看板的“其他”一栏用它，这样每个文档都落在某一栏里。
        // 写成了列表或映射的值也不是取值表里的一个，一并算进来；只对枚举字段成立，compileQuery 已经把关。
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
                // 两头在编译条件时解析过；写得不合法的到不了这里，parseNumber 失败当作这一头不限。
                if (compiled.from && value->asReal < compiled.from->asReal) return false;
                if (compiled.to && value->asReal > compiled.to->asReal) return false;
                return true;
            }
            // 日期和时间是定长的 ISO 写法，按字典序比较就是按时间比较。
            return (condition.from.empty() || text >= condition.from) && (condition.to.empty() || text <= condition.to);
        case Condition::Op::Contains:
        case Condition::Op::Unset:
        case Condition::Op::Other: return false;
    }
    return false;
}

// 编号集带了值就先换成集合：区间里每篇查一次，别在 matches 里线性找。空集照常过滤，一篇都不命中。
std::unordered_set<std::string> idSetOf(const Query& query) {
    std::unordered_set<std::string> idSet;
    if (query.ids.has_value()) idSet.insert(query.ids->begin(), query.ids->end());
    return idSet;
}

// 和条件、编号集无关的那几样：关键字、子文件夹、带没带问题。tags 的条件单独算，聚合标签时要把它摘出去。
bool globallyMatches(const DocumentData& doc, const Query& query, const std::unordered_set<std::string>* idFilter) {
    if (!query.keyword.empty() && !asciiContainsIgnoreCase(doc.title, query.keyword) &&
        !asciiContainsIgnoreCase(doc.id, query.keyword)) {
        return false;
    }
    if (!query.folder.empty() && doc.folder != query.folder) return false;
    // 有问题就命中：错误和警告都算，和设置页问题汇总列出全部问题的口径一致。
    if (query.hasIssues && doc.issues.empty()) return false;
    if (idFilter != nullptr && idFilter->find(doc.id) == idFilter->end()) return false;
    return true;
}

bool matches(const DocumentData& doc, const CompiledQuery& compiled, const Query& query, std::string_view skip,
             const std::unordered_set<std::string>* idFilter) {
    if (!globallyMatches(doc, query, idFilter)) return false;
    if (skip != "tags" && !containsAll(doc.tags, query.tags)) return false;
    for (const CompiledCondition& condition : compiled.conditions) {
        if (condition.condition->field == skip) continue;
        if (!conditionHolds(doc, condition)) return false;
    }
    return true;
}

// 一行在一个排序列上的键。text 指向文档里的值，或者指向 rowKeys 里算出来的引用列比较键。
struct SortValue {
    bool missing = true;
    double number = 0.0;
    std::string_view text;
};

// 一行在一个列上的排序键。引用列的比较键是算出来的字符串，调用方把它们收在 refKeys 里，text 指向那里。
// 收键的容器往里加时不能搬动已有的元素：短的字符串存在对象自己里面，搬走了 text 就指到了别处。
SortValue sortValue(const DocumentData& doc, const Column& column, std::deque<std::string>& refKeys) {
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
    if (column.field->type == FieldType::Enum) {
        // 按取值表里的顺序：下标当数比。
        const int index = column.field->valueIndex(block->value.text);
        return {false, static_cast<double>(index), std::string_view()};
    }
    if (column.field->type == FieldType::Ref) {
        refKeys.push_back(docIdOrderKey(block->value.text));
        return {false, 0.0, refKeys.back()};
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
        case FieldType::Enum: return x.number < y.number ? -1 : (x.number > y.number ? 1 : 0);
        case FieldType::Ref: return compareText(x.text, y.text);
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

// 位掩码：每个条件占一位，标签的条件占最后一位。多于 64 个条件就多占几个字。
struct Mask {
    std::vector<std::uint64_t> words;
    explicit Mask(std::size_t bits) : words((bits + 63) / 64, 0) {}
    void set(std::size_t bit) { words[bit / 64] |= std::uint64_t{1} << (bit % 64); }
};

// 聚合的一个维度。每个维度对“除它自己以外的其余条件”命中的文档计数。
struct Dimension {
    enum class Kind : std::uint8_t { Tags, Enum, Text };
    Kind kind;
    const FieldDef* field;  // 标签维度没有字段
    std::size_t limit = 0;  // 取值超过这么多就整个不要（string、strings、ref）
    Mask skip;              // 这个维度自己的条件占的位：数它时不要求这些位
    std::optional<EnumCount> counter;
    std::map<std::string, std::size_t> counts;
    std::vector<std::string_view> seen;  // strings 字段这一篇的取值，查重用；容量留着复用
    std::size_t unset = 0;
    bool tooMany = false;

    Dimension(Kind kindOf, const FieldDef* fieldOf, std::size_t bits) : kind(kindOf), field(fieldOf), skip(bits) {}
};

// 这些位里在范围内的那一些：最后一个字里超出范围的位不算。
std::uint64_t definedBits(std::size_t word, std::size_t words, std::size_t bits) {
    if (word + 1 < words || bits % 64 == 0) return ~std::uint64_t{0};
    return (std::uint64_t{1} << (bits % 64)) - 1;
}

// 范围内的位是不是都置上了。
bool allSet(const Mask& mask, std::size_t bits) {
    for (std::size_t w = 0; w < mask.words.size(); ++w) {
        if (mask.words[w] != definedBits(w, mask.words.size(), bits)) return false;
    }
    return true;
}

// 除了 skip 里的位，范围内的位是不是都置上了。
bool allSetExcept(const Mask& mask, const Mask& skip, std::size_t bits) {
    for (std::size_t w = 0; w < mask.words.size(); ++w) {
        const std::uint64_t wanted = definedBits(w, mask.words.size(), bits);
        if ((mask.words[w] | skip.words[w]) != wanted) return false;
    }
    return true;
}

void addTo(Dimension& dim, const DocumentData& doc) {
    if (dim.tooMany) return;
    if (dim.kind == Dimension::Kind::Tags) {
        for (const std::string& tag : doc.tags) ++dim.counts[tag];
        return;
    }
    if (dim.kind == Dimension::Kind::Enum) {
        dim.counter->add(doc);
        return;
    }
    const frontmatter::KeyBlock* block = doc.find(dim.field->name);
    if (block == nullptr || block->value.isNullish()) {
        ++dim.unset;
    } else if (dim.field->type == FieldType::Strings) {
        dim.seen.clear();
        // 值不合法的文档两边都不算；空列表等于没有取值。
        if (!block->value.forEachStringItem([&](std::string_view item) {
                dim.seen.push_back(item);
                return true;
            })) {
            return;
        }
        if (dim.seen.empty()) {
            ++dim.unset;
            return;
        }
        for (auto item = dim.seen.cbegin(); item != dim.seen.cend(); ++item) {
            // 同一篇里重复写的只算一次，筛选片上的数字才和筛出来的篇数对得上。
            if (std::find(dim.seen.cbegin(), item, *item) == item) ++dim.counts[std::string(*item)];
        }
        dim.tooMany = dim.counts.size() > dim.limit;
    } else if (block->value.isScalar()) {
        ++dim.counts[block->value.text];
        dim.tooMany = dim.counts.size() > dim.limit;
    }
}

}  // namespace

Page<std::shared_ptr<const DocSummary>> Library::query(const Query& query, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const CollectionDef& collection = requireCollection(*state, query.collection);

    // 集合的配置有错误时照样能列出文档，只是没有字段可以筛和排。
    static const TypeDef kNoType;
    const TypeDef* type = state->type(collection.typeName);
    const TypeDef& fields = type != nullptr ? *type : kNoType;
    const CompiledQuery compiled = compileQuery(query, fields);
    const std::unordered_set<std::string> idSet = idSetOf(query);
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() ? &idSet : nullptr;

    const auto [begin, end] = state->collectionRange(query.collection);

    std::vector<std::shared_ptr<const DocumentData>> found;
    for (std::size_t i = begin; i < end; ++i) {
        if (matches(*state->docs[i], compiled, query, std::string_view(), idFilter)) found.push_back(state->docs[i]);
    }

    Page<std::shared_ptr<const DocSummary>> page;
    page.total = found.size();
    page.page = query.page;
    page.pageSize = query.pageSize;
    const std::size_t first = static_cast<std::size_t>(query.page - 1) * static_cast<std::size_t>(query.pageSize);
    const std::size_t last =
        first < found.size() ? (std::min)(first + static_cast<std::size_t>(query.pageSize), found.size()) : first;
    const auto take = [&](const auto& docAt) {
        page.items.reserve(last - first);
        for (std::size_t i = first; i < last; ++i) page.items.push_back(summarizeDocument(docAt(i), type));
    };

    const std::size_t columns = compiled.sortColumns.size();
    if (columns == 0) {
        // 不带排序：快照里集合内本来就是比较键升序（加载时排好，换入不动位置），命中按这个顺序取页就是 id 升序。
        // 排序是为有排序键的查询准备的，这里不能让默认的列表页替它付每一行一份键的代价。
        take([&](std::size_t i) -> const DocumentData& { return *found[i]; });
        return page;
    }

    // 排序键先为每一行算好再排，键和行的下标放在一起：比较的时候顺着比过去，不用每比一次再到别处取键。
    // 缺值的行排在最后，和升降无关，所以每一级先比“缺不缺”，有值的才比值；次级键固定是 id 升序，翻页才不会
    // 重复或漏行。最后一级把 sortKey 也放进键里，整个比较器不再碰文档。
    std::deque<std::string> refKeys;
    struct Row {
        std::vector<SortValue> keys;  // 各列的键，最后多一项是 id 的比较键
        const DocumentData* doc;
    };
    std::vector<Row> rows;
    rows.reserve(found.size());
    for (const auto& doc : found) {
        Row row;
        row.keys.reserve(columns + 1);
        for (std::size_t k = 0; k < columns; ++k) row.keys.push_back(sortValue(*doc, compiled.sortColumns[k], refKeys));
        row.keys.push_back(SortValue{false, 0.0, doc->sortKey});
        row.doc = doc.get();
        rows.push_back(std::move(row));
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        for (std::size_t k = 0; k < columns; ++k) {
            const SortValue& x = a.keys[k];
            const SortValue& y = b.keys[k];
            if (x.missing || y.missing) {
                if (x.missing != y.missing) return y.missing;
            } else {
                int c = compareValues(x, y, compiled.sortColumns[k]);
                if (query.sort[k].descending) c = -c;
                if (c != 0) return c < 0;
            }
        }
        return a.keys[columns].text < b.keys[columns].text;
    });
    take([&](std::size_t i) -> const DocumentData& { return *rows[i].doc; });
    return page;
}

Facets Library::facets(const Query& query, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const CollectionDef& collection = requireCollection(*state, query.collection);

    static const TypeDef kNoType;
    const TypeDef* type = state->type(collection.typeName);
    const TypeDef& fields = type != nullptr ? *type : kNoType;
    const CompiledQuery compiled = compileQuery(query, fields);
    const std::unordered_set<std::string> idSet = idSetOf(query);
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() ? &idSet : nullptr;

    const auto [begin, end] = state->collectionRange(query.collection);

    // 一遍扫过去给每篇算出它满足哪些条件，每个维度只数“除了自己那个字段上的条件以外都满足”的文档。
    // 按维度各扫一遍的话，条件要在每篇上重算一遍：维度有几个就多算几遍。
    const std::size_t count = compiled.conditions.size();
    const std::size_t bits = count + 1;  // 多出来的一位给标签的条件
    const auto conditionsOn = [&](std::string_view field) {
        Mask mask(bits);
        for (std::size_t i = 0; i < count; ++i) {
            if (compiled.conditions[i].condition->field == field) mask.set(i);
        }
        return mask;
    };

    std::vector<Dimension> dims;
    {
        Dimension tags(Dimension::Kind::Tags, nullptr, bits);
        tags.skip.set(count);
        const Mask onTags = conditionsOn("tags");
        for (std::size_t w = 0; w < tags.skip.words.size(); ++w) tags.skip.words[w] |= onTags.words[w];
        dims.push_back(std::move(tags));
    }
    // 每个 enum 字段一项：这一组里各个取值的篇数，外加没设置这个键的篇数。
    for (const FieldDef& field : fields.fields) {
        if (field.type != FieldType::Enum) continue;
        Dimension dim(Dimension::Kind::Enum, &field, bits);
        dim.skip = conditionsOn(field.name);
        dim.counter.emplace(field);
        dims.push_back(std::move(dim));
    }
    // 取值有限的 string 和 strings 字段（比如负责人）和单个 ref 字段（比如里程碑）也各一项，取值按码位排序。
    // 标题每篇都不一样，不聚合；refs 是列表，依赖列表做不成筛选片，也不聚合。
    // strings 的每一项各计一次，所以一篇多人的任务在每个人的计数里都算。
    for (const FieldDef& field : fields.fields) {
        const bool text = (field.type == FieldType::String && field.name != "title") || field.type == FieldType::Strings;
        if (!text && field.type != FieldType::Ref) continue;
        Dimension dim(Dimension::Kind::Text, &field, bits);
        dim.skip = conditionsOn(field.name);
        dim.limit = text ? kMaxStringFacetValues : kMaxRefFacetValues;
        dims.push_back(std::move(dim));
    }

    Mask holds(bits);
    std::size_t total = 0;
    for (std::size_t i = begin; i < end; ++i) {
        const DocumentData& doc = *state->docs[i];
        if (!globallyMatches(doc, query, idFilter)) continue;
        std::fill(holds.words.begin(), holds.words.end(), 0);
        if (containsAll(doc.tags, query.tags)) holds.set(count);
        for (std::size_t k = 0; k < count; ++k) {
            if (conditionHolds(doc, compiled.conditions[k])) holds.set(k);
        }
        if (allSet(holds, bits)) ++total;
        for (Dimension& dim : dims) {
            if (allSetExcept(holds, dim.skip, bits)) addTo(dim, doc);
        }
    }

    Facets out;
    out.total = total;
    // 标签：按码位排序。
    for (const Dimension& dim : dims) {
        if (dim.kind == Dimension::Kind::Tags) {
            for (const auto& entry : dim.counts) out.tags.push_back(FacetValue{entry.first, entry.second});
        }
    }
    // 取值超过上限的字段不出这一行。
    for (Dimension& dim : dims) {
        if (dim.kind == Dimension::Kind::Tags || dim.tooMany) continue;
        FieldFacet facet;
        if (dim.kind == Dimension::Kind::Enum) {
            facet = dim.counter->finish();
        } else {
            facet.field = dim.field->name;
            for (const auto& entry : dim.counts) facet.values.push_back(FacetValue{entry.first, entry.second});
            facet.unset = dim.unset;
        }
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
