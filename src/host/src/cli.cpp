#include "tickink/host/cli.hpp"

#include <charconv>
#include <filesystem>
#include <functional>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "tickink/host/http.hpp"
#include "tickink/host/instance.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"
#include "tickink/platform/process.hpp"
#include "tickink/platform/system.hpp"

namespace tickink::host {

namespace {

constexpr int kFailed = 1;  // 命令没做成
constexpr int kUsage = 2;   // 命令行写错了
constexpr int kDefaultPort = 7465;
constexpr int kPortAttempts = 100;

int usage() {
    std::cout << "TickInk " << kTickinkVersion << "\n\n"
              << "Usage:\n"
              << "  tickink init <path> [--seed <name>]  Create a library skeleton from one seed set per presentation\n"
              << "  tickink browser <path> [options]     Serve a library and open it in the browser\n"
              << "  tickink <presentation> browser <path> [options]\n"
              << "                                       Open one presentation in particular\n"
              << "  tickink --version | --help\n\n"
              << "Configuration and document problems are listed on the Settings page of the presentation.\n"
              << "Options for browser:\n"
              << "  --port <n>   Listen on this port; if it is taken, stop instead of picking another\n"
              << "  --no-open    Do not open the browser\n";
    return 0;
}

int usageError(const std::string& message) {
    std::cerr << "tickink: " << message << "\nRun 'tickink --help' for usage.\n";
    return kUsage;
}

void printWarnings(const std::vector<std::string>& warnings) {
    for (const std::string& warning : warnings) std::cerr << "tickink: warning: " << warning << '\n';
}

void printErrors(const std::vector<std::string>& errors) {
    for (const std::string& error : errors) std::cerr << "tickink: error: " << error << '\n';
}

int failWith(const tickink::Error& error) {
    std::cerr << "tickink: error: " << error.message << '\n';
    for (const Issue& issue : error.details) {
        std::cerr << "  " << issue.file;
        if (issue.line > 0) std::cerr << ':' << issue.line;
        std::cerr << ": [" << issue.code << "] " << issue.detail << '\n';
    }
    return kFailed;
}

// 把命令行里的路径解析成绝对路径。
std::filesystem::path resolvePath(const std::string& text) {
    std::error_code ec;
    std::filesystem::path path = std::filesystem::absolute(platform::utf8ToPath(text), ec);
    if (ec) path = platform::utf8ToPath(text);
    return path.lexically_normal();
}

// 把种子目录拷进知识库。只建缺失的文件，已有的不覆盖。
void copySeed(const std::filesystem::path& from, const std::filesystem::path& to, const std::string& rel,
              std::vector<std::string>& created, std::vector<std::string>& errors) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(from, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        const std::string name = platform::pathToUtf8(it->path().filename());
        const std::string child = rel.empty() ? name : rel + "/" + name;
        const std::filesystem::path target = to / it->path().filename();

        if (it->is_symlink(ec) || ec) continue;
        if (it->is_directory(ec) && !ec) {
            std::filesystem::create_directories(target, ec);
            copySeed(it->path(), target, child, created, errors);
        } else if (it->is_regular_file(ec) && !ec) {
            std::error_code copyEc;
            if (std::filesystem::copy_file(it->path(), target, std::filesystem::copy_options::skip_existing, copyEc)) {
                created.push_back(child);
            } else if (copyEc && !std::filesystem::exists(target)) {
                errors.push_back("cannot create " + child + ": " + copyEc.message());
            }
        }
    }
}

int runInit(const std::filesystem::path& exeDir, const std::vector<std::string>& args) {
    // tickink init <path> [--seed <name>]。--seed 选每个呈现的那一套种子，不写是 default 那一套。
    std::optional<std::string> path;
    std::optional<std::string> set;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--seed" && i + 1 < args.size()) {
            set = args[++i];
        } else if (args[i] == "--seed") {
            return usageError("--seed needs the name of a seed set");
        } else if (args[i].starts_with("--")) {
            return usageError("unknown option '" + args[i] + "' for init");
        } else if (!path) {
            path = args[i];
        } else {
            return usageError("init needs the path of one library");
        }
    }
    if (!path) return usageError("init needs the path of a library");
    const std::string wanted = set.value_or(kDefaultSeed);

    // 种子放在插件的目录里，宿主只负责拷贝：库和宿主都不该知道 task 是什么。
    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(exeDir / "plugins", errors);
    printWarnings(plugins.warnings);
    if (!errors.empty()) {
        printErrors(errors);
        return kFailed;
    }

    // 要的那一套一个呈现都没有：多半是名字写错了。这时连目录都不建，列出现有的名字。
    bool anySeed = false;
    std::vector<std::string> skipped;
    std::vector<std::string> sets;
    for (const Plugin& plugin : plugins.plugins) {
        if (plugin.seeds.empty()) continue;
        std::string names;
        for (const auto& entry : plugin.seeds) names += names.empty() ? entry.first : ", " + entry.first;
        sets.push_back("  " + plugin.name + ": " + names);
        if (plugin.seed(wanted).empty()) {
            skipped.push_back(plugin.name);
            continue;
        }
        anySeed = true;
    }
    if (!anySeed && set) {
        std::cerr << "tickink: error: no presentation has a seed set '" << wanted << "'\n";
        if (sets.empty()) sets.push_back("  no presentation has a seed");
        for (const std::string& line : sets) std::cerr << line << '\n';
        return kFailed;
    }

    const std::filesystem::path root = resolvePath(*path);
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (!std::filesystem::is_directory(root, ec)) {
        std::cerr << "tickink: error: cannot create the directory " << platform::displayPath(root) << '\n';
        return kFailed;
    }

    std::vector<std::string> created;
    for (const Plugin& plugin : plugins.plugins) {
        const std::filesystem::path seed = plugin.seed(wanted);
        if (seed.empty()) continue;
        copySeed(seed, root, std::string(), created, errors);
    }
    printErrors(errors);

    std::cout << "Initialized " << platform::displayPath(root) << '\n';
    if (!anySeed) {
        std::cout << "No presentation with a seed is installed next to tickink; nothing to copy.\n";
    } else if (created.empty()) {
        std::cout << "Nothing to add: every seed file is already there.\n";
    } else {
        for (const std::string& file : created) std::cout << "  created " << file << '\n';
    }
    // 没有这一套的呈现照常跳过，说一声：选的那一套只装在几个呈现里是常事，漏掉一个也看得见。
    for (const std::string& name : skipped) {
        std::cout << "Presentation '" << name << "' has no seed set '" << wanted << "'; skipped.\n";
    }
    // 配置和文档的问题不在命令行上列：打开界面到设置页的问题汇总里看，带着文件和行号。
    if (errors.empty()) std::cout << "Open the library in your browser; issues are listed on the Settings page.\n";
    return errors.empty() ? 0 : kFailed;
}

struct BrowserOptions {
    std::optional<std::string> path;
    std::optional<int> port;
    bool openBrowser = true;
    std::optional<std::string> error;
};

BrowserOptions parseBrowser(const std::vector<std::string>& args) {
    BrowserOptions out;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--no-open") {
            out.openBrowser = false;
        } else if (arg == "--port") {
            if (i + 1 >= args.size()) {
                out.error = "--port needs a number";
                return out;
            }
            const std::string& value = args[++i];
            int port = 0;
            const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), port);
            if (ec != std::errc{} || end != value.data() + value.size() || port < 1 || port > 65535) {
                out.error = "--port needs a number from 1 to 65535";
                return out;
            }
            out.port = port;
        } else if (!arg.empty() && arg.front() == '-') {
            out.error = "unknown option '" + arg + "'";
            return out;
        } else if (out.path) {
            out.error = "unexpected argument '" + arg + "'";
            return out;
        } else {
            out.path = arg;
        }
    }
    if (!out.path) out.error = "browser needs the path of a library";
    return out;
}

// 用户按 Ctrl+C 或者关掉窗口时调用。关窗口之后进程随时会被结束，所以先删实例记录，再停服务。
struct Stopper {
    std::mutex mutex;
    std::function<void()> dispose;
    std::function<void()> stop;
};

int runBrowser(const std::filesystem::path& exeDir, const std::vector<std::string>& args,
               const std::string& presentation, const PluginSet* loaded = nullptr,
               const std::vector<std::string>* loadedErrors = nullptr) {
    const BrowserOptions options = parseBrowser(args);
    if (options.error) return usageError(*options.error);

    const std::filesystem::path root = resolvePath(*options.path);
    if (!std::filesystem::is_directory(root)) {
        std::cerr << "tickink: error: not a directory: " << platform::displayPath(root) << '\n';
        return kFailed;
    }

    // 指定了呈现的写法在分派时已经装过一遍插件（要认呈现的名字），直接用那一份，不再读一遍全部清单。
    std::vector<std::string> ownErrors;
    const PluginSet plugins = loaded != nullptr ? *loaded : loadPlugins(exeDir / "plugins", ownErrors);
    const std::vector<std::string>& errors = loadedErrors != nullptr ? *loadedErrors : ownErrors;
    printWarnings(plugins.warnings);
    if (!errors.empty()) {
        printErrors(errors);
        return kFailed;
    }

    // 打开哪个呈现由命令决定，没指定就是默认呈现。
    const Plugin* target = nullptr;
    if (presentation.empty()) {
        target = plugins.defaultPlugin();
    } else {
        target = plugins.byName(presentation);
        if (target == nullptr) {
            std::string names;
            for (const Plugin& plugin : plugins.plugins) names += names.empty() ? plugin.name : ", " + plugin.name;
            std::cerr << "tickink: error: there is no presentation '" << presentation << "'. Installed: "
                      << (names.empty() ? "none" : names) << '\n';
            return kFailed;
        }
    }
    // 根路径不归任何呈现，地址一律指到入口上。没有呈现时只能看接口。
    const std::string entry = target != nullptr ? target->prefix + "/" : std::string("/api/library");
    const auto url = [&](int port) { return "http://127.0.0.1:" + std::to_string(port) + entry; };

    AcquireResult acquired = acquireInstance(root / ".tickink" / "instance.json", platform::currentProcess(), systemProbes());
    if (acquired.status == AcquireResult::Status::Failed) {
        std::cerr << "tickink: error: " << acquired.message << '\n';
        return kFailed;
    }
    if (acquired.status == AcquireResult::Status::UseExisting) {
        // 重复执行命令，等于打开已有的那个实例。
        std::cout << "This library is already being served.\n  " << url(acquired.port) << '\n';
        if (options.openBrowser) platform::openBrowser(url(acquired.port));
        return 0;
    }

    try {
        // 尽力而为的失败要有人知道：本地副本写不进去时在这里打一行，保存照常进行。
        Library library(root, [](std::string_view message) { std::cerr << message << '\n'; });
        HttpServer server(library, plugins);

        // 显式指定的端口被占用就报错：换掉地址会让“记住地址”失效。默认端口被占用就向后试。
        int port = -1;
        if (options.port) {
            if (server.bindPort(*options.port)) port = *options.port;
            if (port < 0) {
                std::cerr << "tickink: error: port " << *options.port << " is already in use\n";
                acquired.guard.dispose();  // 这个实例没起来，别在盘上留一份记录
                return kFailed;
            }
        } else {
            for (int candidate = kDefaultPort; candidate < kDefaultPort + kPortAttempts && port < 0; ++candidate) {
                if (server.bindPort(candidate)) port = candidate;
            }
            if (port < 0) {
                std::cerr << "tickink: error: no free port from " << kDefaultPort << " to "
                          << kDefaultPort + kPortAttempts - 1 << '\n';
                acquired.guard.dispose();
                return kFailed;
            }
        }
        server.setPort(port);
        if (std::error_code ec = acquired.guard.setPort(port); ec) {
            std::cerr << "tickink: error: cannot write the instance record: " << ec.message() << '\n';
            acquired.guard.dispose();  // 记录是我们建的，这一路失败也不能留在盘上
            return kFailed;
        }

        const auto stopper = std::make_shared<Stopper>();
        platform::setInterruptHandler([stopper] {
            // 拿着锁调用，调用完才放开：主线程从 listen 返回之后要拿同一把锁才能清掉回调、离开这个作用域，
            // 所以回调跑着的时候 server 和 guard 一定还活着。
            std::lock_guard<std::mutex> lock(stopper->mutex);
            if (stopper->dispose) stopper->dispose();
            if (stopper->stop) stopper->stop();
        });
        {
            std::lock_guard<std::mutex> lock(stopper->mutex);
            stopper->dispose = [&guard = acquired.guard] { guard.dispose(); };
            stopper->stop = [&server] { server.raw().stop(); };
        }

        std::cout << "TickInk " << kTickinkVersion << " is serving\n  " << platform::displayPath(root) << "\nat\n  "
                  << url(port) << "\nPress Ctrl+C to stop.\n"
                  << std::flush;

        // 打开浏览器要过一遍系统 shell，慢的时候要几百毫秒，而这段时间浏览器已经在来请求的路上了：端口已经绑好，
        // 内核会先把连接收进队列。所以监听不能等它，放到另一个线程里去做。那个线程只拿地址，不碰这里的任何东西；
        // 监听结束时把它收进来，打开浏览器的调用做完了才退出。
        struct Join {
            std::thread thread;
            ~Join() {
                if (thread.joinable()) thread.join();
            }
        } opener;
        if (options.openBrowser) {
            // 线程起不来（资源耗尽）不是引擎的错误，也不该带着实例记录倒下：打不开浏览器只是不方便，服务照常起。
            // 线程构造抛的是 system_error，不是 tickink::Error，所以要在这里单独接住。
            try {
                opener.thread = std::thread([address = url(port)] { platform::openBrowser(address); });
            } catch (const std::exception& e) {
                std::cerr << "tickink: warning: cannot open the browser (" << e.what() << "); open " << url(port)
                          << " yourself\n";
            }
        }

        server.raw().listen_after_bind();

        // 监听结束之后，收尾的回调不能再碰这些对象。这里拿锁会等到收尾回调跑完。
        std::lock_guard<std::mutex> lock(stopper->mutex);
        stopper->dispose = nullptr;
        stopper->stop = nullptr;
        acquired.guard.dispose();
    } catch (const tickink::Error& e) {
        return failWith(e);
    }
    return 0;
}

}  // namespace

int runCli(const std::vector<std::string>& args, const std::filesystem::path& exeDir) {
    if (args.empty()) return usage();
    const std::string& first = args[0];
    const std::vector<std::string> rest(args.begin() + 1, args.end());
    const std::filesystem::path exe = exeDir.empty() ? platform::executableDirectory() : exeDir;

    if (first == "--help" || first == "-h" || first == "help") return usage();
    if (first == "--version" || first == "-v") {
        std::cout << "tickink " << kTickinkVersion << '\n';
        return 0;
    }
    if (first == "init") return runInit(exe, rest);
    if (first == "browser") return runBrowser(exe, rest, std::string());

    // tickink <呈现> browser <path>
    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(exe / "plugins", errors);
    if (rest.size() >= 2 && rest[0] == "browser" && plugins.byName(first) != nullptr) {
        return runBrowser(exe, std::vector<std::string>(rest.begin() + 1, rest.end()), first, &plugins, &errors);
    }

    std::string names;
    for (const Plugin& plugin : plugins.plugins) names += names.empty() ? plugin.name : ", " + plugin.name;
    return usageError("unknown command '" + first + "'. Installed presentations: " + (names.empty() ? "none" : names));
}

}  // namespace tickink::host
