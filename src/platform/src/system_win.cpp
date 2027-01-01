#include "tickink/platform/system.hpp"

#include "tickink/platform/path.hpp"

#include <cstdio>
#include <mutex>

#include <windows.h>
#include <objbase.h>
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
    // ShellExecute 要用 COM。它跑在调用方另起的线程上（不挡着监听），那个线程没人初始化过 COM；
    // 文档要求调用方先按单线程套间初始化，shell 替调用方初始化只是实践上通常没事，没有保证。
    const HRESULT initialized = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const std::wstring wide(utf8ToPath(url).native());
    const HINSTANCE result = ::ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    // 配对撤销只看这次调用成没成功：S_OK 和 S_FALSE（这个线程已经按同样的套间初始化过）都算成功，各要配一次；
    // 失败（比如线程已经是多线程套间）没有初始化可撤，不配。
    if (SUCCEEDED(initialized)) ::CoUninitialize();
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
