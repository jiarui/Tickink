#pragma once

#include <cstdint>

namespace tickink::platform {

// 监听套接字在 bind 之前要设的选项。socket 是平台的原生套接字句柄，按整数传进来。
// Windows 上必须独占：默认的地址重用会让同一个端口被两个进程绑上，“端口被占用”就探测不出来。
// POSIX 上允许重用处于 TIME_WAIT 的地址，但不允许两个活着的监听者共用端口。
void prepareListeningSocket(std::uintptr_t socket);

}  // namespace tickink::platform
