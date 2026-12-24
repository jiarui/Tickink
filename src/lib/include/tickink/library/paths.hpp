#pragma once

#include <optional>
#include <vector>
#include <string>
#include <string_view>

namespace tickink {

// 知识库内的相对路径一律是 UTF-8 字符串、用斜杠分隔、不带开头的斜杠。下面几个函数只做文本层面的
// 规范化，不碰文件系统；真实路径的检查在宿主的附件接口里做。

// 用户写在配置里的相对路径：不允许反斜杠、冒号、控制字符、空段和 ..，单独的 . 段被去掉，
// 结尾的斜杠被去掉。不合法时返回空。
std::optional<std::string> normalizeConfigPath(std::string_view text);

// 能不能当文件名的一段用：在 Windows 上也合法，而且在 Windows 和 Linux 上指的是同一个名字。
bool isPortableName(std::string_view name);

// 文档文件的认定：取 path 的最后一段，扩展名是 .md（不分大小写）就返回去掉扩展名的名字，不是的返回空。
// path 可以是知识库内的相对路径，也可以只是文件名。
//
// 不问文件系统：库会被拷到区分大小写和不区分大小写的文件系统上，哪一篇是文档、编号是多少，在两种文件系统上
// 必须是同一个答案，所以规则由库自己定。扫描认文档、建索引、分配编号和解析链接都只认这一处。
std::optional<std::string_view> documentStem(std::string_view path);

// 解析一个相对于 baseDir 的链接目标，baseDir 是知识库内的相对路径（知识库根是空串）。
// target 里允许 . 和 ..，但走到知识库根之外就失败。成功时 out 是规范化之后的相对路径。
bool resolveRelative(std::string_view baseDir, std::string_view target, std::string& out);

// path 是否落在目录 dir 之下，或者是 dir 本身。
bool isUnderDirectory(std::string_view path, std::string_view dir);

// 正文里形如 [..](编号.md) 的内部文档链接里的编号。只认最普通的内联链接，路径部分不带斜杠、不带协议；
// 从链出编号分配和悬空引用的钉住用：指向已删除编号的正文链接同样占着那个编号。
std::vector<std::string> documentNumberLinks(std::string_view markdown);

// 把地址里的百分号编码还原：%20 是空格在地址里的写法，文件名里没有这三个字符。
// % 后面不是两位十六进制的地方原样留着；解出来不是合法的 UTF-8 时返回空。
std::optional<std::string> percentDecode(std::string_view text);

}  // namespace tickink
