#include "tickink/model/judgment.hpp"

#include <algorithm>

#include "tickink/model/scalar.hpp"

namespace tickink {

std::string_view quantifierName(Quantifier quantifier) {
    switch (quantifier) {
        case Quantifier::All: return "all";
        case Quantifier::Any: return "any";
    }
    return "all";
}

std::string_view judgmentProblemName(JudgmentProblem problem) {
    switch (problem) {
        case JudgmentProblem::Target: return "target";
        case JudgmentProblem::Values: return "values";
        case JudgmentProblem::Relation: return "relation";
        case JudgmentProblem::Scope: return "scope";
    }
    return "target";
}

namespace {

// 按单个空格切开，两头的空段落也留着：有没有空的由调用处统一判。
std::vector<std::string_view> wordsOf(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t begin = 0;
    for (;;) {
        const std::size_t space = text.find(' ', begin);
        out.push_back(text.substr(begin, space == std::string_view::npos ? std::string_view::npos : space - begin));
        if (space == std::string_view::npos) break;
        begin = space + 1;
    }
    return out;
}

// 逗号隔开的取值：至少一个，每一项都是标识符。枚举的取值本来就只能是标识符，所以取值里不会有空格和逗号。
std::optional<std::vector<std::string>> valuesOf(std::string_view text) {
    std::vector<std::string> out;
    std::size_t begin = 0;
    for (;;) {
        const std::size_t comma = text.find(',', begin);
        const std::string_view item = text.substr(begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin);
        if (!isIdentifier(item)) return std::nullopt;
        out.emplace_back(item);
        if (comma == std::string_view::npos) break;
        begin = comma + 1;
    }
    return out;
}

std::optional<Quantifier> quantifierOf(std::string_view word) {
    if (word == "all") return Quantifier::All;
    if (word == "any") return Quantifier::Any;
    return std::nullopt;
}

}  // namespace

std::optional<JudgmentTarget> parseJudgmentTarget(std::string_view text) {
    const std::vector<std::string_view> words = wordsOf(text);
    if (std::any_of(words.begin(), words.end(), [](std::string_view word) { return word.empty(); })) {
        return std::nullopt;
    }
    // 最短的一句是 all <类型> has <字段>。
    if (words.size() < 4) return std::nullopt;
    const std::optional<Quantifier> quantifier = quantifierOf(words[0]);
    if (!quantifier || !isIdentifier(words[1])) return std::nullopt;

    JudgmentTarget target;
    target.quantifier = *quantifier;
    target.type = std::string(words[1]);
    std::size_t at = 2;
    if (at < words.size() && words[at] == "of") {
        ++at;
        if (at >= words.size() || !isIdentifier(words[at])) return std::nullopt;
        target.scope = std::string(words[at++]);
    }
    // if 说的是查的那一堆有没有东西：一篇都没有算满足。它紧跟在类型或者范围的后面，后面还得有 P。
    // 字段恰好叫 if 的，第一种形状就写不出来，和 has 一样，不特殊处理。
    if (at < words.size() && words[at] == "if") {
        target.ifAny = true;
        ++at;
    }
    if (at >= words.size()) return std::nullopt;

    if (words[at] == "has") {
        ++at;
        if (at >= words.size()) return std::nullopt;
        // has 后面不带点是这一篇自己的引用字段；恰好一个点、两边都是标识符是“类型.字段”。
        // 第二个点留在字段那一段里，过不了标识符这一关。
        const std::size_t dot = words[at].find('.');
        if (dot == std::string_view::npos) {
            if (!isIdentifier(words[at])) return std::nullopt;
            target.shape = JudgmentShape::Link;
            target.field = std::string(words[at]);
        } else {
            const std::string_view type = words[at].substr(0, dot);
            const std::string_view field = words[at].substr(dot + 1);
            if (!isIdentifier(type) || !isIdentifier(field)) return std::nullopt;
            target.shape = JudgmentShape::Incoming;
            target.fromType = std::string(type);
            target.fromField = std::string(field);
        }
        if (at + 1 < words.size() && words[at + 1] == "where") {
            // where <字段> in <取值>：at 落在取值上。
            at += 4;
            if (at >= words.size() || !isIdentifier(words[at - 2]) || words[at - 1] != "in") return std::nullopt;
            const std::optional<std::vector<std::string>> values = valuesOf(words[at]);
            if (!values) return std::nullopt;
            target.whereField = std::string(words[at - 2]);
            target.values = *values;
        }
    } else {
        // at 指着字段：后面是 in 和取值。
        at += 2;
        if (at >= words.size() || !isIdentifier(words[at - 2]) || words[at - 1] != "in") return std::nullopt;
        const std::optional<std::vector<std::string>> values = valuesOf(words[at]);
        if (!values) return std::nullopt;
        target.shape = JudgmentShape::Field;
        target.field = std::string(words[at - 2]);
        target.values = *values;
    }

    // 到这里 at 是最后用到的那个词，后面不能再有别的。
    if (at + 1 != words.size()) return std::nullopt;
    return target;
}

}  // namespace tickink
