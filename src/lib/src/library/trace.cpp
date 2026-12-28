#include "tickink/library/trace.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tickink/library/judgment.hpp"
#include "tickink/library/links.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

namespace {

constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);

bool isRef(const FieldDef& field) {
    return field.type == FieldType::Ref || field.type == FieldType::Refs;
}

// 不分上下游的关系：新的写法是 symmetric，过渡期 trace: related 照旧认，两处都写了也只算一条。
bool isSymmetric(const FieldDef& field) {
    return field.symmetric || field.trace == Trace::Related;
}

// 引用字段的期望类型：写了有效的 of 是它们，没写或者写错的是字段所在的类型（一个）。
// 它只决定类型相符不符、关系怎么分组；去哪个集合找编号永远是全库。
std::vector<std::string> targetsOf(const FieldDef& field, const TypeDef& holder) {
    return expectedTypesOf(holder, field);
}

// 引用字段指向的类型是不是只有这一个：没写，或者只写了一个。要选定一个类型才能做的事（相关关系的两头并组、
// 就地新建、上下文引用）只认这一种；指向好几个类型的分不清是哪个，不猜。
std::optional<std::string> soleTarget(const FieldDef& field, const TypeDef& holder) {
    const std::vector<std::string> targets = targetsOf(field, holder);
    return targets.size() == 1 ? std::optional<std::string>(targets.front()) : std::nullopt;
}

// 引用字段是不是指向这个类型的文档。
bool pointsAt(const TypeDef& holder, const FieldDef& field, const std::string& docType) {
    const std::vector<std::string> targets = targetsOf(field, holder);
    return std::find(targets.begin(), targets.end(), docType) != targets.end();
}

}  // namespace

// 见 library/trace.hpp 的声明。作废只看显式声明的生命周期字段。没值的当作没作废。
bool isDropped(const TypeDef* type, const DocumentData& doc) {
    const FieldDef* lifecycle = type != nullptr ? type->lifecycleField() : nullptr;
    if (lifecycle == nullptr || !lifecycle->dropped) return false;
    if (const frontmatter::KeyBlock* block = doc.find(lifecycle->name);
        block != nullptr && block->value.isScalar()) {
        return std::find(lifecycle->dropped->begin(), lifecycle->dropped->end(), block->value.text) !=
               lifecycle->dropped->end();
    }
    return false;
}

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
// 引用字段里它是编号；独立性声明比的字符串字段里，它是每一项。
std::vector<std::string> idsOf(const frontmatter::KeyBlock* block) {
    std::vector<std::string> out;
    if (block == nullptr) return out;
    const auto add = [&](std::string_view text) {
        const std::size_t begin = text.find_first_not_of(" \t");
        if (begin == std::string_view::npos) return;
        const std::string id(text.substr(begin, text.find_last_not_of(" \t") - begin + 1));
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    };
    const ConfigValue& value = block->value;
    if (value.isScalar()) {
        add(value.text);
    } else if (value.isSequence()) {
        for (const ConfigValue& item : value.sequence) {
            if (item.isScalar()) add(item.text);
        }
    }
    return out;
}

// 一个类型的全部集合，按名字排。
std::vector<std::string> collectionsOfType(const LibrarySkeleton& skeleton, const std::string& typeName) {
    std::vector<std::string> out;
    for (const auto& entry : skeleton.collections) {
        if (entry.second.typeName == typeName) out.push_back(entry.first);
    }
    return out;
}

namespace {

// 这一篇的这个枚举字段的取值在不在这串取值里。没值、不是标量（列表、映射、空值）都不算有。
bool takesValue(const DocumentData& doc, const FieldDef& field, const std::vector<std::string>& allowed) {
    const frontmatter::KeyBlock* block = doc.find(field.name);
    if (block == nullptr || !block->value.isScalar()) return false;
    return std::find(allowed.begin(), allowed.end(), block->value.text) != allowed.end();
}

}  // namespace

namespace {
// 两组字符串有没有一样的项。独立性声明比的就是这个：两边都是字符串或字符串列表的字段。
bool sharesValue(const std::vector<std::string>& one, const std::vector<std::string>& other) {
    return std::find_first_of(one.begin(), one.end(), other.begin(), other.end()) != one.end();
}

// 一个可找的集合都没有时退回这一篇自己所在的集合。
std::vector<std::string> orOwnCollection(std::vector<std::string> names, const std::string& own) {
    if (names.empty()) names.push_back(own);
    return names;
}

// 目标类型的各个集合：界面按集合列组、落回表格时用。解析不看集合，编号全库唯一。
std::vector<std::string> targetCollections(const FieldDef& field, const LibrarySkeleton& skeleton,
                                            const std::string& own) {
    const CollectionDef* def = skeleton.collection(own);
    const TypeDef* holder = def != nullptr ? skeleton.type(def->typeName) : nullptr;
    if (holder == nullptr) return {own};
    std::vector<std::string> names;
    for (const std::string& target : targetsOf(field, *holder)) {
        for (const std::string& name : collectionsOfType(skeleton, target)) {
            if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        }
    }
    return orOwnCollection(std::move(names), own);
}

// 按条件取时到哪些集合里找持有方：持有方类型的全部集合，不管它自己写没写 of、也不管这一篇在哪个集合。
std::vector<std::string> holderCollections(const FieldDef& /*field*/, const TypeDef& holder,
                                            const LibrarySkeleton& skeleton, const std::string& own) {
    return orOwnCollection(collectionsOfType(skeleton, holder.name), own);
}

// 这一篇的上级：它所在的文件夹以那一篇的编号命名。序号够集合要求的位数才算本集合的编号，位数不够的只是
// 碰巧像编号的分组文件夹。在集合根上、或者在普通的分组文件夹里的文档没有。
std::optional<std::string> parentOf(const DocumentData& doc, const CollectionDef& collection) {
    if (doc.folder.empty()) return std::nullopt;
    const std::size_t slash = doc.folder.rfind('/');
    const std::string name = doc.folder.substr(slash == std::string::npos ? 0 : slash + 1);
    const std::optional<DocNumber> number = parseDocNumber(name);
    if (!number || !collection.ownsPrefix(number->prefix) ||
        number->digits.size() < static_cast<std::size_t>(collection.idWidth)) {
        return std::nullopt;
    }
    return name;
}

// 一条关系在一个集合里的指向，扫一遍得到。单篇的追溯、一批节点的追溯和整条关系都读它：谁指向谁、谁没设置、
// 谁指向了找不到的编号只有这一份。
struct Pointing {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<std::size_t> unset;  // 字段没设置的文档。文件夹里的层级没有这一样：没有上级不算没设置
    std::vector<RelationTrace::Missing> missing;
};

// field 是关系所在的字段，为空是文件夹里的层级。collection 是持有方所在的集合：一条关系在它的每个集合里各算各的。
Pointing pointingsOf(const LibraryState& state, const std::string& collection, const FieldDef* field) {
    Pointing out;
    const auto [begin, end] = state.collectionRange(collection);
    const CollectionDef* def = state.collection(collection);
    // 同一个集合里的文档都是同一个类型：作废的判断只查一次类型。
    const TypeDef* holder = def != nullptr ? state.skeleton->type(def->typeName) : nullptr;
    const std::vector<std::string> expected =
        field != nullptr && holder != nullptr ? targetsOf(*field, *holder) : std::vector<std::string>();
    for (std::size_t i = begin; i < end; ++i) {
        const DocumentData& doc = *state.docs[i];
        if (field == nullptr) {
            // 上级在同一个集合里；不在的（文件夹在、那一篇不在）记下来。
            const std::optional<std::string> parent = def != nullptr ? parentOf(doc, *def) : std::nullopt;
            if (!parent) continue;
            const auto hit = state.skeleton->byId.find(*parent);
            if (hit == state.skeleton->byId.end() || state.docs[hit->second]->collection != collection) {
                out.missing.push_back(RelationTrace::Missing{doc.id, *parent, "notFound", std::string()});
                continue;
            }
            out.holders[hit->second].push_back(i);
            continue;
        }
        const std::vector<std::string> ids = idsOf(doc.find(field->name));
        if (ids.empty()) {
            // 作废的文档照实列在组里，但判断不认它：没有来源不算无来源。
            if (!isDropped(holder, doc)) out.unset.push_back(i);
            continue;
        }
        for (const std::string& wanted : ids) {
            const RefResolution resolved = resolveRef(*state.skeleton, wanted, expected);
            // 只有有效边算关联；类型不符、已删除、撞号、写错都记原因，不能任挑一篇或悄悄丢掉原因。
            if (resolved.state != RefState::Valid || resolved.doc >= state.docs.size()) {
                const std::string target =
                    resolved.doc < state.docs.size() ? state.docs[resolved.doc]->id : std::string();
                out.missing.push_back(RelationTrace::Missing{doc.id, wanted, std::string(refStateName(resolved.state)), target});
                continue;
            }
            out.holders[resolved.doc].push_back(i);
        }
    }
    return out;
}

}  // namespace

// 见 library/trace.hpp 的声明。
RelationScan allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field) {
    RelationScan out;
    for (const std::string& name : collectionsOfType(*state.skeleton, type.name)) {
        const Pointing pointing = pointingsOf(state, name, field);
        for (const auto& [target, list] : pointing.holders) {
            std::vector<std::size_t>& into = out.holders[target];
            into.insert(into.end(), list.begin(), list.end());
        }
        out.unset.insert(out.unset.end(), pointing.unset.begin(), pointing.unset.end());
        out.missing.insert(out.missing.end(), pointing.missing.begin(), pointing.missing.end());
    }
    return out;
}

namespace {

// 被这条关系指向的各个类型的集合里，不作废的每一篇，按集合、编号各交给 on 一次：它不需要被谁落实。
// 没被指向的清单和到了没到都在这上面数。文件夹里的层级不下判断，一篇都不给。
template <typename On>
void eachTarget(const LibraryState& state, const TypeDef& type, const FieldDef& field, On&& on) {
    for (const std::string& target : targetsOf(field, type)) {
        for (const std::string& name : collectionsOfType(*state.skeleton, target)) {
            const CollectionDef* def = state.collection(name);
            const TypeDef* targetType = def != nullptr ? state.skeleton->type(def->typeName) : nullptr;
            const auto [begin, end] = state.collectionRange(name);
            for (std::size_t i = begin; i < end; ++i) {
                if (!isDropped(targetType, *state.docs[i])) on(i);
            }
        }
    }
}

// 快照里的下标就是“集合、编号”的顺序；指向好几个类型时各类型的集合不是连着的，排一次再换成编号。
std::vector<DocId> idsSorted(const LibraryState& state, std::vector<std::size_t>& found) {
    std::sort(found.begin(), found.end());
    std::vector<DocId> out;
    for (const std::size_t i : found) out.push_back(state.docs[i]->id);
    return out;
}

// 这条关系里没有被指向的：不在 holders 的键上的，或者指着它的全都作废了（作废的不替谁补上覆盖）。
// 文件夹里的层级不下判断，不给。
std::vector<DocId> unreferencedIn(const LibraryState& state, const TypeDef& type, const FieldDef* field,
                                  const RelationScan& all) {
    std::vector<std::size_t> found;
    if (field == nullptr) return {};
    eachTarget(state, type, *field, [&](std::size_t i) {
        const auto holders = all.holders.find(i);
        const bool referenced = holders != all.holders.end() &&
                                std::any_of(holders->second.begin(), holders->second.end(), [&](std::size_t h) {
                                    return !isDropped(&type, *state.docs[h]);
                                });
        if (!referenced) found.push_back(i);
    });
    return idsSorted(state, found);
}

// 这条关系里没到的被指向文档：指着它的准则没有全部满足，或者一条都没有。准则是不作废的持有方，各按自己的判断算；
// 判不了的也算没到，不说成到了。调用处已经确认持有方的类型带 judgment 字段。
std::vector<DocId> unreachedIn(const LibraryState& state, const TypeDef& type, const FieldDef& field,
                               const RelationScan& all) {
    std::vector<std::size_t> found;
    JudgmentEvaluator verdicts(state);
    eachTarget(state, type, field, [&](std::size_t i) {
        const auto holders = all.holders.find(i);
        if (holders != all.holders.end() && reachedOf(state, verdicts, type, holders->second).reached) return;
        found.push_back(i);
    });
    return idsSorted(state, found);
}

// 一个节点的各组组头：键、方向、关系写在谁身上、到哪里找。还没有文档。
std::vector<TraceGroup> groupHeaders(const LibrarySkeleton& skeleton, const DocumentData& node, TraceGrouping grouping) {
    std::vector<TraceGroup> groups;
    const TypeDef* type = skeleton.type(node.typeName);
    const CollectionDef* collection = skeleton.collection(node.collection);

    // 一条入向的关系（指向这一篇的字段）各成几组：持有方的每个集合各一组，或者一条关系一组、入向的各项都列出来。
    const auto addInbound = [&](const char* prefix, TraceGroup::Side side, const TypeDef& holder, const FieldDef& field) {
        const std::vector<std::string> names = holderCollections(field, holder, skeleton, node.collection);
        const std::size_t count = grouping == TraceGrouping::PerRelation ? 1 : names.size();
        for (std::size_t at = 0; at < count; ++at) {
            TraceGroup group;
            // 一条关系一组时键里写持有方的类型，组在这一篇之内才唯一。
            group.key = std::string(prefix) +
                        (grouping == TraceGrouping::PerRelation ? holder.name : names[at]) + ":" + field.name;
            group.side = side;
            group.holderType = holder.name;
            group.field = field.name;
            group.targetTypes = {holder.name};
            if (grouping == TraceGrouping::PerRelation) {
                for (const std::string& name : names) {
                    group.inbound.push_back(TraceGroup::Inbound{name, holder.name, field.name});
                }
            } else {
                group.inbound.push_back(TraceGroup::Inbound{names[at], holder.name, field.name});
            }
            groups.push_back(std::move(group));
        }
    };

    // 上游：本类型的每个引用字段。双向的关系不分上下游，收到相关里。
    std::vector<const FieldDef*> relatedOwn;
    if (type != nullptr) {
        for (const FieldDef& field : type->fields) {
            if (!isRef(field)) continue;
            if (isSymmetric(field)) {
                relatedOwn.push_back(&field);
                continue;
            }
            TraceGroup group;
            group.key = "up:" + field.name;
            group.holderType = type->name;
            group.field = field.name;
            group.targetTypes = targetsOf(field, *type);
            group.collections = targetCollections(field, skeleton, node.collection);
            group.ids = idsOf(node.find(field.name));
            groups.push_back(std::move(group));
        }
        // 文件夹里的上级。
        if (collection != nullptr) {
            if (const std::optional<std::string> parent = parentOf(node, *collection)) {
                TraceGroup group;
                group.key = "up:@parent";
                group.kind = TraceGroup::Kind::Parent;
                group.holderType = type->name;
                group.targetTypes = {type->name};
                group.collections = {node.collection};
                group.ids = std::vector<std::string>{*parent};
                groups.push_back(std::move(group));
            }
        }
    }

    // 正文链接到谁：排在字段的上游和上级之后。正文写的是路径不是编号，所以没有 ids，列的是解析出来的目标。
    {
        TraceGroup group;
        group.key = std::string("up:") + kLinksRelation;
        group.kind = TraceGroup::Kind::Links;
        group.holderType = node.typeName;
        groups.push_back(std::move(group));
    }

    // 下游：指向这个类型的字段，写在各个类型里。双向的关系不分上下游，记下来收到相关里。
    std::vector<std::pair<const TypeDef*, const FieldDef*>> relatedInbound;
    for (const auto& entry : skeleton.types) {
        const TypeDef& holder = entry.second;
        for (const FieldDef& field : holder.fields) {
            if (!isRef(field) || !pointsAt(holder, field, node.typeName)) continue;
            if (isSymmetric(field)) {
                relatedInbound.emplace_back(&holder, &field);
                continue;
            }
            addInbound("down:", TraceGroup::Side::Downstream, holder, field);
        }
    }

    // 子项只给带可用编号的文档：路径型句柄的文档没有可以拿来命名文件夹的编号。
    if (type != nullptr && !node.number.empty()) {
        TraceGroup group;
        group.key = "down:@children";
        group.side = TraceGroup::Side::Downstream;
        group.kind = TraceGroup::Kind::Children;
        group.holderType = type->name;
        group.targetTypes = {type->name};
        group.inbound.push_back(TraceGroup::Inbound{node.collection, type->name, std::string()});
        groups.push_back(std::move(group));
    }

    // 谁从正文链到这一篇：排在字段下游和子项之后。来源跨类型跨集合，没有单一的关系可以拿来做筛选条件。
    {
        TraceGroup group;
        group.key = std::string("down:") + kLinksRelation;
        group.side = TraceGroup::Side::Downstream;
        group.kind = TraceGroup::Kind::Links;
        groups.push_back(std::move(group));
    }

    // 相关：写一头就够，读的时候两头都看。自己这一头的每个相关字段一组，列它指向的文档；对面那一头写了
    // 相关字段指向这个类型的，并进来。两头都写了只算一条：这个类型里指向那个类型的相关字段恰好一个时才并；
    // 自指的相关字段（任务和任务互相阻塞）两头读的是同一个字段，只并它自己。多于一个就分不清该并给谁，
    // 各成一组，不猜。
    if (type != nullptr) {
        std::set<const FieldDef*> merged;
        for (const FieldDef* field : relatedOwn) {
            const std::vector<std::string> targets = targetsOf(*field, *type);
            // 指向好几个类型的相关字段分不清该和谁并：只列自己指向的，不和对面那一头并。
            const std::optional<std::string> target = soleTarget(*field, *type);
            const bool self = target && *target == type->name;
            const std::size_t ownCount = static_cast<std::size_t>(std::count_if(
                relatedOwn.begin(), relatedOwn.end(),
                [&](const FieldDef* own) { return soleTarget(*own, *type) == target; }));

            TraceGroup group;
            group.key = "rel:" + field->name;
            group.side = TraceGroup::Side::Related;
            group.holderType = type->name;
            group.field = field->name;
            group.targetTypes = targets;
            group.collections = targetCollections(*field, skeleton, node.collection);
            group.ids = idsOf(node.find(field->name));
            if (target) {
                for (const auto& [holder, theirs] : relatedInbound) {
                    if (holder->name != *target || (self ? theirs != field : ownCount != 1)) continue;
                    merged.insert(theirs);
                    for (const std::string& name : holderCollections(*theirs, *holder, skeleton, node.collection)) {
                        group.inbound.push_back(TraceGroup::Inbound{name, holder->name, theirs->name});
                    }
                }
            }
            groups.push_back(std::move(group));
        }
        // 没有并进去的对面那一头：和下游一样读。
        for (const auto& [holder, field] : relatedInbound) {
            if (merged.count(field) != 0) continue;
            addInbound("rel:", TraceGroup::Side::Related, *holder, *field);
        }
    }
    return groups;
}

// 哪些类型被引用字段指着、哪些类型自己有引用字段。列出来的每一篇有没有组可展开只取决于这两样和带不带编号。
struct Reach {
    std::set<std::string> pointed;
    std::set<std::string> withRefs;
};

Reach reachOf(const LibrarySkeleton& skeleton) {
    Reach out;
    for (const auto& entry : skeleton.types) {
        for (const FieldDef& field : entry.second.fields) {
            if (!isRef(field)) continue;
            out.withRefs.insert(entry.first);
            for (const std::string& target : targetsOf(field, entry.second)) out.pointed.insert(target);
        }
    }
    return out;
}

// 一条 depends 关系的图：节点是持有类型的文档，边是字段里指向同一个类型的文档的引用。
struct Graph {
    // 节点在快照里的下标，按快照的顺序（集合、编号）。
    std::vector<std::size_t> nodes;
    // 节点的编号在 nodes 里的下标。
    std::unordered_map<std::string_view, std::size_t> indexOf;
    // 出边：指向的节点在 nodes 里的下标，照字段里的顺序。
    std::vector<std::vector<std::size_t>> edges;
};

Graph graphOf(const LibraryState& state, const TypeDef& type, const FieldDef& field) {
    Graph graph;
    for (const std::string& name : collectionsOfType(*state.skeleton, type.name)) {
        const auto [begin, end] = state.collectionRange(name);
        for (std::size_t i = begin; i < end; ++i) {
            // 作废的文档不参与判断：它不在环上，指向它和从它出发的边都跟着消失。
            if (isDropped(&type, *state.docs[i])) continue;
            graph.indexOf.emplace(state.docs[i]->id, graph.nodes.size());
            graph.nodes.push_back(i);
        }
    }
    graph.edges.resize(graph.nodes.size());
    for (std::size_t k = 0; k < graph.nodes.size(); ++k) {
        const DocumentData& holder = *state.docs[graph.nodes[k]];
        const std::vector<std::string> expected = targetsOf(field, type);
        for (const std::string& id : idsOf(holder.find(field.name))) {
            // 只有有效边算边：编号不可用、类型不符、已删除、撞号的都不成环；跨集合的有效边照样连。
            const RefResolution resolved = resolveRef(*state.skeleton, id, expected);
            if (resolved.state != RefState::Valid || resolved.doc >= state.docs.size()) continue;
            const auto node = graph.indexOf.find(state.docs[resolved.doc]->id);
            if (node == graph.indexOf.end()) continue;
            graph.edges[k].push_back(node->second);
        }
    }
    return graph;
}

// 强连通分量，迭代写法：一万篇排成一条链也不爆栈。只要非平凡的分量：多于一篇的，和自己指向自己的。
std::vector<std::vector<std::size_t>> components(const Graph& graph) {
    const std::size_t size = graph.nodes.size();
    std::vector<std::uint32_t> index(size, 0);  // 0 表示还没到过
    std::vector<std::uint32_t> low(size, 0);
    std::vector<bool> onStack(size, false);
    std::vector<std::size_t> stack;
    struct Frame {
        std::size_t node;
        std::size_t child;  // 这个节点的下一条出边
    };
    std::vector<Frame> frames;
    std::uint32_t counter = 0;
    std::vector<std::vector<std::size_t>> out;

    for (std::size_t root = 0; root < size; ++root) {
        if (index[root] != 0) continue;
        frames.push_back({root, 0});
        while (!frames.empty()) {
            const std::size_t v = frames.back().node;
            if (frames.back().child == 0) {
                index[v] = low[v] = ++counter;
                stack.push_back(v);
                onStack[v] = true;
            }
            if (frames.back().child < graph.edges[v].size()) {
                const std::size_t w = graph.edges[v][frames.back().child++];
                if (index[w] == 0) {
                    frames.push_back({w, 0});
                } else if (onStack[w]) {
                    low[v] = (std::min)(low[v], index[w]);
                }
                continue;
            }
            // 出边都走完了：回到上一层，把能回到的最早祖先带上去。
            frames.pop_back();
            if (!frames.empty()) {
                const std::size_t parent = frames.back().node;
                low[parent] = (std::min)(low[parent], low[v]);
            }
            if (low[v] != index[v]) continue;
            // v 是这个分量里最早到的那一篇：栈上它上面的都是同一个分量。
            std::vector<std::size_t> component;
            for (;;) {
                const std::size_t w = stack.back();
                stack.pop_back();
                onStack[w] = false;
                component.push_back(w);
                if (w == v) break;
            }
            const bool itself = std::find(graph.edges[v].begin(), graph.edges[v].end(), v) != graph.edges[v].end();
            if (component.size() > 1 || itself) out.push_back(std::move(component));
        }
    }
    return out;
}

// 从 from 出发、只在分量的成员里走，到第一个让 isTarget 成立的节点为止的最短路，两头都在。
// 到不了时返回空：强连通的分量里到不了，只有出发的那一篇就是目标这一种。
template <typename IsTarget>
std::vector<std::size_t> pathIn(const Graph& graph, const std::vector<bool>& member, std::size_t from, IsTarget isTarget) {
    std::vector<std::size_t> previous(graph.nodes.size(), kNotFound);
    std::vector<bool> seen(graph.nodes.size(), false);
    std::vector<std::size_t> queue{from};
    seen[from] = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        for (const std::size_t w : graph.edges[queue[head]]) {
            if (!member[w] || seen[w]) continue;
            seen[w] = true;
            previous[w] = queue[head];
            if (!isTarget(w)) {
                queue.push_back(w);
                continue;
            }
            std::vector<std::size_t> path;
            for (std::size_t at = w; at != kNotFound; at = previous[at]) path.push_back(at);
            std::reverse(path.begin(), path.end());
            return path;
        }
    }
    return {};
}

// 分量的闭合走法：从 entry 出发，每次去最近的还没到过的成员，都到过了之后回到 entry。
std::vector<std::size_t> walk(const Graph& graph, const std::vector<std::size_t>& component, std::size_t entry) {
    std::vector<bool> member(graph.nodes.size(), false);
    std::vector<bool> visited(graph.nodes.size(), false);
    std::size_t remaining = 0;
    for (const std::size_t v : component) {
        member[v] = true;
        ++remaining;
    }
    visited[entry] = true;
    --remaining;

    std::vector<std::size_t> path{entry};
    std::size_t current = entry;
    // 下一段先看出边的那一头：简单的环上下一个成员就在隔壁，不必搜。搜的话每次都要清一遍全图的标记，大环上是平方级的。
    const auto nextStep = [&](std::size_t target) {
        for (const std::size_t w : graph.edges[current]) {
            if (member[w] && (target == kNotFound ? !visited[w] : w == target)) {
                return std::vector<std::size_t>{current, w};
            }
        }
        return pathIn(graph, member, current, [&](std::size_t v) { return target == kNotFound ? !visited[v] : v == target; });
    };
    while (remaining > 0) {
        const std::vector<std::size_t> leg = nextStep(kNotFound);
        if (leg.empty()) break;
        for (std::size_t at = 1; at < leg.size(); ++at) {
            path.push_back(leg[at]);
            if (!visited[leg[at]]) {
                visited[leg[at]] = true;
                --remaining;
            }
        }
        current = leg.back();
    }
    const std::vector<std::size_t> back = nextStep(entry);
    for (std::size_t at = 1; at < back.size(); ++at) path.push_back(back[at]);
    // 只有一篇、它指向自己：从它出发回到它就是它自己那一条边。
    if (back.empty() && current == entry) path.push_back(entry);
    return path;
}

TraceCycle cycleOf(const LibraryState& state, const Graph& graph, const std::vector<std::size_t>& component,
                   std::size_t entry, const FieldDef& field) {
    const std::vector<std::size_t> path = walk(graph, component, entry);
    const DocumentData& doc = *state.docs[graph.nodes[entry]];

    TraceCycle cycle;
    cycle.file = doc.path;
    // 键块在文件里的行号，从 1 数。
    if (const frontmatter::KeyBlock* block = doc.find(field.name); block != nullptr) {
        cycle.line = doc.frontmatter->split.contentFirstLine + block->keyLine + 1;
    }
    std::set<std::size_t> seen;
    for (const std::size_t k : path) {
        cycle.path.push_back(state.docs[graph.nodes[k]]->id);
        if (seen.insert(k).second) cycle.members.push_back(cycle.path.back());
    }
    return cycle;
}

// 一条 depends 关系的图和它的分量。整批节点里只建一次，在环上的各取自己所在的那个分量。
struct Dependency {
    Graph graph;
    std::vector<std::vector<std::size_t>> parts;
};

Dependency dependenciesOf(const LibraryState& state, const TypeDef& type, const FieldDef& field) {
    // 边都从持有方指向目标：目标里没有它自己的类型时走不回来，成不了环，不必建图。
    if (!pointsAt(type, field, type.name)) return {};
    Dependency out;
    out.graph = graphOf(state, type, field);
    out.parts = components(out.graph);
    return out;
}

// 这个节点所在的那个环，从它起。不在环上时没有。
std::optional<TraceCycle> cycleFrom(const LibraryState& state, const Dependency& dependency, const DocumentData& node,
                                    const FieldDef& field) {
    const auto at = dependency.graph.indexOf.find(node.id);
    if (at == dependency.graph.indexOf.end()) return std::nullopt;
    for (const std::vector<std::size_t>& part : dependency.parts) {
        if (std::find(part.begin(), part.end(), at->second) == part.end()) continue;
        return cycleOf(state, dependency.graph, part, at->second, field);
    }
    return std::nullopt;
}

// 整条关系里的环，按入口排：每个分量一条，入口是分量里排在最前的那一篇。
std::vector<TraceCycle> cyclesIn(const LibraryState& state, const Dependency& dependency, const FieldDef& field) {
    std::vector<std::pair<std::size_t, TraceCycle>> found;
    for (const std::vector<std::size_t>& part : dependency.parts) {
        const std::size_t entry = *std::min_element(part.begin(), part.end());
        found.emplace_back(entry, cycleOf(state, dependency.graph, part, entry, field));
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<TraceCycle> out;
    for (auto& [entry, cycle] : found) out.push_back(std::move(cycle));
    return out;
}


}  // namespace

// 读一个字段的标量取值，没有或者不是标量时为空。
std::string scalarValueOf(const DocumentData& doc, const FieldDef* field) {
    if (field == nullptr) return {};
    if (const frontmatter::KeyBlock* block = doc.find(field->name); block != nullptr && block->value.isScalar()) {
        return block->value.text;
    }
    return {};
}

TraceRow rowOf(const LibrarySkeleton& skeleton, const DocumentData& doc, const FieldDef* byField, const Reach& reach,
               JudgmentEvaluator& verdicts, ReachedEvaluator& reached) {
    TraceRow row;
    row.id = doc.id;
    row.number = doc.number;
    row.canHaveChildren = !doc.number.empty();
    row.childFolder = doc.number.empty() ? std::string() : (doc.folder.empty() ? doc.number : doc.folder + "/" + doc.number);
    row.title = doc.title;
    row.type = doc.typeName;
    row.collection = doc.collection;
    row.folder = doc.folder;
    row.hasErrors = doc.hasErrors();
    const TypeDef* type = skeleton.type(doc.typeName);
    row.lifecycle = scalarValueOf(doc, type != nullptr ? type->lifecycleField() : nullptr);
    row.dropped = isDropped(type, doc);
    if (byField != nullptr) row.value = scalarValueOf(doc, byField);
    // 这一篇自己还有没有组可展开：有引用字段、有谁指向它的类型、带编号（有子项那一组），或者正文里有链接。
    // 后一样只读它自己的字段，不必为了知道能不能展开先扫一遍全库的正文链接。
    row.expandable = !doc.number.empty() || !doc.bodyLinks.empty() || reach.withRefs.count(doc.typeName) != 0 ||
                     reach.pointed.count(doc.typeName) != 0;
    // 求值跟着这一篇自己的类型走，和它出现在哪种组里无关。没有（或有多个）judgment 字段时不带：没有这一项就是不下判断。
    if (judgmentFieldOf(skeleton.type(doc.typeName)) != nullptr) row.judgment = verdicts.evaluate(doc);
    // 到了没到也一样跟着这一篇走：它是准则指着的目标时才有，作废的、没人拿准则指着的不带。
    row.reached = reached.evaluate(doc);
    return row;
}

TraceService::TraceService(std::shared_ptr<const LibraryState> snapshot, const LinkGraphCache* links)
    : state_(std::move(snapshot)), links_(links) {}

const LinkGraph& TraceService::linkGraph() const {
    if (graph_ == nullptr) {
        graph_ = links_ != nullptr ? links_->get(state_) : std::make_shared<const LinkGraph>(linkGraphOf(*state_));
    }
    return *graph_;
}

std::vector<NodeTrace> TraceService::traces(const TraceRequest& request) const {
    if (request.pageSize < 0 || request.pageSize > kMaxPageSize) {
        throwError(errors::kBadRequest, "pageSize must be between 0 and " + std::to_string(kMaxPageSize));
    }
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;

    // 找得到的节点和它们各组的组头，顺序照请求。
    std::vector<std::size_t> nodes;
    std::vector<std::vector<TraceGroup>> headers;
    for (const DocId& id : request.ids) {
        const auto slot = skeleton.byId.find(id);
        if (slot == skeleton.byId.end()) continue;
        nodes.push_back(slot->second);
        headers.push_back(groupHeaders(skeleton, *state.docs[slot->second], request.grouping));
    }
    if (nodes.empty()) return {};

    // 按条件取的组要查的指向：每个（集合，关系）只扫一遍，整批节点共用。文件夹里的层级没有字段，用空串。
    std::set<std::pair<std::string, std::string>> asked;
    for (const std::vector<TraceGroup>& groups : headers) {
        for (const TraceGroup& group : groups) {
            for (const TraceGroup::Inbound& inbound : group.inbound) asked.emplace(inbound.collection, inbound.field);
        }
    }
    std::map<std::pair<std::string, std::string>, Pointing> scans;
    for (const std::pair<std::string, std::string>& key : asked) {
        const FieldDef* field = nullptr;
        if (!key.second.empty()) {
            const CollectionDef* collection = skeleton.collection(key.first);
            const TypeDef* holder = collection != nullptr ? skeleton.type(collection->typeName) : nullptr;
            field = holder != nullptr ? holder->field(key.second) : nullptr;
        }
        if (!key.second.empty() && field == nullptr) continue;
        scans.emplace(key, pointingsOf(state, key.first, field));
    }

    // 依赖成环：同一条关系只算一遍。
    std::map<std::pair<std::string, std::string>, Dependency> dependencies;
    const Reach reach = reachOf(skeleton);
    // 判断的求值一次调用一个：同一段条件文字只算一遍，整批节点共用。到了没到也是：每条关系只扫一遍。
    JudgmentEvaluator verdicts(state);
    ReachedEvaluator reached(state);
    // 正文链接的邻接：整批节点共用同一份，Library 传进来的是按快照缓存的那份。
    const LinkGraph& links = linkGraph();

    std::vector<NodeTrace> out;
    out.reserve(nodes.size());
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const std::size_t at = nodes[n];
        std::vector<TraceGroup>& groups = headers[n];
        const std::size_t count = groups.size();

        // 取数：按编号取的逐个编号找，找不到的记下来；按条件取的从扫好的指向里取指向这一篇的那一项。
        std::vector<std::vector<const DocumentData*>> found(count);
        // 每组里前面几篇是自己指向的（按编号取的那一段），其余是对面指向这一篇的。独立性按这个分两头比。
        std::vector<std::size_t> ownCount(count, 0);
        for (std::size_t k = 0; k < count; ++k) {
            TraceGroup& group = groups[k];
            if (group.kind == TraceGroup::Kind::Links) {
                // 上游组列这一篇正文链到谁，按正文里的顺序，解析不到的进 missing；下游组列谁从正文链到这一篇。
                if (group.side == TraceGroup::Side::Upstream) {
                    const auto targets = links.outgoing.find(at);
                    if (targets != links.outgoing.end()) {
                        for (const std::size_t i : targets->second) found[k].push_back(state.docs[i].get());
                    }
                    const auto broken = links.missing.find(at);
                    if (broken != links.missing.end()) {
                        for (const LinkGraph::Missing& entry : broken->second) {
                            group.missing.push_back(entry.target);
                            group.missingInfo.push_back({entry.target, entry.reason, std::string()});
                        }
                    }
                } else {
                    const auto sources = links.incoming.find(at);
                    if (sources != links.incoming.end()) {
                        for (const std::size_t i : sources->second) found[k].push_back(state.docs[i].get());
                    }
                }
                ownCount[k] = found[k].size();
                continue;
            }
            if (group.ids) {
                const TypeDef* holder = skeleton.type(group.holderType);
                const FieldDef* relation =
                    holder != nullptr && group.kind == TraceGroup::Kind::Field ? holder->field(group.field) : nullptr;
                const std::vector<std::string> expected =
                    relation != nullptr ? targetsOf(*relation, *holder) : std::vector<std::string>();
                for (const std::string& wanted : *group.ids) {
                    if (group.kind == TraceGroup::Kind::Parent) {
                        const auto hit = skeleton.byId.find(wanted);
                        if (hit == skeleton.byId.end() ||
                            state.docs[hit->second]->collection != state.docs[at]->collection) {
                            group.missing.push_back(wanted);
                            group.missingInfo.push_back({wanted, "notFound", std::string()});
                            continue;
                        }
                        found[k].push_back(state.docs[hit->second].get());
                        continue;
                    }
                    const RefResolution resolved = resolveRef(skeleton, wanted, expected);
                    if (resolved.state == RefState::Valid && resolved.doc < state.docs.size()) {
                        found[k].push_back(state.docs[resolved.doc].get());
                        continue;
                    }
                    group.missing.push_back(wanted);
                    const std::string target =
                        resolved.doc < state.docs.size() ? state.docs[resolved.doc]->id : std::string();
                    group.missingInfo.push_back({wanted, std::string(refStateName(resolved.state)), target});
                }
            }
            ownCount[k] = found[k].size();
            for (const TraceGroup::Inbound& inbound : group.inbound) {
                const auto scan = scans.find({inbound.collection, inbound.field});
                if (scan == scans.end()) continue;
                const auto hit = scan->second.holders.find(at);
                if (hit == scan->second.holders.end()) continue;
                for (const std::size_t i : hit->second) found[k].push_back(state.docs[i].get());
            }
        }

        // 这一篇自己作废了就不判：作废的文档不参与任何判断。
        const DocumentData& node = *state.docs[at];
        const bool nodeDropped = isDropped(skeleton.type(node.typeName), node);

        for (std::size_t k = 0; k < count; ++k) {
            TraceGroup& group = groups[k];
            // 两头都读的相关：自己指向的排在前面，对面那一头里已经列过的不重复。
            if (group.ids && !group.inbound.empty()) {
                std::set<const DocumentData*> seen;
                std::vector<const DocumentData*> unique;
                for (const DocumentData* doc : found[k]) {
                    if (seen.insert(doc).second) unique.push_back(doc);
                }
                found[k] = std::move(unique);
            }
            // 分布、进展看列的文档的类型的生命周期字段和写了 done 的枚举字段。指向好几个类型的组里类型混杂，不判。
            // 正文链接只是提及和跳转，不参与任何判断：列的文档涉及哪些类型只作参考，不给分布。
            if (group.kind == TraceGroup::Kind::Links) {
                for (const DocumentData* doc : found[k]) {
                    if (std::find(group.targetTypes.begin(), group.targetTypes.end(), doc->typeName) ==
                        group.targetTypes.end()) {
                        group.targetTypes.push_back(doc->typeName);
                    }
                }
            }
            const TypeDef* targetType =
                group.kind != TraceGroup::Kind::Links && group.targetTypes.size() == 1 ? skeleton.type(group.targetTypes.front())
                                                                                       : nullptr;
            const FieldDef* lifecycleField = targetType != nullptr ? targetType->lifecycleField() : nullptr;
            if (lifecycleField != nullptr) {
                EnumCount counter(*lifecycleField);
                for (const DocumentData* doc : found[k]) counter.add(*doc);
                group.lifecycleDistribution = counter.finish();
            }
            group.total = found[k].size();
            // 作废的文档照实列在组里，但不参与任何判断：进展这些的分母是没作废的那些。
            // 混着几个类型的组也按每篇自己的类型判作废，不拿某个代表类型顶替。
            group.nonDropped = static_cast<std::size_t>(std::count_if(found[k].begin(), found[k].end(),
                                                                     [&](const DocumentData* doc) {
                                                                         return !isDropped(skeleton.type(doc->typeName), *doc);
                                                                     }));
            // 判断的求值：只有列的是带 judgment 字段的类型的文档、按条件取的入向组才有。作废的照实列着，不数。
            if (group.kind == TraceGroup::Kind::Field && !group.ids && judgmentFieldOf(targetType) != nullptr) {
                TraceGroup::Judged judged;
                for (const DocumentData* doc : found[k]) {
                    if (isDropped(targetType, *doc)) continue;
                    switch (outcomeOf(verdicts.evaluate(*doc))) {
                        case JudgmentOutcome::Met: ++judged.met; break;
                        case JudgmentOutcome::Unmet: ++judged.unmet; break;
                        case JudgmentOutcome::Unjudged: ++judged.unjudged; break;
                    }
                }
                group.judged = judged;
                // 列的就是指着这一篇的准则：至少一条、而且都满足，才算到了。这一篇自己作废时不下这个判断。
                if (!nodeDropped) {
                    const std::size_t total = judged.met + judged.unmet + judged.unjudged;
                    group.reached = ReachedResult{judged.met > 0 && judged.met == total, total, judged.met, judged.unjudged};
                }
            }
            // 下面几样判断都算好了挂在组上，界面只读。这一篇自己作废时都不给：作废的文档不参与任何判断。
            const TypeDef* holderType = skeleton.type(group.holderType);
            const FieldDef* relation =
                holderType != nullptr && group.kind == TraceGroup::Kind::Field ? holderType->field(group.field) : nullptr;
            if (!nodeDropped && group.total > 0 && targetType != nullptr) {
                // 进展：每个写了 done 的枚举字段各一份，分母是不作废的篇数。空的组没有进展可说，0/0 只是噪音。
                for (const FieldDef* field : targetType->progressFields()) {
                    TraceGroup::Progress progress;
                    progress.field = field->name;
                    progress.total = group.nonDropped;
                    for (const DocumentData* doc : found[k]) {
                        if (!isDropped(targetType, *doc) && takesValue(*doc, *field, *field->done)) ++progress.done;
                    }
                    group.progress.push_back(std::move(progress));
                }
            }
            if (!nodeDropped && relation != nullptr) {
                // 未覆盖：derive 的下游一个不作废的持有方都没有，没有任务落实的需求。
                // 无来源：derive 的上游是空的；写了编号但都找不到的是断链，那一篇自己另有警告，不算这里。
                if (relation->trace == Trace::Derive) {
                    if (group.side == TraceGroup::Side::Downstream && group.nonDropped == 0) group.uncovered = true;
                    if (group.side == TraceGroup::Side::Upstream && group.ids && group.ids->empty() && group.missing.empty()) {
                        group.unsourced = true;
                    }
                }
                // 阻塞和还没做完：数上游的依赖、下游所影响的里面没到 done 的。列的类型的生命周期字段写了 done 才判。
                const bool blocks = relation->trace == Trace::Depends && group.side == TraceGroup::Side::Upstream;
                const bool affects = relation->trace == Trace::Affects && group.side == TraceGroup::Side::Downstream;
                if ((blocks || affects) && targetType != nullptr && lifecycleField != nullptr && lifecycleField->done) {
                    std::size_t done = 0;
                    for (const DocumentData* doc : found[k]) {
                        if (!isDropped(targetType, *doc) && takesValue(*doc, *lifecycleField, *lifecycleField->done)) ++done;
                    }
                    // 作废的不在分母里，所以不会减出负数。
                    const std::size_t left = group.nonDropped - done;
                    if (blocks) group.blocked = left;
                    else group.pending = left;
                }
            }
            // 只要组头的不带行。
            const std::size_t shown =
                request.pageSize > 0 ? (std::min)(found[k].size(), static_cast<std::size_t>(request.pageSize)) : 0;
            group.items.reserve(shown);
            for (std::size_t i = 0; i < shown; ++i) {
                group.items.push_back(rowOf(skeleton, *found[k][i], nullptr, reach, verdicts, reached));
            }
        }

        // 依赖成环：只报这一篇所在的那个环，从这一篇起。
        for (TraceGroup& group : groups) {
            if (group.side != TraceGroup::Side::Upstream || group.kind != TraceGroup::Kind::Field) continue;
            const TypeDef* holder = skeleton.type(group.holderType);
            const FieldDef* field = holder != nullptr ? holder->field(group.field) : nullptr;
            if (field == nullptr || field->trace != Trace::Depends) continue;
            const std::pair<std::string, std::string> key(group.holderType, group.field);
            auto computed = dependencies.find(key);
            if (computed == dependencies.end()) {
                computed = dependencies.emplace(key, dependenciesOf(state, *holder, *field)).first;
            }
            if (const std::optional<TraceCycle> cycle = cycleFrom(state, computed->second, *state.docs[at], *field)) {
                group.cycle = *cycle;
            }
        }

        // 独立性：字段声明了 independent 时，数这一组里两头的字段有一样值的篇数。自己指向的（按编号取的那一段）
        // 比的是这一篇的 by 和列出来的那篇的 from；对面指向这一篇的反过来，比的是列出来那篇的 by 和这一篇的 from。
        // 两头都读的相关里同一篇可能出现两次，只算一次。
        for (std::size_t k = 0; k < count; ++k) {
            const TraceGroup& group = groups[k];
            if (group.kind != TraceGroup::Kind::Field) continue;
            const TypeDef* holder = skeleton.type(group.holderType);
            const FieldDef* field = holder != nullptr ? holder->field(group.field) : nullptr;
            if (field == nullptr || !field->independent || nodeDropped) continue;
            const Independence& rule = *field->independent;
            const std::vector<std::string> mine = idsOf(node.find(rule.by));
            const std::vector<std::string> theirs = idsOf(node.find(rule.from));
            std::set<const DocumentData*> seen;
            std::size_t overlap = 0;
            for (std::size_t i = 0; i < found[k].size(); ++i) {
                const DocumentData* doc = found[k][i];
                if (!seen.insert(doc).second) continue;
                // 列出来的作废文档不比：它不参与判断，出现在组里只是照实列出。
                if (isDropped(skeleton.type(doc->typeName), *doc)) continue;
                const bool own = i < ownCount[k];
                const std::vector<std::string> docValues = idsOf(doc->find(own ? rule.from : rule.by));
                if (sharesValue(own ? mine : theirs, docValues)) ++overlap;
            }
            groups[k].overlap = overlap;
        }

        // 正文链接的两组空了就不画：既没有连上的，也没有断的。
        std::erase_if(groups, [](const TraceGroup& group) {
            return group.kind == TraceGroup::Kind::Links && group.total == 0 && group.missing.empty();
        });

        out.push_back(NodeTrace{state.docs[at]->id, DocumentTrace{std::move(groups)}});
    }
    return out;
}

DocumentTrace TraceService::trace(const DocId& id, int pageSize, TraceGrouping grouping) const {
    if (pageSize < 1 || pageSize > kMaxPageSize) {
        throwError(errors::kBadRequest, "pageSize must be between 1 and " + std::to_string(kMaxPageSize));
    }
    TraceRequest request;
    request.ids = {id};
    request.grouping = grouping;
    request.pageSize = pageSize;
    std::vector<NodeTrace> found = traces(request);
    if (found.empty()) throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    return std::move(found.front().trace);
}

RelationTrace TraceService::relation(const std::string& typeName, const std::string& fieldName,
                                     const std::optional<std::string>& by, bool withCycles, bool missingOnly) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const TypeDef* type = skeleton.type(typeName);
    if (type == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
    }
    // 文件夹里的层级和正文链接也是关系：都不落在字段上，输出的形状和字段的关系一样。
    const bool children = fieldName == kChildrenRelation;
    const bool links = fieldName == kLinksRelation;
    const FieldDef* field = children || links ? nullptr : type->field(fieldName);
    if (!children && !links && (field == nullptr || !isRef(*field))) {
        throwError(errors::kBadRequest, "'" + fieldName + "' is not a reference field of type '" + typeName + "'",
                   {{"type", typeName}, {"field", fieldName}});
    }
    const FieldDef* byField = nullptr;
    if (by) {
        byField = type->field(*by);
        if (byField == nullptr || byField->type != FieldType::Enum) {
            throwError(errors::kBadRequest, "'" + *by + "' is not an enum field of type '" + typeName + "'",
                       {{"type", typeName}, {"by", *by}});
        }
    }

    RelationTrace out;
    out.type = typeName;
    out.field = fieldName;
    out.list = children || links || field->type == FieldType::Refs;
    // 正文链接不限目标的类型，targetTypes 是空的；没写 of 的字段默认同类型，两者靠这一点区分。
    out.targetTypes = children ? std::vector<std::string>{typeName} : links ? std::vector<std::string>{} : targetsOf(*field, *type);
    if (field != nullptr) out.trace = field->trace;

    // 正文链接：这个类型的文档正文里链到谁，目标不限类型和集合，按被链接的文档分组；解析不到的按写它的文档记。
    // 它只是提及和跳转，不参与任何判断：没有没设置的、没有被指向的，也没有环和求值。
    // 图是全库一份（按快照缓存的），这里只看来源是这个类型的那些边。
    if (links) {
        const LinkGraph& graph = linkGraph();
        const auto ofThisType = [&](std::size_t source) { return state.docs[source]->typeName == typeName; };
        for (const auto& [source, entries] : graph.missing) {
            if (!ofThisType(source)) continue;
            for (const LinkGraph::Missing& entry : entries) {
                out.missing.push_back(RelationTrace::Missing{state.docs[source]->id, entry.target, entry.reason, std::string()});
            }
        }
        if (!missingOnly) {
            for (const auto& [target, sources] : graph.incoming) {
                RelationTrace::Group group;
                group.id = state.docs[target]->id;
                group.holders.reserve(sources.size());
                for (const std::size_t i : sources) {
                    if (ofThisType(i)) group.holders.push_back(state.docs[i]->id);
                }
                if (group.holders.empty()) continue;
                group.total = group.holders.size();
                if (byField != nullptr) {
                    EnumCount counter(*byField);
                    for (const std::size_t i : sources) {
                        if (ofThisType(i)) counter.add(*state.docs[i]);
                    }
                    group.distribution = counter.finish();
                }
                out.groups.push_back(std::move(group));
            }
        }
        return out;
    }

    // 被指向的文档 → 持有方，连同没设置字段的和指向了找不到的编号的：一条关系在持有方的每个集合里各扫一遍。
    const RelationScan all = allPointings(state, *type, field);
    out.missing = all.missing;
    // 只要断链的（设置页查正文和引用里打不开的）：分布和后面的判断都不算，这里扫出的 holders 和 unset 直接丢掉。
    if (missingOnly) return out;
    for (const std::size_t i : all.unset) out.unset.push_back(state.docs[i]->id);
    // 没被指向的只有这一个意思：没有任何未作废的文档指着它，不看 trace。界面只在 derive 关系上把它叫“未覆盖”。
    out.unreferenced = unreferencedIn(state, *type, field, all);
    for (const auto& [target, list] : all.holders) {
        RelationTrace::Group group;
        group.id = state.docs[target]->id;
        group.total = list.size();
        group.holders.reserve(list.size());
        for (const std::size_t i : list) group.holders.push_back(state.docs[i]->id);
        if (byField != nullptr) {
            EnumCount counter(*byField);
            for (const std::size_t i : list) counter.add(*state.docs[i]);
            group.distribution = counter.finish();
        }
        out.groups.push_back(std::move(group));
    }
    // 不是 depends 的关系上要环不给，也不报错。
    if (withCycles && field != nullptr && field->trace == Trace::Depends) {
        out.cycles = cyclesIn(state, dependenciesOf(state, *type, *field), *field);
    }
    // 关系写在带 judgment 字段的类型上时，持有方就是准则：另有判断不满足的那些，和被指向的文档里没到的。
    // 两份都按集合、编号排。文件夹里的层级不落在字段上，没有这两项。
    if (field != nullptr && judgmentFieldOf(type) != nullptr) {
        out.unmet = unmetOf(state, *type);
        out.unreached = unreachedIn(state, *type, *field, all);
    }
    return out;
}

std::vector<DocId> TraceService::unreferenced(const std::string& typeName, const std::string& fieldName) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const TypeDef* type = skeleton.type(typeName);
    if (type == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
    }
    const FieldDef* field = type->field(fieldName);
    if (field == nullptr || !isRef(*field)) {
        throwError(errors::kBadRequest, "'" + fieldName + "' is not a reference field of type '" + typeName + "'",
                   {{"type", typeName}, {"field", fieldName}});
    }
    return unreferencedIn(state, *type, field, allPointings(state, *type, field));
}

std::vector<DocId> TraceService::unreached(const std::string& typeName, const std::string& fieldName) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const TypeDef* type = skeleton.type(typeName);
    if (type == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
    }
    const FieldDef* field = type->field(fieldName);
    if (field == nullptr || !isRef(*field)) {
        throwError(errors::kBadRequest, "'" + fieldName + "' is not a reference field of type '" + typeName + "'",
                   {{"type", typeName}, {"field", fieldName}});
    }
    // 准则是带 judgment 字段的类型的文档；关系写在别的类型上时，指着它的不是准则，谈不上了到没到。
    if (judgmentFieldOf(type) == nullptr) {
        throwError(errors::kBadRequest,
                   "'" + typeName + "' has no single judgment field; unreached only judges relations on such types",
                   {{"type", typeName}, {"field", fieldName}});
    }
    return unreachedIn(state, *type, *field, allPointings(state, *type, field));
}

std::vector<TraceRow> TraceService::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const Reach reach = reachOf(skeleton);
    JudgmentEvaluator verdicts(state);
    ReachedEvaluator reached(state);
    std::vector<TraceRow> out;
    out.reserve(ids.size());
    for (const DocId& id : ids) {
        // 找不到的编号不在结果里：编号多半来自先前取的整条关系，那一篇可能已经删了，界面画成找不到。
        const auto hit = skeleton.byId.find(id);
        if (hit == skeleton.byId.end()) continue;
        const DocumentData& doc = *state.docs[hit->second];
        // 调用方显式指定 by 时，把那个枚举字段的取值另放在 value 里；没指定就不带。生命周期和结论字段一直按角色给。
        const TypeDef* type = skeleton.type(doc.typeName);
        const FieldDef* wanted = by ? (type != nullptr ? type->field(*by) : nullptr) : nullptr;
        const FieldDef* byField = wanted != nullptr && wanted->type == FieldType::Enum ? wanted : nullptr;
        out.push_back(rowOf(skeleton, doc, byField, reach, verdicts, reached));
    }
    return out;
}

}  // namespace tickink
