#include "tickink/frontmatter/yaml.hpp"

#include <string>

#include <yaml-cpp/yaml.h>

namespace tickink::frontmatter {

namespace {

// keyLine：这是映射里某个键的值时，键所在的行；其余情况是 -1。
ConfigValue convert(const YAML::Node& node, int keyLine) {
    ConfigValue value;
    const int markLine = node.Mark().line;
    // 值从下一行才开始时（块序列、块映射、空值），行号报到键所在的行：用户是看着键找问题的。
    value.line = keyLine >= 0 && markLine != keyLine ? keyLine : markLine;

    switch (node.Type()) {
        case YAML::NodeType::Undefined:
        case YAML::NodeType::Null:
            value.kind = ConfigValue::Kind::Null;
            break;
        case YAML::NodeType::Scalar:
            value.kind = ConfigValue::Kind::Scalar;
            value.text = node.Scalar();
            // 不加引号的标量解析器标 "?"，其余（引号、块标量）标 "!"。
            value.style = node.Tag() == "?" ? ScalarStyle::Plain : ScalarStyle::DoubleQuoted;
            break;
        case YAML::NodeType::Sequence:
            value.kind = ConfigValue::Kind::Sequence;
            for (const YAML::Node& item : node) value.sequence.push_back(convert(item, -1));
            break;
        case YAML::NodeType::Map:
            value.kind = ConfigValue::Kind::Mapping;
            for (const auto& entry : node) {
                const YAML::Node& key = entry.first;
                const YAML::Node& item = entry.second;
                const int keyLine2 = key.Mark().line;
                const std::string name = key.Type() == YAML::NodeType::Scalar ? key.Scalar() : std::string();
                value.mapping.emplace_back(name, convert(item, keyLine2));
            }
            break;
    }
    return value;
}

}  // namespace

ConfigValue parseConfig(std::string_view text, const std::string& file, std::string_view syntaxCode,
                        std::vector<Issue>& issues) {
    try {
        return convert(YAML::Load(std::string(text)), -1);
    } catch (const YAML::Exception& e) {
        issues.push_back(Issue::error(syntaxCode, file, Issue::toLine(e.mark.line), e.msg));
    } catch (const std::exception& e) {
        issues.push_back(Issue::error(syntaxCode, file, 0, e.what()));
    }
    return {};
}

}  // namespace tickink::frontmatter
