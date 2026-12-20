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
#include <utility>
#include <vector>

#include "tickink/host/http.hpp"
#include "tickink/host/instance.hpp"
#include "tickink/host/plugin.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"
#include "tickink/platform/path.hpp"
#include "tickink/platform/process.hpp"
#include "tickink/platform/system.hpp"

namespace tickink::host {

namespace {

constexpr int kFailed = 1;  // 命令没做成
constexpr int kUsage = 2;   // 命令行写错了
constexpr int kDefaultPort = 7465;
constexpr int kPortAttempts = 100;
constexpr int kCheckPageSize = 500;

int usage() {
    std::cout << "TickInk " << kTickinkVersion << "\n\n"
              << "Usage:\n"
              << "  tickink init <path>                  Create a library skeleton\n"
              << "  tickink browser <path> [options]     Serve a library and open it in the browser\n"
              << "  tickink <presentation> browser <path> [options]\n"
              << "                                       Open one presentation in particular\n"
              << "  tickink check <path>                 Check configuration and documents, print the problems\n"
              << "  tickink --version | --help\n\n"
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

void printIssue(const Issue& issue) {
    std::cout << issue.file;
    if (issue.line > 0) std::cout << ':' << issue.line;
    std::cout << ": " << (issue.isError() ? "error" : "warning") << ": [" << issue.code << "] " << issue.detail;
    for (const Issue::Param& param : issue.params) std::cout << " (" << param.first << '=' << param.second << ')';
    std::cout << '\n';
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
    if (args.size() != 1) return usageError("init needs the path of a library");

    const std::filesystem::path root = resolvePath(args[0]);
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (!std::filesystem::is_directory(root, ec)) {
        std::cerr << "tickink: error: cannot create the directory " << platform::displayPath(root) << '\n';
        return kFailed;
    }

    // 种子放在插件的目录里，宿主只负责拷贝：库和宿主都不该知道 task 是什么。
    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(exeDir / "plugins", errors);
    printWarnings(plugins.warnings);
    if (!errors.empty()) {
        printErrors(errors);
        return kFailed;
    }

    std::vector<std::string> created;
    bool anySeed = false;
    for (const Plugin& plugin : plugins.plugins) {
        if (plugin.seed.empty()) continue;
        anySeed = true;
        copySeed(plugin.seed, root, std::string(), created, errors);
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
               const std::string& presentation) {
    const BrowserOptions options = parseBrowser(args);
    if (options.error) return usageError(*options.error);

    const std::filesystem::path root = resolvePath(*options.path);
    if (!std::filesystem::is_directory(root)) {
        std::cerr << "tickink: error: not a directory: " << platform::displayPath(root) << '\n';
        return kFailed;
    }

    std::vector<std::string> errors;
    const PluginSet plugins = loadPlugins(exeDir / "plugins", errors);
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
        if (options.openBrowser) platform::openBrowser(url(port));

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

// 全部通过退出码 0，有错误 1，只有警告 0。为 CI 和提交前的钩子准备。
int runCheck(const std::vector<std::string>& args) {
    if (args.size() != 1) return usageError("check needs the path of a library");

    try {
        Library library(resolvePath(args[0]));
        std::size_t errors = 0;
        std::size_t warnings = 0;

        const LibraryInfo info = library.info(true);
        for (const Issue& issue : info.issues) {
            printIssue(issue);
            issue.isError() ? ++errors : ++warnings;
        }
        for (const CollectionDef& collection : info.collections) {
            Query query;
            query.collection = collection.name;
            query.pageSize = kCheckPageSize;
            // 重扫在上面 info(true) 里强制做过一次了。翻页不再强制重扫：2 秒内复用同一份快照，
            // 大库翻很多页也只扫一次。
            for (;;) {
                const auto page = library.query(query, false);
                for (const auto& doc : page.items) {
                    for (const Issue& issue : doc->issues) {
                        printIssue(issue);
                        issue.isError() ? ++errors : ++warnings;
                    }
                }
                if (static_cast<std::size_t>(query.page) * query.pageSize >= page.total) break;
                ++query.page;
            }
        }

        // 循环依赖不挂在某一篇上：每个声明成 depends 的关系现算一遍，一个环一行，挂在环的入口那一篇上。
        // 文档本身没有写错，所以是警告。
        const auto joined = [](const std::vector<std::string>& parts, const char* separator) {
            std::string out;
            for (const std::string& part : parts) {
                if (!out.empty()) out += separator;
                out += part;
            }
            return out;
        };
        for (const TypeDef& type : library.types(false)) {
            for (const FieldDef& field : type.fields) {
                const bool reference = field.type == FieldType::Ref || field.type == FieldType::Refs;
                if (!reference || field.trace != Trace::Depends) continue;
                for (const TraceCycle& cycle : library.relation(type.name, field.name, std::nullopt, true, false).cycles) {
                    Issue issue = Issue::warning(issue_code::kDocRefCycle, cycle.file, cycle.line,
                                                 "documents wait on each other in a circle: " + joined(cycle.path, " -> "));
                    issue.with("field", field.name).with("cycle", joined(cycle.members, ", "));
                    printIssue(issue);
                    ++warnings;
                }
            }
        }

        std::cout << errors << " error(s), " << warnings << " warning(s)\n";
        return errors > 0 ? kFailed : 0;
    } catch (const tickink::Error& e) {
        return failWith(e);
    }
}

}  // namespace

int runCli(const std::vector<std::string>& args) {
    if (args.empty()) return usage();
    const std::string& first = args[0];
    const std::vector<std::string> rest(args.begin() + 1, args.end());

    if (first == "--help" || first == "-h" || first == "help") return usage();
    if (first == "--version" || first == "-v") {
        std::cout << "tickink " << kTickinkVersion << '\n';
        return 0;
    }
    if (first == "init") return runInit(platform::executableDirectory(), rest);
    if (first == "browser") return runBrowser(platform::executableDirectory(), rest, std::string());
    if (first == "check") return runCheck(rest);

    // tickink <呈现> browser <path>
    const std::filesystem::path exeDir = platform::executableDirectory();
    std::vector<std::string> ignored;
    const PluginSet plugins = loadPlugins(exeDir / "plugins", ignored);
    if (rest.size() >= 2 && rest[0] == "browser" && plugins.byName(first) != nullptr) {
        return runBrowser(exeDir, std::vector<std::string>(rest.begin() + 1, rest.end()), first);
    }

    std::string names;
    for (const Plugin& plugin : plugins.plugins) names += names.empty() ? plugin.name : ", " + plugin.name;
    return usageError("unknown command '" + first + "'. Installed presentations: " + (names.empty() ? "none" : names));
}

}  // namespace tickink::host
