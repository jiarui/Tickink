#pragma once

#include <functional>
#include <string>
#include <vector>

namespace tickink::platform {

// 让控制台按 UTF-8 解释输出。Windows 上才有效果，其他平台是空操作。
void useUtf8Console();

// 让标准输出原样写出字节，不翻译行尾。Windows 的文本模式会把 \n 写成 \r\n，自己带着 CRLF 的内容
// （导出的 CSV）会变成 \r\r\n。其他平台本来就是原样写，是空操作。
void useBinaryStdout();

// 命令行参数，UTF-8 编码，不含程序名。Windows 上 argv 是本地代码页的编码，中文路径会乱码，
// 所以从宽字符的命令行重新取一遍。
std::vector<std::string> utf8Arguments(int argc, char** argv);

// 在系统默认的浏览器里打开一个地址。
bool openBrowser(const std::string& url);

// 用户按 Ctrl+C，或者终端要求进程退出时调用一次。handler 在另一个线程里跑，要尽快返回。
void setInterruptHandler(std::function<void()> handler);

}  // namespace tickink::platform
