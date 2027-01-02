#include "internal.hpp"

#include <algorithm>

#include "tickink/model/error.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink {

namespace {

void validateCondition(const Condition& condition, const Column& column) {
    bool ok = true;
    switch (condition.op) {
        case Condition::Op::Unset: ok = true; break;
        case Condition::Op::Other: ok = isEnum(column); break;
        // strings 既是列表又认 in：筛选片上多选时，命中其中任意一个就算。
        case Condition::Op::In: ok = (!isList(column) || isStrings(column)) && !condition.values.empty(); break;
        case Condition::Op::Contains: ok = isList(column) && !condition.values.empty(); break;
        case Condition::Op::Under: ok = column.kind == Column::Kind::Folder && !condition.values.empty(); break;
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
        throwError(errors::kBadRequest, "condition does not fit field '" + condition.field + "'", {{"field", condition.field}});
    }
}

// 条件里的值规范成身份键：位数不同的补零写法是同一个编号。不是编号写法的值不进这张表，照原文比。
std::vector<std::string> idKeysOf(const Condition& condition) {
    std::vector<std::string> out;
    out.reserve(condition.values.size());
    for (const std::string& value : condition.values) {
        if (const std::optional<DocNumber> number = parseDocNumber(value)) out.push_back(numberKey(*number));
    }
    return out;
}

// 枚举的取值表一不一样：跨类型排枚举列时，下标当数比，取值表不同就没有可比的下标。
bool sameValues(const FieldDef& a, const FieldDef& b) {
    return a.values == b.values;
}

}  // namespace

bool containsValue(const std::vector<std::string>& list, std::string_view value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

bool containsAll(const std::vector<std::string>& list, const std::vector<std::string>& wanted) {
    for (const std::string& item : wanted) {
        if (!containsValue(list, item)) return false;
    }
    return true;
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

// 一个列名：系统列 id、folder、tags 之外，必须是类型里声明的字段。
Column columnOf(std::string_view name, const TypeDef& type) {
    if (name == "id") return {Column::Kind::Id, nullptr};
    if (name == "folder") return {Column::Kind::Folder, nullptr};
    if (name == "tags") return {Column::Kind::Tags, nullptr};
    if (const FieldDef* field = type.field(name)) return {Column::Kind::Field, field};
    throwError(errors::kBadRequest, "unknown field '" + std::string(name) + "'", {{"field", std::string(name)}});
}

std::vector<CompiledType> compileForScope(const Query& query, const std::vector<const TypeDef*>& types) {
    static const TypeDef kNoType;
    // 一个类型都没有的范围（类型存在但还没有集合）也要过一遍校验：按“没有任何字段”的类型编，字段条件一律报未知。
    std::vector<const TypeDef*> compile = types.empty() ? std::vector<const TypeDef*>{nullptr} : types;

    std::vector<CompiledType> out;
    out.reserve(compile.size());
    for (const TypeDef* type : compile) {
        CompiledType compiled;
        compiled.type = type;
        compiled.conditions.reserve(query.conditions.size());
        for (const Condition& condition : query.conditions) {
            CompiledCondition entry;
            entry.condition = &condition;
            const FieldDef* field = type != nullptr ? type->field(condition.field) : nullptr;
            if (condition.field == "id") {
                entry.column = Column{Column::Kind::Id, nullptr};
            } else if (condition.field == "folder") {
                entry.column = Column{Column::Kind::Folder, nullptr};
            } else if (condition.field == "tags") {
                entry.column = Column{Column::Kind::Tags, nullptr};
            } else if (field != nullptr) {
                entry.column = Column{Column::Kind::Field, field};
            }
            // 类型里没有这个字段：column 留空，这个类型的文档一篇也不命中这条条件。
            if (entry.column) {
                validateCondition(condition, *entry.column);
                const bool byIdentity = condition.op == Condition::Op::In &&
                                        (entry.column->kind == Column::Kind::Id ||
                                         (entry.column->kind == Column::Kind::Field && entry.column->field->type == FieldType::Ref));
                if (byIdentity) entry.idKeys = idKeysOf(condition);
                if (condition.op == Condition::Op::Range && entry.column->kind == Column::Kind::Field &&
                    entry.column->field->type == FieldType::Number) {
                    entry.from = condition.from.empty() ? std::optional<Number>() : std::optional<Number>(parseNumber(condition.from));
                    entry.to = condition.to.empty() ? std::optional<Number>() : std::optional<Number>(parseNumber(condition.to));
                }
            }
            compiled.conditions.push_back(std::move(entry));
        }
        out.push_back(std::move(compiled));
    }

    // 一条条件在范围里的每个类型都找不到字段，才是写错了字段名。
    for (std::size_t k = 0; k < query.conditions.size(); ++k) {
        bool known = false;
        for (const CompiledType& compiled : out) {
            if (compiled.conditions[k].column) {
                known = true;
                break;
            }
        }
        if (!known) {
            throwError(errors::kBadRequest, "unknown field '" + query.conditions[k].field + "'",
                       {{"field", query.conditions[k].field}});
        }
    }

    // 排序列在每个还有文档可能命中的类型里都得有，而且得是同一种字段；枚举的取值表也要一样，否则下标没有可比性。
    // 条件已经把范围收窄到声明了它的类型：过不了条件的类型一篇也不会出来，不必在它里面找排序列。
    // 校验过的列给每一个类型都放一份：比较时各类型的列是同一份定义，取首类型的那一份也不会是空的。
    for (std::size_t k = 0; k < query.sort.size(); ++k) {
        std::optional<FieldType> kind;
        const FieldDef* firstEnum = nullptr;
        std::optional<Column> validated;
        for (const CompiledType& compiled : out) {
            if (!isActive(compiled)) continue;
            const TypeDef& fields = compiled.type != nullptr ? *compiled.type : kNoType;
            const Column column = columnOf(query.sort[k].field, fields);
            if (!isSortable(column)) {
                throwError(errors::kBadRequest, "cannot sort by '" + query.sort[k].field + "'",
                           {{"field", query.sort[k].field}});
            }
            if (column.kind == Column::Kind::Field) {
                if (kind && *kind != column.field->type) {
                    throwError(errors::kBadRequest, "cannot sort by '" + query.sort[k].field +
                                                         "': the field is not the same kind in every type",
                               {{"field", query.sort[k].field}});
                }
                kind = column.field->type;
                if (column.field->type == FieldType::Enum) {
                    if (firstEnum && !sameValues(*firstEnum, *column.field)) {
                        throwError(errors::kBadRequest, "cannot sort by '" + query.sort[k].field +
                                                         "': the enum values differ between types",
                                   {{"field", query.sort[k].field}});
                    }
                    firstEnum = column.field;
                }
            }
            if (!validated) validated = column;
        }
        // 一个类型都过不了条件时结果是空的，排序列不必校验；每个类型的列清单还是一样长。
        for (CompiledType& compiled : out) {
            if (validated) compiled.sortColumns.push_back(*validated);
        }
    }
    return out;
}

bool isActive(const CompiledType& compiled) {
    for (const CompiledCondition& condition : compiled.conditions) {
        if (!condition.column) return false;
    }
    return true;
}

bool conditionHolds(const DocumentData& doc, const CompiledCondition& compiled) {
    // 这个类型没有这个字段：条件把范围收窄到声明了它的类型。
    if (!compiled.column) return false;
    const Column& column = *compiled.column;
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
            case Condition::Op::Range:
            case Condition::Op::Under: return false;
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
            case Condition::Op::Under:
                // 在它底下：就是这个文件夹，或者在它的子文件夹里。以它开头还不够，T-0001 不是一个叫 T-00010 的文件夹的上级。
                for (const std::string& prefix : condition.values) {
                    if (doc.folder == prefix || (doc.folder.size() > prefix.size() && doc.folder.starts_with(prefix) &&
                                                 doc.folder[prefix.size()] == '/')) {
                        return true;
                    }
                }
                return false;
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
        // 写成了列表或映射的值也不是取值表里的一个，一并算进来；只对枚举字段成立，compileForScope 已经把关。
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
        case Condition::Op::In:
            if (containsValue(condition.values, text)) return true;
            // 单个引用按编号筛（追溯里“在表格中查看”带着引用值）：和追溯的解析一个规矩，按身份键比。
            if (column.field->type == FieldType::Ref) {
                const std::optional<DocNumber> number = parseDocNumber(text);
                return number && containsValue(compiled.idKeys, numberKey(*number));
            }
            return false;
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
        case Condition::Op::Other:
        case Condition::Op::Under: return false;
    }
    return false;
}

// 编号集带了值就先换成集合：区间里每篇查一次，别在 matches 里线性找。空集照常过滤，一篇都不命中。
std::unordered_set<std::string> idSetOf(const Query& query) {
    std::unordered_set<std::string> idSet;
    if (query.ids.has_value()) idSet.insert(query.ids->begin(), query.ids->end());
    return idSet;
}

bool globallyMatches(const DocumentData& doc, const Query& query, const std::unordered_set<std::string>* idFilter,
                     const SemiJoin* semiJoin) {
    if (!query.keyword.empty() && !asciiContainsIgnoreCase(doc.title, query.keyword) &&
        !asciiContainsIgnoreCase(doc.id, query.keyword)) {
        return false;
    }
    if (!query.folder.empty() && doc.folder != query.folder) return false;
    // 有问题就命中：错误和警告都算，和设置页问题汇总列出全部问题的口径一致。
    if (query.hasIssues && doc.issues.empty()) return false;
    if (idFilter != nullptr && idFilter->find(doc.id) == idFilter->end()) return false;
    if (semiJoin != nullptr && semiJoin->find(doc.id) == semiJoin->end()) return false;
    return true;
}

bool matches(const DocumentData& doc, const CompiledType& compiled, const Query& query,
             const std::unordered_set<std::string>* idFilter, const SemiJoin* semiJoin, std::string_view skip) {
    if (!globallyMatches(doc, query, idFilter, semiJoin)) return false;
    if (skip != "tags" && !containsAll(doc.tags, query.tags)) return false;
    for (const CompiledCondition& condition : compiled.conditions) {
        if (condition.condition->field == skip) continue;
        if (!conditionHolds(doc, condition)) return false;
    }
    return true;
}

void validatePaging(const Query& query, int minPageSize) {
    if (query.page < 1) throwError(errors::kBadRequest, "page must start at 1", {{"param", "page"}});
    if (query.pageSize && (*query.pageSize < minPageSize || *query.pageSize > kMaxPageSize)) {
        throwError(errors::kBadRequest, "pageSize must be between " + std::to_string(minPageSize) + " and " +
                                            std::to_string(kMaxPageSize),
                   {{"param", "pageSize"}});
    }
}

int pageSizeOf(const Query& query) { return query.pageSize.value_or(50); }

}  // namespace tickink
