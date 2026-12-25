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

namespace {

// 一个字段在文档里的标量值；缺失、不是标量（列表、映射、空值）都不算有一个值。
std::optional<std::string> scalarFieldOf(const DocumentData& doc, std::string_view name) {
    const frontmatter::KeyBlock* block = doc.find(name);
    if (block == nullptr || !block->value.isScalar()) return std::nullopt;
    return block->value.text;
}

bool listedValue(const DocumentData& doc, const FieldDef& field, const std::vector<std::string>& allowed) {
    const std::optional<std::string> value = scalarFieldOf(doc, field.name);
    return value && std::find(allowed.begin(), allowed.end(), *value) != allowed.end();
}

// 一条入边能不能充当支撑：先看关系字段上的 evidence 声明。调用处已经确认 evidence 声明有效。
bool holderQualifies(const TypeDef& holderType, const FieldDef& field, const DocumentData& holder) {
    if (isDropped(&holderType, holder)) return false;
    if (!field.evidence || field.evidence->mode == EvidenceMode::Any) return true;
    const Evidence& rule = *field.evidence;
    if (!rule.valid) return false;
    if (rule.mode == EvidenceMode::Settled) {
        if (const FieldDef* lifecycle = holderType.lifecycleField(); lifecycle != nullptr && lifecycle->done) {
            if (!listedValue(holder, *lifecycle, *lifecycle->done)) return false;
        }
        if (const FieldDef* verdict = holderType.verdictField(); verdict != nullptr && verdict->passed) {
            if (!listedValue(holder, *verdict, *verdict->passed)) return false;
        }
        return true;
    }
    if (rule.lifecycle) {
        const FieldDef* lifecycle = holderType.lifecycleField();
        if (lifecycle == nullptr || !listedValue(holder, *lifecycle, *rule.lifecycle)) return false;
    }
    if (rule.verdict) {
        const FieldDef* verdict = holderType.verdictField();
        if (verdict == nullptr || !listedValue(holder, *verdict, *rule.verdict)) return false;
    }
    return true;
}

// 关系字段上写了不合法的 evidence 声明时，覆盖判断整体无效，不退回 any。
bool evidenceBroken(const FieldDef* field) {
    return field != nullptr && field->evidence && !field->evidence->valid;
}

}  // namespace

namespace {
// 一个字段取值里的字符串：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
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

// 两组字符串有没有一样的项。独立性声明比的就是这个：两边都是字符串或字符串列表的字段。
bool sharesValue(const std::vector<std::string>& one, const std::vector<std::string>& other) {
    return std::find_first_of(one.begin(), one.end(), other.begin(), other.end()) != one.end();
}

// 一个类型的全部集合，按名字排。
std::vector<std::string> collectionsOfType(const LibrarySkeleton& skeleton, const std::string& typeName) {
    std::vector<std::string> out;
    for (const auto& entry : skeleton.collections) {
        if (entry.second.typeName == typeName) out.push_back(entry.first);
    }
    return out;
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

// 一条关系在持有方的每个集合里各扫一遍，合起来。整条关系和“没有被指向”的筛选共用这一份扫描。
struct Pointings {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<std::size_t> unset;
    std::vector<RelationTrace::Missing> missing;
};

Pointings allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field) {
    Pointings out;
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

// 这条关系里没有任何文档指向的：被指向的各个类型的集合里，不在 holders 的键上的那些，按集合、编号排。
// 文件夹里的层级不下判断，不给。
std::vector<DocId> uncoveredIn(const LibraryState& state, const TypeDef& type, const FieldDef* field,
                               const Pointings& all, bool qualified) {
    std::vector<DocId> out;
    if (field == nullptr) return out;
    std::vector<std::size_t> found;
    for (const std::string& target : targetsOf(*field, type)) {
        for (const std::string& name : collectionsOfType(*state.skeleton, target)) {
            const CollectionDef* def = state.collection(name);
            const TypeDef* targetType = def != nullptr ? state.skeleton->type(def->typeName) : nullptr;
            const auto [begin, end] = state.collectionRange(name);
            for (std::size_t i = begin; i < end; ++i) {
                // 作废的文档不参与判断：它不需要被谁落实，也不替别人补上覆盖。
                if (isDropped(targetType, *state.docs[i])) continue;
                const auto holders = all.holders.find(i);
                const bool covered = holders != all.holders.end() &&
                                     std::any_of(holders->second.begin(), holders->second.end(), [&](std::size_t h) {
                                         const DocumentData& doc = *state.docs[h];
                                         if (qualified) return holderQualifies(type, *field, doc);
                                         return !isDropped(&type, doc);
                                     });
                if (!covered) found.push_back(i);
            }
        }
    }
    // 快照里的下标就是“集合、编号”的顺序；指向好几个类型时各类型的集合不是连着的，排一次。
    std::sort(found.begin(), found.end());
    for (const std::size_t i : found) out.push_back(state.docs[i]->id);
    return out;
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
            if (field.trace == Trace::Related) {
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

    // 下游：指向这个类型的字段，写在各个类型里。双向的关系不分上下游，记下来收到相关里。
    std::vector<std::pair<const TypeDef*, const FieldDef*>> relatedInbound;
    for (const auto& entry : skeleton.types) {
        const TypeDef& holder = entry.second;
        for (const FieldDef& field : holder.fields) {
            if (!isRef(field) || !pointsAt(holder, field, node.typeName)) continue;
            if (field.trace == Trace::Related) {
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


// 校验、候选名册、逐篇违规判定和对象候选下拉，全部从同一份判断声明里取；
// 任何一处规则改动都不会只改到一半，也不再有“默认空清单即满足”的兜底。
struct JudgmentContext {
    std::map<std::pair<std::string, std::string>, Pointings> pointings;
    std::map<std::pair<std::string, std::string>, std::set<std::size_t>> overlaps;
    std::map<std::pair<std::string, std::string>, Dependency> dependencies;
};

struct JudgmentRule {
    JudgmentShape shape = JudgmentShape::Relation;
    std::optional<JudgmentProblem> (*check)(const LibrarySkeleton&, const JudgmentTarget&);
    // 候选的文档来自哪些类型，只看骨架：运行时候选名册从这里扫，作用域查归属字段也看它，两处不会各说各的。
    std::vector<std::string> (*types)(const LibrarySkeleton&, const JudgmentTarget&);
    bool (*violates)(const LibraryState&, JudgmentContext&, const JudgmentTarget&, std::size_t);
};

std::optional<JudgmentProblem> checkTargetType(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    return skeleton.type(target.type) != nullptr ? std::nullopt : std::optional<JudgmentProblem>(JudgmentProblem::Type);
}

std::optional<JudgmentProblem> checkTargetRelation(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetType(skeleton, target)) return JudgmentProblem::Type;
    const TypeDef* type = skeleton.type(target.type);
    const FieldDef* field = type->field(target.field);
    if (field == nullptr || !isRef(*field)) return JudgmentProblem::Field;
    return std::nullopt;
}

std::optional<JudgmentProblem> checkUndone(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetType(skeleton, target)) return JudgmentProblem::Type;
    // 没做完看显式声明的生命周期字段和它的 done，和进展、阻塞、作废看的是同一个字段。
    const FieldDef* lifecycle = skeleton.type(target.type)->lifecycleField();
    if (lifecycle == nullptr || !lifecycle->done) return JudgmentProblem::Done;
    return std::nullopt;
}

std::optional<JudgmentProblem> checkUnpassed(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetType(skeleton, target)) return JudgmentProblem::Type;
    // 没通过要看结论怎么算通过，也要有作废出口，否则历史失败永远留在有效集合里。
    const TypeDef* type = skeleton.type(target.type);
    const FieldDef* verdict = type->verdictField();
    if (verdict == nullptr || !verdict->passed) return JudgmentProblem::Verdict;
    const FieldDef* lifecycle = type->lifecycleField();
    if (lifecycle == nullptr || !lifecycle->dropped) return JudgmentProblem::Dropped;
    return std::nullopt;
}

std::optional<JudgmentProblem> checkUncovered(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetRelation(skeleton, target)) return *checkTargetRelation(skeleton, target);
    const FieldDef* field = skeleton.type(target.type)->field(target.field);
    // 未覆盖只沿 trace: derive 判；evidence 写错了判断整体无效，不能当“没有约束”继续算。
    if (field->trace != Trace::Derive) return JudgmentProblem::Derive;
    if (evidenceBroken(field)) return JudgmentProblem::Evidence;
    return std::nullopt;
}

std::optional<JudgmentProblem> checkUnreferenced(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    // 只看有没有未作废的引用指过来，和 trace、evidence 都无关。
    return checkTargetRelation(skeleton, target);
}

std::optional<JudgmentProblem> checkUnset(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    return checkTargetRelation(skeleton, target);
}

std::optional<JudgmentProblem> checkOverlap(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetRelation(skeleton, target)) return *checkTargetRelation(skeleton, target);
    // independent 写错时扫描收尾就已经把它从字段上去掉了，所以写错在这里就是“没有”。
    if (!skeleton.type(target.type)->field(target.field)->independent) return JudgmentProblem::Independent;
    return std::nullopt;
}

std::optional<JudgmentProblem> checkCycle(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    if (checkTargetRelation(skeleton, target)) return *checkTargetRelation(skeleton, target);
    const TypeDef* type = skeleton.type(target.type);
    const FieldDef* field = type->field(target.field);
    if (field->trace != Trace::Depends) return JudgmentProblem::Depends;
    // 不指向自己类型的依赖走不回来，dependenciesOf 连图都不建；这不是“没有环”，而是这个判断不适用。
    if (!pointsAt(*type, *field, type->name)) return JudgmentProblem::SelfType;
    return std::nullopt;
}

// 一个类型的全部集合里不作废的文档下标，按快照顺序（集合、编号）。候选名册和违规清单都从这里派生。
std::vector<std::size_t> activeDocsOf(const LibraryState& state, const std::vector<std::string>& types) {
    std::vector<std::size_t> out;
    for (const std::string& name : types) {
        const TypeDef* type = state.skeleton->type(name);
        for (const std::string& collection : collectionsOfType(*state.skeleton, name)) {
            const auto [begin, end] = state.collectionRange(collection);
            for (std::size_t i = begin; i < end; ++i) {
                if (!isDropped(type, *state.docs[i])) out.push_back(i);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// 没做完、没通过、无来源、重合和依赖成环看一个类型的文档：判断的对象写的就是它。
std::vector<std::string> typeOfTarget(const LibrarySkeleton&, const JudgmentTarget& target) {
    return {target.type};
}

// 未覆盖和未被指向看被指向的各个类型：写了有效的 of 是它们，指向好几个时是并集。
std::vector<std::string> typesOfPointed(const LibrarySkeleton& skeleton, const JudgmentTarget& target) {
    const TypeDef& holder = *skeleton.type(target.type);
    return targetsOf(*holder.field(target.field), holder);
}

const Pointings& contextPointings(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target) {
    const auto key = std::make_pair(target.type, target.field);
    const auto found = context.pointings.find(key);
    if (found != context.pointings.end()) return found->second;
    const TypeDef& holder = *state.skeleton->type(target.type);
    return context.pointings.emplace(key, allPointings(state, holder, holder.field(target.field))).first->second;
}

const std::set<std::size_t>& contextOverlap(const LibraryState& state, JudgmentContext& context,
                                            const JudgmentTarget& target) {
    const auto key = std::make_pair(target.type, target.field);
    const auto found = context.overlaps.find(key);
    if (found != context.overlaps.end()) return found->second;
    const TypeDef& holder = *state.skeleton->type(target.type);
    const FieldDef& field = *holder.field(target.field);
    const Pointings& all = contextPointings(state, context, target);
    std::set<std::size_t> hit;
    // 一轮里按关系只算一次：持有方的 by 和被指向方的 from 有一样取值的持有方，各算一次。
    for (const auto& [pointedAt, holders] : all.holders) {
        const DocumentData& pointed = *state.docs[pointedAt];
        if (isDropped(state.skeleton->type(pointed.typeName), pointed)) continue;
        const std::vector<std::string> theirs = idsOf(pointed.find(field.independent->from));
        for (const std::size_t h : holders) {
            const DocumentData& doc = *state.docs[h];
            if (isDropped(&holder, doc)) continue;
            if (sharesValue(idsOf(doc.find(field.independent->by)), theirs)) hit.insert(h);
        }
    }
    return context.overlaps.emplace(key, std::move(hit)).first->second;
}

const Dependency& contextDependency(const LibraryState& state, JudgmentContext& context,
                                     const JudgmentTarget& target) {
    const auto key = std::make_pair(target.type, target.field);
    const auto found = context.dependencies.find(key);
    if (found != context.dependencies.end()) return found->second;
    const TypeDef& holder = *state.skeleton->type(target.type);
    return context.dependencies.emplace(key, dependenciesOf(state, holder, *holder.field(target.field))).first->second;
}

bool violatesUndone(const LibraryState& state, JudgmentContext&, const JudgmentTarget& target, std::size_t at) {
    const FieldDef& lifecycle = *state.skeleton->type(target.type)->lifecycleField();
    const auto value = scalarFieldOf(*state.docs[at], lifecycle.name);
    return !value || std::find(lifecycle.done->begin(), lifecycle.done->end(), *value) == lifecycle.done->end();
}

bool violatesUnpassed(const LibraryState& state, JudgmentContext&, const JudgmentTarget& target, std::size_t at) {
    const FieldDef& verdict = *state.skeleton->type(target.type)->verdictField();
    const auto value = scalarFieldOf(*state.docs[at], verdict.name);
    return !value || std::find(verdict.passed->begin(), verdict.passed->end(), *value) == verdict.passed->end();
}

bool violatesUncovered(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target,
                       std::size_t at) {
    const TypeDef& holder = *state.skeleton->type(target.type);
    const FieldDef& field = *holder.field(target.field);
    const Pointings& all = contextPointings(state, context, target);
    const auto holders = all.holders.find(at);
    if (holders == all.holders.end()) return true;
    return !std::any_of(holders->second.begin(), holders->second.end(), [&](std::size_t h) {
        return holderQualifies(holder, field, *state.docs[h]);
    });
}

bool violatesUnreferenced(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target,
                          std::size_t at) {
    const TypeDef& holder = *state.skeleton->type(target.type);
    const Pointings& all = contextPointings(state, context, target);
    const auto holders = all.holders.find(at);
    if (holders == all.holders.end()) return true;
    return !std::any_of(holders->second.begin(), holders->second.end(),
                        [&](std::size_t h) { return !isDropped(&holder, *state.docs[h]); });
}

bool violatesUnset(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target, std::size_t at) {
    const Pointings& all = contextPointings(state, context, target);
    return std::find(all.unset.begin(), all.unset.end(), at) != all.unset.end();
}

bool violatesOverlap(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target,
                     std::size_t at) {
    return contextOverlap(state, context, target).count(at) != 0;
}

bool violatesCycle(const LibraryState& state, JudgmentContext& context, const JudgmentTarget& target, std::size_t at) {
    const Dependency& dependency = contextDependency(state, context, target);
    for (const std::vector<std::size_t>& part : dependency.parts) {
        for (const std::size_t k : part) {
            if (dependency.graph.nodes[k] == at) return true;
        }
    }
    return false;
}

const JudgmentRule& ruleOf(Judgment kind) {
    static const std::map<Judgment, JudgmentRule> rules = {
        {Judgment::Undone, {JudgmentShape::Type, checkUndone, typeOfTarget, violatesUndone}},
        {Judgment::Unpassed, {JudgmentShape::Type, checkUnpassed, typeOfTarget, violatesUnpassed}},
        {Judgment::Uncovered,
         {JudgmentShape::Relation, checkUncovered, typesOfPointed, violatesUncovered}},
        {Judgment::Unreferenced,
         {JudgmentShape::Relation, checkUnreferenced, typesOfPointed, violatesUnreferenced}},
        {Judgment::Unset, {JudgmentShape::Relation, checkUnset, typeOfTarget, violatesUnset}},
        {Judgment::Overlap, {JudgmentShape::Relation, checkOverlap, typeOfTarget, violatesOverlap}},
        {Judgment::Cycle, {JudgmentShape::Relation, checkCycle, typeOfTarget, violatesCycle}},
    };
    return rules.at(kind);
}

// 作用域在类型这一层的前置。锚点字段在持有方的类型上，只能是单个引用或枚举；候选的每个类型上都要有一个同名的归属字段，
// 引用对引用或引用列表、枚举对枚举，而且两头要连得上：引用的两头指向得上同一个类型，枚举的两头有相同的取值，
// 不然范围永远是空的。哪一条不对都是对不上：求值判不了，不退回全库。
std::optional<JudgmentProblem> scopeProblem(const LibrarySkeleton& skeleton, const TypeDef& holder,
                                            const JudgmentTarget& target) {
    const FieldDef* anchor = holder.field(target.scope);
    if (anchor == nullptr || (anchor->type != FieldType::Ref && anchor->type != FieldType::Enum)) {
        return JudgmentProblem::ScopeAnchor;
    }
    const bool reference = anchor->type == FieldType::Ref;
    const std::vector<std::string> mine = reference ? targetsOf(*anchor, holder) : std::vector<std::string>();
    for (const std::string& name : ruleOf(target.kind).types(skeleton, target)) {
        const TypeDef* type = skeleton.type(name);
        const FieldDef* field = type != nullptr ? type->field(target.scope) : nullptr;
        // 归属可以是引用列表：一个任务同时属于好几个里程碑。枚举的锚点只配枚举。
        if (field == nullptr || (reference ? !isRef(*field) : field->type != FieldType::Enum)) {
            return JudgmentProblem::ScopeField;
        }
        if (!reference) {
            const bool shared = std::find_first_of(field->values.begin(), field->values.end(), anchor->values.begin(),
                                                    anchor->values.end()) != field->values.end();
            if (!shared) return JudgmentProblem::ScopeField;
            continue;
        }
        const std::vector<std::string> theirs = targetsOf(*field, *type);
        if (std::find_first_of(theirs.begin(), theirs.end(), mine.begin(), mine.end()) == theirs.end()) {
            return JudgmentProblem::ScopeField;
        }
    }
    return std::nullopt;
}

}  // namespace

// 见 library/trace.hpp 的声明。前置分两处：判断自己的那一份，和写了作用域时作用域的那一份。
// 文档警告、求值、下拉候选都从它走。
std::optional<JudgmentProblem> conditionProblem(const LibrarySkeleton& skeleton, const std::string& holder,
                                                const JudgmentTarget& target) {
    if (const std::optional<JudgmentProblem> problem = ruleOf(target.kind).check(skeleton, target)) return problem;
    if (target.scope.empty()) return std::nullopt;
    // 写着作用域却认不出持有方的类型，和锚点字段不存在是同一种对不上。
    const TypeDef* type = skeleton.type(holder);
    if (type == nullptr) return JudgmentProblem::ScopeAnchor;
    return scopeProblem(skeleton, *type, target);
}

// 见 library/trace.hpp 的声明。按声明表逐个问“这个对象能不能判”，前端不再自己推一遍规则。
std::vector<JudgmentOption> judgmentOptions(const LibrarySkeleton& skeleton, std::string_view lang,
                                            const std::optional<std::string>& holder) {
    // 作用域的锚点只能在持有方的引用和枚举字段里挑，所以要知道持有方的类型，才谈得上每个对象能配哪些锚点。
    const TypeDef* owner = holder ? skeleton.type(*holder) : nullptr;
    if (holder && owner == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + *holder, {{"type", *holder}});
    }
    const auto scopesOf = [&](Judgment kind, const TypeDef& type, const FieldDef* field) {
        std::vector<JudgmentOption::Scope> out;
        if (owner == nullptr) return out;
        for (const FieldDef& anchor : owner->fields) {
            if (anchor.type != FieldType::Ref && anchor.type != FieldType::Enum) continue;
            const JudgmentTarget scoped{kind, type.name, field != nullptr ? field->name : std::string(), anchor.name};
            if (scopeProblem(skeleton, *owner, scoped)) continue;
            out.push_back({anchor.name, anchor.labelFor(lang)});
        }
        return out;
    };
    static const Judgment kinds[] = {Judgment::Undone,    Judgment::Unpassed, Judgment::Uncovered, Judgment::Unset,
                                     Judgment::Unreferenced, Judgment::Overlap, Judgment::Cycle};
    std::vector<JudgmentOption> out;
    for (const Judgment kind : kinds) {
        const JudgmentRule& rule = ruleOf(kind);
        if (rule.shape == JudgmentShape::Type) {
            for (const auto& [name, type] : skeleton.types) {
                if (rule.check(skeleton, JudgmentTarget{kind, name, {}, {}})) continue;
                out.push_back(JudgmentOption{kind, name, type.labelFor(lang), scopesOf(kind, type, nullptr)});
            }
            continue;
        }
        for (const auto& [name, type] : skeleton.types) {
            for (const FieldDef& field : type.fields) {
                if (!isRef(field)) continue;
                if (rule.check(skeleton, JudgmentTarget{kind, name, field.name, {}})) continue;
                out.push_back(JudgmentOption{kind, name + "." + field.name,
                                             type.labelFor(lang) + " · " + field.labelFor(lang),
                                             scopesOf(kind, type, &field)});
            }
        }
    }
    return out;
}

namespace {

// 类型里有且只有一个 judgment 字段时就是它。声明了多个时整类不下判断：接口的每一行、每一组只放得下一份结论，
// 不按 YAML 顺序取第一个。
const FieldDef* judgmentFieldOf(const TypeDef* type) {
    if (type == nullptr) return nullptr;
    const FieldDef* found = nullptr;
    for (const FieldDef& field : type->fields) {
        if (field.type != FieldType::Judgment) continue;
        if (found != nullptr) return nullptr;
        found = &field;
    }
    return found;
}


constexpr std::size_t kSampleLimit = 5;

// 作用域的锚点在持有方这一篇上的取值：引用是它解析到的文档在快照里的下标，枚举是取值本身。两者只设其一。
struct Anchor {
    std::optional<std::size_t> doc;
    std::string value;
};

// 锚点要解析得出来才算有作用域。没有值、引用写的不是一个编号、解析不到有效的文档，都是判不了：
// 解析不到的原因这一篇自己另有引用的警告，这里不重复报，只是不说成满足。
bool anchorOf(const LibraryState& state, const DocumentData& holder, const TypeDef& holderType,
              const JudgmentTarget& target, Anchor& out) {
    const FieldDef* field = holderType.field(target.scope);
    if (field == nullptr) return false;
    if (field->type == FieldType::Enum) {
        const std::optional<std::string> value = scalarFieldOf(holder, target.scope);
        if (!value) return false;
        out.value = *value;
        return true;
    }
    const std::vector<std::string> ids = idsOf(holder.find(target.scope));
    if (ids.size() != 1) return false;
    const RefResolution resolved = resolveRef(*state.skeleton, ids.front(), targetsOf(*field, holderType));
    if (resolved.state != RefState::Valid || resolved.doc >= state.docs.size()) return false;
    out.doc = resolved.doc;
    return true;
}

// 候选在不在作用域里：它的归属字段和锚点同值。引用按解析到的文档比，归属是列表时任一项相等就算；枚举按取值比。
// 归属引用断链的文档不属于任何范围：它是那一篇自己的问题，由一条全库的 unset 判断去兜，这里不替它猜归属。
bool inScope(const LibraryState& state, const DocumentData& candidate, const TypeDef& candidateType,
             const JudgmentTarget& target, const Anchor& anchor) {
    const FieldDef* field = candidateType.field(target.scope);
    if (field == nullptr) return false;
    if (!anchor.doc) return scalarFieldOf(candidate, target.scope) == anchor.value;
    const std::vector<std::string> expected = targetsOf(*field, candidateType);
    for (const std::string& id : idsOf(candidate.find(target.scope))) {
        const RefResolution resolved = resolveRef(*state.skeleton, id, expected);
        if (resolved.state == RefState::Valid && resolved.doc == *anchor.doc) return true;
    }
    return false;
}

// 一次调用里的判断求值：候选名册和违规清单同域，底层算法的每一项前提都由声明表的 check 和 types 守住，
// 不再有“算不出来当成空清单即满足”的退路。上下文按关系复用，整批节点只扫一遍。
class Evaluator {
public:
    explicit Evaluator(const LibraryState& state) : state_(state) {}

    // 一篇文档的判断求值。没写值、形状不对、对象或作用域对不上、锚点解析不出来或者候选名册为空时 met 为空：判不了不是不满足。
    // 调用处负责先看类型有没有（且只有一个）judgment 字段。
    TraceRow::JudgmentResult verdict(const DocumentData& doc) {
        const FieldDef* field = judgmentFieldOf(state_.skeleton->type(doc.typeName));
        if (field == nullptr) return {};
        const frontmatter::KeyBlock* block = doc.find(field->name);
        // 写成了列表或映射的值是形状不对，当没有判断。
        if (block == nullptr || !block->value.isScalar()) return {};
        const std::optional<JudgmentTarget> target = parseJudgmentTarget(block->value.text);
        if (!target) return {};

        // 作用域随锚点变：同一段文字挂在两个里程碑下的准则，结果不同。锚点先解析出来，缓存的键里带上它。
        Anchor anchor;
        if (!target->scope.empty() &&
            !anchorOf(state_, doc, *state_.skeleton->type(doc.typeName), *target, anchor)) {
            return {};
        }
        std::string key(block->value.text);
        if (!target->scope.empty()) {
            key += '\n';
            key += anchor.doc ? state_.docs[*anchor.doc]->id : anchor.value;
        }
        if (const auto hit = cache_.find(key); hit != cache_.end()) return hit->second;
        TraceRow::JudgmentResult result = decide(*target, doc.typeName, anchor);
        cache_.emplace(std::move(key), result);
        return result;
    }

private:
    TraceRow::JudgmentResult decide(const JudgmentTarget& target, const std::string& holder, const Anchor& anchor) {
        TraceRow::JudgmentResult out;
        // 类型这一层的前置：对象对不对、作用域两头的字段对不对。
        if (conditionProblem(*state_.skeleton, holder, target)) return out;
        const JudgmentRule& rule = ruleOf(target.kind);
        std::vector<std::size_t> candidates = activeDocsOf(state_, rule.types(*state_.skeleton, target));
        // 作用域只筛候选名册：谁来作证照旧由 evidence 和全库的引用解析决定，依赖成环也照旧在全库的图上找、只数名册里的。
        if (!target.scope.empty()) {
            candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                            [&](std::size_t at) {
                                                const DocumentData& candidate = *state_.docs[at];
                                                return !inScope(state_, candidate,
                                                                *state_.skeleton->type(candidate.typeName), target,
                                                                anchor);
                                            }),
                             candidates.end());
        }
        if (candidates.empty()) return out;

        out.active = candidates.size();
        for (const std::size_t at : candidates) {
            if (!rule.violates(state_, context_, target, at)) continue;
            ++out.violations;
            if (out.sample.size() < kSampleLimit) out.sample.push_back(state_.docs[at]->id);
        }
        out.met = out.violations == 0;
        return out;
    }

    const LibraryState& state_;
    JudgmentContext context_;
    std::map<std::string, TraceRow::JudgmentResult> cache_;
};

// 读一个字段的标量取值，没有或者不是标量时为空。
std::string scalarValueOf(const DocumentData& doc, const FieldDef* field) {
    if (field == nullptr) return {};
    if (const frontmatter::KeyBlock* block = doc.find(field->name); block != nullptr && block->value.isScalar()) {
        return block->value.text;
    }
    return {};
}

TraceRow rowOf(const LibrarySkeleton& skeleton, const DocumentData& doc, const FieldDef* byField, const Reach& reach,
               Evaluator& verdicts) {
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
    row.verdict = scalarValueOf(doc, type != nullptr ? type->verdictField() : nullptr);
    row.dropped = isDropped(type, doc);
    if (byField != nullptr) row.value = scalarValueOf(doc, byField);
    row.expandable =
        !doc.number.empty() || reach.withRefs.count(doc.typeName) != 0 || reach.pointed.count(doc.typeName) != 0;
    // 求值跟着这一篇自己的类型走，和它出现在哪种组里无关。没有（或有多个）judgment 字段时不带：没有这一项就是不下判断。
    if (judgmentFieldOf(skeleton.type(doc.typeName)) != nullptr) row.judgment = verdicts.verdict(doc);
    return row;
}

}  // namespace

TraceService::TraceService(std::shared_ptr<const LibraryState> snapshot) : state_(std::move(snapshot)) {}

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
    // 条件的求值一次调用一个：同一段条件文字只算一遍，整批节点共用。
    Evaluator verdicts(state);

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
            // 分布、进展看列的文档的类型显式声明的生命周期和结论字段。指向好几个类型的组里类型混杂，不判。
            const TypeDef* targetType =
                group.targetTypes.size() == 1 ? skeleton.type(group.targetTypes.front()) : nullptr;
            const FieldDef* lifecycleField = targetType != nullptr ? targetType->lifecycleField() : nullptr;
            const FieldDef* verdictField = targetType != nullptr ? targetType->verdictField() : nullptr;
            if (lifecycleField != nullptr) {
                EnumCount counter(*lifecycleField);
                for (const DocumentData* doc : found[k]) counter.add(*doc);
                group.lifecycleDistribution = counter.finish();
            }
            if (verdictField != nullptr) {
                EnumCount counter(*verdictField);
                for (const DocumentData* doc : found[k]) {
                    if (!isDropped(targetType, *doc)) counter.add(*doc);
                }
                group.verdictDistribution = counter.finish();
            }
            group.total = found[k].size();
            // 作废的文档照实列在组里，但不参与任何判断：进展这些的分母是没作废的那些。
            // 混着几个类型的组也按每篇自己的类型判作废，不拿某个代表类型顶替。
            group.nonDropped = static_cast<std::size_t>(std::count_if(found[k].begin(), found[k].end(),
                                                                     [&](const DocumentData* doc) {
                                                                         return !isDropped(skeleton.type(doc->typeName), *doc);
                                                                     }));
            // 覆盖判断按关系字段上的 evidence 数合格的持有方；声明写错时不给这一项，界面就不下判断。
            if (group.kind == TraceGroup::Kind::Field && group.side == TraceGroup::Side::Downstream) {
                const TypeDef* holderType = skeleton.type(group.holderType);
                const FieldDef* relation = holderType != nullptr ? holderType->field(group.field) : nullptr;
                if (holderType != nullptr && relation != nullptr && relation->trace == Trace::Derive &&
                    !evidenceBroken(relation)) {
                    group.qualified = static_cast<std::size_t>(std::count_if(
                        found[k].begin(), found[k].end(), [&](const DocumentData* doc) {
                            return holderQualifies(*holderType, *relation, *doc);
                        }));
                }
            }
            // 条件的求值：只有列的是带 condition 字段的类型的文档、按条件取的入向组才有。作废的照实列着，不数。
            if (group.kind == TraceGroup::Kind::Field && !group.ids && judgmentFieldOf(targetType) != nullptr) {
                TraceGroup::Judged judged;
                for (const DocumentData* doc : found[k]) {
                    if (isDropped(targetType, *doc)) continue;
                    const auto result = verdicts.verdict(*doc);
                    if (!result.met) {
                        ++judged.unjudged;
                    } else if (*result.met) {
                        ++judged.met;
                    } else {
                        ++judged.unmet;
                    }
                }
                group.judged = judged;
            }
            // 只要组头的不带行。
            const std::size_t shown =
                request.pageSize > 0 ? (std::min)(found[k].size(), static_cast<std::size_t>(request.pageSize)) : 0;
            group.items.reserve(shown);
            for (std::size_t i = 0; i < shown; ++i) {
                group.items.push_back(rowOf(skeleton, *found[k][i], nullptr, reach, verdicts));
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
        const DocumentData& node = *state.docs[at];
        // 这一篇自己作废了就不判：作废的文档不参与任何判断。
        const bool nodeDropped = isDropped(skeleton.type(node.typeName), node);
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
                                     const std::optional<std::string>& by, bool withCycles) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const TypeDef* type = skeleton.type(typeName);
    if (type == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
    }
    // 文件夹里的层级也是一条关系：不落在字段上，按上级分组、持有方是子项，输出的形状和字段的关系一样。
    const bool children = fieldName == kChildrenRelation;
    const FieldDef* field = children ? nullptr : type->field(fieldName);
    if (!children && (field == nullptr || !isRef(*field))) {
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
    out.list = children || field->type == FieldType::Refs;
    out.targetTypes = children ? std::vector<std::string>{typeName} : targetsOf(*field, *type);
    if (field != nullptr) out.trace = field->trace;

    // 被指向的文档 → 持有方，连同没设置字段的和指向了找不到的编号的：一条关系在持有方的每个集合里各扫一遍。
    const Pointings all = allPointings(state, *type, field);
    for (const std::size_t i : all.unset) out.unset.push_back(state.docs[i]->id);
    out.missing = all.missing;
    const bool coverageBroken = evidenceBroken(field);
    const bool qualifiedCoverage = field != nullptr && field->trace == Trace::Derive && !coverageBroken;
    out.uncoveredValid = !coverageBroken;
    // 有效的 derive 关系数合格持有方；别的字段照旧给原始关联（调用方只沿 derive 下覆盖判断）。
    out.uncovered = uncoveredIn(state, *type, field, all, qualifiedCoverage);
    const bool restrictedEvidence =
        qualifiedCoverage && field->evidence && field->evidence->mode != EvidenceMode::Any;
    for (const auto& [target, list] : all.holders) {
        RelationTrace::Group group;
        group.id = state.docs[target]->id;
        group.total = list.size();
        group.holders.reserve(list.size());
        for (const std::size_t i : list) group.holders.push_back(state.docs[i]->id);
        if (restrictedEvidence) {
            std::vector<DocId> qualified;
            for (const std::size_t i : list) {
                if (holderQualifies(*type, *field, *state.docs[i])) qualified.push_back(state.docs[i]->id);
            }
            group.qualified = std::move(qualified);
        }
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
    // 关系写在带 condition 字段的类型上时，持有方里条件不满足的那些。持有方的每个集合按名字走、集合里按快照的顺序走，
    // 所以是按编号排的。文件夹里的层级不落在字段上，没有这一项。
    if (field != nullptr && judgmentFieldOf(type) != nullptr) {
        Evaluator verdicts(state);
        out.unmet.emplace();
        for (const std::string& name : collectionsOfType(skeleton, type->name)) {
            const auto [begin, end] = state.collectionRange(name);
            for (std::size_t i = begin; i < end; ++i) {
                const DocumentData& doc = *state.docs[i];
                if (isDropped(type, doc)) continue;
                const auto result = verdicts.verdict(doc);
                if (result.met == std::optional<bool>(false)) out.unmet->push_back(doc.id);
            }
        }
    }
    return out;
}

std::vector<DocId> TraceService::uncovered(const std::string& typeName, const std::string& fieldName) const {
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
    if (field->trace != Trace::Derive) {
        throwError(errors::kBadRequest,
                   "'" + fieldName + "' is not a trace: derive relation of type '" + typeName + "'",
                   {{"type", typeName}, {"field", fieldName}});
    }
    if (evidenceBroken(field)) {
        throwError(errors::kBadRequest,
                   "'" + fieldName + "' has an invalid evidence declaration of type '" + typeName + "'",
                   {{"type", typeName}, {"field", fieldName}});
    }
    return uncoveredIn(state, *type, field, allPointings(state, *type, field), true);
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
    return uncoveredIn(state, *type, field, allPointings(state, *type, field), false);
}

std::vector<TraceRow> TraceService::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const Reach reach = reachOf(skeleton);
    Evaluator verdicts(state);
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
        out.push_back(rowOf(skeleton, doc, byField, reach, verdicts));
    }
    return out;
}

}  // namespace tickink
