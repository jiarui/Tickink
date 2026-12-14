#pragma once

#include <string>
#include <vector>

namespace tickink::host {

// 命令行入口。args 不含程序名，UTF-8 编码。返回进程的退出码。
// 命令行输出只有英文。
int runCli(const std::vector<std::string>& args);

}  // namespace tickink::host
