#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "tickink/model/document.hpp"

namespace tickink {

// 字段条件。多个条件之间是“同时满足”。
struct Condition {
    enum class Op : std::uint8_t {
        In,         // 值在 values 之内
        Unset,      // 没有这个键
        Other,      // 兜底：没有这个键，或者值不在枚举的取值表里。只对 enum 字段
        Range,      // 闭区间，from 或 to 为空表示这一头不限
        Contains,   // 列表字段里含有 values 里的每一个
        Unreferenced, // 没有任何未作废的文档沿这条关系指向它，不看 trace。field 写“<类型>.<字段>”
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
    // 有问题就命中，错误和警告都算。纯结构条件：不依赖字段的种类，任何集合都合法。
    bool hasIssues = false;
    // 编号/句柄的集合。有值和无值必须用 optional 严格分开：有值就按集合过滤，有值且为空表示一篇都不命中，
    // 只有没值才不过滤。语义筛选经常算出空集（比如所有里程碑都到了），空集一旦退化成“不过滤”，
    // 整个集合会被原样列出来。
    std::optional<std::vector<DocId>> ids;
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
