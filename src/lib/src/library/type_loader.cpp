#include "tickink/library/loader.hpp"

#include "tickink/frontmatter/yaml.hpp"
#include "tickink/library/convert.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/judgment.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"

#include <algorithm>
#include <iterator>

namespace tickink {

namespace {

bool isSystemKey(std::string_view name) {
    return name == "type" || name == "tags" || name == "id" || name == "folder";
}

// 这几个写法在 YAML 1.1 里是布尔或空值，在 1.2 里是普通字符串，跨工具读会变义。
bool isYaml11Literal(std::string_view text) {
    static const std::string_view words[] = {"on", "off", "yes", "no", "y", "n", "null", "~"};
    return std::any_of(std::begin(words), std::end(words),
                       [&](std::string_view word) { return asciiEqualIgnoreCase(text, word); });
}

// 本地化文本：要么是一个字符串，要么是“语言 → 文本”的表。
std::optional<LocalizedText> readLocalized(const ConfigValue& value, std::string_view file,
                                           std::string_view code, std::vector<Issue>& issues,
                                           Issue::Severity severity = Issue::Severity::Error) {
    if (value.kind == ConfigValue::Kind::Scalar) {
        LocalizedText text;
        text.plain = value.text;
        return text;
    }
    if (value.kind == ConfigValue::Kind::Mapping) {
        LocalizedText text;
        bool usable = true;
        for (const auto& entry : value.mapping) {
            if (entry.second.kind != ConfigValue::Kind::Scalar) {
                usable = false;
                continue;
            }
            text.entries.emplace_back(entry.first, entry.second.text);
        }
        if (usable) return text;
    }
    const int line = Issue::toLine(value.line);
    issues.push_back(severity == Issue::Severity::Warning
                         ? Issue::warning(code, std::string(file), line,
                                          "expected a string or a {language: text} mapping")
                         : Issue::error(code, std::string(file), line,
                                        "expected a string or a {language: text} mapping"));
    return std::nullopt;
}

void parseField(TypeDef& type, const std::string& name, const ConfigValue& def,
                std::vector<Issue>& issues) {
    const std::string& file = type.file;

    // 先放进列表，字段顺序和报错与否无关。
    type.fields.push_back(FieldDef{});
    FieldDef& out = type.fields.back();
    out.name = name;

    if (!isIdentifier(name) || isSystemKey(name)) {
        issues.push_back(Issue::error(issue_code::kTypeFieldNameInvalid, file, Issue::toLine(def.line),
                                      "'" + name + "' is not a valid field name")
                             .with("name", name));
    }
    if (!def.isMapping()) {
        issues.push_back(
            Issue::error(issue_code::kTypeFieldInvalid, file, Issue::toLine(def.line), "field definition must be a mapping")
                .with("field", name));
        return;
    }

    // 字段的类型自己没读出来时，下面只看类型的那几个声明都不查：那个错误已经报过，再报一遍只是噪音。
    bool typeKnown = false;
    if (const ConfigValue* value = def.find("type")) {
        const std::optional<FieldType> parsed =
            value->isScalar() ? parseFieldType(value->text) : std::nullopt;
        if (parsed) {
            out.type = *parsed;
            typeKnown = true;
        } else {
            issues.push_back(Issue::error(issue_code::kTypeFieldTypeUnknown, file, Issue::toLine(value->line),
                                          "unknown field type")
                                 .with("field", name)
                                 .with("type", value->isScalar() ? value->text : std::string()));
        }
    } else {
        issues.push_back(Issue::error(issue_code::kTypeFieldInvalid, file, Issue::toLine(def.line),
                                      "field definition has no 'type'")
                             .with("field", name));
    }

    if (const ConfigValue* value = def.find("of"); value && !value->isNullish()) {
        // 指向哪些类型。写一个类型名也行，读成一项。写得对不对要到所有类型都读齐了才判得准，留给 finalizeState 报：
        // 形状不对和空列表都留一个空名字在那里，报得出这一条。
        if (value->isScalar()) {
            out.of.push_back(value->text);
        } else if (value->isSequence()) {
            for (const ConfigValue& item : value->sequence) out.of.push_back(item.isScalar() ? item.text : std::string());
            if (out.of.empty()) out.of.emplace_back();
        } else {
            out.of.emplace_back();
        }
        out.ofLine = Issue::toLine(value->line);
    }

    if (const ConfigValue* value = def.find("required")) {
        const std::optional<bool> parsed = value->isScalar() ? parseBoolean(value->text) : std::nullopt;
        if (parsed) {
            out.required = *parsed;
        } else {
            issues.push_back(Issue::error(issue_code::kTypeFieldInvalid, file, Issue::toLine(value->line),
                                          "'required' must be true or false")
                                 .with("field", name));
        }
    }

    if (const ConfigValue* value = def.find("managed")) {
        if (value->isScalar() && value->text == "created") {
            out.managed = Managed::Created;
        } else if (value->isScalar() && value->text == "updated") {
            out.managed = Managed::Updated;
        } else {
            issues.push_back(Issue::error(issue_code::kTypeManagedInvalid, file, Issue::toLine(value->line),
                                          "'managed' must be 'created' or 'updated'")
                                 .with("field", name));
        }
        if (out.type != FieldType::Datetime) {
            issues.push_back(Issue::error(issue_code::kTypeManagedNotDatetime, file, Issue::toLine(value->line),
                                          "managed fields must have type datetime")
                                 .with("field", name));
        }
    }
    // created 和 updated 只能由引擎托管，而且各管各的。
    const bool isManagedName = name == "created" || name == "updated";
    const bool properlyManaged = out.type == FieldType::Datetime &&
                                 (name == "created" ? out.managed == Managed::Created : out.managed == Managed::Updated);
    if (isManagedName && !properlyManaged) {
        issues.push_back(Issue::error(issue_code::kTypeManagedRequired, file, Issue::toLine(def.line),
                                      std::string("'") + name + "' must be a datetime field managed as '" + name + "'")
                             .with("field", name));
    }

    if (out.type == FieldType::Enum) {
        const ConfigValue* declared = def.find("values");
        const bool usable = declared != nullptr && declared->isSequence() && !declared->sequence.empty();
        if (!usable) {
            issues.push_back(Issue::error(issue_code::kTypeEnumNoValues, file,
                                          Issue::toLine(declared ? declared->line : def.line),
                                          "enum field needs a non-empty list of values")
                                 .with("field", name));
        } else {
            for (const ConfigValue& entry : declared->sequence) {
                const std::string item = entry.isScalar() ? entry.text : std::string();
                const int line = entry.line;
                std::string_view code;
                std::string detail;
                if (entry.isNull()) {
                    // 解析器把 ~ 和 null 读成空节点：它们正是要拦下来的写法。
                    code = issue_code::kTypeEnumValueAmbiguous;
                    detail = "a null literal (~ or null) cannot be an enum value";
                } else if (!entry.isScalar() || !isIdentifier(item)) {
                    code = issue_code::kTypeEnumValueInvalid;
                    detail = "'" + item + "' is not a lowercase identifier";
                } else if (isYaml11Literal(item)) {
                    code = issue_code::kTypeEnumValueAmbiguous;
                    detail = "'" + item + "' is a YAML 1.1 boolean or null literal";
                } else if (std::find(out.values.begin(), out.values.end(), item) != out.values.end()) {
                    code = issue_code::kTypeEnumDuplicateValue;
                    detail = "duplicate enum value '" + item + "'";
                }
                if (code.empty()) {
                    out.values.push_back(item);
                } else {
                    issues.push_back(Issue::error(code, file, Issue::toLine(line), std::move(detail))
                                         .with("field", name)
                                         .with("value", item));
                }
            }

            if (const ConfigValue* labels = def.find("labels"); labels && !labels->isNullish()) {
                if (labels->isMapping()) {
                    for (const auto& entry : labels->mapping) {
                        if (auto text = readLocalized(entry.second, file, issue_code::kTypeLabelsInvalid, issues)) {
                            out.labels.emplace_back(entry.first, std::move(*text));
                        }
                    }
                } else {
                    issues.push_back(Issue::error(issue_code::kTypeLabelsInvalid, file, Issue::toLine(labels->line),
                                                  "'labels' must be a mapping of value to label")
                                         .with("field", name));
                }
            }
        }
    }

    // 枚举的取值表本身有问题时不查默认值，免得同一个毛病报两遍。
    const bool enumBroken = out.type == FieldType::Enum && out.values.empty();
    if (const ConfigValue* value = def.find("default"); value && !value->isNullish() && !enumBroken) {
        const bool valid = conformsToType(*value, out.type, out);
        if (!valid) {
            const bool enumMiss = out.type == FieldType::Enum && value->isScalar();
            issues.push_back(Issue::error(enumMiss ? issue_code::kTypeEnumDefaultNotInValues
                                                   : issue_code::kTypeFieldDefaultInvalid,
                                          file, Issue::toLine(value->line), "default value does not fit the field type")
                                 .with("field", name));
        } else {
            out.default_ = fieldValueOf(*value, out);
        }
    }

    if (const ConfigValue* value = def.find("label"); value && !value->isNullish()) {
        out.label = readLocalized(*value, file, issue_code::kTypeLabelInvalid, issues);
    }

    // 新建的三个提示只影响界面，所以写错了只是警告、当作没写，字段照常可用。
    const bool managedField = out.managed != Managed::None;

    if (const ConfigValue* value = def.find("ask"); value && !value->isNullish()) {
        const std::optional<bool> parsed = value->isScalar() ? parseBoolean(value->text) : std::nullopt;
        // 托管字段由引擎在写入时填，界面上只读，问不出东西来。
        if (!parsed || (managedField && *parsed)) {
            issues.push_back(Issue::warning(issue_code::kTypeFieldAskInvalid, file, Issue::toLine(value->line),
                                            managedField && parsed ? "'ask' cannot be used on a managed field"
                                                                   : "'ask' must be true or false")
                                 .with("field", name));
        } else {
            out.ask = *parsed;
        }
    }

    if (const ConfigValue* value = def.find("placeholder"); value && !value->isNullish()) {
        // 占位值只属于字符串：它就是新建时写进文件的那个值，别的类型的初值用 default。
        std::optional<LocalizedText> text;
        // 占位值是给还缺值的必填字段垫一下的，可选字段缺值就留着不写，用不上它。托管字段只能是 datetime，
        // 所以“不是字符串”已经把“托管”算在里面。
        if (out.type == FieldType::String && out.required) {
            text = readLocalized(*value, file, issue_code::kTypeFieldPlaceholderInvalid, issues,
                                 Issue::Severity::Warning);
        } else {
            issues.push_back(Issue::warning(issue_code::kTypeFieldPlaceholderInvalid, file,
                                            Issue::toLine(value->line),
                                            "'placeholder' only belongs on a required string field")
                                 .with("field", name));
        }
        if (text) {
            // 和 string 的值一样得是非空的单行文字，否则建出来的文档自己就不合法。
            const auto printable = [](std::string_view item) { return !item.empty() && !hasUnprintableChar(item); };
            const bool plainOk = !text->plain || printable(*text->plain);
            const bool entriesOk = std::all_of(text->entries.begin(), text->entries.end(),
                                               [&](const auto& entry) { return printable(entry.second); });
            if (!text->empty() && plainOk && entriesOk) {
                out.placeholder = std::move(*text);
            } else {
                issues.push_back(Issue::warning(issue_code::kTypeFieldPlaceholderInvalid, file,
                                                Issue::toLine(value->line),
                                                "'placeholder' must be a non-empty single-line text")
                                     .with("field", name));
            }
        }
    }

    if (const ConfigValue* value = def.find("focus"); value && !value->isNullish()) {
        const std::optional<bool> parsed = value->isScalar() ? parseBoolean(value->text) : std::nullopt;
        // out 是 fields 的最后一项，它前面的都是已经读过的字段。
        const bool taken = parsed && *parsed && std::any_of(type.fields.begin(), type.fields.end() - 1,
                                                            [](const FieldDef& earlier) { return earlier.focus; });
        if (!parsed || (managedField && *parsed) || taken) {
            std::string detail = "'focus' must be true or false";
            if (taken) detail = "only one field can have 'focus'; this one is ignored";
            else if (parsed && managedField) detail = "'focus' cannot be used on a managed field";
            issues.push_back(Issue::warning(issue_code::kTypeFieldFocusInvalid, file, Issue::toLine(value->line),
                                            std::move(detail))
                                 .with("field", name));
        } else {
            out.focus = *parsed;
        }
    }

    // 追溯的两个声明只影响界面上的判断，写错了同样只是警告、写错的那个当作没写，字段照常可用。
    if (const ConfigValue* value = def.find("trace"); value && !value->isNullish() && typeKnown) {
        const bool reference = out.type == FieldType::Ref || out.type == FieldType::Refs;
        const std::optional<Trace> parsed = value->isScalar() ? parseTrace(value->text) : std::nullopt;
        if (parsed && reference) {
            out.trace = *parsed;
        } else {
            issues.push_back(Issue::warning(issue_code::kTypeFieldTraceInvalid, file, Issue::toLine(value->line),
                                            reference ? "'trace' must be derive, depends, related or affects"
                                                      : "'trace' is only meaningful on ref and refs fields")
                                     .with("field", name));
        }
    }

    // 证据资格：只有 ref / refs 且 trace: derive 上的关系才谈得上“合格持有方”。
    // 形状对不对在这里判；显式列出的取值等角色定下来之后在 resolveEvidence 里核对。
    if (const ConfigValue* value = def.find("evidence"); value && !value->isNullish() && typeKnown) {
        out.evidenceLine = Issue::toLine(value->line);
        const bool reference = out.type == FieldType::Ref || out.type == FieldType::Refs;
        const bool derive = out.trace == Trace::Derive;
        Evidence parsed;
        bool ok = reference && derive;
        std::string detail;
        if (!reference) {
            detail = "'evidence' is only meaningful on ref and refs fields";
        } else if (!derive) {
            detail = "'evidence' is only meaningful on ref and refs fields with 'trace: derive'";
        } else if (value->isScalar()) {
            if (value->text == "any") {
                parsed.mode = EvidenceMode::Any;
            } else if (value->text == "settled") {
                parsed.mode = EvidenceMode::Settled;
            } else {
                ok = false;
                detail = "'evidence' must be any, settled, or a mapping with 'lifecycle' and/or 'verdict'";
            }
        } else if (value->isMapping()) {
            parsed.mode = EvidenceMode::Explicit;
            bool anyKey = false;
            for (const auto& entry : value->mapping) {
                anyKey = true;
                std::optional<std::vector<std::string>>* slot = nullptr;
                if (entry.first == "lifecycle") slot = &parsed.lifecycle;
                else if (entry.first == "verdict") slot = &parsed.verdict;
                if (slot == nullptr) {
                    ok = false;
                    detail = "'evidence' only accepts 'lifecycle' and 'verdict'";
                    break;
                }
                if (!entry.second.isSequence() || entry.second.sequence.empty()) {
                    ok = false;
                    detail = "'evidence." + entry.first + "' must be a non-empty list of values";
                    break;
                }
                std::vector<std::string> listed;
                for (const ConfigValue& item : entry.second.sequence) {
                    if (!item.isScalar() || item.text.empty() || !isIdentifier(item.text)) {
                        ok = false;
                        detail = "'evidence." + entry.first + "' must list identifier values";
                        break;
                    }
                    if (std::find(listed.begin(), listed.end(), item.text) == listed.end()) listed.push_back(item.text);
                }
                if (!ok) break;
                *slot = std::move(listed);
            }
            if (ok && !anyKey) {
                ok = false;
                detail = "'evidence' mapping needs 'lifecycle' and/or 'verdict'";
            }
        } else {
            ok = false;
            detail = "'evidence' must be any, settled, or a mapping with 'lifecycle' and/or 'verdict'";
        }
        if (!ok) parsed = Evidence{};
        if (!ok) parsed.valid = false;
        out.evidence = parsed;
        if (!ok) {
            issues.push_back(Issue::warning(issue_code::kTypeFieldEvidenceInvalid, file, out.evidenceLine,
                                            std::move(detail))
                                 .with("field", name));
        }
    }

    // done 和 dropped 是同一种声明：写在 enum 上，列出哪些取值算“到头了”（done 是做完，dropped 是作废）。
    // 形状检查共用一份，写错了只是警告、整份当作没写。取值表自己有问题时不查：那个错误已经报过，
    // 这里也判不了取值在不在表里。有一项不在表里，整份当作没写：留下半份的话，界面会按剩下的取值
    // 算出一个像是真的比例。返回值是声明的行号，没写时为 0，给两个声明之间的交叉检查用。
    const auto readTerminal = [&](const char* key, std::optional<std::vector<std::string>> FieldDef::*slot,
                                  std::string_view code) -> int {
        const ConfigValue* value = def.find(key);
        if (value == nullptr || value->isNullish() || !typeKnown) return 0;
        const int line = Issue::toLine(value->line);
        if (out.type != FieldType::Enum) {
            issues.push_back(Issue::warning(code, file, line,
                                            std::string("'") + key + "' only belongs on enum fields")
                                 .with("field", name));
        } else if (!enumBroken) {
            if (value->isSequence()) {
                std::vector<std::string> listed;
                bool usable = true;
                for (const ConfigValue& entry : value->sequence) {
                    const std::string item = entry.isScalar() ? entry.text : std::string();
                    const bool known = entry.isScalar() && out.valueIndex(item) >= 0;
                    if (known && std::find(listed.begin(), listed.end(), item) == listed.end()) listed.push_back(item);
                    if (!known) {
                        usable = false;
                        issues.push_back(Issue::warning(code, file, Issue::toLine(entry.line),
                                                        std::string("'") + key +
                                                            "' lists a value that is not one of this field's values")
                                             .with("field", name)
                                             .with("value", item));
                    }
                }
                if (usable) out.*slot = std::move(listed);
            } else {
                issues.push_back(Issue::warning(code, file, line,
                                                std::string("'") + key + "' must be a list of this field's values")
                                     .with("field", name));
            }
        }
        return line;
    };
    readTerminal("done", &FieldDef::done, issue_code::kTypeEnumDoneInvalid);
    const int droppedLine = readTerminal("dropped", &FieldDef::dropped, issue_code::kTypeEnumDroppedInvalid);
    readTerminal("passed", &FieldDef::passed, issue_code::kTypeEnumPassedInvalid);

    // 一个取值既是做完又是作废的话，判断就说不清了：整份 dropped 当作没写。
    if (out.done && out.dropped) {
        const auto clash = std::find_if(out.dropped->begin(), out.dropped->end(), [&](const std::string& item) {
            return std::find(out.done->begin(), out.done->end(), item) != out.done->end();
        });
        if (clash != out.dropped->end()) {
            issues.push_back(Issue::warning(issue_code::kTypeEnumDroppedInvalid, file, droppedLine,
                                            "'done' and 'dropped' share the value '" + *clash + "'; 'dropped' is ignored")
                                 .with("field", name)
                                 .with("value", *clash));
            out.dropped.reset();
        }
    }

    // 独立性声明同 trace 和 done：只影响追溯里的提醒，写错了只是警告、当作没写。这里只认形状，两个字段名
    // 是不是真的字段要到所有类型读齐了才判得准，留给 finalizeState。
    if (const ConfigValue* value = def.find("independent"); value && !value->isNullish() && typeKnown) {
        const bool reference = out.type == FieldType::Ref || out.type == FieldType::Refs;
        const ConfigValue* by = value->isMapping() ? value->find("by") : nullptr;
        const ConfigValue* from = value->isMapping() ? value->find("from") : nullptr;
        const bool named = by != nullptr && from != nullptr && by->isScalar() && from->isScalar() &&
                           isIdentifier(by->text) && isIdentifier(from->text);
        out.independentLine = Issue::toLine(value->line);
        if (named && reference) {
            out.independent = Independence{by->text, from->text};
        } else {
            issues.push_back(Issue::warning(issue_code::kTypeFieldIndependentInvalid, file, Issue::toLine(value->line),
                                            reference ? "'independent' must be {by: <field>, from: <field>}"
                                                      : "'independent' is only meaningful on ref and refs fields")
                                 .with("field", name));
        }
    }
}

}  // namespace

bool conformsToType(const ConfigValue& value, FieldType type, const FieldDef& field) {
    if (value.isNullish()) return false;
    switch (type) {
        // 字符串和引用都是一段单行文字。多出来的字符引擎写不进 YAML（见 hasUnprintableChar），所以读取时就不认。
        case FieldType::String:
        case FieldType::Ref: return value.isScalar() && !hasUnprintableChar(value.text);
        case FieldType::Strings: return value.stringItems().has_value();
        case FieldType::Number: return value.isScalar() && parseNumber(value.text).has_value();
        case FieldType::Boolean: return value.isScalar() && parseBoolean(value.text).has_value();
        case FieldType::Date: return value.isScalar() && isDate(value.text);
        case FieldType::Datetime: return value.isScalar() && isDatetime(value.text);
        case FieldType::Enum:
            return value.isScalar() && field.valueIndex(value.text) >= 0;
        case FieldType::Refs: {
            const std::optional<std::vector<std::string>> list = value.stringList();
            if (!list) return false;
            for (const std::string& item : *list) {
                if (hasUnprintableChar(item)) return false;
            }
            return true;
        }
        // 判断是一段单行文字，还要切得出种类和对象。只看形状：对象指的东西在不在，要到所有类型读齐了才判得准。
        case FieldType::Judgment:
            return value.isScalar() && !hasUnprintableChar(value.text) && parseJudgmentTarget(value.text).has_value();
    }
    return false;
}

// 解析角色并清掉不该生效的声明。role 只写在 enum 上；同一个角色重复声明时整份判空（不取第一个），
// done/dropped 只属于生命周期，passed 只属于结论。旧类型没有任何 role 时，唯一带 done/dropped 的枚举字段
// 补成隐式生命周期并给一条警告；有两个字段分别带时判歧义，不猜。
void resolveRoles(TypeDef& type, const ConfigValue& root, std::vector<Issue>& issues) {
    const ConfigValue* fieldsValue = root.find("fields");
    if (fieldsValue == nullptr || !fieldsValue->isMapping()) return;
    const auto& mapping = fieldsValue->mapping;
    if (mapping.size() != type.fields.size()) return;

    std::vector<int> roleLines(type.fields.size(), 0);
    std::vector<bool> roleKey(type.fields.size(), false);
    std::vector<bool> roleRejected(type.fields.size(), false);
    bool anyRoleKey = false;

    for (std::size_t i = 0; i < mapping.size(); ++i) {
        FieldDef& field = type.fields[i];
        const ConfigValue& def = mapping[i].second;
        const ConfigValue* value = def.isMapping() ? def.find("role") : nullptr;
        if (value == nullptr || value->isNullish()) continue;
        roleKey[i] = true;
        anyRoleKey = true;
        roleLines[i] = Issue::toLine(value->line);
        const std::optional<Role> parsed = value->isScalar() ? parseRole(value->text) : std::nullopt;
        if (field.type == FieldType::Enum && parsed) {
            field.role = *parsed;
        } else {
            roleRejected[i] = true;
            issues.push_back(Issue::warning(issue_code::kTypeFieldRoleInvalid, type.file, roleLines[i],
                                            field.type == FieldType::Enum
                                                ? "'role' must be lifecycle or verdict"
                                                : "'role' is only meaningful on enum fields")
                                 .with("field", field.name));
        }
    }

    // 同一个角色声明了两次：都清掉，不保留第一个。
    for (const Role role : {Role::Lifecycle, Role::Verdict}) {
        std::vector<std::size_t> holders;
        for (std::size_t i = 0; i < type.fields.size(); ++i) {
            if (type.fields[i].role == role) holders.push_back(i);
        }
        if (holders.size() <= 1) continue;
        const std::string name(roleName(role));
        for (const std::size_t i : holders) {
            roleRejected[i] = true;
            issues.push_back(Issue::warning(issue_code::kTypeFieldRoleInvalid, type.file, roleLines[i],
                                            "only one field can have 'role: " + name + "'; no field takes the role")
                                 .with("field", type.fields[i].name));
            type.fields[i].role = Role::None;
        }
    }

    // 旧类型兼容：没有任何 role 键时，找唯一带 done/dropped 的枚举字段当作生命周期。
    if (!anyRoleKey) {
        std::vector<std::size_t> candidates;
        for (std::size_t i = 0; i < type.fields.size(); ++i) {
            const FieldDef& field = type.fields[i];
            if (field.type == FieldType::Enum && (field.done || field.dropped)) candidates.push_back(i);
        }
        if (candidates.size() == 1) {
            FieldDef& field = type.fields[candidates[0]];
            field.role = Role::Lifecycle;
            if (field.passed) {
                issues.push_back(Issue::warning(issue_code::kTypeEnumPassedInvalid, type.file, Issue::toLine(mapping[candidates[0]].second.line),
                                                "'passed' only belongs on a verdict field")
                                     .with("field", field.name));
                field.passed.reset();
            }
            issues.push_back(Issue::warning(issue_code::kTypeFieldRoleImplicit, type.file, 0,
                                            "type has no 'role'; inferred lifecycle from the only enum field with done/dropped")
                                 .with("field", field.name));
        } else if (candidates.size() > 1) {
            for (const std::size_t i : candidates) {
                roleRejected[i] = true;
                issues.push_back(Issue::warning(issue_code::kTypeFieldRoleInvalid, type.file, Issue::toLine(mapping[i].second.line),
                                                "more than one enum field declares done or dropped; add 'role: lifecycle' to one of them")
                                     .with("field", type.fields[i].name));
            }
        }
    }

    // 按最终角色清理声明：不在生命周期上的 done/dropped、不在结论上的 passed 都不生效。
    for (std::size_t i = 0; i < type.fields.size(); ++i) {
        FieldDef& field = type.fields[i];
        const bool lifecycle = field.role == Role::Lifecycle;
        const bool verdict = field.role == Role::Verdict;
        if (roleRejected[i]) {
            field.done.reset();
            field.dropped.reset();
            field.passed.reset();
            continue;
        }
        if (!lifecycle && (field.done || field.dropped)) {
            const int line = Issue::toLine(mapping[i].second.line);
            if (field.done) {
                issues.push_back(Issue::warning(issue_code::kTypeEnumDoneInvalid, type.file, line,
                                                "'done' only belongs on a lifecycle field")
                                     .with("field", field.name));
                field.done.reset();
            }
            if (field.dropped) {
                issues.push_back(Issue::warning(issue_code::kTypeEnumDroppedInvalid, type.file, line,
                                                "'dropped' only belongs on a lifecycle field")
                                     .with("field", field.name));
                field.dropped.reset();
            }
        }
        if (!verdict && field.passed) {
            issues.push_back(Issue::warning(issue_code::kTypeEnumPassedInvalid, type.file, Issue::toLine(mapping[i].second.line),
                                            "'passed' only belongs on a verdict field")
                                 .with("field", field.name));
            field.passed.reset();
        }
    }
}

// 显式 evidence 的取值要在对应角色的字段取值表里，生命周期上还不能列 dropped 的取值（作废全局优先）。
// 不对整份声明判无效：判断变成未判，而不是悄悄放宽成 any。
void resolveEvidence(TypeDef& type, std::vector<Issue>& issues) {
    for (FieldDef& field : type.fields) {
        if (!field.evidence || !field.evidence->valid || field.evidence->mode != EvidenceMode::Explicit) continue;
        Evidence& rule = *field.evidence;
        std::string detail;
        std::string badValue;
        const auto checkList = [&](const std::optional<std::vector<std::string>>& listed,
                                   const FieldDef* role, const char* roleName) -> bool {
            if (!listed) return true;
            if (role == nullptr) {
                detail = std::string("'evidence.") + roleName + "' needs this type to declare a role: " + roleName +
                         " field";
                return false;
            }
            for (const std::string& value : *listed) {
                if (role->valueIndex(value) < 0) {
                    detail = std::string("'evidence.") + roleName + "' lists a value that is not one of the " +
                             roleName + " field's values";
                    badValue = value;
                    return false;
                }
                if (role->dropped &&
                    std::find(role->dropped->begin(), role->dropped->end(), value) != role->dropped->end()) {
                    detail = std::string("'evidence.") + roleName +
                             "' cannot list a dropped value; dropped documents never count as support";
                    badValue = value;
                    return false;
                }
            }
            return true;
        };
        if (!checkList(rule.lifecycle, type.lifecycleField(), "lifecycle") ||
            !checkList(rule.verdict, type.verdictField(), "verdict")) {
            rule.valid = false;
            Issue issue = Issue::warning(issue_code::kTypeFieldEvidenceInvalid, type.file, field.evidenceLine,
                                         std::move(detail));
            issue.with("field", field.name);
            if (!badValue.empty()) issue.with("value", badValue);
            issues.push_back(std::move(issue));
        }
    }
}

TypeDef loadType(std::string_view name, std::string_view text, std::string_view file) {
    TypeDef type;
    type.name = std::string(name);
    type.file = std::string(file);

    std::vector<Issue> issues;
    if (!isIdentifier(name)) {
        issues.push_back(Issue::error(issue_code::kTypeNameInvalid, type.file, 0,
                                      "type name must be a lowercase identifier; it comes from the file name")
                             .with("name", type.name));
    }
    const ConfigValue root =
        frontmatter::parseConfig(text, type.file, issue_code::kTypeYamlSyntax, issue_code::kTypeEncoding, issues);
    if (!root.isMapping()) {
        // 语法错误已经由 parseConfig 记下，这里只补“不是映射”这一种。
        if (issues.empty()) {
            issues.push_back(Issue::error(issue_code::kTypeNotMapping, type.file, 1, "type file must be a mapping"));
        }
        type.issues = std::move(issues);
        return type;
    }

    if (const ConfigValue* value = root.find("label"); value && !value->isNullish()) {
        type.label = readLocalized(*value, file, issue_code::kTypeLabelInvalid, issues);
    }
    if (const ConfigValue* value = root.find("bodyTemplate"); value && !value->isNullish()) {
        if (value->isScalar()) {
            type.bodyTemplate = value->text;
        } else {
            issues.push_back(Issue::error(issue_code::kTypeBodyTemplateInvalid, type.file, Issue::toLine(value->line),
                                          "'bodyTemplate' must be a string"));
        }
    }
    if (const ConfigValue* value = root.find("sections"); value && !value->isNullish()) {
        // 每一项是一个二级标题：非空的单行文字，不重复。它只影响编辑器里的空栏，所以不合法的项只是警告并跳过，
        // 不让类型失效。
        if (value->isSequence()) {
            for (const ConfigValue& item : value->sequence) {
                const bool title = item.isScalar() && !item.text.empty() && item.text.find_first_of("\r\n") == std::string::npos;
                if (title && std::find(type.sections.begin(), type.sections.end(), item.text) == type.sections.end()) {
                    type.sections.push_back(item.text);
                } else {
                    issues.push_back(Issue::warning(issue_code::kTypeSectionsInvalid, type.file, Issue::toLine(item.line),
                                                    "'sections' items must be single-line titles that are not repeated")
                                         .with("value", item.isScalar() ? item.text : std::string()));
                }
            }
        } else {
            issues.push_back(Issue::warning(issue_code::kTypeSectionsInvalid, type.file, Issue::toLine(value->line),
                                            "'sections' must be a list of titles"));
        }
    }
    if (const ConfigValue* value = root.find("attachments"); value && !value->isNullish()) {
        std::optional<std::string> dir;
        if (value->isScalar()) dir = normalizeConfigPath(value->text);
        // 不指向点开头的目录，也不指向 types/。
        bool hidden = false;
        if (dir) {
            std::size_t start = 0;
            while (start <= dir->size()) {
                if ((*dir)[start] == '.') hidden = true;
                const std::size_t slash = dir->find('/', start);
                if (slash == std::string::npos) break;
                start = slash + 1;
            }
        }
        if (dir && !hidden && *dir != "types" && dir->rfind("types/", 0) != 0) {
            type.attachments = std::move(dir);
        } else {
            issues.push_back(Issue::error(issue_code::kTypeAttachmentsInvalid, type.file, Issue::toLine(value->line),
                                          "'attachments' must be a relative path inside the library, not under types/")
                                 .with("path", value->isScalar() ? value->text : std::string()));
        }
    }

    if (const ConfigValue* value = root.find("fields"); value && !value->isNullish()) {
        if (value->isMapping()) {
            for (const auto& entry : value->mapping) parseField(type, entry.first, entry.second, issues);
        } else {
            issues.push_back(Issue::error(issue_code::kTypeFieldsInvalid, type.file, Issue::toLine(value->line),
                                          "'fields' must be a mapping")
                                 );
        }
    }

    resolveRoles(type, root, issues);
    resolveEvidence(type, issues);
    // 一个类型至多一个 judgment 字段：接口每一行、每一组只放得下一份结论，多声明时整类不下判断，不按位置取第一个。
    int judgmentFields = 0;
    for (const FieldDef& field : type.fields) {
        if (field.type == FieldType::Judgment) ++judgmentFields;
    }
    if (judgmentFields > 1) {
        issues.push_back(Issue::warning(issue_code::kTypeFieldJudgmentMultiple, type.file, 0,
                                        "a type may declare at most one judgment field")
                             .with("type", type.name));
    }
    type.issues = std::move(issues);
    return type;
}

}  // namespace tickink
