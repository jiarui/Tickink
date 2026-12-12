#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace tickink::platform {

// 路径在引擎内部一律是 UTF-8 字符串，只在调用系统接口的边界转换。
//
// 换出来的字符串用什么分隔符由调用处选：
// - pathToUtf8 / displayPath 是平台原生写法（Windows 上是反斜杠）；
// - genericUtf8 一律是斜杠，知识库内的相对路径都用它。

std::filesystem::path utf8ToPath(std::string_view utf8);

// 转不了（文件名不是合法的 UTF-16）时返回空，不抛异常。
std::optional<std::string> tryPathToUtf8(const std::filesystem::path& path);
std::string pathToUtf8(const std::filesystem::path& path);

std::optional<std::string> tryGenericUtf8(const std::filesystem::path& path);
std::string genericUtf8(const std::filesystem::path& path);

// 去掉 Windows 上 canonical() 带出来的 \\?\ 前缀。实例记录和界面上显示的路径用这个。
std::string displayPath(const std::filesystem::path& path);

}  // namespace tickink::platform
