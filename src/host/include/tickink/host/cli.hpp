#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace tickink::host {

// 命令行入口。args 不含程序名，UTF-8 编码。返回进程的退出码。
// 命令行输出只有英文。
// exeDir 是 exe 所在的目录，呈现插件从它旁边的 plugins/ 加载；空表示 exe 真正所在的目录。
// 测试把插件放在临时目录里时传进来，不必往构建目录里写东西。
int runCli(const std::vector<std::string>& args, const std::filesystem::path& exeDir = {});

}  // namespace tickink::host
