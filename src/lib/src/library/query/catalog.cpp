#include "internal.hpp"

#include "tickink/library/query.hpp"
#include "tickink/model/error.hpp"

namespace tickink {

namespace {

// 一个可找的集合都没有时退回这一篇自己所在的集合。
std::vector<std::string> orOwnCollection(std::vector<std::string> names, const std::string& own) {
    if (names.empty()) names.push_back(own);
    return names;
}

}  // namespace

bool isRef(const FieldDef& field) {
    return field.type == FieldType::Ref || field.type == FieldType::Refs;
}

std::vector<std::string> targetsOf(const FieldDef& field, const TypeDef& holder) {
    return expectedTypesOf(holder, field);
}

std::optional<std::string> soleTarget(const FieldDef& field, const TypeDef& holder) {
    const std::vector<std::string> targets = targetsOf(field, holder);
    return targets.size() == 1 ? std::optional<std::string>(targets.front()) : std::nullopt;
}

bool pointsAt(const TypeDef& holder, const FieldDef& field, const std::string& docType) {
    const std::vector<std::string> targets = targetsOf(field, holder);
    return std::find(targets.begin(), targets.end(), docType) != targets.end();
}

// 按条件取时到哪些集合里找持有方：持有方类型的全部集合，不管它自己写没写 of、也不管这一篇在哪个集合。
std::vector<std::string> holderCollections(const FieldDef& /*field*/, const TypeDef& holder,
                                            const LibrarySkeleton& skeleton, const std::string& own) {
    return orOwnCollection(collectionsOfType(skeleton, holder.name), own);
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

std::optional<std::string> parentOf(const DocumentData& doc, const CollectionDef& collection) {
    if (doc.folder.empty()) return std::nullopt;
    const std::size_t slash = doc.folder.rfind('/');
    const std::string name = doc.folder.substr(slash == std::string::npos ? 0 : slash + 1);
    const std::optional<DocNumber> number = parseDocNumber(name);
    // 序号够集合要求的位数才算本集合的编号，位数不够的只是碰巧像编号的分组文件夹。
    if (!number || !collection.ownsPrefix(number->prefix) ||
        number->digits.size() < static_cast<std::size_t>(collection.idWidth)) {
        return std::nullopt;
    }
    return name;
}

NamedRelation parseRelation(const LibrarySkeleton& skeleton, const std::string& relation) {
    NamedRelation out;
    const std::size_t dot = relation.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == relation.size()) {
        throwError(errors::kBadRequest, "a relation is written as <type>.<field>, <type>.@children or <type>.@links",
                   {{"relation", relation}});
    }
    const std::string typeName = relation.substr(0, dot);
    const std::string fieldName = relation.substr(dot + 1);
    out.holder = skeleton.type(typeName);
    if (out.holder == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
    }
    out.children = fieldName == kChildrenRelation;
    out.links = fieldName == kLinksRelation;
    if (!out.children && !out.links) {
        out.field = out.holder->field(fieldName);
        if (out.field == nullptr || !isRef(*out.field)) {
            throwError(errors::kBadRequest, "'" + fieldName + "' is not a reference field of type '" + typeName + "'",
                       {{"type", typeName}, {"field", fieldName}});
        }
    }
    return out;
}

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

}  // namespace tickink
