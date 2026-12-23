#include "tickink/platform/system.hpp"

#include "tickink/platform/path.hpp"

#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <mutex>

#include <windows.h>
#include <shellapi.h>

namespace tickink::platform {

namespace {

std::mutex g_mutex;
std::function<void()> g_handler;

BOOL WINAPI onControlEvent(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT: {
            // 只触发一次：先取走，再在锁外调用。
            std::function<void()> handler;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                handler = std::move(g_handler);
                g_handler = nullptr;
            }
            if (handler) handler();
            return TRUE;
        }
        default:
            return FALSE;
    }
}

}  // namespace

void useUtf8Console() {
    ::SetConsoleOutputCP(CP_UTF8);
    ::SetConsoleCP(CP_UTF8);
}

void useBinaryStdout() {
    // std::cout 默认和 C 的 stdout 同步，改它的模式对两者都生效；改完之后的输出都不再翻译行尾。
    (void)::_setmode(::_fileno(stdout), _O_BINARY);
}

std::vector<std::string> utf8Arguments(int argc, char** argv) {
    (void)argc;
    (void)argv;
    std::vector<std::string> out;

    int count = 0;
    LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
    if (wide == nullptr) return out;
    for (int i = 1; i < count; ++i) {
        const std::u8string text = std::filesystem::path(wide[i]).u8string();
        out.emplace_back(reinterpret_cast<const char*>(text.data()), text.size());
    }
    ::LocalFree(wide);
    return out;
}

bool openBrowser(const std::string& url) {
    const std::wstring wide(utf8ToPath(url).native());
    const HINSTANCE result = ::ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

void setInterruptHandler(std::function<void()> handler) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_handler = std::move(handler);
    }
    ::SetConsoleCtrlHandler(onControlEvent, TRUE);
}

}  // namespace tickink::platform
