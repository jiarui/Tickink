#include "internal.hpp"

namespace tickink {

namespace {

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
    std::vector<std::string_view> seen;  // strings 字段这一篇的取值，查查重用；容量留着复用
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

// 一个字段在范围里的每个类型里是不是同一种字段（枚举还要取值表一样）。同名的字段在每个类型里声明得一样才合成
// 一个维度，否则各类型的取值对不上，这个维度不给。类型里没有这个字段的，不算一样。只看还有文档可能命中的类型：
// 条件把范围收窄到声明了它的类型，别的类型一篇也不进聚合。
bool sameFieldEverywhere(const std::vector<const CompiledType*>& types, const FieldDef& field) {
    for (const CompiledType* compiled : types) {
        if (compiled->type == nullptr) return false;
        const FieldDef* mine = compiled->type->field(field.name);
        if (mine == nullptr || mine->type != field.type) return false;
        if (field.type == FieldType::Enum && mine->values != field.values) return false;
    }
    return true;
}

// string 字段和单个 ref 字段的取值超过这么多种就不进聚合：这种字段筛不动，也没必要把剩下的篇数完。
constexpr std::size_t kMaxStringFacetValues = 100;
constexpr std::size_t kMaxRefFacetValues = 200;

}  // namespace

// 聚合：一遍扫过去给每篇算出它满足哪些条件，每个维度只数“除了自己那个字段上的条件以外都满足”的文档。
// 按维度各扫一遍的话，条件要在每篇上重算一遍：维度有几个就多算几遍。
Facets runFacets(const LibraryState& state, const Query& query, const ResolvedScope& scope,
                 const std::vector<CompiledType>& types, const SemiJoin* semiJoin) {
    static const TypeDef kNoType;
    const std::unordered_set<std::string> idSet = idSetOf(query);
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() ? &idSet : nullptr;

    // 维度只看还有文档可能命中的类型：条件把范围收窄到声明了它的类型，过不了的类型一篇也不进聚合。
    // 维度从其中第一个类型的声明来，只留每个类型里都一样的字段；点名了 groupBy 就只留点名的。
    // 一个类型都过不了条件时聚合是空的：没有维度，点名的维度不必对得上任何类型。
    std::vector<const CompiledType*> active;
    for (const CompiledType& compiled : types) {
        if (isActive(compiled)) active.push_back(&compiled);
    }
    const TypeDef& fields = active.empty() || active.front()->type == nullptr ? kNoType : *active.front()->type;
    // 条件的位图按条件数定宽，随便哪个类型的都一样宽：没有活跃的类型时拿第一个类型的撑着，逐篇判断时自会全不命中。
    const CompiledType* const source = active.empty() ? (types.empty() ? nullptr : &types.front()) : active.front();
    const std::vector<CompiledCondition>& conditions = source == nullptr ? std::vector<CompiledCondition>() : source->conditions;
    const std::size_t count = conditions.size();
    const std::size_t bits = count + 1;  // 多出来的一位给标签的条件
    const auto conditionsOn = [&](std::string_view field) {
        Mask mask(bits);
        for (std::size_t i = 0; i < count; ++i) {
            if (conditions[i].condition->field == field) mask.set(i);
        }
        return mask;
    };
    const bool named = query.groupBy && !query.groupBy->empty();
    const auto wanted = [&](const std::string& name) {
        return !named || std::find(query.groupBy->begin(), query.groupBy->end(), name) != query.groupBy->end();
    };
    if (named && !active.empty()) {
        for (const std::string& name : *query.groupBy) {
            if (name != "tags" && fields.field(name) == nullptr) {
                throwError(errors::kBadRequest, "unknown field '" + name + "'", {{"field", name}});
            }
        }
    }

    std::vector<Dimension> dims;
    if (wanted("tags")) {
        Dimension tags(Dimension::Kind::Tags, nullptr, bits);
        tags.skip.set(count);
        const Mask onTags = conditionsOn("tags");
        for (std::size_t w = 0; w < tags.skip.words.size(); ++w) tags.skip.words[w] |= onTags.words[w];
        dims.push_back(std::move(tags));
    }
    // 每个 enum 字段一项：这一组里各个取值的篇数，外加没设置这个键的篇数。
    for (const FieldDef& field : fields.fields) {
        if (field.type != FieldType::Enum || !wanted(field.name) || !sameFieldEverywhere(active, field)) continue;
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
        if ((!text && field.type != FieldType::Ref) || !wanted(field.name) || !sameFieldEverywhere(active, field)) continue;
        Dimension dim(Dimension::Kind::Text, &field, bits);
        dim.skip = conditionsOn(field.name);
        dim.limit = text ? kMaxStringFacetValues : kMaxRefFacetValues;
        dims.push_back(std::move(dim));
    }

    // 每种类型的编译结果按下标找：条件里的字段定义是各类型自己的。
    std::map<const TypeDef*, std::size_t> slotOf;
    for (std::size_t k = 0; k < types.size(); ++k) slotOf.emplace(types[k].type, k);
    const std::vector<CompiledCondition> none;

    Mask holds(bits);
    std::size_t total = 0;
    for (const CollectionDef* collection : scope.collections) {
        const auto [begin, end] = state.collectionRange(collection->name);
        const auto slot = slotOf.find(state.type(collection->typeName));
        const std::vector<CompiledCondition>& mine = slot != slotOf.end() ? types[slot->second].conditions : none;
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& doc = *state.docs[i];
            if (!globallyMatches(doc, query, idFilter, semiJoin)) continue;
            std::fill(holds.words.begin(), holds.words.end(), 0);
            if (containsAll(doc.tags, query.tags)) holds.set(count);
            for (std::size_t k = 0; k < count; ++k) {
                if (conditionHolds(doc, mine[k])) holds.set(k);
            }
            if (allSet(holds, bits)) ++total;
            for (Dimension& dim : dims) {
                if (allSetExcept(holds, dim.skip, bits)) addTo(dim, doc);
            }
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

}  // namespace tickink
