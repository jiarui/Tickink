#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "tickink/model/document.hpp"

namespace tickink {

// 墓碑放在知识库根下的独立目录里，跟着库走（同步、git），不放 .tickink：
// .tickink 是本机状态，换台机器就没了，编号就会被重新发出去。
inline constexpr std::string_view kTombstoneDir = "tombstones";
inline constexpr std::string_view kTombstonePrefixesDir = "tombstones/prefixes";

// 身份键（PREFIX#5）和墓碑文件名（PREFIX_5.tomb）之间一一对应。
// 前缀里没有下划线，最后一个下划线是前缀和序号的分界，没有歧义。
std::string tombstoneFileName(std::string_view identityKey);
// 文件名不是墓碑、或者解析不出身份键时返回空。
std::string tombstoneKeyOfFile(std::string_view fileName);

// 墓碑文件的内容就是一行 rev=<16 位十六进制的内容哈希>，记录删除时那一篇文件的样子。
std::string tombstoneContent(std::string_view rev);
// 内容不对时返回空；正常返回 16 位哈希。
std::optional<std::string> parseTombstoneContent(std::string_view text);

// 前缀保留标记：建集合时写，删集合也不收回。内容是 plain 或 folder，记着这个前缀的编号带不带文件夹。
std::string prefixMarkerFile(std::string_view prefix);
std::string prefixMarkerContent(bool fromFolder);
std::optional<bool> parsePrefixMarkerContent(std::string_view text);

}  // namespace tickink
