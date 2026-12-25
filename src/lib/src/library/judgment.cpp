#include "tickink/library/judgment.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "tickink/library/trace.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"

namespace tickink {

const FieldDef* judgmentFieldOf(const TypeDef* type) {
    const FieldDef* found = nullptr;
    if (type == nullptr) return nullptr;
    for (const FieldDef& field : type->fields) {
        if (field.type != FieldType::Judgment) continue;
        // 声明了多个时整类不下判断：接口的每一行、每一组只放得下一份结论，不按 YAML 顺序取第一个。
        if (found != nullptr) return nullptr;
        found = &field;
    }
    return found;
}

namespace {

bool isRef(const FieldDef& field) {
    return field.type == FieldType::Ref || field.type == FieldType::Refs;
}

// 一个字段在文档里的标量值；缺失、不是标量（列表、映射、空值）都不算有一个值。
std::optional<std::string> scalarFieldOf(const DocumentData& doc, std::string_view name) {
    const frontmatter::KeyBlock* block = doc.find(name);
    if (block == nullptr || !block->value.isScalar()) return std::nullopt;
    return block->value.text;
}

// 这一篇的这个枚举字段取在这些值里。没值、出了取值表都读不出一个取值，不算。
bool takesValue(const DocumentData& doc, std::string_view field, const std::vector<std::string>& values) {
    const std::optional<std::string> value = scalarFieldOf(doc, field);
    return value && std::find(values.begin(), values.end(), *value) != values.end();
}

bool resolves(const RefResolution& resolved, std::size_t size) {
    return resolved.state == RefState::Valid && resolved.doc < size;
}

JudgmentMismatch off(JudgmentProblem reason, std::string name) {
    return JudgmentMismatch{reason, std::move(name)};
}

// 引用字段指得到的那些类型，读得出来的才算。
std::vector<const TypeDef*> pointedTypes(const LibrarySkeleton& skeleton, const TypeDef& holder, const FieldDef& field) {
    std::vector<const TypeDef*> out;
    for (const std::string& name : expectedTypesOf(holder, field)) {
        const TypeDef* type = skeleton.type(name);
        if (type != nullptr) out.push_back(type);
    }
    return out;
}

// where 的字段在对面的每一个类型上都是枚举、取值都在取值表里才算对得上。
std::optional<JudgmentMismatch> whereProblem(const std::vector<const TypeDef*>& sides, std::string_view field,
                                             const std::vector<std::string>& values) {
    if (field.empty()) return std::nullopt;
    for (const TypeDef* side : sides) {
        const FieldDef* declared = side->field(field);
        if (declared == nullptr || declared->type != FieldType::Enum) return off(JudgmentProblem::Target, std::string(field));
        const auto missing = std::find_if(values.begin(), values.end(),
                                          [&](const std::string& value) { return declared->valueIndex(value) < 0; });
        if (missing != values.end()) return off(JudgmentProblem::Values, *missing);
    }
    return std::nullopt;
}

// 作用域的两头：锚点在持有方类型上是单个引用或枚举；查的那个类型上有同名的归属字段，引用配引用（可以是列表）、
// 枚举配枚举，并且两头连得上——引用的两头指向得上同一个类型，枚举的两头有相同的取值，不然范围永远是空的。
// 哪一条不对都是对不上：求值判不了，不退回全库。
std::optional<JudgmentMismatch> scopeProblem(const TypeDef* holder, const TypeDef& type, const std::string& scope) {
    const FieldDef* anchor = holder != nullptr ? holder->field(scope) : nullptr;
    const FieldDef* own = type.field(scope);
    if (anchor == nullptr || own == nullptr || (anchor->type != FieldType::Ref && anchor->type != FieldType::Enum)) {
        return off(JudgmentProblem::Scope, scope);
    }
    if (anchor->type == FieldType::Enum) {
        if (own->type != FieldType::Enum) return off(JudgmentProblem::Scope, scope);
        const bool shared = std::find_first_of(anchor->values.begin(), anchor->values.end(), own->values.begin(),
                                               own->values.end()) != anchor->values.end();
        return shared ? std::nullopt : std::optional<JudgmentMismatch>(off(JudgmentProblem::Scope, scope));
    }
    if (!isRef(*own)) return off(JudgmentProblem::Scope, scope);
    const std::vector<std::string> mine = expectedTypesOf(*holder, *anchor);
    const std::vector<std::string> theirs = expectedTypesOf(type, *own);
    const bool connected = std::find_first_of(mine.begin(), mine.end(), theirs.begin(), theirs.end()) != mine.end();
    return connected ? std::nullopt : std::optional<JudgmentMismatch>(off(JudgmentProblem::Scope, scope));
}

JudgmentFieldOption fieldOption(const FieldDef& field, std::string_view lang) {
    JudgmentFieldOption out;
    out.value = field.name;
    out.label = field.labelFor(lang);
    out.done = field.done ? *field.done : std::vector<std::string>();
    for (const std::string& value : field.values) out.values.push_back({value, field.valueLabel(value, lang)});
    return out;
}

// where 的候选：对面的每一个类型上都是枚举的字段，取值只留它们的取值表都有的那些，名字取第一个类型的。
// 两边没有一个共同的取值时，这个字段配不出一句对得上的话，不给。
std::vector<JudgmentFieldOption> whereOptions(const std::vector<const TypeDef*>& sides, std::string_view lang) {
    std::vector<JudgmentFieldOption> out;
    if (sides.empty()) return out;
    const TypeDef& first = *sides.front();
    for (const FieldDef& field : first.fields) {
        if (field.type != FieldType::Enum || field.values.empty()) continue;
        JudgmentFieldOption option = fieldOption(field, lang);
        bool shared = true;
        for (std::size_t i = 1; i < sides.size() && shared; ++i) {
            const FieldDef* theirs = sides[i]->field(field.name);
            if (theirs == nullptr || theirs->type != FieldType::Enum) {
                shared = false;
                break;
            }
            option.values.erase(
                std::remove_if(option.values.begin(), option.values.end(),
                               [&](const JudgmentOption& value) { return theirs->valueIndex(value.value) < 0; }),
                option.values.end());
            // 默认勾选的取值也得还配得上。
            option.done.erase(
                std::remove_if(option.done.begin(), option.done.end(),
                               [&](const std::string& value) { return theirs->valueIndex(value) < 0; }),
                option.done.end());
        }
        if (shared && !option.values.empty()) out.push_back(std::move(option));
    }
    return out;
}

}  // namespace

std::optional<JudgmentMismatch> judgmentProblem(const LibrarySkeleton& skeleton, const std::string& holder,
                                                const JudgmentTarget& target) {
    const TypeDef* type = skeleton.type(target.type);
    if (type == nullptr) return off(JudgmentProblem::Target, target.type);
    switch (target.shape) {
        case JudgmentShape::Field: {
            const FieldDef* field = type->field(target.field);
            if (field == nullptr || field->type != FieldType::Enum) return off(JudgmentProblem::Target, target.field);
            const auto missing = std::find_if(target.values.begin(), target.values.end(),
                                              [&](const std::string& value) { return field->valueIndex(value) < 0; });
            if (missing != target.values.end()) return off(JudgmentProblem::Values, *missing);
            break;
        }
        case JudgmentShape::Link: {
            const FieldDef* field = type->field(target.field);
            if (field == nullptr || !isRef(*field)) return off(JudgmentProblem::Target, target.field);
            if (const std::optional<JudgmentMismatch> problem =
                    whereProblem(pointedTypes(skeleton, *type, *field), target.whereField, target.values)) {
                return problem;
            }
            break;
        }
        case JudgmentShape::Incoming: {
            const TypeDef* from = skeleton.type(target.fromType);
            const FieldDef* field = from != nullptr ? from->field(target.fromField) : nullptr;
            if (from == nullptr || field == nullptr || !isRef(*field)) {
                return off(JudgmentProblem::Target, target.fromType + "." + target.fromField);
            }
            // 对面的引用得指向查的那个类型，不然一篇都指不过来。
            const std::vector<std::string> expected = expectedTypesOf(*from, *field);
            if (std::find(expected.begin(), expected.end(), type->name) == expected.end()) {
                return off(JudgmentProblem::Relation, target.fromType + "." + target.fromField);
            }
            if (const std::optional<JudgmentMismatch> problem = whereProblem({from}, target.whereField, target.values)) {
                return problem;
            }
            break;
        }
    }
    if (target.scope.empty()) return std::nullopt;
    // 写着作用域却认不出持有方的类型，和锚点字段不存在是同一种对不上。
    return scopeProblem(skeleton.type(holder), *type, target.scope);
}

std::vector<JudgmentTypeOption> judgmentOptions(const LibrarySkeleton& skeleton, std::string_view lang,
                                                const std::optional<std::string>& holder) {
    // 锚点只能在持有方的引用和枚举字段里挑，所以要知道持有方的类型，才谈得上每个类型能配哪些锚点。
    const TypeDef* owner = holder ? skeleton.type(*holder) : nullptr;
    if (holder && owner == nullptr) {
        throwError(errors::kTypeNotFound, "type does not exist: " + *holder, {{"type", *holder}});
    }
    std::vector<JudgmentTypeOption> out;
    for (const auto& entry : skeleton.types) {
        const TypeDef& type = entry.second;
        JudgmentTypeOption item;
        item.value = type.name;
        item.label = type.labelFor(lang);
        if (owner != nullptr) {
            for (const FieldDef& anchor : owner->fields) {
                if (anchor.type != FieldType::Ref && anchor.type != FieldType::Enum) continue;
                if (scopeProblem(owner, type, anchor.name)) continue;
                item.scopes.push_back({anchor.name, anchor.labelFor(lang)});
            }
        }
        for (const FieldDef& field : type.fields) {
            // 没有取值的枚举字段配不出一句话。
            if (field.type == FieldType::Enum && !field.values.empty()) item.enums.push_back(fieldOption(field, lang));
            if (!isRef(field)) continue;
            item.links.push_back({field.name, field.labelFor(lang),
                                  whereOptions(pointedTypes(skeleton, type, field), lang)});
        }
        for (const auto& other : skeleton.types) {
            for (const FieldDef& field : other.second.fields) {
                if (!isRef(field)) continue;
                const std::vector<std::string> expected = expectedTypesOf(other.second, field);
                if (std::find(expected.begin(), expected.end(), type.name) == expected.end()) continue;
                item.incoming.push_back({other.second.name + "." + field.name,
                                         other.second.labelFor(lang) + " · " + field.labelFor(lang),
                                         whereOptions({&other.second}, lang)});
            }
        }
        out.push_back(std::move(item));
    }
    return out;
}

JudgmentEvaluator::JudgmentEvaluator(const LibraryState& state) : state_(state) {}

// 空集：all 判不了、any 不满足（说了“至少一篇”却一篇都没有）；写了 if 的都算满足。
JudgmentResult JudgmentEvaluator::conclude(const JudgmentTarget& target, const Counts& counts) {
    if (counts.total == 0) {
        if (target.ifAny) return JudgmentResult{true, 0, 0, std::nullopt};
        const std::optional<bool> met = target.quantifier == Quantifier::Any ? std::optional<bool>(false) : std::nullopt;
        return JudgmentResult{met, 0, 0, std::nullopt};
    }
    const bool met = target.quantifier == Quantifier::All ? counts.hit == counts.total : counts.hit > 0;
    return JudgmentResult{met, counts.total, counts.hit, std::nullopt};
}

std::optional<JudgmentResult> JudgmentEvaluator::evaluate(const DocumentData& doc) {
    const FieldDef* field = judgmentFieldOf(state_.skeleton->type(doc.typeName));
    if (field == nullptr) return std::nullopt;
    const frontmatter::KeyBlock* block = doc.find(field->name);
    // 没写值、写成了列表或映射、切不出一句话，都是判不了：候选一篇都没有。
    if (block == nullptr || !block->value.isScalar()) return JudgmentResult{};
    const std::optional<JudgmentTarget> target = parseJudgmentTarget(block->value.text);
    if (!target) return JudgmentResult{};

    const Plan& plan = planFor(doc.typeName, block->value.text, *target);
    if (plan.problem) return JudgmentResult{std::nullopt, 0, 0, plan.problem->reason};
    // 作用域随锚点变：同一句话挂在两个范围下的准则，结果不同，各取各的桶。锚点解析不出来也是判不了。
    const std::optional<std::string> anchor = target->scope.empty() ? std::optional<std::string>(std::string())
                                                                     : anchorOf(doc, *target);
    if (!anchor) return JudgmentResult{};
    static const Counts kNone;
    const auto bucket = plan.buckets.find(*anchor);
    return conclude(*target, bucket != plan.buckets.end() ? bucket->second : kNone);
}

const JudgmentEvaluator::Plan& JudgmentEvaluator::planFor(const std::string& holder, const std::string& text,
                                                          const JudgmentTarget& target) {
    const auto key = std::make_pair(holder, text);
    if (const auto found = plans_.find(key); found != plans_.end()) return found->second;
    Plan plan;
    // 句子对不对得上跟着持有方的类型走：锚点字段在它上面，所以缓存键带上持有方类型。
    plan.problem = judgmentProblem(*state_.skeleton, holder, target);
    if (!plan.problem) scan(target, plan);
    return plans_.emplace(key, std::move(plan)).first->second;
}

void JudgmentEvaluator::scan(const JudgmentTarget& target, Plan& plan) {
    const LibrarySkeleton& skeleton = *state_.skeleton;
    const TypeDef& type = *skeleton.type(target.type);
    // 归属字段是引用时按解析到的文档分桶，是枚举时按取值。
    const FieldDef* scope = target.scope.empty() ? nullptr : type.field(target.scope);
    const bool byDoc = scope != nullptr && isRef(*scope);
    const std::vector<std::string> scopeExpected = byDoc ? expectedTypesOf(type, *scope) : std::vector<std::string>();
    // has <字段>：这一篇的引用字段和它的期望类型。has <类型>.<字段>：谁指向谁，整条关系只扫一遍，各句共用。
    const FieldDef* link = target.shape == JudgmentShape::Link ? type.field(target.field) : nullptr;
    const std::vector<std::string> linkExpected = link != nullptr ? expectedTypesOf(type, *link) : std::vector<std::string>();
    const RelationScan* incoming =
        target.shape == JudgmentShape::Incoming ? &scanOf(target.fromType, target.fromField) : nullptr;

    for (const std::string& name : collectionsOfType(skeleton, type.name)) {
        const auto [begin, end] = state_.collectionRange(name);
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& candidate = *state_.docs[i];
            // 作废的文档不参与判断：不需要满足，也不进分母。
            if (isDropped(&type, candidate)) continue;
            // 这一篇落在哪些范围里。归属是列表时落在几个范围里就各算一次；归属是断链的文档哪个范围都不属于：
            // 它是那一篇自己的问题，由它自己的引用警告去报，这里不替它猜归属。
            std::vector<std::string> keys;
            if (scope == nullptr) {
                keys.emplace_back();
            } else if (!byDoc) {
                if (const std::optional<std::string> value = scalarFieldOf(candidate, target.scope)) keys.push_back(*value);
            } else {
                for (const std::string& id : idsOf(candidate.find(target.scope))) {
                    const RefResolution resolved = resolveRef(skeleton, id, scopeExpected);
                    if (resolves(resolved, state_.docs.size())) keys.push_back(state_.docs[resolved.doc]->id);
                }
            }
            if (keys.empty()) continue;
            bool hit = false;
            switch (target.shape) {
                case JudgmentShape::Field: hit = takesValue(candidate, target.field, target.values); break;
                case JudgmentShape::Link: {
                    // 有效链接：解析得到，对面不作废。断链、撞号、类型不符都不算。
                    for (const std::string& id : idsOf(candidate.find(link->name))) {
                        const RefResolution resolved = resolveRef(skeleton, id, linkExpected);
                        if (!resolves(resolved, state_.docs.size())) continue;
                        const DocumentData& other = *state_.docs[resolved.doc];
                        if (isDropped(skeleton.type(other.typeName), other)) continue;
                        if (target.whereField.empty() || takesValue(other, target.whereField, target.values)) {
                            hit = true;
                            break;
                        }
                    }
                    break;
                }
                case JudgmentShape::Incoming: {
                    const auto found = incoming->holders.find(i);
                    if (found == incoming->holders.end()) break;
                    const TypeDef& from = *skeleton.type(target.fromType);
                    for (const std::size_t h : found->second) {
                        const DocumentData& other = *state_.docs[h];
                        if (isDropped(&from, other)) continue;
                        if (target.whereField.empty() || takesValue(other, target.whereField, target.values)) {
                            hit = true;
                            break;
                        }
                    }
                    break;
                }
            }
            for (const std::string& key : keys) {
                Counts& into = plan.buckets[key];
                ++into.total;
                into.hit += hit ? 1 : 0;
            }
        }
    }
}

const RelationScan& JudgmentEvaluator::scanOf(const std::string& type, const std::string& field) {
    const auto key = std::make_pair(type, field);
    if (const auto found = scans_.find(key); found != scans_.end()) return found->second;
    const TypeDef& from = *state_.skeleton->type(type);
    return scans_.emplace(key, allPointings(state_, from, from.field(field))).first->second;
}

std::optional<std::string> JudgmentEvaluator::anchorOf(const DocumentData& holder, const JudgmentTarget& target) const {
    const TypeDef& holderType = *state_.skeleton->type(holder.typeName);
    const FieldDef& field = *holderType.field(target.scope);
    if (field.type == FieldType::Enum) return scalarFieldOf(holder, target.scope);
    const std::vector<std::string> ids = idsOf(holder.find(target.scope));
    if (ids.size() != 1) return std::nullopt;
    const RefResolution resolved = resolveRef(*state_.skeleton, ids.front(), expectedTypesOf(holderType, field));
    // 锚点要解析得出来才算有作用域。没有值、引用写的不是一个编号、解析不到有效的文档，都是判不了：
    // 解析不到的原因这一篇自己另有引用的警告，这里不重复报，只是不说成满足。
    if (!resolves(resolved, state_.docs.size())) return std::nullopt;
    return state_.docs[resolved.doc]->id;
}

JudgmentOutcome outcomeOf(const std::optional<JudgmentResult>& result) {
    if (!result || !result->met) return JudgmentOutcome::Unjudged;
    return *result->met ? JudgmentOutcome::Met : JudgmentOutcome::Unmet;
}

std::vector<DocId> unmetOf(const LibraryState& state, const TypeDef& type) {
    std::vector<DocId> out;
    JudgmentEvaluator verdicts(state);
    for (const std::string& name : collectionsOfType(*state.skeleton, type.name)) {
        const auto [begin, end] = state.collectionRange(name);
        for (std::size_t i = begin; i < end; ++i) {
            const DocumentData& doc = *state.docs[i];
            // 作废的准则留档，不再说它满不满足。
            if (isDropped(&type, doc)) continue;
            if (outcomeOf(verdicts.evaluate(doc)) == JudgmentOutcome::Unmet) out.push_back(doc.id);
        }
    }
    return out;
}

ReachedResult reachedOf(const LibraryState& state, JudgmentEvaluator& verdicts, const TypeDef& holder,
                        const std::vector<std::size_t>& holders) {
    ReachedResult out;
    for (const std::size_t h : holders) {
        const DocumentData& doc = *state.docs[h];
        // 作废的准则留档，不替被指着的那一篇说话。
        if (isDropped(&holder, doc)) continue;
        ++out.total;
        switch (outcomeOf(verdicts.evaluate(doc))) {
            case JudgmentOutcome::Met: ++out.met; break;
            case JudgmentOutcome::Unjudged: ++out.unjudged; break;
            case JudgmentOutcome::Unmet: break;
        }
    }
    // 至少有一条准则，而且都满足，才算到了：判不了的和一条都没有的都算没到，不说成到了。
    out.reached = out.total > 0 && out.met == out.total;
    return out;
}

ReachedEvaluator::ReachedEvaluator(const LibraryState& state) : state_(state), verdicts_(state) {
    const LibrarySkeleton& skeleton = *state_.skeleton;
    for (const auto& entry : skeleton.types) {
        const TypeDef& holder = entry.second;
        // 没有 judgment 字段的类型，它指过来不算准则：任务指着里程碑，不替里程碑判到了没到。
        if (judgmentFieldOf(&holder) == nullptr) continue;
        for (const FieldDef& field : holder.fields) {
            if (!isRef(field)) continue;
            for (const std::string& target : expectedTypesOf(holder, field)) {
                relations_[target].emplace_back(holder.name, field.name);
            }
        }
    }
}

const RelationScan& ReachedEvaluator::scanOf(const std::string& type, const std::string& field) {
    const auto key = std::make_pair(type, field);
    if (const auto found = scans_.find(key); found != scans_.end()) return found->second;
    const TypeDef& holder = *state_.skeleton->type(type);
    return scans_.emplace(key, allPointings(state_, holder, holder.field(field))).first->second;
}

std::optional<ReachedResult> ReachedEvaluator::evaluate(const DocumentData& doc) {
    const TypeDef* type = state_.skeleton->type(doc.typeName);
    // 作废的目标不下判断，和别的判断一样。
    if (type == nullptr || isDropped(type, doc)) return std::nullopt;
    const auto relations = relations_.find(doc.typeName);
    // 没有哪种准则指着这个类型：不下判断，也不扫。
    if (relations == relations_.end()) return std::nullopt;
    const auto at = state_.skeleton->byId.find(doc.id);
    if (at == state_.skeleton->byId.end()) return std::nullopt;
    // 几种准则同时指着这一篇时合起来算：每一条都得满足。
    ReachedResult out;
    for (const auto& [holderName, fieldName] : relations->second) {
        const RelationScan& scan = scanOf(holderName, fieldName);
        const auto found = scan.holders.find(at->second);
        if (found == scan.holders.end()) continue;
        const ReachedResult part = reachedOf(state_, verdicts_, *state_.skeleton->type(holderName), found->second);
        out.total += part.total;
        out.met += part.met;
        out.unjudged += part.unjudged;
    }
    out.reached = out.total > 0 && out.met == out.total;
    return out;
}

}  // namespace tickink
