#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/frontmatter/value.hpp"
#include "tickink/library/attachments.hpp"
#include "tickink/library/collection.hpp"
#include "tickink/library/library.hpp"
#include "tickink/library/loader.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/model/document.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/lang.hpp"
#include "tickink/model/scalar.hpp"
#include "tickink/model/utf8.hpp"

using namespace tickink;

namespace {

const Issue* find(const std::vector<Issue>& issues, std::string_view code) {
    for (const Issue& issue : issues) {
        if (issue.code == code) return &issue;
    }
    return nullptr;
}

// 只有一个字段定义的类型，外面套上最小可用的 frontmatter。
TypeDef field(const std::string& definition) { return loadType("x", "fields:\n  f: " + definition + "\n", "types/x.yaml"); }

}  // namespace

TEST_CASE("a well-formed type definition loads") {
    const TypeDef type = loadType(
        "task",
        "label: { zh-CN: 任务, en: Task }\n"
        "bodyTemplate: |\n"
        "  ## 描述\n"
        "sections: [描述, 验收标准]\n"
        "attachments: tasks/assets/\n"
        "fields:\n"
        "  title:\n"
        "    type: string\n"
        "    required: true\n"
        "    label: { zh-CN: 标题, en: Title }\n"
        "  state:\n"
        "    type: enum\n"
        "    values: [todo, doing, done]\n"
        "    default: todo\n"
        "    labels:\n"
        "      todo: { zh-CN: 待办, en: To do }\n"
        "  created: { type: datetime, managed: created }\n"
        "unknownKey: ignored\n",
        "types/task.yaml");

    REQUIRE(type.valid());
    CHECK(type.name == "task");
    CHECK(type.file == "types/task.yaml");
    CHECK(type.labelFor("zh-CN") == "任务");
    CHECK(type.labelFor("en") == "Task");
    CHECK(type.bodyTemplate == std::optional<std::string>("## 描述\n"));
    CHECK(type.sections == std::vector<std::string>{"描述", "验收标准"});
    // 结尾的斜杠被去掉。
    CHECK(type.attachments == std::optional<std::string>("tasks/assets"));
    REQUIRE(type.fields.size() == 3);
    CHECK(type.fields[0].name == "title");
    CHECK(type.fields[0].required);
    CHECK(type.fields[0].labelFor("zh-CN") == "标题");
    CHECK(type.fields[1].default_->text == "todo");
    CHECK(type.fields[1].valueLabel("todo", "zh-CN") == "待办");
    CHECK(type.fields[1].valueLabel("todo", "en") == "To do");
    CHECK(type.fields[1].valueLabel("doing", "zh-CN") == "doing");  // 没有显示名的取值回到取值本身
    CHECK(type.fields[2].managed == Managed::Created);
    CHECK(type.field("state") == &type.fields[1]);
    CHECK(type.field("nope") == nullptr);
}

TEST_CASE("labels fall back from the current language to English to the identifier") {
    const TypeDef type = loadType("x", "label: 名字\nfields:\n  f: { type: string, label: { zh-CN: 字段 } }\n", "types/x.yaml");
    CHECK(type.labelFor("en") == "名字");     // 字符串写法对所有语言都一样
    CHECK(type.fields[0].labelFor("zh-CN") == "字段");
    CHECK(type.fields[0].labelFor("en") == "f");  // 没有英文就回到字段名

    const TypeDef bare = loadType("x", "fields:\n  f: { type: enum, values: [a, b] }\n", "types/x.yaml");
    CHECK(bare.labelFor("zh-CN") == "x");
    CHECK(bare.fields[0].valueLabel("a", "en") == "a");
}

TEST_CASE("language tags are reduced to the two interface languages") {
    CHECK(normalizeLanguage("zh-CN") == "zh-CN");
    CHECK(normalizeLanguage("zh-TW") == "zh-CN");
    CHECK(normalizeLanguage("zh-HK") == "zh-CN");
    CHECK(normalizeLanguage("zh") == "zh-CN");
    CHECK(normalizeLanguage("ZH-tw") == "zh-CN");
    CHECK(normalizeLanguage("en-US") == "en");
    CHECK(normalizeLanguage("fr") == "en");
    CHECK(normalizeLanguage("") == "en");
}

TEST_CASE("problems in a type definition are reported with file and line") {
    struct Case {
        const char* name;
        std::string definition;
        std::string_view code;
    };
    const Case cases[] = {
        {"unknown field type", "{ type: colour }", issue_code::kTypeFieldTypeUnknown},
        {"no field type", "{ required: true }", issue_code::kTypeFieldInvalid},
        {"field is not a mapping", "string", issue_code::kTypeFieldInvalid},
        {"enum without values", "{ type: enum }", issue_code::kTypeEnumNoValues},
        {"enum with an empty list", "{ type: enum, values: [] }", issue_code::kTypeEnumNoValues},
        {"duplicate enum value", "{ type: enum, values: [a, b, a] }", issue_code::kTypeEnumDuplicateValue},
        {"enum value is not an identifier", "{ type: enum, values: [Not-Lower] }", issue_code::kTypeEnumValueInvalid},
        {"enum value is a yaml 1.1 boolean", "{ type: enum, values: [on, off] }", issue_code::kTypeEnumValueAmbiguous},
        {"enum value is a yaml 1.1 null word", "{ type: enum, values: [n, null] }", issue_code::kTypeEnumValueAmbiguous},
        {"default is not one of the values", "{ type: enum, values: [a], default: b }",
         issue_code::kTypeEnumDefaultNotInValues,},
        {"default does not fit the type", "{ type: number, default: abc }", issue_code::kTypeFieldDefaultInvalid},
        {"managed on a non-datetime field", "{ type: string, managed: updated }", issue_code::kTypeManagedNotDatetime},
        {"managed value is unknown", "{ type: datetime, managed: sometime }", issue_code::kTypeManagedInvalid},
        {"required is not a boolean", "{ type: string, required: yes }", issue_code::kTypeFieldInvalid},
        {"label is not text", "{ type: string, label: [a, b] }", issue_code::kTypeLabelInvalid},
        {"labels is not a mapping", "{ type: enum, values: [a], labels: [a] }", issue_code::kTypeLabelsInvalid},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const TypeDef type = field(item.definition);
        const Issue* issue = find(type.issues, item.code);
        REQUIRE(issue != nullptr);
        // fields: 在第 1 行，字段定义在第 2 行。
        CHECK(issue->file == "types/x.yaml");
        CHECK(issue->line == 2);
        CHECK_FALSE(type.valid());
    }

    // created 和 updated 只能由引擎托管，而且各管各的。
    const auto named = [](const std::string& definition) {
        return loadType("x", "fields:\n  " + definition + "\n", "types/x.yaml");
    };
    REQUIRE(find(named("created: { type: datetime }").issues, issue_code::kTypeManagedRequired) != nullptr);
    REQUIRE(find(named("created: { type: datetime, managed: updated }").issues, issue_code::kTypeManagedRequired) !=
            nullptr);
    REQUIRE(find(named("updated: { type: string }").issues, issue_code::kTypeManagedRequired) != nullptr);
    CHECK(named("updated: { type: datetime, managed: updated }").valid());
    // 别的名字也可以托管。
    CHECK(field("{ type: datetime, managed: updated }").valid());
}

TEST_CASE("system keys cannot be declared as fields") {
    for (const char* name : {"type", "tags", "id", "folder"}) {
        const TypeDef type = loadType("x", std::string("fields:\n  ") + name + ": { type: string }\n", "types/x.yaml");
        INFO(name);
        REQUIRE(find(type.issues, issue_code::kTypeFieldNameInvalid) != nullptr);
    }
    const TypeDef type = loadType("x", "fields:\n  Upper: { type: string }\n", "types/x.yaml");
    REQUIRE(find(type.issues, issue_code::kTypeFieldNameInvalid) != nullptr);
}

TEST_CASE("'of' says which types a reference points at, and is checked against the other types") {
    const FieldDef reference = field("{ type: ref, of: milestone }").fields[0];
    CHECK(reference.of == std::vector<std::string>{"milestone"});
    CHECK(reference.ofLine == 2);
    // 写一个类型名也行，读成一项；写好几个就是列表，顺序照文件里的。
    CHECK(field("{ type: refs, of: [task, milestone] }").fields[0].of == std::vector<std::string>{"task", "milestone"});
    CHECK(field("{ type: refs, of: [] }").fields[0].of == std::vector<std::string>{""});
    CHECK(field("{ type: ref, of: { task: milestone } }").fields[0].of == std::vector<std::string>{""});
    CHECK(field("{ type: ref }").fields[0].of.empty());

    // 只读一个类型文件时判不了对错：指向的类型在不在，要到全库的类型都读齐才知道。
    CHECK(field("{ type: string, of: milestone }").issues.empty());

    test::TempDir dir;
    dir.write("types/milestone.yaml", "label: 里程碑\nfields:\n  title: { type: string }\n");
    dir.write("types/task.yaml",
              "fields:\n"                                    // 1
              "  milestone: { type: ref, of: milestone }\n"  // 2
              "  depends: { type: refs, of: task }\n"        // 3
              "  owner: { type: string, of: task }\n"        // 4
              "  parent: { type: ref, of: nope }\n"          // 5
              "  other: { type: ref, of: [task, nope] }\n"   // 6
              "  mixed: { type: refs, of: [task, 3-Cats] }\n"  // 7
              "  empty: { type: ref, of: [] }\n"             // 8
              "  both: { type: refs, of: [task, milestone] }\n");  // 9
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    Library library(dir.path);

    const std::optional<TypeDef> task = library.type("task", true);
    REQUIRE(task.has_value());
    // 只是警告：它只影响界面上的补全，类型照常可用。
    CHECK(task->valid());
    CHECK(task->field("milestone")->of == std::vector<std::string>{"milestone"});
    CHECK(task->field("both")->of == std::vector<std::string>{"task", "milestone"});

    const auto param = [](const Issue& issue, std::string_view key) {
        for (const auto& [name, value] : issue.params) {
            if (name == key) return value;
        }
        return std::string();
    };
    const auto warning = [&](const char* fieldName) {
        for (const Issue& issue : task->issues) {
            if (issue.code == issue_code::kTypeFieldOfInvalid && param(issue, "field") == fieldName) return &issue;
        }
        return static_cast<const Issue*>(nullptr);
    };

    const Issue* owner = warning("owner");  // of 只对 ref 和 refs 有意义
    REQUIRE(owner != nullptr);
    CHECK(owner->severity == Issue::Severity::Warning);
    CHECK(owner->file == "types/task.yaml");
    CHECK(param(*owner, "of") == "task");

    const Issue* parent = warning("parent");  // 指向的类型不存在
    REQUIRE(parent != nullptr);
    CHECK(param(*parent, "of") == "nope");

    // 列表里有一个不对，整份 of 当作没写；问题上带着整份写法。
    const Issue* other = warning("other");
    REQUIRE(other != nullptr);
    CHECK(param(*other, "of") == "task, nope");
    CHECK(other->detail == "'of' names a type that does not exist: nope");

    const Issue* mixed = warning("mixed");  // 其中一个不是类型名
    REQUIRE(mixed != nullptr);
    CHECK(param(*mixed, "of") == "task, 3-Cats");
    CHECK(mixed->line == 7);

    const Issue* empty = warning("empty");  // 空列表等于没写对
    REQUIRE(empty != nullptr);
    CHECK(empty->detail == "'of' must be a list of type names");

    CHECK(warning("milestone") == nullptr);
    CHECK(warning("depends") == nullptr);
    CHECK(warning("both") == nullptr);

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeFieldOfInvalid) ++reported;
    }
    CHECK(reported == 5);
}

TEST_CASE("declared sections are single-line titles, and bad ones only warn") {
    const TypeDef repeated = loadType("x", "sections: [描述, 验收标准, 描述]\nfields: {}\n", "types/x.yaml");
    // 类型照常可用：重复的那一项跳过并警告。
    CHECK(repeated.valid());
    CHECK(repeated.sections == std::vector<std::string>{"描述", "验收标准"});
    REQUIRE(repeated.issues.size() == 1);
    CHECK(repeated.issues[0].code == issue_code::kTypeSectionsInvalid);
    CHECK(repeated.issues[0].severity == Issue::Severity::Warning);

    const TypeDef unusable = loadType("x", "sections: [描述, '', [a]]\nfields: {}\n", "types/x.yaml");
    CHECK(unusable.valid());
    CHECK(unusable.sections == std::vector<std::string>{"描述"});

    const TypeDef notList = loadType("x", "sections: 描述\nfields: {}\n", "types/x.yaml");
    CHECK(notList.valid());
    CHECK(notList.sections.empty());
    CHECK(find(notList.issues, issue_code::kTypeSectionsInvalid) != nullptr);

    CHECK(loadType("x", "fields: {}\n", "types/x.yaml").sections.empty());

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    test::TempDir dir;
    dir.write("types/x.yaml", "sections: 描述\nfields: {}\n");
    Library library(dir.path);
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeSectionsInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("the creation hints sit on the field, and bad ones only warn") {
    const TypeDef type = loadType(
        "x",
        "fields:\n"  // 1
        "  title: { type: string, required: true, ask: true, focus: true, placeholder: { zh-CN: 无标题, en: Untitled } }\n"  // 2
        "  due: { type: date, ask: true }\n"                        // 3
        "  plain: { type: string, required: true, placeholder: 草稿 }\n"  // 4
        "  created: { type: datetime, managed: created }\n",        // 5
        "types/x.yaml");
    REQUIRE(type.issues.empty());
    REQUIRE(type.fields.size() == 4);
    CHECK(type.fields[0].ask);
    CHECK(type.fields[0].focus);
    REQUIRE(type.fields[0].placeholder.has_value());
    CHECK(type.fields[0].placeholder->resolve("zh-CN") == std::optional<std::string>("无标题"));
    CHECK(type.fields[0].placeholder->resolve("en") == std::optional<std::string>("Untitled"));
    CHECK(type.fields[1].ask);
    CHECK_FALSE(type.fields[1].focus);
    // 字符串写法对所有语言都一样。
    REQUIRE(type.fields[2].placeholder.has_value());
    CHECK(type.fields[2].placeholder->resolve("en") == std::optional<std::string>("草稿"));
    CHECK_FALSE(type.fields[2].ask);

    struct Case {
        const char* name;
        std::string definition;
        std::string_view code;
    };
    const Case cases[] = {
        {"ask is not a boolean", "{ type: string, ask: sure }", issue_code::kTypeFieldAskInvalid},
        {"ask on a managed field", "{ type: datetime, managed: created, ask: true }",
         issue_code::kTypeFieldAskInvalid},
        {"placeholder is not text", "{ type: string, required: true, placeholder: [a, b] }",
         issue_code::kTypeFieldPlaceholderInvalid},
        {"placeholder is empty", "{ type: string, required: true, placeholder: '' }",
         issue_code::kTypeFieldPlaceholderInvalid},
        {"placeholder on an enum", "{ type: enum, values: [a], required: true, placeholder: a }",
         issue_code::kTypeFieldPlaceholderInvalid},
        {"placeholder on a managed field", "{ type: datetime, managed: created, placeholder: sometime }",
         issue_code::kTypeFieldPlaceholderInvalid},
        {"placeholder on an optional field", "{ type: string, placeholder: 草稿 }",
         issue_code::kTypeFieldPlaceholderInvalid},
        {"focus is not a boolean", "{ type: string, focus: nope }", issue_code::kTypeFieldFocusInvalid},
        {"focus on a managed field", "{ type: datetime, managed: created, focus: true }",
         issue_code::kTypeFieldFocusInvalid},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const TypeDef bad = field(item.definition);
        REQUIRE(bad.issues.size() == 1);
        // fields: 在第 1 行，字段定义在第 2 行。
        CHECK(bad.issues[0].code == item.code);
        CHECK(bad.issues[0].severity == Issue::Severity::Warning);
        CHECK(bad.issues[0].line == 2);
        // 只是警告：类型照常可用，写错的提示当作没写。
        CHECK(bad.valid());
        CHECK_FALSE(bad.fields[0].ask);
        CHECK_FALSE(bad.fields[0].placeholder.has_value());
        CHECK_FALSE(bad.fields[0].focus);
    }

    // 占位值是新建时写进文件的那个值，得是一段单行文字。
    const TypeDef lines = loadType(
        "x", "fields:\n  f:\n    type: string\n    required: true\n    placeholder: |\n      两\n      行\n", "types/x.yaml");
    CHECK(lines.valid());
    REQUIRE(lines.issues.size() == 1);
    CHECK(lines.issues[0].code == issue_code::kTypeFieldPlaceholderInvalid);
    CHECK(lines.issues[0].line == 5);
    CHECK_FALSE(lines.fields[0].placeholder.has_value());

    // 焦点只能落在一栏上：第一个字段留着，多出来的那个不生效。
    const TypeDef twice = loadType("x",
                                   "fields:\n"                            // 1
                                   "  a: { type: string, focus: true }\n"   // 2
                                   "  b: { type: string, focus: true }\n",  // 3
                                   "types/x.yaml");
    CHECK(twice.valid());
    REQUIRE(twice.issues.size() == 1);
    CHECK(twice.issues[0].code == issue_code::kTypeFieldFocusInvalid);
    CHECK(twice.issues[0].line == 3);
    CHECK(twice.fields[0].focus);
    CHECK_FALSE(twice.fields[1].focus);

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    test::TempDir dir;
    dir.write("types/x.yaml", "label: 名字\nfields:\n  f: { type: string, focus: sure }\n");
    Library library(dir.path);
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeFieldFocusInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("'trace' says what kind of relation a reference is, and bad ones only warn") {
    const auto traceOf = [](const std::string& definition) { return field(definition).fields[0].trace; };
    CHECK(traceOf("{ type: ref, trace: derive }") == std::optional<Trace>(Trace::Derive));
    CHECK(traceOf("{ type: refs, trace: depends }") == std::optional<Trace>(Trace::Depends));
    CHECK(traceOf("{ type: ref, trace: related }") == std::optional<Trace>(Trace::Related));
    CHECK(traceOf("{ type: refs, trace: affects }") == std::optional<Trace>(Trace::Affects));
    CHECK(traceOf("{ type: ref }") == std::nullopt);
    CHECK(traceOf("{ type: ref, trace: ~ }") == std::nullopt);  // 没写值等于没写
    CHECK(traceName(Trace::Related) == "related");
    CHECK(traceName(Trace::Affects) == "affects");

    struct Case {
        const char* name;
        std::string definition;
    };
    const Case cases[] = {
        {"unknown kind", "{ type: ref, trace: blocks }"},
        {"not a scalar", "{ type: ref, trace: [derive] }"},
        {"on a string field", "{ type: string, trace: derive }"},
        {"on an enum field", "{ type: enum, values: [a], trace: related }"},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const TypeDef bad = field(item.definition);
        REQUIRE(bad.issues.size() == 1);
        // fields: 在第 1 行，字段定义在第 2 行。
        CHECK(bad.issues[0].code == issue_code::kTypeFieldTraceInvalid);
        CHECK(bad.issues[0].severity == Issue::Severity::Warning);
        CHECK(bad.issues[0].line == 2);
        REQUIRE(bad.issues[0].params.size() == 1);
        CHECK(bad.issues[0].params[0].first == "field");
        CHECK(bad.issues[0].params[0].second == "f");
        // 只是警告：类型照常可用，写错的声明当作没写。
        CHECK(bad.valid());
        CHECK_FALSE(bad.fields[0].trace.has_value());
    }

    // 字段的类型自己都没读出来时不再报：那个错误已经报过一遍。
    const TypeDef broken = field("{ trace: derive }");
    REQUIRE(broken.issues.size() == 1);
    CHECK(broken.issues[0].code == issue_code::kTypeFieldInvalid);

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    test::TempDir dir;
    dir.write("types/x.yaml", "fields:\n  f: { type: string, trace: derive }\n");
    Library library(dir.path);
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeFieldTraceInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("'done' lists the enum values that count as finished, and bad ones only warn") {
    using Values = std::optional<std::vector<std::string>>;
    const auto doneOf = [](const std::string& definition) { return field(definition).fields[0].done; };
    CHECK(doneOf("{ type: enum, values: [a, b], done: [b] }") == Values(std::vector<std::string>{"b"}));
    // 重复的取值只算一次。
    CHECK(doneOf("{ type: enum, values: [a, b], done: [a, a] }") == Values(std::vector<std::string>{"a"}));
    // 空列表也是声明：没有取值算做完。
    CHECK(doneOf("{ type: enum, values: [a, b], done: [] }") == Values(std::vector<std::string>{}));
    CHECK(doneOf("{ type: enum, values: [a, b] }") == std::nullopt);
    CHECK(doneOf("{ type: enum, values: [a, b], done: ~ }") == std::nullopt);

    // 写在非枚举字段上。
    const TypeDef text = field("{ type: string, done: [a] }");
    REQUIRE(text.issues.size() == 1);
    CHECK(text.issues[0].code == issue_code::kTypeEnumDoneInvalid);
    CHECK(text.issues[0].severity == Issue::Severity::Warning);
    CHECK(text.valid());
    CHECK_FALSE(text.fields[0].done.has_value());

    // 不是列表。
    const TypeDef scalar = field("{ type: enum, values: [a], done: a }");
    REQUIRE(scalar.issues.size() == 1);
    CHECK(scalar.issues[0].code == issue_code::kTypeEnumDoneInvalid);
    CHECK(scalar.issues[0].line == 2);
    CHECK_FALSE(scalar.fields[0].done.has_value());

    // 有取值不在取值表里：报到那一项，整份当作没写。
    const TypeDef outside = loadType(
        "x",
        "fields:\n"              // 1
        "  f:\n"                 // 2
        "    type: enum\n"       // 3
        "    values: [a, b]\n"   // 4
        "    done: [a, nope]\n",  // 5
        "types/x.yaml");
    CHECK(outside.valid());
    REQUIRE(outside.issues.size() == 1);
    CHECK(outside.issues[0].code == issue_code::kTypeEnumDoneInvalid);
    CHECK(outside.issues[0].severity == Issue::Severity::Warning);
    CHECK(outside.issues[0].line == 5);
    REQUIRE(outside.issues[0].params.size() == 2);
    CHECK(outside.issues[0].params[0] == Issue::Param("field", "f"));
    CHECK(outside.issues[0].params[1] == Issue::Param("value", "nope"));
    CHECK_FALSE(outside.fields[0].done.has_value());

    // 取值表自己有问题、字段的类型没读出来时都不查：那个错误已经报过一遍。
    const TypeDef noValues = field("{ type: enum, done: [a] }");
    REQUIRE(noValues.issues.size() == 1);
    CHECK(noValues.issues[0].code == issue_code::kTypeEnumNoValues);
    const TypeDef unknown = field("{ done: [a] }");
    REQUIRE(unknown.issues.size() == 1);
    CHECK(unknown.issues[0].code == issue_code::kTypeFieldInvalid);

    // 警告也进配置问题的汇总。
    test::TempDir dir;
    dir.write("types/x.yaml", "fields:\n  f: { type: string, done: [a] }\n");
    Library library(dir.path);
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeEnumDoneInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("'dropped' lists the enum values that are withdrawn, and bad ones only warn") {
    using Values = std::optional<std::vector<std::string>>;
    const auto droppedOf = [](const std::string& definition) { return field(definition).fields[0].dropped; };
    CHECK(droppedOf("{ type: enum, values: [a, b], dropped: [b] }") == Values(std::vector<std::string>{"b"}));
    // 重复的取值只算一次。
    CHECK(droppedOf("{ type: enum, values: [a, b], dropped: [a, a] }") == Values(std::vector<std::string>{"a"}));
    // 空列表也是声明：没有取值算作废。
    CHECK(droppedOf("{ type: enum, values: [a, b], dropped: [] }") == Values(std::vector<std::string>{}));
    CHECK(droppedOf("{ type: enum, values: [a, b] }") == std::nullopt);
    CHECK(droppedOf("{ type: enum, values: [a, b], dropped: ~ }") == std::nullopt);

    // 写在非枚举字段上。
    const TypeDef text = field("{ type: string, dropped: [a] }");
    REQUIRE(text.issues.size() == 1);
    CHECK(text.issues[0].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(text.issues[0].severity == Issue::Severity::Warning);
    CHECK(text.valid());
    CHECK_FALSE(text.fields[0].dropped.has_value());

    // 不是列表。
    const TypeDef scalar = field("{ type: enum, values: [a], dropped: a }");
    REQUIRE(scalar.issues.size() == 1);
    CHECK(scalar.issues[0].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(scalar.issues[0].line == 2);
    CHECK_FALSE(scalar.fields[0].dropped.has_value());

    // 有取值不在取值表里：报到那一项，整份当作没写。
    const TypeDef outside = loadType(
        "x",
        "fields:\n"                    // 1
        "  f:\n"                       // 2
        "    type: enum\n"             // 3
        "    values: [a, b]\n"         // 4
        "    dropped: [a, nope]\n",    // 5
        "types/x.yaml");
    CHECK(outside.valid());
    REQUIRE(outside.issues.size() == 1);
    CHECK(outside.issues[0].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(outside.issues[0].severity == Issue::Severity::Warning);
    CHECK(outside.issues[0].line == 5);
    REQUIRE(outside.issues[0].params.size() == 2);
    CHECK(outside.issues[0].params[0] == Issue::Param("field", "f"));
    CHECK(outside.issues[0].params[1] == Issue::Param("value", "nope"));
    CHECK_FALSE(outside.fields[0].dropped.has_value());

    // 和 done 列了同一个取值：判断就说不清了，整份 dropped 当作没写，报到那个取值。
    const TypeDef clash = loadType(
        "x",
        "fields:\n"                    // 1
        "  f:\n"                       // 2
        "    type: enum\n"             // 3
        "    values: [a, b]\n"         // 4
        "    done: [b]\n"              // 5
        "    dropped: [a, b]\n",       // 6
        "types/x.yaml");
    CHECK(clash.valid());
    REQUIRE(clash.issues.size() == 1);
    CHECK(clash.issues[0].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(clash.issues[0].severity == Issue::Severity::Warning);
    CHECK(clash.issues[0].line == 6);
    REQUIRE(clash.issues[0].params.size() == 2);
    CHECK(clash.issues[0].params[0] == Issue::Param("field", "f"));
    CHECK(clash.issues[0].params[1] == Issue::Param("value", "b"));
    REQUIRE(clash.fields[0].done.has_value());
    CHECK_FALSE(clash.fields[0].dropped.has_value());

    // 两个枚举字段都写了 dropped：一篇算不算作废就说不清了。两份都不算，不保留第一个，各报一条；
    // 没有生命周期字段，两个 done 各管各的进展。
    const TypeDef twice = loadType(
        "x",
        "fields:\n"                                              // 1
        "  f: { type: enum, values: [a, b], done: [a], dropped: [b] }\n"   // 2
        "  g: { type: enum, values: [c, d], dropped: [d] }\n",           // 3
        "types/x.yaml");
    CHECK(twice.valid());
    REQUIRE(twice.issues.size() == 2);
    CHECK(twice.issues[0].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(twice.issues[0].severity == Issue::Severity::Warning);
    CHECK(twice.issues[0].line == 2);
    CHECK(twice.issues[0].params.size() == 1);
    CHECK(twice.issues[0].params[0] == Issue::Param("field", "f"));
    CHECK(twice.issues[1].code == issue_code::kTypeEnumDroppedInvalid);
    CHECK(twice.issues[1].line == 3);
    CHECK_FALSE(twice.fields[0].dropped.has_value());
    CHECK_FALSE(twice.fields[1].dropped.has_value());
    REQUIRE(twice.fields[0].done.has_value());
    CHECK(twice.lifecycleField() == nullptr);
    CHECK(twice.progressFields().size() == 1);

    // 取值表自己有问题、字段的类型没读出来时都不查：那个错误已经报过一遍。
    const TypeDef noValues = field("{ type: enum, dropped: [a] }");
    REQUIRE(noValues.issues.size() == 1);
    CHECK(noValues.issues[0].code == issue_code::kTypeEnumNoValues);
    const TypeDef unknown = field("{ dropped: [a] }");
    REQUIRE(unknown.issues.size() == 1);
    CHECK(unknown.issues[0].code == issue_code::kTypeFieldInvalid);

    // 警告也进配置问题的汇总。
    test::TempDir dir2;
    dir2.write("types/x.yaml", "fields:\n  f: { type: string, dropped: [a] }\n");
    Library library2(dir2.path);
    std::size_t reported = 0;
    for (const Issue& issue : library2.info(true).issues) {
        if (issue.code == issue_code::kTypeEnumDroppedInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("'independent' names the two fields whose values should not overlap, and bad ones only warn") {
    const FieldDef reviewed = field("{ type: refs, independent: { by: reviewer, from: author } }").fields[0];
    REQUIRE(reviewed.independent.has_value());
    CHECK(reviewed.independent->by == "reviewer");
    CHECK(reviewed.independent->from == "author");
    CHECK(reviewed.independentLine == 2);
    CHECK_FALSE(field("{ type: ref }").fields[0].independent.has_value());

    // 形状不对的，单个类型文件里就判得了。
    struct Case {
        const char* name;
        const char* definition;
    };
    const Case cases[] = {
        {"not a mapping", "{ type: ref, independent: reviewer }"},
        {"by is missing", "{ type: ref, independent: { from: author } }"},
        {"from is not a field name", "{ type: ref, independent: { by: reviewer, from: [author] } }"},
        {"on a string field", "{ type: string, independent: { by: reviewer, from: author } }"},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const TypeDef bad = field(item.definition);
        REQUIRE(bad.issues.size() == 1);
        CHECK(bad.issues[0].code == issue_code::kTypeFieldIndependentInvalid);
        CHECK(bad.issues[0].severity == Issue::Severity::Warning);
        // 只是警告：类型照常可用，写错的声明当作没写。
        CHECK(bad.valid());
        CHECK_FALSE(bad.fields[0].independent.has_value());
    }

    // 两个字段名是不是真的字段，要到所有类型读齐了才判得准：by 是本类型的，from 是被指向的那个类型的。
    test::TempDir dir;
    dir.write("types/item.yaml", "fields:\n  author: { type: strings }\n  size: { type: number }\n");
    dir.write("types/review.yaml",
              "fields:\n"                                                                            // 1
              "  reviewer: { type: strings }\n"                                                      // 2
              "  ok: { type: refs, of: item, independent: { by: reviewer, from: author } }\n"        // 3
              "  no_by: { type: refs, of: item, independent: { by: checker, from: author } }\n"       // 4
              "  no_from: { type: refs, of: item, independent: { by: reviewer, from: owner } }\n"     // 5
              "  not_text: { type: refs, of: item, independent: { by: reviewer, from: size } }\n"     // 6
              "  no_of: { type: refs, independent: { by: reviewer, from: reviewer } }\n"              // 7
              "  bad_of: { type: refs, of: nope, independent: { by: checker, from: author } }\n");    // 8
    Library library(dir.path);
    const std::optional<TypeDef> review = library.type("review", true);
    REQUIRE(review.has_value());
    CHECK(review->valid());
    REQUIRE(review->field("ok")->independent.has_value());
    CHECK(review->field("ok")->independent->from == "author");

    const auto param = [](const Issue& issue, std::string_view key) {
        for (const auto& [name, value] : issue.params) {
            if (name == key) return value;
        }
        return std::string();
    };
    std::vector<const Issue*> warnings;
    for (const Issue& issue : review->issues) {
        if (issue.code == issue_code::kTypeFieldIndependentInvalid) warnings.push_back(&issue);
    }
    REQUIRE(warnings.size() == 3);
    // 每条说清是哪一个名字不对。
    CHECK(param(*warnings[0], "field") == "no_by");
    CHECK(param(*warnings[0], "independent") == "checker");
    CHECK(param(*warnings[1], "field") == "no_from");
    CHECK(param(*warnings[1], "independent") == "owner");
    CHECK(param(*warnings[2], "field") == "not_text");
    CHECK(param(*warnings[2], "independent") == "size");
    CHECK(warnings[0]->line > 0);
    // 没写 of 的引用指向自己的类型：from 在本类型里找得住，是声明。
    CHECK(review->field("no_of")->independent.has_value());
    // of 指向的类型不存在时上面已经为 of 报过，这里不再报一遍。
    for (const Issue& issue : review->issues) {
        if (param(issue, "field") == "bad_of") CHECK(issue.code == issue_code::kTypeFieldOfInvalid);
    }

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeFieldIndependentInvalid) ++reported;
    }
    CHECK(reported == 3);
}

TEST_CASE("keys the engine does not interpret pass through with their line numbers") {
    const TypeDef type = loadType(
        "x",
        "label: { zh-CN: 任务, en: Task }\n"                    // 1
        "bodyTemplate: |\n"                                      // 2
        "  ## 描述\n"                                             // 3
        "  这里是中文说明，占到第二行。\n"                            // 4
        "sections: [描述, 验收标准]\n"                             // 5
        "semantics: trace/v1\n"                                  // 6
        "unknownTop: hello\n"                                    // 7
        "fields:\n"                                              // 8
        "  target:\n"                                            // 9
        "    type: refs\n"                                       // 10
        "    of: x\n"                                            // 11
        "    symmetric: true\n"                                  // 12
        "    trace: related\n"                                   // 13
        "    independent: { by: reviewer, from: author }\n"      // 14
        "    ask: true\n"                                        // 15
        "  state: { type: enum, values: [todo, done], done: [done] }\n",  // 16
        "types/x.yaml");
    REQUIRE(type.issues.empty());
    CHECK(type.valid());

    // 类型一级：label、sections、attachments、bodyTemplate、fields 之外的键都透传，行号是键自己的行。
    REQUIRE(type.extensions.isMapping());
    REQUIRE(type.extensions.mapping.size() == 2);
    REQUIRE(type.extensionLines.size() == 2);
    const FieldValue* semantics = type.extensions.find("semantics");
    REQUIRE(semantics != nullptr);
    CHECK(semantics->text == "trace/v1");
    const FieldValue* unknownTop = type.extensions.find("unknownTop");
    REQUIRE(unknownTop != nullptr);
    CHECK(unknownTop->text == "hello");
    CHECK(type.extensionLines.at("semantics") == 6);
    CHECK(type.extensionLines.at("unknownTop") == 7);

    // 字段一级：核心键不透传；已有的声明照旧解析，同时也透传一份。前面有中文和多行的 YAML 时行号仍然准。
    REQUIRE(type.fields.size() == 2);
    const FieldDef& target = type.fields[0];
    CHECK(target.symmetric);
    CHECK(target.trace == std::optional<Trace>(Trace::Related));
    REQUIRE(target.independent.has_value());
    CHECK(target.independent->by == "reviewer");
    CHECK(target.ask);
    REQUIRE(target.extensions.isMapping());
    REQUIRE(target.extensions.mapping.size() == 3);
    REQUIRE(target.extensionLines.size() == 3);
    CHECK(target.extensionLines.at("trace") == 13);
    CHECK(target.extensionLines.at("independent") == 14);
    CHECK(target.extensionLines.at("ask") == 15);
    const FieldValue* independent = target.extensions.find("independent");
    REQUIRE(independent != nullptr);
    CHECK(independent->isMapping());
    const FieldValue* by = independent->find("by");
    REQUIRE(by != nullptr);
    CHECK(by->text == "reviewer");
    const FieldValue* ask = target.extensions.find("ask");
    REQUIRE(ask != nullptr);
    CHECK(ask->text == "true");
    CHECK(target.extensions.find("type") == nullptr);
    CHECK(target.extensions.find("of") == nullptr);
    CHECK(target.extensions.find("symmetric") == nullptr);

    // 键后没写东西的也收：值是 null。
    const TypeDef emptyValue = loadType("x", "custom:\nfields:\n  f: { type: string }\n", "types/x.yaml");
    REQUIRE(emptyValue.valid());
    const FieldValue* custom = emptyValue.extensions.find("custom");
    REQUIRE(custom != nullptr);
    CHECK(custom->isNull());
    CHECK(emptyValue.extensionLines.at("custom") == 1);

    // 没有扩展键时是空映射。
    const TypeDef bare = field("{ type: string }");
    CHECK(bare.fields[0].extensions.isMapping());
    CHECK(bare.fields[0].extensions.mapping.empty());
    CHECK(bare.fields[0].extensionLines.empty());
    CHECK(bare.extensions.isMapping());
    CHECK(bare.extensions.mapping.empty());
    CHECK(bare.extensionLines.empty());
}

TEST_CASE("'symmetric' marks a reference as bidirectional, and bad ones only warn") {
    CHECK(field("{ type: ref, symmetric: true }").fields[0].symmetric);
    CHECK_FALSE(field("{ type: refs, symmetric: false }").fields[0].symmetric);
    CHECK_FALSE(field("{ type: ref }").fields[0].symmetric);
    // 和 trace 并存：两个都写时都成立。
    const TypeDef both = field("{ type: ref, symmetric: true, trace: related }");
    CHECK(both.issues.empty());
    CHECK(both.fields[0].symmetric);
    CHECK(both.fields[0].trace == std::optional<Trace>(Trace::Related));

    // 键后留空（null）和 trace、done、ask 一样当没写：按 false 处理，也不报警告。
    const TypeDef nullSym = field("{ type: ref, symmetric: ~ }");
    CHECK(nullSym.issues.empty());
    CHECK_FALSE(nullSym.fields[0].symmetric);

    struct Case {
        const char* name;
        std::string definition;
    };
    const Case cases[] = {
        {"not a boolean", "{ type: ref, symmetric: sure }"},
        {"not a scalar", "{ type: ref, symmetric: [true] }"},
        {"on a string field", "{ type: string, symmetric: true }"},
        {"on an enum field", "{ type: enum, values: [a], symmetric: true }"},
        {"on a managed field", "{ type: datetime, managed: created, symmetric: true }"},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const TypeDef bad = field(item.definition);
        REQUIRE(bad.issues.size() == 1);
        CHECK(bad.issues[0].code == issue_code::kTypeFieldSymmetricInvalid);
        CHECK(bad.issues[0].severity == Issue::Severity::Warning);
        // fields: 在第 1 行，字段定义在第 2 行。
        CHECK(bad.issues[0].line == 2);
        REQUIRE(bad.issues[0].params.size() == 1);
        CHECK(bad.issues[0].params[0].first == "field");
        CHECK(bad.issues[0].params[0].second == "f");
        // 只是警告：类型照常可用，写错的声明按 false 处理。
        CHECK(bad.valid());
        CHECK_FALSE(bad.fields[0].symmetric);
    }

    // 字段的类型自己都没读出来时不再报：那个错误已经报过一遍。
    const TypeDef broken = field("{ symmetric: true }");
    REQUIRE(broken.issues.size() == 1);
    CHECK(broken.issues[0].code == issue_code::kTypeFieldInvalid);

    // 警告也进配置问题的汇总，tickink check 和设置页靠它。
    test::TempDir dir;
    dir.write("types/x.yaml", "fields:\n  f: { type: string, symmetric: true }\n");
    Library library(dir.path);
    std::size_t reported = 0;
    for (const Issue& issue : library.info(true).issues) {
        if (issue.code == issue_code::kTypeFieldSymmetricInvalid) ++reported;
    }
    CHECK(reported == 1);
}

TEST_CASE("declared hints and trace declarations also pass through, and their codes still warn") {
    // 写错的声明照旧发各自的问题码，同时原样透传一份给界面；透传的是文件里的原值，不看对错。
    const TypeDef badAsk = field("{ type: string, ask: sure }");
    REQUIRE(badAsk.issues.size() == 1);
    CHECK(badAsk.issues[0].code == issue_code::kTypeFieldAskInvalid);
    const FieldValue* ask = badAsk.fields[0].extensions.find("ask");
    REQUIRE(ask != nullptr);
    CHECK(ask->text == "sure");
    CHECK(badAsk.fields[0].extensionLines.at("ask") == 2);

    const TypeDef badFocus = field("{ type: string, focus: sure }");
    REQUIRE(badFocus.issues.size() == 1);
    CHECK(badFocus.issues[0].code == issue_code::kTypeFieldFocusInvalid);
    CHECK(badFocus.fields[0].extensions.find("focus") != nullptr);

    const TypeDef badTrace = field("{ type: string, trace: derive }");
    REQUIRE(badTrace.issues.size() == 1);
    CHECK(badTrace.issues[0].code == issue_code::kTypeFieldTraceInvalid);
    const FieldValue* trace = badTrace.fields[0].extensions.find("trace");
    REQUIRE(trace != nullptr);
    CHECK(trace->text == "derive");

    const TypeDef badDone = field("{ type: string, done: [a] }");
    REQUIRE(badDone.issues.size() == 1);
    CHECK(badDone.issues[0].code == issue_code::kTypeEnumDoneInvalid);
    const FieldValue* done = badDone.fields[0].extensions.find("done");
    REQUIRE(done != nullptr);
    CHECK(done->isSequence());
    REQUIRE(done->sequence.size() == 1);
    CHECK(done->sequence[0].text == "a");

    const TypeDef badDropped = field("{ type: string, dropped: [a] }");
    CHECK(find(badDropped.issues, issue_code::kTypeEnumDroppedInvalid) != nullptr);
    CHECK(badDropped.fields[0].extensions.find("dropped") != nullptr);

    const TypeDef badIndependent = field("{ type: string, independent: { by: reviewer, from: author } }");
    CHECK(find(badIndependent.issues, issue_code::kTypeFieldIndependentInvalid) != nullptr);
    CHECK(badIndependent.fields[0].extensions.find("independent") != nullptr);

    const TypeDef badPlaceholder = field("{ type: string, required: true, placeholder: '' }");
    CHECK(find(badPlaceholder.issues, issue_code::kTypeFieldPlaceholderInvalid) != nullptr);
    const FieldValue* placeholder = badPlaceholder.fields[0].extensions.find("placeholder");
    REQUIRE(placeholder != nullptr);
    CHECK(placeholder->text.empty());
}

TEST_CASE("'role', 'passed' and 'evidence' are no longer read: left in an old type file they do nothing and say nothing") {
    // 声明只剩 done、dropped 和 trace。旧库里还留着这几行时照常加载：不报，也不再起作用。
    // passed 要改成 done 才还有进展；怎么跟上见 tracker README 的迁移一节。
    const TypeDef legacy = loadType(
        "x",
        "fields:\n"
        "  state: { type: enum, role: lifecycle, values: [open, closed, voided], done: [closed], dropped: [voided] }\n"
        "  result: { type: enum, role: verdict, values: [pass, fail], passed: [pass] }\n"
        "  items: { type: refs, of: x, trace: derive, evidence: settled }\n",
        "types/x.yaml");
    REQUIRE(legacy.valid());
    CHECK(legacy.issues.empty());
    // 生命周期字段是推出来的，那一行 role 没有参与。
    REQUIRE(legacy.lifecycleField() != nullptr);
    CHECK(legacy.lifecycleField()->name == "state");
    // 结论字段写的是 passed：没有 done，就没有它的进展。
    REQUIRE(legacy.progressFields().size() == 1);
    CHECK(legacy.progressFields()[0]->name == "state");
    CHECK(legacy.field("items")->trace == Trace::Derive);
}

TEST_CASE("attachment directories are validated") {
    const auto attachments = [](const std::string& path) {
        return loadType("x", "attachments: " + path + "\nfields: {}\n", "types/x.yaml");
    };
    for (const char* bad : {"/abs", "../out", "types", "types/task", ".hidden", "tasks/.hidden", "tasks\\assets", "a//b",
                            "CON", "tasks/CON/a", "tasks/a."}) {
        INFO(bad);
        const TypeDef type = attachments(bad);
        REQUIRE(find(type.issues, issue_code::kTypeAttachmentsInvalid) != nullptr);
        CHECK_FALSE(type.valid());
    }
    // 结尾的空格和冒号要加引号才写得进 YAML。
    CHECK(find(attachments("\"tasks/a \"").issues, issue_code::kTypeAttachmentsInvalid) != nullptr);
    CHECK(find(attachments("\"tasks/a:\"").issues, issue_code::kTypeAttachmentsInvalid) != nullptr);
    CHECK(attachments("tasks/assets").attachments == std::optional<std::string>("tasks/assets"));
    CHECK(attachments("files/图片").valid());
}

TEST_CASE("type files that cannot be parsed are reported") {
    const TypeDef broken = loadType("x", "fields:\n  f: { type: string\n", "types/x.yaml");
    REQUIRE(find(broken.issues, issue_code::kTypeYamlSyntax) != nullptr);

    const TypeDef notMapping = loadType("x", "- a\n", "types/x.yaml");
    REQUIRE(find(notMapping.issues, issue_code::kTypeNotMapping) != nullptr);

    const TypeDef badName = loadType("Task", "fields: {}\n", "types/Task.yaml");
    REQUIRE(find(badName.issues, issue_code::kTypeNameInvalid) != nullptr);

    const TypeDef empty = loadType("x", "", "types/x.yaml");
    CHECK_FALSE(empty.valid());

    const TypeDef noFields = loadType("x", "label: 名字\n", "types/x.yaml");
    CHECK(noFields.valid());
}

TEST_CASE("values are checked against field types") {
    const FieldDef text = field("{ type: string }").fields[0];
    CHECK(conformsToType(ConfigValue::makeScalar("a b", ScalarStyle::Plain, 0), FieldType::String, text));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("a\nb", ScalarStyle::Plain, 0), FieldType::String, text));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("", ScalarStyle::Plain, 0), FieldType::String, text));
    CHECK(conformsToType(ConfigValue::makeScalar("", ScalarStyle::DoubleQuoted, 0), FieldType::String, text));
    // 制表符能写进 YAML，别的控制字符不能。
    CHECK(conformsToType(ConfigValue::makeScalar("a\tb", ScalarStyle::Plain, 0), FieldType::String, text));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("a\x01" "b", ScalarStyle::Plain, 0), FieldType::String, text));

    const TypeDef enums = field("{ type: enum, values: [a, b] }");
    CHECK(conformsToType(ConfigValue::makeScalar("a", ScalarStyle::Plain, 0), FieldType::Enum, enums.fields[0]));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("c", ScalarStyle::Plain, 0), FieldType::Enum, enums.fields[0]));

    // 引用和引用列表的每一项都是一段单行文字，和字符串同一条规则。
    const TypeDef ref = field("{ type: ref }");
    CHECK(conformsToType(ConfigValue::makeScalar("T-0001", ScalarStyle::Plain, 0), FieldType::Ref, ref.fields[0]));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("T-0001\n\n\n", ScalarStyle::Plain, 0), FieldType::Ref, ref.fields[0]));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("T-0001\x7F", ScalarStyle::Plain, 0), FieldType::Ref, ref.fields[0]));

    const TypeDef refs = field("{ type: refs }");
    ConfigValue list;
    list.kind = ConfigValue::Kind::Sequence;
    list.sequence.push_back(ConfigValue::makeScalar("T-0001", ScalarStyle::Plain, 0));
    CHECK(conformsToType(list, FieldType::Refs, refs.fields[0]));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("T-0001", ScalarStyle::Plain, 0), FieldType::Refs, refs.fields[0]));
    list.sequence.push_back(ConfigValue::makeScalar("T-0002\n", ScalarStyle::Plain, 0));
    CHECK_FALSE(conformsToType(list, FieldType::Refs, refs.fields[0]));

    // judgment：一句话“all <类型> [of <锚点>] [if] <P>”，按单个空格切词，只认形状。
    CHECK(fieldName(FieldType::Judgment) == "judgment");
    CHECK(parseFieldType("judgment") == std::optional<FieldType>(FieldType::Judgment));
    CHECK(parseFieldType("condition") == std::optional<FieldType>(FieldType::Judgment));
    CHECK(judgmentProblemName(JudgmentProblem::Relation) == "relation");
    CHECK(quantifierName(Quantifier::Any) == "any");
    const FieldDef condition = field("{ type: condition }").fields[0];
    const auto fits = [&](std::string_view text) {
        return conformsToType(ConfigValue::makeScalar(std::string(text), ScalarStyle::Plain, 0), FieldType::Judgment,
                              condition);
    };
    for (const std::string_view good :
         {"all plan state in approved", "any task of milestone state in done", "all sysreq has hlr.source",
          "all code_unit has review.target where state in approved", "all milestone has criterion.milestone",
          "all task state in todo,doing", "any task if has depends where state in done", "all t has f",
          "all task of milestone if state in todo", "all task if has milestone", "all plan if state in approved",
          "all task of milestone if has criterion.milestone where state in active",
          // 字段恰好叫关键字：按位置读，不和关键字混淆。
          "all has state in done", "all task of has state in done", "all task in in done"}) {
        INFO(good);
        CHECK(fits(good));
    }
    for (const std::string_view bad : {
             // 旧写法一个都不留。
             "undone task", "uncovered hlr.source", "unset code_unit.implements", "unreferenced a.b", "overlap review.target",
             "cycle task.depends", "unpassed test_result",
             // 量词和空白：大小写、连续的空格、两头的空格、制表符。
             "Undone task state in done", "some task state in done", "ALL task state in done", "all Task state in done",
             "all  task state in done", " all task state in done", "all task state in done ", "all\ttask state in done",
             "all task state in done extra", "", "all", "all task",
             // 形状一：<字段> in <取值>，取值是逗号隔开的标识符，不留空。
             "all task state done", "all task state in", "all task state in ", "all task state in done,", "all task state in ,done",
             "all task state in a,,b", "all task state in Done", "all task state in if-any", "all task state in done,doing extra",
             // 范围：of 后面恰好一个字段名。
             "all task of", "all task of milestone", "all task of milestone.milestone state in done", "all task of _x state in done",
             "all task of milestone of sprint state in done",
             // has：自己的引用字段，或者对面的“类型.字段”。
             "all task has", "all task has milestone.", "all task has .milestone", "all task has criterion.milestone.extra",
             "all task has 9field", "all task has milestone extra",
             // where：<字段> in <取值>，只许一段。
             "all task has milestone where", "all task has milestone where state", "all task has milestone where state in",
             "all task has milestone where state done", "all task has milestone where state in done extra",
             "all task has milestone where state in done where state in done", "all task has milestone where state in done if-any extra",
             // if：紧跟在类型或者范围后面，后面还得有 P。旧写法的 if-any 不留。
             "all task if", "all task if if state in done", "all task state in done if", "all task if of milestone state in done",
             "all task if extra state in done", "all task if in done", "all task if-any state in done",
             "all task of milestone if",
         }) {
        INFO(bad);
        CHECK_FALSE(fits(bad));
    }
    // 列表和空值都不行。
    ConfigValue listed;
    listed.kind = ConfigValue::Kind::Sequence;
    listed.sequence.push_back(ConfigValue::makeScalar("all plan state in approved", ScalarStyle::Plain, 0));
    CHECK_FALSE(conformsToType(listed, FieldType::Judgment, condition));
    CHECK_FALSE(conformsToType(ConfigValue{}, FieldType::Judgment, condition));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("", ScalarStyle::Plain, 0), FieldType::Judgment, condition));

    // 切出来的各段：三种形状各一句。
    const std::optional<JudgmentTarget> plain = parseJudgmentTarget("all plan state in approved");
    REQUIRE(plain.has_value());
    CHECK(plain->quantifier == Quantifier::All);
    CHECK(plain->shape == JudgmentShape::Field);
    CHECK(plain->type == "plan");
    CHECK(plain->field == "state");
    CHECK(plain->values == std::vector<std::string>{"approved"});
    CHECK(plain->scope.empty());
    CHECK(plain->whereField.empty());
    CHECK_FALSE(plain->ifAny);
    const std::optional<JudgmentTarget> link = parseJudgmentTarget("any task of milestone has depends where state in todo,doing");
    REQUIRE(link.has_value());
    CHECK(link->quantifier == Quantifier::Any);
    CHECK(link->shape == JudgmentShape::Link);
    CHECK(link->type == "task");
    CHECK(link->scope == "milestone");
    CHECK(link->field == "depends");
    CHECK(link->whereField == "state");
    CHECK(link->values == std::vector<std::string>{"todo", "doing"});
    CHECK(link->fromType.empty());
    CHECK(link->fromField.empty());
    CHECK_FALSE(link->ifAny);
    const std::optional<JudgmentTarget> incoming =
        parseJudgmentTarget("all task of milestone if has review.target where state in approved");
    REQUIRE(incoming.has_value());
    CHECK(incoming->shape == JudgmentShape::Incoming);
    CHECK(incoming->scope == "milestone");
    CHECK(incoming->fromType == "review");
    CHECK(incoming->fromField == "target");
    CHECK(incoming->field.empty());
    CHECK(incoming->whereField == "state");
    CHECK(incoming->ifAny);

    // 类型文件里的默认值也按这条规则查。
    const TypeDef withDefault = field("{ type: condition, default: all plan state in approved }");
    REQUIRE(withDefault.valid());
    REQUIRE(withDefault.fields[0].default_.has_value());
    CHECK(withDefault.fields[0].default_->text == "all plan state in approved");
    const TypeDef badDefault = field("{ type: condition, default: undone task }");
    REQUIRE_FALSE(badDefault.valid());
    REQUIRE(badDefault.issues.size() == 1);
    CHECK(badDefault.issues[0].code == issue_code::kTypeFieldDefaultInvalid);
}

TEST_CASE("strings is a list of single-line non-empty values, and a single value counts as one item") {
    using Items = std::optional<std::vector<std::string>>;
    const auto sequence = [](std::vector<std::string> items) {
        ConfigValue value;
        value.kind = ConfigValue::Kind::Sequence;
        for (std::string& item : items) value.sequence.push_back(ConfigValue::makeScalar(std::move(item), ScalarStyle::Plain, 0));
        return value;
    };

    const TypeDef type = field("{ type: strings, default: [a, b] }");
    REQUIRE(type.valid());
    const FieldDef& list = type.fields[0];
    CHECK(list.type == FieldType::Strings);
    CHECK(fieldName(FieldType::Strings) == "strings");
    CHECK(parseFieldType("strings") == std::optional<FieldType>(FieldType::Strings));
    // 默认值也按这条规则查。
    REQUIRE(list.default_.has_value());
    CHECK(list.default_->kind == FieldValue::Kind::Sequence);
    REQUIRE(list.default_->sequence.size() == 2);
    CHECK(list.default_->sequence[0].text == "a");
    CHECK(list.default_->sequence[1].text == "b");
    CHECK(field("{ type: strings, default: bob }").valid());
    REQUIRE_FALSE(field("{ type: strings, default: [a, ''] }").valid());

    // 列表、空列表和单个值都行。refs 不一样，它的单个值不算。
    CHECK(conformsToType(sequence({"a", "b c"}), FieldType::Strings, list));
    CHECK(conformsToType(sequence({}), FieldType::Strings, list));
    CHECK(conformsToType(ConfigValue::makeScalar("Zhang San", ScalarStyle::Plain, 0), FieldType::Strings, list));
    CHECK(sequence({"a", "b"}).stringItems() == Items(std::vector<std::string>{"a", "b"}));
    CHECK(sequence({}).stringItems() == Items(std::vector<std::string>{}));
    CHECK(ConfigValue::makeScalar("Zhang San", ScalarStyle::Plain, 0).stringItems() ==
          Items(std::vector<std::string>{"Zhang San"}));

    // 空项、跨行的项、带控制字符的项、嵌套的列表和没有值都不行。
    CHECK_FALSE(conformsToType(sequence({"a", ""}), FieldType::Strings, list));
    CHECK_FALSE(conformsToType(sequence({"a\nb"}), FieldType::Strings, list));
    CHECK_FALSE(conformsToType(sequence({"a", "b\x01"}), FieldType::Strings, list));
    ConfigValue nested = sequence({});
    nested.sequence.push_back(sequence({"a"}));
    CHECK_FALSE(conformsToType(nested, FieldType::Strings, list));
    CHECK_FALSE(conformsToType(ConfigValue{}, FieldType::Strings, list));
    CHECK_FALSE(conformsToType(ConfigValue::makeScalar("", ScalarStyle::Plain, 0), FieldType::Strings, list));
    CHECK(sequence({""}).stringItems() == std::nullopt);
    CHECK(ConfigValue{}.stringItems() == std::nullopt);
}

TEST_CASE("scalars are typed by the yaml 1.2 core schema") {
    CHECK(parseBoolean("true").value());
    CHECK_FALSE(parseBoolean("FALSE").value());
    CHECK_FALSE(parseBoolean("yes").has_value());
    CHECK_FALSE(parseBoolean("on").has_value());

    CHECK(parseNumber("42")->integer);
    CHECK(parseNumber("42")->asInteger == 42);
    CHECK(parseNumber("-7")->asInteger == -7);
    CHECK(parseNumber("0x1F")->asInteger == 31);
    CHECK(parseNumber("0o17")->asInteger == 15);
    CHECK_FALSE(parseNumber("1.5")->integer);
    CHECK(parseNumber("1e3")->asReal == 1000.0);
    CHECK_FALSE(parseNumber("1e").has_value());
    CHECK_FALSE(parseNumber(".").has_value());
    CHECK_FALSE(parseNumber("abc").has_value());
    CHECK_FALSE(parseNumber("").has_value());
    CHECK_FALSE(parseNumber("99999999999999999999").has_value());
    CHECK(parseNumber("-9223372036854775808")->asInteger == std::numeric_limits<std::int64_t>::min());
    CHECK_FALSE(parseNumber("-9223372036854775809").has_value());

    CHECK(classifyScalar("~") == ScalarType::Null);
    CHECK(classifyScalar("null") == ScalarType::Null);
    CHECK(classifyScalar("TRUE") == ScalarType::Boolean);
    CHECK(classifyScalar("0012") == ScalarType::Integer);
    CHECK(classifyScalar("1.5") == ScalarType::Float);
    CHECK(classifyScalar("T-0001") == ScalarType::String);
    CHECK(classifyScalar("yes") == ScalarType::String);

    CHECK(isDate("2026-12-20"));
    CHECK(isDate("2024-02-29"));
    CHECK_FALSE(isDate("2026-02-29"));
    CHECK_FALSE(isDate("2026-13-01"));
    CHECK_FALSE(isDate("2026-1-1"));
    CHECK(isDatetime("2026-12-09T05:00:00Z"));
    CHECK_FALSE(isDatetime("2026-12-09T24:00:00Z"));
    CHECK_FALSE(isDatetime("2026-12-09T05:00:00"));
    CHECK_FALSE(isDatetime("2026-12-09 05:00:00Z"));
}

TEST_CASE("document numbers are parsed and compared by their numeric part") {
    REQUIRE(parseDocNumber("T-0001").has_value());
    REQUIRE(parseDocNumber("AB12-0001").has_value());
    REQUIRE(parseDocNumber("TOOLONG-0001").has_value());  // 前缀可以很长
    CHECK(parseDocNumber("T-00001")->digits == "00001");

    // 前缀里带连字符：最后一个连字符之后是序号，之前的全是前缀。
    const std::optional<DocNumber> withFolders = parseDocNumber("REQ-SYS-SW-SECURITY-001");
    REQUIRE(withFolders.has_value());
    CHECK(withFolders->prefix == "REQ-SYS-SW-SECURITY");
    CHECK(withFolders->digits == "001");
    // 子项的编号：前缀本身就是上级的编号。
    CHECK(parseDocNumber("REQ-0001-001")->prefix == "REQ-0001");
    // 序号够不够位数由集合的 idWidth 定，这里只看形状。
    CHECK(parseDocNumber("T-123").has_value());

    for (const char* bad : {"t-0001", "T-0001.md", "TOOLONG-0001.md", "T0001", "T-", "-0001", "T-000a", "1T-0001",
                            "REQ--0001", "REQ--SW-0001", "REQ-SW--0001", "-REQ-0001", "REQ-SW-0001-", "T-0001-x"}) {
        INFO(bad);
        CHECK_FALSE(parseDocNumber(bad).has_value());
    }

    // 去掉前导零才是数：位数不同的补零写法是同一个编号。
    CHECK(significantDigits(*parseDocNumber("REQ-001")) == "1");
    CHECK(significantDigits(*parseDocNumber("REQ-0001")) == "1");
    CHECK(significantDigits(*parseDocNumber("REQ-000")) == "0");
    CHECK(numberKey(*parseDocNumber("REQ-001")) == numberKey(*parseDocNumber("REQ-0001")));
    CHECK(numberKey(*parseDocNumber("REQ-SYS-001")) != numberKey(*parseDocNumber("REQ-001")));

    // 不按字符串比较，否则 T-10000 会排在 T-9999 前面。
    CHECK(compareDocIds("T-9999", "T-10000") < 0);
    CHECK(compareDocIds("T-0002", "T-00010") < 0);
    CHECK(compareDocIds("T-0002", "T-0002") == 0);
    CHECK(compareDocIds("AB12-0001", "T-0001") < 0);  // 前缀按码位比
    CHECK(compareDocIds("REQ-001", "REQ-SYS-001") < 0);  // 前缀按码位比，短的在前
    CHECK(compareDocIds("REQ-SYS-001", "REQ-SYS-010") < 0);  // 同一个前缀按数值比
    // 编号在路径型 id 之前，路径型 id 之间按码位比较。
    CHECK(compareDocIds("T-0001", "~tasks/x.md") < 0);
    CHECK(compareDocIds("~tasks/a.md", "~tasks/b.md") < 0);

    CHECK(isPathDocId("~tasks/会议记录.md"));
    CHECK_FALSE(isPathDocId("T-0001"));
    CHECK(pathDocId("tasks/会议记录.md") == "~tasks/会议记录.md");
}

TEST_CASE("a collection prefix is a prefix part of at most 32 characters") {
    CHECK(isIdPrefix("T"));
    CHECK(isIdPrefix("AB12"));
    CHECK(isIdPrefix("REQ-SYS-SW-SECURITY"));
    CHECK(isIdPrefix("REQ-2026"));
    CHECK_FALSE(isIdPrefix(""));
    CHECK_FALSE(isIdPrefix("t"));
    CHECK_FALSE(isIdPrefix("1T"));
    CHECK_FALSE(isIdPrefix("REQ-"));
    CHECK_FALSE(isIdPrefix("-REQ"));
    CHECK_FALSE(isIdPrefix("REQ--SYS"));
    CHECK_FALSE(isIdPrefix("REQ_SYS"));
    CHECK_FALSE(isIdPrefix("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"));  // 33 个字符
    CHECK(isIdPrefix("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"));         // 32 个
}

TEST_CASE("relative paths are normalized without touching the file system") {
    CHECK(normalizeConfigPath("a/b/c") == std::optional<std::string>("a/b/c"));
    CHECK(normalizeConfigPath("tasks/assets/") == std::optional<std::string>("tasks/assets"));
    CHECK(normalizeConfigPath("a/./b") == std::optional<std::string>("a/b"));
    for (const char* bad : {"", "/a", "a/../b", "..", "a//b", " a", "a ", "a\\b", "C:/x", "a/b:", "CON", "com1.txt",
                            "a/NUL", "a/b.", "a/b "}) {
        INFO(bad);
        CHECK_FALSE(normalizeConfigPath(bad).has_value());
    }

    std::string out;
    REQUIRE(resolveRelative("tasks/官网改版", "../../files/截图.png", out));
    CHECK(out == "files/截图.png");
    REQUIRE(resolveRelative("tasks", "T-0002.md", out));
    CHECK(out == "tasks/T-0002.md");
    REQUIRE(resolveRelative("tasks/a/b", "/files/x.png", out));
    CHECK(out == "files/x.png");
    CHECK_FALSE(resolveRelative("tasks", "../../outside.md", out));
    CHECK_FALSE(resolveRelative("", "", out));

    CHECK(isUnderDirectory("files", "files"));
    CHECK(isUnderDirectory("files/a/b.png", "files"));
    CHECK_FALSE(isUnderDirectory("files2/a.png", "files"));
    CHECK(isUnderDirectory("anything", ""));

    // 地址里的百分号编码：% 加两位十六进制才解码，别处的 % 原样留着。
    CHECK(percentDecode("my%20file.png") == std::optional<std::string>("my file.png"));
    CHECK(percentDecode("%E6%88%AA%E5%9B%BE.png") == std::optional<std::string>("\xE6\x88\xAA\xE5\x9B\xBE.png"));
    CHECK(percentDecode("100%.png") == std::optional<std::string>("100%.png"));
    CHECK(percentDecode("a%2Gb") == std::optional<std::string>("a%2Gb"));
    CHECK(percentDecode("") == std::optional<std::string>(""));
    // 解出来不是合法 UTF-8 的不认。
    CHECK_FALSE(percentDecode("%ff.png").has_value());
    CHECK_FALSE(percentDecode("%E6%88").has_value());
}

TEST_CASE("a document file is told by its extension, whatever the case") {
    // 只做文本判断，不问文件系统：同一个库在区分大小写和不区分大小写的文件系统上答案要一样。
    CHECK(documentStem("T-0001.md") == std::optional<std::string_view>("T-0001"));
    CHECK(documentStem("T-0001.MD") == std::optional<std::string_view>("T-0001"));
    CHECK(documentStem("T-0001.Md") == std::optional<std::string_view>("T-0001"));
    CHECK(documentStem("tasks/官网改版/T-0002.mD") == std::optional<std::string_view>("T-0002"));

    // 别的扩展名、没有扩展名、只有扩展名、临时文件，都不是文档。
    for (const char* name : {"T-0001.txt", "T-0001.markdown", "T-0001", "README", ".md", "T-0001.md.tmp", ""}) {
        INFO(name);
        CHECK_FALSE(documentStem(name).has_value());
    }
}

TEST_CASE("attachments are served inline only for the whitelisted types") {
    CHECK(inlineAttachmentType("png") == std::optional<std::string_view>("image/png"));
    CHECK(inlineAttachmentType("pdf") == std::optional<std::string_view>("application/pdf"));
    // 浏览器会把它们当文档执行，只能下载。
    CHECK_FALSE(inlineAttachmentType("svg").has_value());
    CHECK_FALSE(inlineAttachmentType("html").has_value());
    CHECK_FALSE(inlineAttachmentType("xml").has_value());
    CHECK_FALSE(inlineAttachmentType("").has_value());

    // 上传白名单和提供白名单是同一份名单。
    CHECK(isUploadableExtension("PNG"));
    CHECK(isUploadableExtension("webm"));
    CHECK_FALSE(isUploadableExtension("svg"));
    CHECK_FALSE(isUploadableExtension("zip"));
}

TEST_CASE("utf-8 validation is strict") {
    CHECK(isValidUtf8(""));
    CHECK(isValidUtf8("plain ascii"));
    CHECK(isValidUtf8("中文"));
    CHECK(isValidUtf8("\xF0\x9F\x98\x80"));  // emoji
    CHECK_FALSE(isValidUtf8("\xFF"));
    CHECK_FALSE(isValidUtf8("\xC3"));              // 截断
    CHECK_FALSE(isValidUtf8("\xC0\x80"));          // 过长编码
    CHECK_FALSE(isValidUtf8("\xED\xA0\x80"));      // 代理区
    CHECK_FALSE(isValidUtf8("\xF4\x90\x80\x80"));  // 超出 U+10FFFF

    CHECK(asciiContainsIgnoreCase("Hello", "ell"));
    CHECK(asciiContainsIgnoreCase("Hello", "HELLO"));
    CHECK_FALSE(asciiContainsIgnoreCase("Hello", "world"));
    CHECK(asciiContainsIgnoreCase("任务 T-0001", "t-000"));
    CHECK(asciiEqualIgnoreCase("LocalHost", "localhost"));
}

TEST_CASE("characters yaml cannot hold are told apart from printable text") {
    CHECK_FALSE(hasUnprintableChar(""));
    CHECK_FALSE(hasUnprintableChar("plain ascii，中文，emoji \xF0\x9F\x98\x80，制表符\t也行"));
    CHECK_FALSE(hasUnprintableChar("\xC2\x85"));         // U+0085
    CHECK_FALSE(hasUnprintableChar("\xC2\xA0"));         // U+00A0，不换行空格
    CHECK_FALSE(hasUnprintableChar("\xEF\xBF\xBD"));     // U+FFFD，替换字符

    // 换行也在其中：单行的字段不要它。
    CHECK(hasUnprintableChar("a\nb"));
    CHECK(hasUnprintableChar("a\rb"));
    CHECK(hasUnprintableChar("a\x01" "b"));
    CHECK(hasUnprintableChar("a\x1F" "b"));
    CHECK(hasUnprintableChar("a\x7F" "b"));
    CHECK(hasUnprintableChar("\xC2\x80"));  // U+0080，C1 控制字符
    CHECK(hasUnprintableChar("\xC2\x9F"));  // U+009F
    CHECK(hasUnprintableChar("\xEF\xBF\xBE"));  // U+FFFE
    CHECK(hasUnprintableChar("\xEF\xBF\xBF"));  // U+FFFF
}

TEST_CASE("system error text that is not UTF-8 falls back to the error code") {
    // 造一个说明文字不是 UTF-8 的错误类别，像中文 Windows 上按 GBK 给出来的系统提示。
    struct Gbk final : std::error_category {
        const char* name() const noexcept override { return "test.gbk"; }
        std::string message(int) const override { return "\xC3\xEC\xB2\xBB\xB3\xF6\xC0\xB4"; }
    };
    const Gbk category;
    CHECK(errorText(std::error_code(5, category)) == "system error 5");

    const std::error_code plain(2, std::generic_category());
    CHECK_FALSE(plain.message().empty());
    CHECK(errorText(plain) == plain.message());
}

TEST_CASE("the revision hash is stable and prints as sixteen hex digits") {
    const std::uint64_t a = hashContent("---\ntype: task\n---\n");
    CHECK(a == hashContent("---\ntype: task\n---\n"));
    CHECK(a != hashContent("---\ntype: task\n---\n\n"));
    CHECK(revToString(0) == "0000000000000000");
    CHECK(revToString(0x0123456789ABCDEFULL) == "0123456789abcdef");
    CHECK(revToString(a).size() == 16);
}

TEST_CASE("the lifecycle field is derived from done and dropped, never declared and never taken by field order") {
    const auto load = [](const std::string& fields) { return loadType("x", "fields:\n" + fields, "types/x.yaml"); };

    // 写了 dropped 的那个就是，和声明的顺序无关：结论字段写在前面试试。
    const TypeDef withdrawn = load(
        "  result: { type: enum, values: [pass, fail], done: [pass] }\n"
        "  state: { type: enum, values: [open, closed, voided], done: [closed], dropped: [voided] }\n");
    REQUIRE(withdrawn.valid());
    CHECK(withdrawn.issues.empty());
    REQUIRE(withdrawn.lifecycleField() != nullptr);
    CHECK(withdrawn.lifecycleField()->name == "state");
    CHECK(withdrawn.lifecycleField()->role == Role::Lifecycle);
    CHECK(withdrawn.lifecycleField()->done == std::vector<std::string>{"closed"});
    CHECK(withdrawn.lifecycleField()->dropped == std::vector<std::string>{"voided"});
    CHECK(withdrawn.fields[0].role == Role::None);
    // 进展按写了 done 的枚举字段各一份，按声明的顺序：结论也是一份。
    const std::vector<const FieldDef*> progress = withdrawn.progressFields();
    REQUIRE(progress.size() == 2);
    CHECK(progress[0]->name == "result");
    CHECK(progress[1]->name == "state");

    // 没人写 dropped 时，唯一写了 done 的那个是：只有状态字段的任务就是这样。
    const TypeDef onlyDone = load(
        "  title: { type: string }\n"
        "  state: { type: enum, values: [todo, done], done: [done] }\n");
    REQUIRE(onlyDone.lifecycleField() != nullptr);
    CHECK(onlyDone.lifecycleField()->name == "state");
    CHECK_FALSE(onlyDone.lifecycleField()->dropped.has_value());

    // 带空列表的 done 也算写了；别的类型的字段不算。
    const TypeDef emptyDone = field("{ type: enum, values: [a, b], done: [] }");
    REQUIRE(emptyDone.lifecycleField() != nullptr);
    REQUIRE(emptyDone.progressFields().size() == 1);
    CHECK(field("{ type: string, done: [a] }").lifecycleField() == nullptr);
    CHECK(field("{ type: string }").lifecycleField() == nullptr);

    // done 也没人写时，仅有的那个枚举字段就是状态：状态不一定有“做完”的取值，比如加载件的候选、已发布、已退役。
    const TypeDef bare = field("{ type: enum, values: [a, b] }");
    REQUIRE(bare.lifecycleField() != nullptr);
    CHECK(bare.lifecycleField()->name == "f");
    CHECK(bare.lifecycleField()->role == Role::Lifecycle);
    CHECK(bare.progressFields().empty());
    const TypeDef titled = load(
        "  title: { type: string }\n"
        "  state: { type: enum, values: [a, b] }\n");
    REQUIRE(titled.lifecycleField() != nullptr);
    CHECK(titled.lifecycleField()->name == "state");

    // 好几个枚举字段都没写：推不出来，没有生命周期字段，也不报——位置不说明任何事。
    const TypeDef twoBare = load(
        "  one: { type: enum, values: [a] }\n"
        "  two: { type: enum, values: [b] }\n");
    CHECK(twoBare.valid());
    CHECK(twoBare.issues.empty());
    CHECK(twoBare.lifecycleField() == nullptr);

    // 几个枚举字段都只写了 done、没人写 dropped：同样推不出来，也不报——进展照每个字段各算各的。
    const TypeDef several = load(
        "  state: { type: enum, values: [open, closed], done: [closed] }\n"
        "  result: { type: enum, values: [pass, fail], done: [pass] }\n");
    CHECK(several.valid());
    CHECK(several.issues.empty());
    CHECK(several.lifecycleField() == nullptr);
    CHECK(several.fields[0].role == Role::None);
    CHECK(several.fields[1].role == Role::None);
    CHECK(several.progressFields().size() == 2);
}
