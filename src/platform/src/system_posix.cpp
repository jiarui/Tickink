#include "tickink/platform/system.hpp"

#include <cstdlib>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace tickink::platform {

namespace {

// 信号处理函数里只能做异步信号安全的事，所以它只往管道里写一个字节，由一个线程读出来再调用。
int g_pipe[2] = {-1, -1};

void onSignal(int) {
    const char token = 1;
    const ssize_t ignored = ::write(g_pipe[1], &token, 1);
    (void)ignored;
}

}  // namespace

void useUtf8Console() {}

void useBinaryStdout() {}

std::vector<std::string> utf8Arguments(int argc, char** argv) {
    std::vector<std::string> out;
    for (int i = 1; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
}

bool openBrowser(const std::string& url) {
    const pid_t child = ::fork();
    if (child < 0) return false;
    if (child == 0) {
        // 子进程再 fork 一次就退出，让 xdg-open 过继给 init，不给调用方留僵尸进程。
        if (::setsid() < 0) ::_exit(1);
        const pid_t worker = ::fork();
        if (worker < 0) ::_exit(1);
        if (worker > 0) ::_exit(0);

        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
        }
        ::execlp("xdg-open", "xdg-open", url.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    int status = 0;
    ::waitpid(child, &status, 0);
    return true;
}

void setInterruptHandler(std::function<void()> handler) {
    if (::pipe(g_pipe) != 0) return;

    std::thread([handler = std::move(handler)]() {
        char token = 0;
        if (::read(g_pipe[0], &token, 1) == 1) handler();
    }).detach();

    struct sigaction action {};
    action.sa_handler = onSignal;
    ::sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    ::sigaction(SIGINT, &action, nullptr);
    ::sigaction(SIGTERM, &action, nullptr);
}

}  // namespace tickink::platform
