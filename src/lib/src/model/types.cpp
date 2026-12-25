#include "tickink/model/types.hpp"

#include "tickink/model/scalar.hpp"

namespace tickink {

std::string_view fieldName(FieldType type) {
    switch (type) {
        case FieldType::String: return "string";
        case FieldType::Strings: return "strings";
        case FieldType::Number: return "number";
        case FieldType::Boolean: return "boolean";
        case FieldType::Date: return "date";
        case FieldType::Datetime: return "datetime";
        case FieldType::Enum: return "enum";
        case FieldType::Ref: return "ref";
        case FieldType::Refs: return "refs";
        case FieldType::Judgment: return "judgment";
    }
    return "string";
}

std::optional<FieldType> parseFieldType(std::string_view name) {
    // condition 是旧写法，只在读类型文件时兼容；对外一律输出 judgment。
    if (name == "condition") return FieldType::Judgment;
    static const FieldType types[] = {FieldType::String,  FieldType::Strings, FieldType::Number,
                                      FieldType::Boolean, FieldType::Date,    FieldType::Datetime,
                                      FieldType::Enum,    FieldType::Ref,     FieldType::Refs,
                                      FieldType::Judgment};
    for (const FieldType type : types) {
        if (fieldName(type) == name) return type;
    }
    return std::nullopt;
}

std::string_view traceName(Trace trace) {
    switch (trace) {
        case Trace::Derive: return "derive";
        case Trace::Depends: return "depends";
        case Trace::Related: return "related";
        case Trace::Affects: return "affects";
    }
    return "derive";
}

std::optional<Trace> parseTrace(std::string_view name) {
    static const Trace kinds[] = {Trace::Derive, Trace::Depends, Trace::Related, Trace::Affects};
    for (const Trace trace : kinds) {
        if (traceName(trace) == name) return trace;
    }
    return std::nullopt;
}

std::string_view roleName(Role role) {
    switch (role) {
        case Role::None: return "";
        case Role::Lifecycle: return "lifecycle";
        case Role::Verdict: return "verdict";
    }
    return "";
}

std::optional<Role> parseRole(std::string_view name) {
    if (name == "lifecycle") return Role::Lifecycle;
    if (name == "verdict") return Role::Verdict;
    return std::nullopt;
}

std::string_view judgmentName(Judgment kind) {
    switch (kind) {
        case Judgment::Undone: return "undone";
        case Judgment::Unpassed: return "unpassed";
        case Judgment::Uncovered: return "uncovered";
        case Judgment::Unset: return "unset";
        case Judgment::Unreferenced: return "unreferenced";
        case Judgment::Overlap: return "overlap";
        case Judgment::Cycle: return "cycle";
    }
    return "undone";
}

std::optional<Judgment> parseJudgment(std::string_view name) {
    static const Judgment kinds[] = {Judgment::Undone, Judgment::Unpassed, Judgment::Uncovered, Judgment::Unset,
                                     Judgment::Unreferenced, Judgment::Overlap, Judgment::Cycle};
    for (const Judgment kind : kinds) {
        if (judgmentName(kind) == name) return kind;
    }
    return std::nullopt;
}

std::string_view judgmentProblemName(JudgmentProblem problem) {
    switch (problem) {
        case JudgmentProblem::Type: return "type";
        case JudgmentProblem::Field: return "field";
        case JudgmentProblem::Done: return "done";
        case JudgmentProblem::Verdict: return "verdict";
        case JudgmentProblem::Dropped: return "dropped";
        case JudgmentProblem::Derive: return "derive";
        case JudgmentProblem::Evidence: return "evidence";
        case JudgmentProblem::Depends: return "depends";
        case JudgmentProblem::SelfType: return "selfType";
        case JudgmentProblem::Independent: return "independent";
        case JudgmentProblem::ScopeAnchor: return "scopeAnchor";
        case JudgmentProblem::ScopeField: return "scopeField";
    }
    return "type";
}

JudgmentShape judgmentShape(Judgment kind) {
    return kind == Judgment::Undone || kind == Judgment::Unpassed ? JudgmentShape::Type : JudgmentShape::Relation;
}

std::optional<JudgmentTarget> parseJudgmentTarget(std::string_view text) {
    // 只认第一个空格，后面整段都是对象：所以两个连续的空格、用制表符分开，切出来的对象都不是标识符，自然不合法。
    const std::size_t space = text.find(' ');
    if (space == std::string_view::npos || space == 0 || space + 1 == text.size()) return std::nullopt;
    const std::optional<Judgment> kind = parseJudgment(text.substr(0, space));
    if (!kind) return std::nullopt;
    std::string_view object = text.substr(space + 1);

    // 对象后面可以再跟一段“ in <锚点>”。只认前后各带一个空格的小写 in，所以多一个空格、换个大小写都切在对象里，
    // 过不了标识符那一关。锚点必须恰好是一个字段名：出现两次、后面空着、带着点，都不合法。
    std::string_view scope;
    if (const std::size_t at = object.find(" in "); at != std::string_view::npos) {
        scope = object.substr(at + 4);
        object = object.substr(0, at);
        if (scope.find(" in ") != std::string_view::npos || !isIdentifier(scope)) return std::nullopt;
    }

    JudgmentTarget target;
    target.kind = *kind;
    // 作用域先落进结果：下面按对象的形状分支，每种判断都要带着它，漏了就是悄悄退回全库。
    target.scope = std::string(scope);
    if (*kind == Judgment::Undone || *kind == Judgment::Unpassed) {
        if (!isIdentifier(object)) return std::nullopt;
        target.type = std::string(object);
        return target;
    }
    const std::size_t dot = object.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == object.size()) return std::nullopt;
    const std::string_view type = object.substr(0, dot);
    const std::string_view field = object.substr(dot + 1);
    // 第二个点留在 field 里，过不了标识符这一关：a.b.c 就是在这里被挡下的。
    if (!isIdentifier(type) || !isIdentifier(field)) return std::nullopt;
    target.type = std::string(type);
    target.field = std::string(field);
    return target;
}

std::string FieldDef::labelFor(std::string_view lang) const {
    if (label) {
        if (auto text = label->resolve(lang)) return *text;
    }
    return name;
}

int FieldDef::valueIndex(std::string_view value) const {
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (values[i] == value) return static_cast<int>(i);
    }
    return -1;
}

std::string FieldDef::valueLabel(std::string_view value, std::string_view lang) const {
    for (const auto& entry : labels) {
        if (entry.first == value) {
            if (auto text = entry.second.resolve(lang)) return *text;
            break;
        }
    }
    return std::string(value);
}

bool TypeDef::valid() const {
    for (const Issue& issue : issues) {
        if (issue.isError()) return false;
    }
    return true;
}

const FieldDef* TypeDef::field(std::string_view fieldName) const {
    for (const FieldDef& def : fields) {
        if (def.name == fieldName) return &def;
    }
    return nullptr;
}

const FieldDef* TypeDef::lifecycleField() const {
    for (const FieldDef& def : fields) {
        if (def.role == Role::Lifecycle) return &def;
    }
    return nullptr;
}

const FieldDef* TypeDef::verdictField() const {
    for (const FieldDef& def : fields) {
        if (def.role == Role::Verdict) return &def;
    }
    return nullptr;
}

std::string TypeDef::labelFor(std::string_view lang) const {
    if (label) {
        if (auto text = label->resolve(lang)) return *text;
    }
    return name;
}

}  // namespace tickink
