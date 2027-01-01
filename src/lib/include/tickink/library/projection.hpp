#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/value.hpp"

#include <cstdint>
#include <optional>

namespace tickink {

// 投影请求：类型 → 要取的字段名，加上“类型.字段”写的关系清单。一次取齐语义层要用的字段值和原始边，
// 调用方在这份结果上算结论、报问题，不再按字符串自己解析编号。
struct ProjectionRequest {
    // 只取声明的字段：投影是纯语义计算和行号定位用的，不是列表摘要，整篇的字段不跟着出来。
    std::map<std::string, std::vector<std::string>> types;
    std::vector<std::string> relations;
    // 上次拿到的版本令牌（响应里的 version，原样带回）：给了而且引擎还覆盖得到，就只回这个版本之后变化的部分。
    // 令牌不透明，只有一个引擎实例、同一段日志里的版本才认得出来；请求的字段和关系清单要和上次一样，
    // 增量才对得上；清单变了就别带它。
    std::optional<std::string> since;
};

// 一篇投影文档。fields 只含请求的字段，键不省略：文件里没写或者是空值时是空值，调用方统一按“缺失/空”处理。
// fieldLines 只在文件里有这个键时才有：报文档问题时要填真实的行号。
struct ProjectionDoc {
    DocId id;
    std::string path;        // 相对知识库根，报语义问题时作 Issue.file
    std::string number;      // 规范编号，没有时是空串
    std::string type;
    std::string collection;
    std::vector<std::pair<std::string, FieldValue>> fields;
    std::vector<std::pair<std::string, int>> fieldLines;
};

// 一条关系的解析成功的边：[持有方 id, 被指向方 id]。作废的两端也在里面，排除作废是调用方的事；同一对只留一条。
struct ProjectionRelation {
    std::string relation;
    std::vector<std::pair<std::string, std::string>> edges;
};

struct Projection {
    std::vector<ProjectionDoc> docs;
    std::vector<ProjectionRelation> relations;
    // 这份结果对应的快照的版本令牌（LibraryState::projectionVersion，形如 <epoch>:<序号>，不透明字符串）。
    // 调用方下次原样带它作 since。测试直接建的投影可以是空串。
    std::string version;
    // 增量时为真：docs 只有变化了的文档（按原位置、原顺序给，id 不变），relations 里每条只有持有方变化了的边。
    // 调用方把自己手里那份修补：docs 按原位置换进去，每条关系里把持有方落在这些文档上的旧边去掉再并入新的边。
    // 增量只会来自换入（保存或者重扫发现已有文档改了）：文件增删、配置变化都走整份，所以没有“没了的文档”，
    // 没变的持有方的边也不会变（边的两头只取决于它自己的字段值和全库的 id，这两样都没动）。
    // 整份时为假，docs 和 relations 就是全部。
    bool delta = false;
};

}  // namespace tickink
