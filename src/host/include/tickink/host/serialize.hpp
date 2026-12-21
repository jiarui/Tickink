#pragma once

#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "tickink/library/library.hpp"
#include "tickink/model/trace.hpp"

namespace tickink::host {

// 库的模型到 JSON。接口的形状在这里定，前端照着它写类型。

nlohmann::json toJson(const Issue& issue);

// 不加引号的标量按 YAML 1.2 核心 schema 定类型（数字、布尔、空值），其余都是字符串。
// 给呈现管的配置和类型没声明的键用：库不知道它们的意思，原样递过去。
nlohmann::json toJson(const ConfigValue& value);

// 按字段类型取值。值不合法时退回通用写法，界面上才看得到它现在写的是什么。
nlohmann::json fieldToJson(const ConfigValue& value, const FieldDef& field);

// label 按当前语言回退：当前语言、英文、标识符本身。
nlohmann::json toJson(const TypeDef& type, std::string_view lang);
nlohmann::json toJson(const CollectionDef& collection, std::string_view lang);
// 摘要：不含正文。type 为空表示类型加载不出来，字段只能按通用写法给。
nlohmann::json toJson(const DocumentData& doc, const TypeDef* type, std::string_view lang);
nlohmann::json toJson(const LibraryInfo& library, std::string_view lang);
// 追溯：一篇文档的各组，和整条关系。行是紧凑的，不带字段和问题。
nlohmann::json toJson(const TraceRow& row);
// 按编号取的一批行，{"items": […]}：不分页，顺序照请求，找不到的编号不在里面。
nlohmann::json toJson(const std::vector<TraceRow>& rows);
nlohmann::json toJson(const TraceGroup& group);
nlohmann::json toJson(const DocumentTrace& trace);
// 一批节点的追溯，{"items": [{"id", "groups"}]}：顺序照请求，找不到的编号不在里面。
nlohmann::json toJson(const std::vector<NodeTrace>& traces);
nlohmann::json toJson(const RelationTrace& trace);

}  // namespace tickink::host
