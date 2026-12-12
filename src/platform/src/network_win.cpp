#include "tickink/platform/network.hpp"

#include <winsock2.h>

namespace tickink::platform {

void prepareListeningSocket(std::uintptr_t socket) {
    // SO_EXCLUSIVEADDRUSE：别的套接字不能再绑同一个地址和端口，哪怕它设了地址重用。
    int exclusive = 1;
    ::setsockopt(static_cast<SOCKET>(socket), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                 static_cast<int>(sizeof(exclusive)));
}

}  // namespace tickink::platform
