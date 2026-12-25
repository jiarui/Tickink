#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/judgment.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"

namespace tickink {

struct LibrarySkeleton;
struct LibraryState;
struct DocumentData;
struct RelationScan;

// 一个类型里有且只有一个 judgment 字段时就是它。声明了多个时整类不下判断：接口的每一行、每一组只放得下一份结论，
// 不按 YAML 顺序取第一个。
const FieldDef* judgmentFieldOf(const TypeDef* type);

// 一句判断落在哪一类：满足、不满足、判不了。求值没有（类型里没有 judgment 字段）也算判不了。
// 组上的篇数、行上的徽章、到了没到，都按这一份分。
enum class JudgmentOutcome : std::uint8_t { Met, Unmet, Unjudged };
JudgmentOutcome outcomeOf(const std::optional<JudgmentResult>& result);

// 对不上的地方：原因，和那个对不上的名字（类型、字段、关系或锚点），文案里要点明是哪一个。
struct JudgmentMismatch {
    JudgmentProblem reason;
    std::string name;
};

// 一条判断句和全库的类型声明对不对得上。holder 是写这个判断字段的类型：作用域的锚点字段在它上面，
// 没有作用域时不用。对是空；不对时返回第一处。文档的问题和求值共用这一份声明：
// 对不上的判断判不了，绝不说成不满足，也绝不退回全库。
std::optional<JudgmentMismatch> judgmentProblem(const LibrarySkeleton& skeleton, const std::string& holder,
                                                const JudgmentTarget& target);

// 候选的各级：value 是写进句子里的那一段文字，label 是按界面语言排好的名字。
struct JudgmentOption {
    std::string value;
    std::string label;
};

// 一个能写进 in 或者 where 的枚举字段，和它的全部取值。done 是字段上声明了的“做完”的取值：控件拿它当默认勾选，没有声明是空的。
struct JudgmentFieldOption {
    std::string value;
    std::string label;
    std::vector<std::string> done;
    std::vector<JudgmentOption> values;
};

// 一个引用，和它能配的 where 字段。形状里写 has 的那一段。
struct JudgmentLinkOption {
    std::string value;  // 这一篇自己的引用字段是字段名；对面指过来的是“类型.字段”
    std::string label;
    std::vector<JudgmentFieldOption> wheres;
};

// 一个能查的类型，和它能配的三种形状的候选。
struct JudgmentTypeOption {
    std::string value;
    std::string label;
    // of 的锚点：持有方类型上能和这个类型的同名字段连得上的字段。只在按持有方类型取候选时才有。
    std::vector<JudgmentOption> scopes;
    std::vector<JudgmentFieldOption> enums;     // <字段> in <取值>
    std::vector<JudgmentLinkOption> links;      // has <字段>
    std::vector<JudgmentLinkOption> incoming;   // has <类型>.<字段>
};

// 当前库里全部合法的候选，按界面语言排好名字。前端的级联下拉直接读这一份，不再自己推规则。
// 给了 holder 时每个类型另带锚点候选。holder 不是类型名时抛 TYPE_NOT_FOUND。
std::vector<JudgmentTypeOption> judgmentOptions(const LibrarySkeleton& skeleton, std::string_view lang,
                                                const std::optional<std::string>& holder = std::nullopt);

// 一份快照上的判断求值。同一句话在一个持有方类型上只扫一遍、按锚点分桶，整批文档共用一个：
// 挂在两个范围下的同一句话，各取各的桶，不必各扫一遍。
class JudgmentEvaluator {
public:
    explicit JudgmentEvaluator(const LibraryState& state);

    // 这一篇的判断求值。调用处先看类型有没有（且只有一个）judgment 字段：没有时是空，接口上不出 judgment 这一项。
    // 没写值、形状不对、锚点解析不出来都是判不了；句子对不上类型声明时判不了，并带上原因。
    std::optional<JudgmentResult> evaluate(const DocumentData& doc);

private:
    struct Counts {
        std::size_t total = 0;
        std::size_t hit = 0;
    };
    // 一句话在一个持有方类型上的求值：对不上类型声明时只有原因；对得上时候选只扫一遍，按锚点分桶。
    struct Plan {
        std::optional<JudgmentMismatch> problem;
        std::map<std::string, Counts> buckets;  // 锚点的键 → 计数；没有作用域时只有一个空键
    };

    const Plan& planFor(const std::string& holder, const std::string& text, const JudgmentTarget& target);
    void scan(const JudgmentTarget& target, Plan& plan);
    const RelationScan& scanOf(const std::string& type, const std::string& field);
    std::optional<std::string> anchorOf(const DocumentData& holder, const JudgmentTarget& target) const;
    static JudgmentResult conclude(const JudgmentTarget& target, const Counts& counts);

    const LibraryState& state_;
    std::map<std::pair<std::string, std::string>, Plan> plans_;  // （持有方类型，句子）
    std::map<std::pair<std::string, std::string>, RelationScan> scans_;  // （类型，字段）→ 谁指向谁
};

// 一个类型里判断不满足的文档，按编号排。只数不作废的；判不了的不算不满足。给列表上的 unmet 条件和整条关系用。
std::vector<DocId> unmetOf(const LibraryState& state, const TypeDef& type);

// 一串指向同一篇的准则（都是 holder 类型的文档）里不作废的，按各自的求值分三类，得出这一篇的到了没到。
// 整条关系、单篇的追溯和行上共用这一种数法。holders 是它们在快照里的下标。
ReachedResult reachedOf(const LibraryState& state, JudgmentEvaluator& verdicts, const TypeDef& holder,
                        const std::vector<std::size_t>& holders);

// 一批文档的到了没到。准则是带 judgment 字段的类型的文档，它用哪个字段指过来就沿哪条关系找；每条关系只扫一遍，
// 整批共用。一次请求里的每一行各取各的。
class ReachedEvaluator {
public:
    explicit ReachedEvaluator(const LibraryState& state);

    // 这一篇的到了没到。这一篇作废、或者没有任何带 judgment 字段的类型指着它的类型时是空：不下判断，也不扫。
    std::optional<ReachedResult> evaluate(const DocumentData& doc);

private:
    const RelationScan& scanOf(const std::string& type, const std::string& field);

    const LibraryState& state_;
    JudgmentEvaluator verdicts_;
    // 被指向的类型 → （准则的类型，它指向这个类型用的字段）。
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> relations_;
    std::map<std::pair<std::string, std::string>, RelationScan> scans_;
};

}  // namespace tickink
