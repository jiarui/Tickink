#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tickink {

// 字段条件。多个条件之间是“同时满足”。
struct Condition {
    enum class Op : std::uint8_t {
        In,         // 值在 values 之内
        Unset,      // 没有这个键
        Other,      // 兜底：没有这个键，或者值不在枚举的取值表里。只对 enum 字段
        Range,      // 闭区间，from 或 to 为空表示这一头不限
        Contains,   // 列表字段里含有 values 里的每一个
        Uncovered,    // 沿这条 trace: derive 关系没有任何合格持有方指向它。field 写“<类型>.<字段>”
        Unreferenced, // 没有任何未作废的文档沿这条关系指向它，不看 trace 和 evidence。field 同上
        Unreached,    // 没到：沿这条关系指着它的准则（带 judgment 字段的类型的文档）没有全部满足，或者一条都没有。field 同上
        Unmet,        // 这一篇自己的判断不满足。field 只写“<类型>”，集合也得是这个类型的
    };
    Op op = Op::In;
    std::string field;
    std::vector<std::string> values;
    std::string from;
    std::string to;
};

struct SortKey {
    std::string field;
    bool descending = false;
};

// 查询的范围是单个集合。排序在后端执行，次级键固定是 id 升序，调用处不用带。
struct Query {
    std::string collection;
    std::string keyword;  // 标题和编号的子串
    std::vector<std::string> tags;  // 同时满足
    std::vector<Condition> conditions;
    std::string folder;  // 子文件夹，相对集合根；空表示不限
    std::vector<SortKey> sort;
    int page = 1;
    int pageSize = 50;
};

template <typename T>
struct Page {
    std::vector<T> items;
    std::size_t total = 0;
    int page = 1;
    int pageSize = 50;
};

struct FacetValue {
    std::string value;
    std::size_t count = 0;
};

// 每个字段一项：各个取值的计数，加上没设置这个键的篇数。
// enum 字段的取值按声明顺序，没出现的也在，计数是 0；取值有限的 string 字段和单个 ref 字段只列出现过的，按码位排序。
struct FieldFacet {
    std::string field;
    std::vector<FacetValue> values;
    std::size_t unset = 0;
};

struct Facets {
    std::size_t total = 0;  // 满足全部条件的篇数
    std::vector<FacetValue> tags;
    std::vector<FieldFacet> fields;
};

}  // namespace tickink
