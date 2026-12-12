#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace tickink::platform {

// 目标已存在。createNewFile 和 renameNoReplace 用它表示“没有写成，原文件没动”。
bool isFileExistsError(const std::error_code& ec);

// 读整个文件。
std::error_code readFile(const std::filesystem::path& path, std::string& out);

// 写整个文件：先写同目录下的点开头的临时文件（<name>.tmp），再改名覆盖。
// 目标被别的程序占着时改名会失败，所以失败后稍等重试几次再报错。
std::error_code writeFileAtomic(const std::filesystem::path& target, std::string_view data);

// 独占创建：目标已存在时不覆盖，返回“文件已存在”。写到一半失败时会删掉残缺的文件。
std::error_code createNewFile(const std::filesystem::path& target, std::string_view data);

// 不覆盖的改名：目标已存在时失败，不覆盖。上传附件用它落盘。
// std::filesystem::rename 在两个平台上都会覆盖，不能用在这种场合。
std::error_code renameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to);

std::error_code removeFile(const std::filesystem::path& path);

// 真实路径：解析符号链接、8.3 短名和大小写。目标不存在时 ec 非零。
std::filesystem::path canonicalPath(const std::filesystem::path& path, std::error_code& ec);

// 文件的修改时间和大小，按需重扫靠它们判断文件有没有变。取不到时 ec 非零。
struct FileStat {
    std::filesystem::file_time_type modified{};
    std::uintmax_t size = 0;
};
FileStat statFile(const std::filesystem::path& path, std::error_code& ec);

// path 是不是一个目录联接。Windows 的标准库不把目录联接当成符号链接，要单独认出来，
// 扫描时才能不跟着它走出知识库。别的平台恒为 false。
bool isJunction(const std::filesystem::path& path);

}  // namespace tickink::platform
