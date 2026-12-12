#include "tickink/platform/network.hpp"

#include <sys/socket.h>
#include <unistd.h>

namespace tickink::platform {

void prepareListeningSocket(std::uintptr_t socket) {
    // 只开地址重用，不开端口重用：重启时不受 TIME_WAIT 影响，又不会两个监听者共用一个端口。
    int reuse = 1;
    ::setsockopt(static_cast<int>(socket), SOL_SOCKET, SO_REUSEADDR, &reuse, static_cast<socklen_t>(sizeof(reuse)));
}

}  // namespace tickink::platform
