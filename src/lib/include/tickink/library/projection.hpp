#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "tickink/model/document.hpp"
#include "tickink/model/value.hpp"

namespace tickink {

// 投影请求：类型 → 要取的字段名，加上“类型.字段”写的关系清单。一次取齐语义层要用的字段值和原始边，
// 调用方在这份结果上算结论、报问题，不再按字符串自己解析编号。
struct ProjectionRequest {
    // 只取声明的字段：投影是纯语义计算和行号定位用的，不是列表摘要，整篇的字段不跟着出来。
    std::map<std::string, std::vector<std::string>> types;
    std::vector<std::string> relations;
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
};

}  // namespace tickink
