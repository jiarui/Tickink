#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "tickink/model/document.hpp"

namespace tickink {

// 字段条件。多个条件之间是“同时满足”。都是单篇文档自己的结构判断：按判断的筛选（没被指向、没到、不满足）
// 由界面算成编号集，走 Query 上的 ids，引擎不认这些语义。
struct Condition {
    enum class Op : std::uint8_t {
        In,         // 值在 values 之内
        Unset,      // 没有这个键
        Other,      // 兜底：没有这个键，或者值不在枚举的取值表里。只对 enum 字段
        Range,      // 闭区间，from 或 to 为空表示这一头不限
        Contains,   // 列表字段里含有 values 里的每一个
        Under,      // 在它底下：folder 等于它，或者以它加 / 开头。只对 folder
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

// 查询的范围：一个集合、一个类型的全部集合、几个类型的全部集合，或者全库。集合名不稳定（移动、改名就变），
// 拿得住链接的是按类型的范围。
struct Scope {
    enum class Kind : std::uint8_t { Collection, Type, Types, All };
    Kind kind = Kind::All;
    std::string name;                // Collection、Type
    std::vector<std::string> names;  // Types

    static Scope collection(std::string n) {
        Scope scope;
        scope.kind = Kind::Collection;
        scope.name = std::move(n);
        return scope;
    }
    static Scope type(std::string n) {
        Scope scope;
        scope.kind = Kind::Type;
        scope.name = std::move(n);
        return scope;
    }
    static Scope types(std::vector<std::string> ns) {
        Scope scope;
        scope.kind = Kind::Types;
        scope.names = std::move(ns);
        return scope;
    }
    static Scope all() { return Scope(); }
};

// 一条关系的展开。relation 写“类型.字段”、@children、@links，或者 *（目录里和 target 有关的全部关系）。
// forward 是从 target 沿关系走出去，reverse 是沿关系指进 target，both 只配 *，两头的都列、一篇只列一次。
// 带 target 是筛选：出来的是关系的另一侧。不带 target 是出边，平铺或按目标分组。
struct Expand {
    enum class Direction : std::uint8_t { Forward, Reverse, Both };
    std::string relation;
    Direction direction = Direction::Forward;
    std::vector<DocId> target;
    std::optional<std::string> by;  // 整条关系：持有方按它分布
    bool missingOnly = false;       // 整条关系：只算 missing，groups 是空的
};

// 行带哪些列：全字段、紧凑（编号、标题、类型、集合、文件夹和几个标志）、只要编号、只要编号和标题，
// 或者每个类型各选一些字段（投影）。
enum class Fields : std::uint8_t { All, Compact, Ids, Titles, Map };

// 一条查询：扁平的、字段固定的请求结构——没有递归，没有任意深度的嵌套，没有多跳，没有子查询。
// 参数的组合认得出几种形状（QueryShape），其余是 BAD_REQUEST；形状从参数推出来，不另写判别字段。
struct Query {
    Scope scope;

    // 筛选。每一样都是单篇文档自己的结构判断。
    std::string keyword;  // 标题和编号的子串
    std::vector<std::string> tags;  // 同时满足
    std::vector<Condition> conditions;
    std::string folder;  // 子文件夹，相对集合根；空表示不限
    // 有问题就命中，错误和警告都算。
    bool hasIssues = false;
    // 编号/句柄的集合。有值和无值必须用 optional 严格分开：有值就按集合过滤，有值且为空表示一篇都不命中，
    // 只有没值才不过滤。语义筛选经常算出空集，空集一旦退化成“不过滤”，整个范围会被原样列出来。
    std::optional<std::vector<DocId>> ids;

    std::vector<Expand> expand;

    // 有值就是分组：空数组是默认的聚合维度，非空只聚这几维；没值不分组。键是 relation、collection、target 或字段名。
    std::optional<std::vector<std::string>> groupBy;

    Fields fields = Fields::All;
    // fields 是 Map 时的清单：类型 → 字段。字段清单为空的类型也列出它的文档。
    std::map<std::string, std::vector<std::string>> fieldsByType;

    std::vector<SortKey> sort;
    int page = 1;
    // 列表：每页的行数，不写是 50。追溯：每组第一页的行数，不写是 50，0 是只要组头。
    std::optional<int> pageSize;
    // 投影：上次拿到的版本令牌，原样带回。只认字符串，不比较大小。
    std::optional<std::string> since;
    // 行是紧凑的时候另带的一个枚举列（追溯里按编号取行用）：文档的类型没有这个字段时那一行没有它。
    std::optional<std::string> by;
};

// 参数组合出来的形状。每一种是求值器里的一条计划，共用同一套算子。
enum class QueryShape : std::uint8_t { List, Facets, Trace, Relation, Projection, Titles };

// 按参数的形状分类，不看类型和集合存不存在。不是几种形状之一抛 BAD_REQUEST，params 带第一个不合法的键。
QueryShape shapeOf(const Query& query);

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
