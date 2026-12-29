#include "tickink/library/trace.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tickink/library/links.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

namespace {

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

// 一个字段取值里的编号：单个值算一个，列表逐个算；空白的和重复的去掉，顺序照文件里的。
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

// 一条关系在一个集合里的指向，扫一遍得到。单篇的追溯、一批节点的追溯和整条关系都读它：谁指向谁、
// 谁指向了找不到的编号只有这一份。
struct Pointing {
    // 被指向的文档在快照里的下标 → 指向它的文档的下标，按集合、编号排。文件夹里的层级里被指的是上级。
    std::map<std::size_t, std::vector<std::size_t>> holders;
    std::vector<RelationTrace::Missing> missing;
};

// field 是关系所在的字段，为空是文件夹里的层级。collection 是持有方所在的集合：一条关系在它的每个集合里各算各的。
Pointing pointingsOf(const LibraryState& state, const std::string& collection, const FieldDef* field) {
    Pointing out;
    const auto [begin, end] = state.collectionRange(collection);
    const CollectionDef* def = state.collection(collection);
    // 同一个集合里的文档都是同一个类型：期望类型只查一次。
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
        for (const std::string& wanted : idsOf(doc.find(field->name))) {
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
        out.missing.insert(out.missing.end(), pointing.missing.begin(), pointing.missing.end());
    }
    return out;
}

namespace {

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
            if (field.symmetric) {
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
            if (field.symmetric) {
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

}  // namespace

// 读一个字段的标量取值，没有或者不是标量时为空。
std::string scalarValueOf(const DocumentData& doc, const FieldDef* field) {
    if (field == nullptr) return {};
    if (const frontmatter::KeyBlock* block = doc.find(field->name); block != nullptr && block->value.isScalar()) {
        return block->value.text;
    }
    return {};
}

TraceRow rowOf(const DocumentData& doc, const FieldDef* byField, const Reach& reach) {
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
    if (byField != nullptr) row.value = scalarValueOf(doc, byField);
    // 这一篇自己还有没有组可展开：有引用字段、有谁指向它的类型、带编号（有子项那一组），或者正文里有链接。
    // 后一样只读它自己的字段，不必为了知道能不能展开先扫一遍全库的正文链接。
    row.expandable = !doc.number.empty() || !doc.bodyLinks.empty() || reach.withRefs.count(doc.typeName) != 0 ||
                     reach.pointed.count(doc.typeName) != 0;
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

    const Reach reach = reachOf(skeleton);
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
            // 正文链接只是提及和跳转：列的文档涉及哪些类型只作参考，去重后给界面标一下。
            if (group.kind == TraceGroup::Kind::Links) {
                for (const DocumentData* doc : found[k]) {
                    if (std::find(group.targetTypes.begin(), group.targetTypes.end(), doc->typeName) ==
                        group.targetTypes.end()) {
                        group.targetTypes.push_back(doc->typeName);
                    }
                }
            }
            group.total = found[k].size();
            // 只要组头的不带行。
            const std::size_t shown =
                request.pageSize > 0 ? (std::min)(found[k].size(), static_cast<std::size_t>(request.pageSize)) : 0;
            group.items.reserve(shown);
            for (std::size_t i = 0; i < shown; ++i) {
                group.items.push_back(rowOf(*found[k][i], nullptr, reach));
            }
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
                                     const std::optional<std::string>& by, bool missingOnly) const {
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

    // 正文链接：这个类型的文档正文里链到谁，目标不限类型和集合，按被链接的文档分组；解析不到的按写它的文档记。
    // 它只是提及和跳转，不参与任何判断。图是全库一份（按快照缓存的），这里只看来源是这个类型的那些边。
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

    // 被指向的文档 → 持有方，连同指向了找不到的编号的：一条关系在持有方的每个集合里各扫一遍。
    const RelationScan all = allPointings(state, *type, field);
    out.missing = all.missing;
    // 只要断链的（设置页查正文和引用里打不开的）：分布不算，这里扫出的 holders 直接丢掉。
    if (missingOnly) return out;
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
    return out;
}

std::vector<TraceRow> TraceService::traceRows(const std::vector<DocId>& ids, const std::optional<std::string>& by) const {
    const LibraryState& state = *state_;
    const LibrarySkeleton& skeleton = *state.skeleton;
    const Reach reach = reachOf(skeleton);
    std::vector<TraceRow> out;
    out.reserve(ids.size());
    for (const DocId& id : ids) {
        // 找不到的编号不在结果里：编号多半来自先前取的整条关系，那一篇可能已经删了，界面画成找不到。
        const auto hit = skeleton.byId.find(id);
        if (hit == skeleton.byId.end()) continue;
        const DocumentData& doc = *state.docs[hit->second];
        // 调用方显式指定 by 时，把那个枚举字段的取值另放在 value 里；没指定就不带。行可以跨类型，同一个字段名
        // 不会每个类型都有，所以不校验它：文档的类型没有这个枚举字段时那一行没有状态。
        const TypeDef* type = skeleton.type(doc.typeName);
        const FieldDef* wanted = by ? (type != nullptr ? type->field(*by) : nullptr) : nullptr;
        const FieldDef* byField = wanted != nullptr && wanted->type == FieldType::Enum ? wanted : nullptr;
        out.push_back(rowOf(doc, byField, reach));
    }
    return out;
}

}  // namespace tickink
