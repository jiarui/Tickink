#include "internal.hpp"

#include <algorithm>
#include <deque>
#include <memory>

#include "tickink/model/error.hpp"

namespace tickink {

namespace {

// 展开里的这个记号：目录里和 target 有关的全部关系。
constexpr std::string_view kAllRelations = "*";
// 一批最多这么多个 target，同追溯的上限。
constexpr std::size_t kMaxTargets = 500;

[[noreturn]] void badShape(std::string_view key, std::string message) {
    throwError(errors::kBadRequest, std::move(message), {{"param", std::string(key)}});
}

bool hasFilter(const Query& query) {
    return !query.keyword.empty() || !query.tags.empty() || !query.conditions.empty() || !query.folder.empty() ||
           query.hasIssues || query.ids.has_value();
}

bool hasPaging(const Query& query) { return query.page != 1 || query.pageSize.has_value(); }

void requireNoFilter(const Query& query, std::string_view key, std::string_view what) {
    if (hasFilter(query)) {
        badShape(key, std::string(what) + " takes no filters, only a scope");
    }
}

void requireNoPaging(const Query& query, std::string_view key, std::string_view what) {
    if (hasPaging(query) || !query.sort.empty()) {
        badShape(key, std::string(what) + " is not paged or sorted");
    }
}

// 追溯和整条关系的分组键。
void requireKeys(const std::vector<std::string>& keys, const std::vector<std::string>& allowed, std::string_view key) {
    for (const std::string& name : keys) {
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) badShape(key, "unknown grouping key '" + name + "'");
    }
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
        // 按取值表里的顺序：下标当数比。排序列在每个类型里的取值表都一样，compileForScope 已经把关。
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

// 列表：范围里的文档过筛选，排序，取一页。行按 fields 带全字段或紧凑的那几样。
template <typename Row, typename Materialize>
Page<Row> listPage(const LibraryState& state, const Query& query, const ResolvedScope& scope,
                   const std::vector<CompiledType>& compiled, const SemiJoin* semiJoin, Materialize materialize) {
    // 只有编号集一个条件、不排序：按句柄逐个查表，不扫范围。按编号取行走这条路，几千个编号换来的是几千次哈希查找，
    // 不是一遍全库扫描；查出来的下标排一下就是快照顺序（docs 本来按集合、编号排好）。
    const bool idsOnly = query.ids.has_value() && query.keyword.empty() && query.tags.empty() && query.conditions.empty() &&
                         query.folder.empty() && !query.hasIssues && query.expand.empty() && query.sort.empty();
    const std::unordered_set<std::string> idSet = idsOnly ? std::unordered_set<std::string>() : idSetOf(query);
    const std::unordered_set<std::string>* const idFilter = query.ids.has_value() && !idsOnly ? &idSet : nullptr;

    // 每种类型的编译结果按下标找：条件和排序列里的字段定义是各类型自己的。
    std::map<const TypeDef*, std::size_t> slotOf;
    for (std::size_t k = 0; k < compiled.size(); ++k) slotOf.emplace(compiled[k].type, k);
    const auto compiledOf = [&](const DocumentData& doc) -> const CompiledType& {
        return compiled[slotOf.find(state.type(doc.typeName))->second];
    };

    std::vector<const DocumentData*> found;
    if (idsOnly) {
        std::vector<std::size_t> hits;
        hits.reserve(query.ids->size());
        for (const DocId& id : *query.ids) {
            const auto hit = state.skeleton->byId.find(id);
            // 重复写着的编号只列一次，顺序照快照。
            if (hit != state.skeleton->byId.end() && scope.contains(hit->second)) hits.push_back(hit->second);
        }
        std::sort(hits.begin(), hits.end());
        hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
        found.reserve(hits.size());
        for (const std::size_t i : hits) found.push_back(state.docs[i].get());
    } else {
        for (const CollectionDef* collection : scope.collections) {
            const auto [begin, end] = state.collectionRange(collection->name);
            const CompiledType& forType = compiled[slotOf.find(state.type(collection->typeName))->second];
            for (std::size_t i = begin; i < end; ++i) {
                if (matches(*state.docs[i], forType, query, idFilter, semiJoin, std::string_view())) found.push_back(state.docs[i].get());
            }
        }
    }

    Page<Row> page;
    page.total = found.size();
    page.page = query.page;
    page.pageSize = pageSizeOf(query);
    const std::size_t first = static_cast<std::size_t>(query.page - 1) * static_cast<std::size_t>(page.pageSize);
    const std::size_t last =
        first < found.size() ? (std::min)(first + static_cast<std::size_t>(page.pageSize), found.size()) : first;
    const auto take = [&](const auto& docAt) {
        page.items.reserve(last - first);
        for (std::size_t i = first; i < last; ++i) page.items.push_back(materialize(*docAt(i)));
    };

    const std::size_t columns = query.sort.size();
    if (columns == 0) {
        // 不带排序：快照里集合内本来就是比较键升序（加载时排好，换入不动位置），按集合逐段走就是快照顺序。
        // 排序是为有排序键的查询准备的，这里不能让默认的列表页替它付每一行一份键的代价。
        take([&](std::size_t i) -> const DocumentData* { return found[i]; });
        return page;
    }

    // 排序键先为每一行算好再排，键和行的下标放在一起：比较的时候顺着比过去，不用每比一次再到别处取键。
    // 缺值的行排在最后，和升降无关，所以每一级先比“缺不缺”，有值的才比值；次级键固定是 id 升序，翻页才不会
    // 重复或漏行。最后一级把 sortKey 也放进键里，整个比较器不再碰文档。
    std::deque<std::string> refKeys;
    struct SortedRow {
        std::vector<SortValue> keys;  // 各列的键，最后多一项是 id 的比较键
        const DocumentData* doc;
    };
    std::vector<SortedRow> rows;
    rows.reserve(found.size());
    for (const DocumentData* doc : found) {
        const CompiledType& forType = compiledOf(*doc);
        SortedRow row;
        row.keys.reserve(columns + 1);
        for (std::size_t k = 0; k < columns; ++k) row.keys.push_back(sortValue(*doc, forType.sortColumns[k], refKeys));
        row.keys.push_back(SortValue{false, 0.0, doc->sortKey});
        row.doc = doc;
        rows.push_back(std::move(row));
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const SortedRow& a, const SortedRow& b) {
        for (std::size_t k = 0; k < columns; ++k) {
            const SortValue& x = a.keys[k];
            const SortValue& y = b.keys[k];
            if (x.missing || y.missing) {
                if (x.missing != y.missing) return y.missing;
            } else {
                int c = compareValues(x, y, compiled.front().sortColumns[k]);
                if (query.sort[k].descending) c = -c;
                if (c != 0) return c < 0;
            }
        }
        return a.keys[columns].text < b.keys[columns].text;
    });
    take([&](std::size_t i) -> const DocumentData* { return rows[i].doc; });
    return page;
}

QueryResult runList(const LibraryState& state, const Query& query, const LinkGraph* graph) {
    const ResolvedScope scope = resolveScope(state, query.scope);
    const std::vector<const TypeDef*> types = typesIn(state, scope);
    const std::vector<CompiledType> compiled = compileForScope(query, types);

    // 展开当筛选：和 target 相连的那一侧，再和别的条件取交。正文链接的图只在真要用时才建。
    std::unique_ptr<SemiJoin> semiJoin;
    if (!query.expand.empty()) {
        const std::vector<std::size_t> hits = expandSet(state, query.expand.front(), graph);
        semiJoin = std::make_unique<SemiJoin>();
        for (const std::size_t i : hits) semiJoin->insert(state.docs[i]->id);
    }

    const Reach reach = reachOf(*state.skeleton);
    const auto byFieldOf = [&](const DocumentData& doc) -> const FieldDef* {
        if (!query.by) return nullptr;
        const TypeDef* type = state.type(doc.typeName);
        const FieldDef* field = type != nullptr ? type->field(*query.by) : nullptr;
        return field != nullptr && field->type == FieldType::Enum ? field : nullptr;
    };

    if (query.fields == Fields::Compact) {
        return listPage<TraceRow>(state, query, scope, compiled, semiJoin.get(), [&](const DocumentData& doc) {
            return rowOf(doc, byFieldOf(doc), reach);
        });
    }
    return listPage<std::shared_ptr<const DocSummary>>(
        state, query, scope, compiled, semiJoin.get(), [&](const DocumentData& doc) {
            return summarizeDocument(doc, state.type(doc.typeName));
        });
}

QueryResult runTitles(const LibraryState& state, const Query& query) {
    const ResolvedScope scope = resolveScope(state, query.scope);
    std::vector<DocRef> out;
    for (const CollectionDef* collection : scope.collections) {
        const auto [begin, end] = state.collectionRange(collection->name);
        // 编号不可用的文档（文件名不合规、编号重复）引用不了，不在候选值里。
        for (std::size_t i = begin; i < end; ++i) {
            if (!state.docs[i]->number.empty()) out.push_back(DocRef{state.docs[i]->id, state.docs[i]->title});
        }
    }
    return out;
}

}  // namespace

QueryShape shapeOf(const Query& query) {
    // 标题清单：只要一个范围。
    if (query.fields == Fields::Titles) {
        if (hasFilter(query) || !query.expand.empty() || query.groupBy || hasPaging(query) || !query.sort.empty() ||
            query.since || query.by) {
            badShape("fields", "title rows take only a scope");
        }
        return QueryShape::Titles;
    }

    // 投影：每个类型选字段的清单，可以带 since。
    if (query.fields == Fields::Map || query.since) {
        if (query.fields != Fields::Map) badShape("since", "'since' only goes with a field map");
        if (hasFilter(query) || query.groupBy || hasPaging(query) || !query.sort.empty() || query.by) {
            badShape("fields", "a field map takes only a scope, whole relations and 'since'");
        }
        for (const Expand& expand : query.expand) {
            if (expand.relation == kAllRelations) badShape("expand", "a field map expands whole relations, not neighbourhoods");
            if (!expand.target.empty()) badShape("target", "a whole relation takes no targets");
            if (expand.direction != Expand::Direction::Forward) badShape("direction", "a whole relation is read forward");
            if (expand.by || expand.missingOnly) badShape("expand", "a field map takes no 'by' and no 'missingOnly'");
        }
        return QueryShape::Projection;
    }

    if (query.fields == Fields::Ids && query.expand.empty()) badShape("fields", "'ids' rows only go with a whole relation");

    if (!query.expand.empty()) {
        if (query.expand.size() != 1) badShape("expand", "one expansion at a time");
        const Expand& expand = query.expand.front();

        if (expand.relation == kAllRelations) {
            if (expand.target.empty() || expand.target.size() > kMaxTargets) {
                badShape("target", "a neighbourhood takes 1 to " + std::to_string(kMaxTargets) + " targets");
            }
            if (expand.by || expand.missingOnly) badShape("expand", "a neighbourhood takes no 'by' and no 'missingOnly'");
            // 没有分组：邻域当筛选的列表，全部邻域平铺成一页，别的筛选照常取交。
            if (!query.groupBy) {
                if (query.since) badShape("since", "'since' only goes with a field map");
                if (query.fields != Fields::All && query.fields != Fields::Compact) badShape("fields", "a neighbourhood lists full or compact rows");
                if (query.by && query.fields != Fields::Compact) badShape("by", "'by' goes with compact rows");
                validatePaging(query, 1);
                return QueryShape::List;
            }
            // 追溯：一批节点的邻域，按关系分组，行是紧凑的。
            requireNoFilter(query, "expand", "a neighbourhood");
            if (query.page != 1 || !query.sort.empty() || query.since || query.by) {
                badShape("expand", "a neighbourhood takes only targets, groupBy and pageSize");
            }
            if (query.fields != Fields::Compact && query.fields != Fields::All) badShape("fields", "neighbourhood rows are compact");
            if (!query.groupBy) badShape("groupBy", "a neighbourhood groups by relation");
            requireKeys(*query.groupBy, {"relation", "collection"}, "groupBy");
            if (std::find(query.groupBy->begin(), query.groupBy->end(), "relation") == query.groupBy->end()) {
                badShape("groupBy", "a neighbourhood groups by relation");
            }
            validatePaging(query, 0);
            return QueryShape::Trace;
        }

        if (!expand.target.empty()) {
            // 列表，展开当筛选。
            if (expand.by || expand.missingOnly) badShape("expand", "an expansion used as a filter takes no 'by' and no 'missingOnly'");
            if (expand.direction == Expand::Direction::Both) badShape("direction", "'both' only goes with *");
            if (query.groupBy) badShape("groupBy", "a list is not grouped; drop groupBy or the targets");
            if (query.fields == Fields::Ids) badShape("fields", "'ids' rows only go with a whole relation");
            if (query.by && query.fields != Fields::Compact) badShape("by", "'by' goes with compact rows");
            if (query.since) badShape("since", "'since' only goes with a field map");
            validatePaging(query, 1);
            return QueryShape::List;
        }

        // 整条关系：按目标分组，成员是编号。
        if (expand.direction != Expand::Direction::Forward) badShape("direction", "a whole relation is read forward");
        requireNoFilter(query, "expand", "a whole relation");
        requireNoPaging(query, "expand", "a whole relation");
        if (query.since || query.by) badShape("expand", "a whole relation takes only groupBy, by and missingOnly");
        if (query.fields != Fields::Ids && query.fields != Fields::All) badShape("fields", "a whole relation lists ids");
        if (!query.groupBy || *query.groupBy != std::vector<std::string>{"target"}) {
            badShape("groupBy", "a whole relation groups by target");
        }
        return QueryShape::Relation;
    }

    // 聚合：groupBy 有值就是它，空数组是默认的维度。
    if (query.groupBy) {
        if (hasPaging(query) || !query.sort.empty() || query.since || query.by) {
            badShape("groupBy", "an aggregation takes only a scope, filters and groupBy");
        }
        if (query.fields != Fields::All) badShape("fields", "an aggregation returns counts, not rows");
        return QueryShape::Facets;
    }

    // 列表。
    if (query.since) badShape("since", "'since' only goes with a field map");
    if (query.fields == Fields::Ids) badShape("fields", "'ids' rows only go with a whole relation");
    if (query.by && query.fields != Fields::Compact) badShape("by", "'by' goes with compact rows");
    validatePaging(query, 1);
    return QueryShape::List;
}

QueryService::QueryService(std::shared_ptr<const LibraryState> snapshot, const LinkGraphCache* links, const ProjectionLog* log)
    : state_(std::move(snapshot)), links_(links), log_(log) {}

const LinkGraph& QueryService::linkGraph() const {
    if (graph_ == nullptr) {
        graph_ = links_ != nullptr ? links_->get(state_) : std::make_shared<const LinkGraph>(linkGraphOf(*state_));
    }
    return *graph_;
}

QueryResult QueryService::run(const Query& query) const {
    const LibraryState& state = *state_;
    switch (shapeOf(query)) {
        case QueryShape::List: {
            // 正文链接的图建一遍要解析全库的正文，只有真要用它的展开（邻域、@links）才建。
            const Expand* expand = query.expand.empty() ? nullptr : &query.expand.front();
            const bool needsLinks = expand != nullptr &&
                                   (expand->relation == kAllRelations || expand->relation == kLinksRelation ||
                                    expand->relation.ends_with(".@links"));
            return runList(state, query, needsLinks ? &linkGraph() : nullptr);
        }
        case QueryShape::Facets: {
            const ResolvedScope scope = resolveScope(state, query.scope);
            return runFacets(state, query, scope, compileForScope(query, typesIn(state, scope)), nullptr);
        }
        case QueryShape::Trace:
            return runTrace(state, query, linkGraph());
        case QueryShape::Relation: {
            const bool needsLinks = query.expand.front().relation.ends_with(".@links");
            return runRelation(state, query, needsLinks ? &linkGraph() : nullptr);
        }
        case QueryShape::Projection:
            return runProjection(state, query, log_);
        case QueryShape::Titles: {
            if (query.scope.kind != Scope::Kind::Collection && query.scope.kind != Scope::Kind::Type) {
                badShape("scope", "title rows take one collection or one type");
            }
            return runTitles(state, query);
        }
    }
    throwError(errors::kInternal, "unknown query shape");
}

}  // namespace tickink
