#pragma once

#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "tickink/library/library.hpp"
#include "tickink/library/projection.hpp"
#include "tickink/model/trace.hpp"

namespace tickink::host {

// 库的模型到 JSON。接口的形状在这里定，前端照着它写类型。

nlohmann::json toJson(const Issue& issue);

// 库边界上的值：空、字符串、数字、布尔、列表和映射，原样写成 JSON。
nlohmann::json toJson(const FieldValue& value);

// label 按当前语言回退：当前语言、英文、标识符本身。
nlohmann::json toJson(const TypeDef& type, std::string_view lang);
nlohmann::json toJson(const CollectionDef& collection, std::string_view lang);
// 摘要：不含正文。字段已经按类型转好。
nlohmann::json toJson(const DocSummary& doc, std::string_view lang);
// 投影：请求的字段值和解析成功的边。字段值和摘要同一个形状。直接给出 JSON 正文：这个响应有几 MB、十几万个键，
// 先建树再 dump 比直接写慢好几倍。
std::string projectionToJsonText(const Projection& projection);
nlohmann::json toJson(const LibraryInfo& library, std::string_view lang);
// 追溯：一篇文档的各组，和整条关系。行是紧凑的，不带字段和问题。
nlohmann::json toJson(const TraceRow& row);
// 一页：{"items": […], "total", "page", "pageSize"}。摘要带显示名，紧凑行不带。
nlohmann::json toJson(const Page<std::shared_ptr<const DocSummary>>& page, std::string_view lang);
nlohmann::json toJson(const Page<TraceRow>& page);
// 聚合：{"total", "tags", "fields"}。
nlohmann::json toJson(const Facets& facets);
// 一条查询的结果：按形状写活跃的那一支自己的 JSON，和原来各个读端点的形状相同，不做超集。投影那支几 MB，
// 走 projectionToJsonText 直接写正文；这里是给测试和小响应用的，会先建树。
nlohmann::json toJson(const QueryResult& result, std::string_view lang);
nlohmann::json toJson(const TraceGroup& group);
// 追溯形状的响应，{"items": [{"id", "groups"}]}：顺序照请求，找不到的编号不在里面。
nlohmann::json toJson(const std::vector<NodeTrace>& traces);
nlohmann::json toJson(const RelationTrace& trace);

}  // namespace tickink::host
