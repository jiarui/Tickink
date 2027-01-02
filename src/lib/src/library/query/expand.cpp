#include "internal.hpp"

#include <algorithm>
#include <unordered_set>

#include "tickink/library/query.hpp"
#include "tickink/model/error.hpp"

namespace tickink {

namespace {

// 一个关系在一个集合里的指向，扫一遍得到。单篇的追溯、一批节点的追溯、整条关系和投影都读它：
// 谁指向谁、谁指向了找不到的编号只有这一份。
struct Pointing {
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<std::pair<std::size_t, std::size_t>> edges;
    std::vector<RelationTrace::Missing> missing;
};

bool sideWanted(TraceGroup::Side side, Expand::Direction direction) {
    switch (direction) {
        case Expand::Direction::Forward: return side == TraceGroup::Side::Upstream;
        case Expand::Direction::Reverse: return side == TraceGroup::Side::Downstream;
        case Expand::Direction::Both: return true;
    }
    return false;
}

}  // namespace

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
std::vector<std::string> idsOf(const frontmatter::KeyBlock* block) {
    std::vector<std::string> out;
    forEachId(block, [&](std::string_view id) {
        out.emplace_back(id);
        return true;
    });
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

RelationScan pointingsOf(const LibraryState& state, const std::string& collection, const FieldDef* field,
                         const std::vector<std::size_t>* only) {
    Pointing out;
    const auto [begin, end] = state.collectionRange(collection);
    const CollectionDef* def = state.collection(collection);
    // 同一个集合里的文档都是同一个类型：期望类型只查一次。
    const TypeDef* holder = def != nullptr ? state.skeleton->type(def->typeName) : nullptr;
    const std::vector<std::string> expected =
        field != nullptr && holder != nullptr ? targetsOf(*field, *holder) : std::vector<std::string>();
    // 只扫给定的下标：它们排好序，先在这一段里二分出范围。
    std::size_t first = begin;
    std::size_t last = end;
    if (only != nullptr) {
        first = static_cast<std::size_t>(std::lower_bound(only->begin(), only->end(), begin) - only->begin());
        last = static_cast<std::size_t>(std::lower_bound(only->begin(), only->end(), end) - only->begin());
    }
    for (std::size_t at = first; at < last; ++at) {
        const std::size_t i = only != nullptr ? (*only)[at] : at;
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
            out.edges.emplace_back(i, hit->second);
            continue;
        }
        forEachId(doc.find(field->name), [&](std::string_view wanted) {
            const RefResolution resolved = resolveRef(*state.skeleton, wanted, expected);
            // 只有有效边算关联；类型不符、已删除、撞号、写错都记原因，不能任挑一篇或悄悄丢掉原因。
            if (resolved.state != RefState::Valid || resolved.doc >= state.docs.size()) {
                const std::string target =
                    resolved.doc < state.docs.size() ? state.docs[resolved.doc]->id : std::string();
                out.missing.push_back(
                    RelationTrace::Missing{doc.id, std::string(wanted), std::string(refStateName(resolved.state)), target});
                return true;
            }
            out.holders[resolved.doc].push_back(i);
            out.edges.emplace_back(i, resolved.doc);
            return true;
        });
    }
    RelationScan scan;
    scan.holders = std::move(out.holders);
    scan.edges = std::move(out.edges);
    scan.missing = std::move(out.missing);
    return scan;
}

RelationScan allPointings(const LibraryState& state, const TypeDef& type, const FieldDef* field,
                          const std::vector<std::size_t>* only) {
    RelationScan out;
    for (const std::string& name : collectionsOfType(*state.skeleton, type.name)) {
        const RelationScan pointing = pointingsOf(state, name, field, only);
        for (const auto& [target, list] : pointing.holders) {
            std::vector<std::size_t>& into = out.holders[target];
            into.insert(into.end(), list.begin(), list.end());
        }
        out.edges.insert(out.edges.end(), pointing.edges.begin(), pointing.edges.end());
        out.missing.insert(out.missing.end(), pointing.missing.begin(), pointing.missing.end());
    }
    return out;
}

std::vector<NodeGroups> traceCore(const LibraryState& state, const std::vector<DocId>& ids, Expand::Direction direction,
                                  TraceGrouping grouping, const LinkGraph& links) {
    const LibrarySkeleton& skeleton = *state.skeleton;
    // 找得到的节点和它们各组的组头，顺序照请求；先按方向挑面，不要的组连扫都不扫。
    std::vector<NodeGroups> out;
    for (const DocId& id : ids) {
        const auto slot = skeleton.byId.find(id);
        if (slot == skeleton.byId.end()) continue;
        std::vector<TraceGroup> groups = groupHeaders(skeleton, *state.docs[slot->second], grouping);
        std::vector<TraceGroup> wanted;
        for (TraceGroup& group : groups) {
            if (sideWanted(group.side, direction)) wanted.push_back(std::move(group));
        }
        out.push_back(NodeGroups{slot->second, std::move(wanted), {}});
    }
    if (out.empty()) return out;

    // 按条件取的组要查的指向：每个（集合，关系）只扫一遍，整批节点共用。文件夹里的层级没有字段，用空串。
    std::set<std::pair<std::string, std::string>> asked;
    for (const NodeGroups& node : out) {
        for (const TraceGroup& group : node.groups) {
            for (const TraceGroup::Inbound& inbound : group.inbound) asked.emplace(inbound.collection, inbound.field);
        }
    }
    std::map<std::pair<std::string, std::string>, RelationScan> scans;
    for (const std::pair<std::string, std::string>& key : asked) {
        const FieldDef* field = nullptr;
        if (!key.second.empty()) {
            const CollectionDef* collection = skeleton.collection(key.first);
            const TypeDef* holder = collection != nullptr ? skeleton.type(collection->typeName) : nullptr;
            field = holder != nullptr ? holder->field(key.second) : nullptr;
        }
        if (!key.second.empty() && field == nullptr) continue;
        scans.emplace(key, pointingsOf(state, key.first, field, nullptr));
    }

    for (NodeGroups& node : out) {
        const std::size_t at = node.node;
        const std::size_t count = node.groups.size();
        // 取数：按编号取的逐个编号找，找不到的记下来；按条件取的从扫好的指向里取指向这一篇的那一项。
        std::vector<std::vector<std::size_t>> found(count);
        for (std::size_t k = 0; k < count; ++k) {
            TraceGroup& group = node.groups[k];
            if (group.kind == TraceGroup::Kind::Links) {
                // 上游组列这一篇正文链到谁，按正文里的顺序，解析不到的进 missing；下游组列谁从正文链到这一篇。
                if (group.side == TraceGroup::Side::Upstream) {
                    found[k] = links.outgoing[at];
                    for (const LinkGraph::Missing& entry : links.missing[at]) {
                        group.missing.push_back(entry.target);
                        group.missingInfo.push_back({entry.target, entry.reason, std::string()});
                    }
                } else {
                    found[k] = links.incoming[at];
                }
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
                        if (hit == skeleton.byId.end() || state.docs[hit->second]->collection != state.docs[at]->collection) {
                            group.missing.push_back(wanted);
                            group.missingInfo.push_back({wanted, "notFound", std::string()});
                            continue;
                        }
                        found[k].push_back(hit->second);
                        continue;
                    }
                    const RefResolution resolved = resolveRef(skeleton, wanted, expected);
                    if (resolved.state == RefState::Valid && resolved.doc < state.docs.size()) {
                        found[k].push_back(resolved.doc);
                        continue;
                    }
                    group.missing.push_back(wanted);
                    const std::string target = resolved.doc < state.docs.size() ? state.docs[resolved.doc]->id : std::string();
                    group.missingInfo.push_back({wanted, std::string(refStateName(resolved.state)), target});
                }
            }
            for (const TraceGroup::Inbound& inbound : group.inbound) {
                const auto scan = scans.find({inbound.collection, inbound.field});
                if (scan == scans.end()) continue;
                const auto hit = scan->second.holders.find(at);
                if (hit == scan->second.holders.end()) continue;
                found[k].insert(found[k].end(), hit->second.begin(), hit->second.end());
            }
        }

        for (std::size_t k = 0; k < count; ++k) {
            const TraceGroup& group = node.groups[k];
            // 两头都读的相关：自己指向的排在前面，对面那一头里已经列过的不重复。
            if (group.ids && !group.inbound.empty()) {
                std::set<std::size_t> seen;
                std::vector<std::size_t> unique;
                for (const std::size_t index : found[k]) {
                    if (seen.insert(index).second) unique.push_back(index);
                }
                found[k] = std::move(unique);
            }
        }
        node.found = std::move(found);
    }
    return out;
}

std::vector<std::size_t> expandSet(const LibraryState& state, const Expand& expand, const LinkGraph* links) {
    std::vector<std::size_t> out;
    const LibrarySkeleton& skeleton = *state.skeleton;
    std::vector<std::size_t> targets;
    for (const DocId& id : expand.target) {
        const auto hit = skeleton.byId.find(id);
        if (hit != skeleton.byId.end()) targets.push_back(hit->second);
    }
    // 正向是从 target 走出去的，反向是指进 target 的；both 两头都要，去重留给末尾。
    const bool forward = expand.direction != Expand::Direction::Reverse;
    const bool reverse = expand.direction != Expand::Direction::Forward;
    if (expand.relation == "*") {
        // 全部邻域：和追溯同一套组头和取数，只是把各组合起来、不截断。
        for (const NodeGroups& node : traceCore(state, expand.target, expand.direction, TraceGrouping::PerRelation, *links)) {
            for (const std::vector<std::size_t>& list : node.found) out.insert(out.end(), list.begin(), list.end());
        }
    } else {
        const bool anySource = expand.relation == kLinksRelation;
        const NamedRelation relation = anySource ? NamedRelation{} : parseRelation(skeleton, expand.relation);
        if (anySource || relation.links) {
            // 正文链接：不限来源类型的（谁的正文链到 target，或 target 的正文链到谁）或限定一种来源类型的。
            for (const std::size_t at : targets) {
                if (reverse) {
                    const std::vector<std::size_t>& side = links->incoming[at];
                    out.insert(out.end(), side.begin(), side.end());
                }
                if (forward) {
                    const std::vector<std::size_t>& side = links->outgoing[at];
                    out.insert(out.end(), side.begin(), side.end());
                }
            }
        } else {
            const RelationScan scan = allPointings(state, *relation.holder, relation.field);
            if (reverse) {
                // 指进 target 的：持有方。
                for (const std::size_t at : targets) {
                    const auto hit = scan.holders.find(at);
                    if (hit != scan.holders.end()) out.insert(out.end(), hit->second.begin(), hit->second.end());
                }
            }
            if (forward) {
                // 从 target 走出去的：被指向的那一侧。边是 (持有方, 被指向方)。
                const std::unordered_set<std::size_t> wanted(targets.begin(), targets.end());
                for (const auto& [holder, target] : scan.edges) {
                    if (wanted.count(holder) != 0) out.push_back(target);
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

}  // namespace tickink
