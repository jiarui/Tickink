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

// 引用字段指向哪个类型：写了 of 是它，没写的是字段所在的类型。
std::string targetOf(const FieldDef& field, const TypeDef& holder) {
    return field.of ? *field.of : holder.name;
}

// 引用字段是不是指向这个类型的文档。
bool pointsAt(const TypeDef& holder, const FieldDef& field, const std::string& docType) {
    return targetOf(field, holder) == docType;
}

// 类型里第一个枚举字段，比如任务的状态。分布、进展和行上的状态都看它。
const FieldDef* firstEnum(const TypeDef* type) {
    if (type == nullptr) return nullptr;
    for (const FieldDef& field : type->fields) {
        if (field.type == FieldType::Enum) return &field;
    }
    return nullptr;
}

// 一个引用字段的取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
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

// 一个可找的集合都没有时退回这一篇自己所在的集合。
std::vector<std::string> orOwnCollection(std::vector<std::string> names, const std::string& own) {
    if (names.empty()) names.push_back(own);
    return names;
}

// 按编号取的编号到哪些集合里找：写了 of 的，是它指向的类型的各个集合；没写的只认这一篇自己所在的集合
// （它和这一篇同一个类型）。
std::vector<std::string> targetCollections(const FieldDef& field, const LibrarySkeleton& skeleton,
                                            const std::string& own) {
    if (!field.of) return {own};
    return orOwnCollection(collectionsOfType(skeleton, *field.of), own);
}

// 按条件取时到哪些集合里找持有方：写了 of 的，是持有它的类型的各个集合；没写的只认这一篇自己所在的集合。
std::vector<std::string> holderCollections(const FieldDef& field, const TypeDef& holder,
                                            const LibrarySkeleton& skeleton, const std::string& own) {
    if (!field.of) return {own};
    return orOwnCollection(collectionsOfType(skeleton, holder.name), own);
}

// 这一篇的子项所在的文件夹：和它同名的文件夹，放在它自己的旁边。
std::string childFolderOf(const DocumentData& doc) {
    return doc.folder.empty() ? doc.id : doc.folder + "/" + doc.id;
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

// 这一篇是不是入向那一项要找的：字段表达的关系看它的字段里有没有那一篇的编号；子项看它在不在那一篇的同名文件夹里。
bool pointsTo(const DocumentData& doc, const TraceGroup::Inbound& inbound, const DocumentData& node) {
    if (inbound.field.empty()) return doc.folder == childFolderOf(node);
    const frontmatter::KeyBlock* block = doc.find(inbound.field);
    if (block == nullptr) return false;
    const ConfigValue& value = block->value;
    const auto equals = [&](const ConfigValue& item) { return item.isScalar() && item.text == node.id; };
    if (value.isScalar()) return equals(value);
    if (!value.isSequence()) return false;
    for (const ConfigValue& item : value.sequence) {
        if (equals(item)) return true;
    }
    return false;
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
            out.pointed.insert(targetOf(field, entry.second));
        }
    }
    return out;
}

TraceRow rowOf(const DocumentData& doc, const FieldDef* stateField, const Reach& reach) {
    TraceRow row;
    row.id = doc.id;
    row.title = doc.title;
    row.type = doc.typeName;
    row.collection = doc.collection;
    row.folder = doc.folder;
    row.hasErrors = doc.hasErrors();
    if (stateField != nullptr) {
        if (const frontmatter::KeyBlock* block = doc.find(stateField->name); block != nullptr && block->value.isScalar()) {
            row.state = block->value.text;
        }
    }
    row.expandable =
        !doc.number.empty() || reach.withRefs.count(doc.typeName) != 0 || reach.pointed.count(doc.typeName) != 0;
    return row;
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
            graph.indexOf.emplace(state.docs[i]->id, graph.nodes.size());
            graph.nodes.push_back(i);
        }
    }
    graph.edges.resize(graph.nodes.size());
    for (std::size_t k = 0; k < graph.nodes.size(); ++k) {
        for (const std::string& id : idsOf(state.docs[graph.nodes[k]]->find(field.name))) {
            // 指向别的类型的引用、编号不可用的文档（重复、位数不够）都不在节点里，成不了环。
            const auto node = graph.indexOf.find(id);
            if (node != graph.indexOf.end()) graph.edges[k].push_back(node->second);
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

// 一条 depends 关系的环，按入口在快照里的顺序排。only 给了时只要包含那一篇的环，并从它出发。
std::vector<TraceCycle> cyclesOf(const LibraryState& state, const TypeDef& type, const FieldDef& field,
                                 const DocId* only) {
    std::vector<TraceCycle> out;
    // 边都从持有方指向目标：两边不是同一个类型时走不回来，成不了环，不必建图。
    if (targetOf(field, type) != type.name) return out;

    const Graph graph = graphOf(state, type, field);
    std::size_t wanted = kNotFound;
    if (only != nullptr) {
        const auto node = graph.indexOf.find(*only);
        if (node == graph.indexOf.end()) return out;
        wanted = node->second;
    }

    std::vector<std::pair<std::size_t, TraceCycle>> found;
    for (const std::vector<std::size_t>& component : components(graph)) {
        std::size_t entry = *std::min_element(component.begin(), component.end());
        if (only != nullptr) {
            if (std::find(component.begin(), component.end(), wanted) == component.end()) continue;
            entry = wanted;
        }
        found.emplace_back(entry, cycleOf(state, graph, component, entry, field));
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [entry, cycle] : found) out.push_back(std::move(cycle));
    return out;
}

}  // namespace

DocumentTrace Library::trace(const DocId& id, int pageSize, bool refresh) {
    if (pageSize < 1 || pageSize > kMaxPageSize) {
        throwError(errors::kBadRequest, "pageSize must be between 1 and " + std::to_string(kMaxPageSize));
    }
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const auto slot = state->skeleton->byId.find(id);
    if (slot == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const DocumentData& node = *state->docs[slot->second];
    const LibrarySkeleton& skeleton = *state->skeleton;
    const TypeDef* type = skeleton.type(node.typeName);
    const CollectionDef* collection = skeleton.collection(node.collection);

    DocumentTrace out;
    std::vector<TraceGroup>& groups = out.groups;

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
            group.targetType = targetOf(field, *type);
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
                group.targetType = type->name;
                group.collections = {node.collection};
                group.ids = std::vector<std::string>{*parent};
                groups.push_back(std::move(group));
            }
        }
    }

    // 下游：指向这个类型的字段，写在各个类型里，持有它的每个集合各一组。
    // 双向的关系不分上下游，记下来收到相关里。
    std::vector<std::pair<const TypeDef*, const FieldDef*>> relatedInbound;
    for (const auto& entry : skeleton.types) {
        const TypeDef& holder = entry.second;
        for (const FieldDef& field : holder.fields) {
            if (!isRef(field) || !pointsAt(holder, field, node.typeName)) continue;
            if (field.trace == Trace::Related) {
                relatedInbound.emplace_back(&holder, &field);
                continue;
            }
            for (const std::string& name : holderCollections(field, holder, skeleton, node.collection)) {
                TraceGroup group;
                group.key = "down:" + name + ":" + field.name;
                group.side = TraceGroup::Side::Downstream;
                group.holderType = holder.name;
                group.field = field.name;
                group.targetType = holder.name;
                group.inbound.push_back(TraceGroup::Inbound{name, holder.name, field.name});
                groups.push_back(std::move(group));
            }
        }
    }

    // 子项只给带编号的文档：路径型 id 的文档没有可以拿来命名文件夹的编号。
    if (type != nullptr && !isPathDocId(node.id)) {
        TraceGroup group;
        group.key = "down:@children";
        group.side = TraceGroup::Side::Downstream;
        group.kind = TraceGroup::Kind::Children;
        group.holderType = type->name;
        group.targetType = type->name;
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
            const std::string target = targetOf(*field, *type);
            const bool self = target == type->name;
            const std::size_t ownCount = static_cast<std::size_t>(std::count_if(
                relatedOwn.begin(), relatedOwn.end(), [&](const FieldDef* own) { return targetOf(*own, *type) == target; }));

            TraceGroup group;
            group.key = "rel:" + field->name;
            group.side = TraceGroup::Side::Related;
            group.holderType = type->name;
            group.field = field->name;
            group.targetType = target;
            group.collections = targetCollections(*field, skeleton, node.collection);
            group.ids = idsOf(node.find(field->name));
            for (const auto& [holder, theirs] : relatedInbound) {
                if (holder->name != target || (self ? theirs != field : ownCount != 1)) continue;
                merged.insert(theirs);
                for (const std::string& name : holderCollections(*theirs, *holder, skeleton, node.collection)) {
                    group.inbound.push_back(TraceGroup::Inbound{name, holder->name, theirs->name});
                }
            }
            groups.push_back(std::move(group));
        }
        // 没有并进去的对面那一头：各成一组，和下游一样读。
        for (const auto& [holder, field] : relatedInbound) {
            if (merged.count(field) != 0) continue;
            for (const std::string& name : holderCollections(*field, *holder, skeleton, node.collection)) {
                TraceGroup group;
                group.key = "rel:" + name + ":" + field->name;
                group.side = TraceGroup::Side::Related;
                group.holderType = holder->name;
                group.field = field->name;
                group.targetType = holder->name;
                group.inbound.push_back(TraceGroup::Inbound{name, holder->name, field->name});
                groups.push_back(std::move(group));
            }
        }
    }

    // 取数：按编号取的逐个编号找，找不到的记下来；按条件取的按集合归拢，一个集合只扫一遍。
    const std::size_t count = groups.size();
    std::vector<std::vector<const DocumentData*>> found(count);
    std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> scans;  // 集合 → (组, 入向项)
    for (std::size_t k = 0; k < count; ++k) {
        TraceGroup& group = groups[k];
        if (group.ids) {
            for (const std::string& wanted : *group.ids) {
                const auto hit = skeleton.byId.find(wanted);
                // 编号对、类型不对（指向别的类型的文档）和编号不存在一样找不到。
                if (hit == skeleton.byId.end() ||
                    std::find(group.collections.begin(), group.collections.end(), state->docs[hit->second]->collection) ==
                        group.collections.end()) {
                    group.missing.push_back(wanted);
                    continue;
                }
                found[k].push_back(state->docs[hit->second].get());
            }
        }
        for (std::size_t at = 0; at < group.inbound.size(); ++at) {
            scans[group.inbound[at].collection].emplace_back(k, at);
        }
    }
    for (const auto& [name, uses] : scans) {
        const auto [begin, end] = state->collectionRange(name);
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& doc = *state->docs[i];
            for (const auto& [k, at] : uses) {
                if (pointsTo(doc, groups[k].inbound[at], node)) found[k].push_back(&doc);
            }
        }
    }

    const Reach reach = reachOf(skeleton);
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
        const FieldDef* stateField = firstEnum(skeleton.type(group.targetType));
        if (stateField != nullptr) {
            EnumCount counter(*stateField);
            for (const DocumentData* doc : found[k]) counter.add(*doc);
            group.distribution = counter.finish();
        }
        group.total = found[k].size();
        const std::size_t shown = (std::min)(found[k].size(), static_cast<std::size_t>(pageSize));
        group.items.reserve(shown);
        for (std::size_t i = 0; i < shown; ++i) group.items.push_back(rowOf(*found[k][i], stateField, reach));
    }

    // 依赖成环：只报这一篇所在的那个环，从这一篇起。同一条关系只算一遍。
    std::map<std::string, std::vector<TraceCycle>> cycles;
    for (TraceGroup& group : groups) {
        if (group.side != TraceGroup::Side::Upstream || group.kind != TraceGroup::Kind::Field) continue;
        const TypeDef* holder = skeleton.type(group.holderType);
        const FieldDef* field = holder != nullptr ? holder->field(group.field) : nullptr;
        if (field == nullptr || field->trace != Trace::Depends) continue;
        const auto computed = cycles.find(group.field);
        const std::vector<TraceCycle>& hits =
            computed != cycles.end() ? computed->second
                                     : cycles.emplace(group.field, cyclesOf(*state, *holder, *field, &node.id)).first->second;
        if (!hits.empty()) group.cycle = hits.front();
    }
    return out;
}

RelationTrace Library::relation(const std::string& typeName, const std::string& fieldName,
                                const std::optional<std::string>& by, bool withCycles, bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const LibrarySkeleton& skeleton = *state->skeleton;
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
    out.targetType = children ? typeName : targetOf(*field, *type);
    if (field != nullptr) out.trace = field->trace;

    // 被指向的文档 → 持有方。键是文档在快照里的下标：按它排就是按集合、编号排。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    for (const std::string& name : collectionsOfType(skeleton, typeName)) {
        const auto [begin, end] = state->collectionRange(name);
        const CollectionDef* collection = skeleton.collection(name);
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& doc = *state->docs[i];
            if (children) {
                // 子项只认自己所在的集合：文件夹在哪个集合里，上级就到哪个集合里找，和单篇追溯一样。
                const std::optional<std::string> parent =
                    collection != nullptr ? parentOf(doc, *collection) : std::nullopt;
                if (!parent) continue;
                const auto hit = skeleton.byId.find(*parent);
                if (hit == skeleton.byId.end() || state->docs[hit->second]->collection != doc.collection) {
                    out.missing.push_back(RelationTrace::Missing{doc.id, *parent});
                    continue;
                }
                holders[hit->second].push_back(i);
                continue;
            }
            const std::vector<std::string> ids = idsOf(doc.find(fieldName));
            if (ids.empty()) {
                out.unset.push_back(doc.id);
                continue;
            }
            for (const std::string& wanted : ids) {
                const auto hit = skeleton.byId.find(wanted);
                if (hit == skeleton.byId.end() || state->docs[hit->second]->typeName != out.targetType) {
                    out.missing.push_back(RelationTrace::Missing{doc.id, wanted});
                    continue;
                }
                holders[hit->second].push_back(i);
            }
        }
    }
    // 没有任何文档指向的：被指向的类型的各个集合里，不在 holders 的键上的那些。文件夹里的层级不下判断，不给。
    if (field != nullptr) {
        for (const std::string& name : collectionsOfType(skeleton, out.targetType)) {
            const auto [begin, end] = state->collectionRange(name);
            for (std::size_t i = begin; i < end; ++i) {
                if (!holders.contains(i)) out.uncovered.push_back(state->docs[i]->id);
            }
        }
    }
    for (const auto& [target, list] : holders) {
        RelationTrace::Group group;
        group.id = state->docs[target]->id;
        group.total = list.size();
        group.holders.reserve(list.size());
        for (const std::size_t i : list) group.holders.push_back(state->docs[i]->id);
        if (byField != nullptr) {
            EnumCount counter(*byField);
            for (const std::size_t i : list) counter.add(*state->docs[i]);
            group.distribution = counter.finish();
        }
        out.groups.push_back(std::move(group));
    }
    // 不是 depends 的关系上要环不给，也不报错。
    if (withCycles && field != nullptr && field->trace == Trace::Depends) out.cycles = cyclesOf(*state, *type, *field, nullptr);
    return out;
}

std::vector<TraceRow> Library::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by,
                                         bool refresh) {
    const std::shared_ptr<const LibraryState> state = fresh(refresh);
    const LibrarySkeleton& skeleton = *state->skeleton;
    const Reach reach = reachOf(skeleton);
    std::vector<TraceRow> out;
    out.reserve(ids.size());
    for (const DocId& id : ids) {
        // 找不到的编号不在结果里：编号多半来自先前取的整条关系，那一篇可能已经删了，界面画成找不到。
        const auto hit = skeleton.byId.find(id);
        if (hit == skeleton.byId.end()) continue;
        const DocumentData& doc = *state->docs[hit->second];
        // 行上的状态取哪个枚举字段：调用方指定的，没指定是类型里的第一个。指定的那个在这个类型里不是枚举字段时
        // 没有状态：行可以跨类型，同一个字段名不会每个类型都有。
        const TypeDef* type = skeleton.type(doc.typeName);
        const FieldDef* wanted = by ? (type != nullptr ? type->field(*by) : nullptr) : firstEnum(type);
        const FieldDef* stateField = wanted != nullptr && wanted->type == FieldType::Enum ? wanted : nullptr;
        out.push_back(rowOf(doc, stateField, reach));
    }
    return out;
}

}  // namespace tickink
