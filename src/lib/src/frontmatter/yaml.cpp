#include "tickink/frontmatter/yaml.hpp"

#include <string>

#include <yaml-cpp/yaml.h>

#include "tickink/model/utf8.hpp"

namespace tickink::frontmatter {

namespace {

// 一个配置文件转换出来的节点总数上限。别名每嵌套一层，展开出来的节点数乘一次，不封顶的话一个小文件
// 就能占满内存。节点接口分不出别名（引用在节点树里就是被引用的那个节点本身），所以数全部的节点；
// 类型定义和集合配置都是几十到几百个节点，离这个数很远。
constexpr std::size_t kMaxConfigNodes = 10000;

// 超出上限时抛出来，带着当时所在的行。
struct TooManyNodes {
    int line;
};

// 标量不是合法的 UTF-8 时抛出来，带着它所在的行。yaml-cpp 不检查编码：存成 GBK 的文件，非法字节会原样
// 留在显示名和取值里，一路带到接口的 JSON 里。带 BOM 的 UTF-16 它自己会转码，不受影响。
struct NotUtf8 {
    int line;
};

// keyLine：这是映射里某个键的值时，键所在的行；其余情况是 -1。
ConfigValue convert(const YAML::Node& node, int keyLine, std::size_t& budget) {
    if (budget-- == 0) throw TooManyNodes{node.Mark().line};
    ConfigValue value;
    const int markLine = node.Mark().line;
    // 值从下一行才开始时（块序列、块映射、空值），行号报到键所在的行：用户是看着键找问题的。
    value.line = keyLine >= 0 && markLine != keyLine ? keyLine : markLine;

    switch (node.Type()) {
        case YAML::NodeType::Undefined:
        case YAML::NodeType::Null:
            value.kind = ConfigValue::Kind::Null;
            break;
        case YAML::NodeType::Scalar: {
            value.kind = ConfigValue::Kind::Scalar;
            const std::string& scalar = node.Scalar();
            if (!isValidUtf8(scalar)) throw NotUtf8{markLine};
            value.text = scalar;
            // 不加引号的标量解析器标 "?"，其余（引号、块标量）标 "!"。
            value.style = node.Tag() == "?" ? ScalarStyle::Plain : ScalarStyle::DoubleQuoted;
            break;
        }
        case YAML::NodeType::Sequence:
            value.kind = ConfigValue::Kind::Sequence;
            for (const YAML::Node& item : node) value.sequence.push_back(convert(item, -1, budget));
            break;
        case YAML::NodeType::Map:
            value.kind = ConfigValue::Kind::Mapping;
            for (const auto& entry : node) {
                const YAML::Node& key = entry.first;
                const YAML::Node& item = entry.second;
                const int keyLine2 = key.Mark().line;
                const std::string name = key.Type() == YAML::NodeType::Scalar ? key.Scalar() : std::string();
                if (!isValidUtf8(name)) throw NotUtf8{keyLine2};
                value.mapping.emplace_back(name, convert(item, keyLine2, budget));
            }
            break;
    }
    return value;
}

}  // namespace

ConfigValue parseConfig(std::string_view text, const std::string& file, std::string_view syntaxCode,
                        std::string_view encodingCode, std::vector<Issue>& issues) {
    try {
        std::size_t budget = kMaxConfigNodes;
        return convert(YAML::Load(std::string(text)), -1, budget);
    } catch (const NotUtf8& problem) {
        issues.push_back(Issue::error(encodingCode, file, Issue::toLine(problem.line), "file is not valid UTF-8"));
    } catch (const TooManyNodes&) {
        issues.push_back(Issue::error(syntaxCode, file, 0,
                                      "the file expands to more than " + std::to_string(kMaxConfigNodes) +
                                          " nodes, probably through YAML aliases"));
    } catch (const YAML::Exception& e) {
        issues.push_back(Issue::error(syntaxCode, file, Issue::toLine(e.mark.line), e.msg));
    } catch (const std::exception& e) {
        issues.push_back(Issue::error(syntaxCode, file, 0, e.what()));
    }
    return {};
}

}  // namespace tickink::frontmatter
