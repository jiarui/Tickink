#include <cstdio>
#include <exception>
#include <string>

#include "tickink/host/cli.hpp"
#include "tickink/platform/system.hpp"

int main(int argc, char** argv) {
    tickink::platform::useUtf8Console();
    try {
        // Windows 上 argv 不是 UTF-8，命令行参数从宽字符重新取。
        return tickink::host::runCli(tickink::platform::utf8Arguments(argc, argv));
    } catch (const std::exception& e) {
        std::fputs(("tickink: fatal error: " + std::string(e.what()) + "\n").c_str(), stderr);
        return 1;
    }
}
