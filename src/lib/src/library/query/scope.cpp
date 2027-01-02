#include "internal.hpp"

#include "tickink/library/query.hpp"
#include "tickink/model/error.hpp"

namespace tickink {

std::size_t ResolvedScope::docCount() const {
    std::size_t out = 0;
    for (const char flag : member) out += flag != 0 ? 1 : 0;
    return out;
}

ResolvedScope resolveScope(const LibraryState& state, const Scope& scope) {
    const LibrarySkeleton& skeleton = *state.skeleton;
    ResolvedScope out;
    const auto addType = [&](const std::string& typeName) {
        if (skeleton.type(typeName) == nullptr) {
            throwError(errors::kTypeNotFound, "type does not exist: " + typeName, {{"type", typeName}});
        }
    };
    switch (scope.kind) {
        case Scope::Kind::Collection: {
            const CollectionDef* collection = skeleton.collection(scope.name);
            if (collection == nullptr) {
                throwError(errors::kCollectionNotFound, "collection does not exist: " + scope.name,
                           {{"collection", scope.name}});
            }
            out.collections.push_back(collection);
            break;
        }
        case Scope::Kind::Type:
            addType(scope.name);
            for (const std::string& name : collectionsOfType(skeleton, scope.name)) {
                out.collections.push_back(skeleton.collection(name));
            }
            break;
        case Scope::Kind::Types: {
            // 几个类型可能各有几个集合，合成一张清单再按集合名排：一个集合只属于一个类型，各类型取到的互不重叠。
            std::set<std::string> names;
            for (const std::string& typeName : scope.names) {
                addType(typeName);
                for (const std::string& name : collectionsOfType(skeleton, typeName)) names.insert(name);
            }
            for (const std::string& name : names) out.collections.push_back(skeleton.collection(name));
            break;
        }
        case Scope::Kind::All:
            for (const auto& entry : skeleton.collections) out.collections.push_back(&entry.second);
            break;
    }
    out.member.assign(state.docs.size(), 0);
    for (const CollectionDef* collection : out.collections) {
        const auto [begin, end] = state.collectionRange(collection->name);
        for (std::size_t i = begin; i < end; ++i) out.member[i] = 1;
    }
    return out;
}

std::vector<const TypeDef*> typesIn(const LibraryState& state, const ResolvedScope& scope) {
    std::vector<const TypeDef*> out;
    for (const CollectionDef* collection : scope.collections) {
        const TypeDef* type = state.type(collection->typeName);
        if (std::find(out.begin(), out.end(), type) == out.end()) out.push_back(type);
    }
    return out;
}

}  // namespace tickink
