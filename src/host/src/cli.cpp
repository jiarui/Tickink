#include "tickink/host/cli.hpp"

#include <charconv>
#include <ctime>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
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
#include "tickink/library/library.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/query.hpp"
#include "tickink/model/trace.hpp"
#include "tickink/model/types.hpp"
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
constexpr int kCheckPageSize = 500;

int usage() {
    std::cout << "TickInk " << kTickinkVersion << "\n\n"
              << "Usage:\n"
              << "  tickink init <path> [--seed <name>]  Create a library skeleton from one seed set per presentation\n"
              << "  tickink browser <path> [options]     Serve a library and open it in the browser\n"
              << "  tickink <presentation> browser <path> [options]\n"
              << "                                       Open one presentation in particular\n"
              << "  tickink check <path>                 Check configuration and documents, print the problems\n"
              << "  tickink export <path> --relation <type>.<field> [--format markdown|csv] [--out <file>]\n"
              << "                                       Write one trace relation as a table\n"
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

// UTC 的 YYYY-MM-DDTHH:MM:SSZ，导出的表头上写它。
std::string utcNow() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return buffer;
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

// 导出里的一行：一条关系的一端。kind 是 link（被指向的 ← 持有方）、uncovered、unreached、unset、missing 之一。
struct ExportRow {
    const char* kind;
    std::string id;     // 这一行的主角：link、uncovered、unreached 是被指向的那一篇，其余是持有方
    std::string title;
    std::string other;  // link 是持有方的编号，missing 是它指向的、找不到的编号
    std::string state;  // 持有方的生命周期字段取值；被指向的那一头没有
    std::string met;    // 第六格：主角的类型里没有 judgment 字段时是空的；有则是 true、false、unjudged
};

// CSV 的一个单元格。带逗号、引号或换行的用双引号包起来，里面的双引号写成两个。
// 以 = + - @ 开头的先加一个单引号：表格软件会把它们当公式执行，而标题是用户写的。
std::string csvCell(std::string_view text) {
    std::string out;
    if (!text.empty() && (text.front() == '=' || text.front() == '+' || text.front() == '-' || text.front() == '@')) {
        out += '\'';
    }
    out += text;
    if (out.find_first_of(",\"\r\n") == std::string::npos) return out;
    std::string quoted = "\"";
    for (char c : out) {
        if (c == '"') quoted += '"';
        quoted += c;
    }
    return quoted + '"';
}

// Markdown 表格的一个单元格：竖线转义，换行写成 <br>。
std::string tableCell(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c == '|') out += "\\|";
        else if (c == '\n') out += "<br>";
        else if (c != '\r') out += c;
    }
    return out;
}

std::string exportCsv(const std::vector<ExportRow>& rows) {
    // 开头的 BOM：表格软件靠它认出 UTF-8，不然中文标题是乱码。行尾按 RFC 4180 用 CRLF。
    std::string out = "\xEF\xBB\xBFkind,id,title,other,state,met\r\n";
    for (const ExportRow& row : rows) {
        out += csvCell(row.kind);
        out += ',';
        out += csvCell(row.id);
        out += ',';
        out += csvCell(row.title);
        out += ',';
        out += csvCell(row.other);
        out += ',';
        out += csvCell(row.state);
        out += ',';
        out += csvCell(row.met);
        out += "\r\n";
    }
    return out;
}

std::string exportMarkdown(const std::vector<ExportRow>& rows, const std::string& relation, const std::string& kind,
                           const std::string& library) {
    std::string out = "# " + tableCell(relation) + "\n\n";
    out += "- Library: " + tableCell(library) + "\n";
    out += "- Exported: " + utcNow() + "\n";
    out += "- Engine: tickink " + std::string(kTickinkVersion) + "\n";
    out += "- Relation: " + tableCell(relation) + " (" + kind + ")\n\n";
    out += "| Kind | ID | Title | Other | State | Met |\n|---|---|---|---|---|---|\n";
    for (const ExportRow& row : rows) {
        out += "| " + tableCell(row.kind) + " | " + tableCell(row.id) + " | " + tableCell(row.title) + " | " +
               tableCell(row.other) + " | " + tableCell(row.state) + " | " + tableCell(row.met) + " |\n";
    }
    return out;
}

// tickink export <path> --relation <type>.<field> [--format markdown|csv] [--out <file>]
// 把一条整条关系写成一张表。数据全部来自追溯接口用的那两个方法，读一遍就写出来：之后库再怎么变，这份文件不变，
// 它才可以被评审引用。写到标准输出，或者 --out 指的文件（已有同名文件时不覆盖）。
int runExport(const std::vector<std::string>& args) {
    std::optional<std::string> path;
    std::optional<std::string> relation;
    std::optional<std::string> out;
    std::string format = "markdown";
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--relation" && i + 1 < args.size()) {
            relation = args[++i];
        } else if (args[i] == "--out" && i + 1 < args.size()) {
            out = args[++i];
        } else if (args[i] == "--format" && i + 1 < args.size()) {
            format = args[++i];
        } else if (args[i].starts_with("--")) {
            return usageError("option '" + args[i] + "' is unknown or needs a value");
        } else if (!path) {
            path = args[i];
        } else {
            return usageError("export needs the path of one library");
        }
    }
    if (!path || !relation) return usageError("export needs the path of a library and --relation <type>.<field>");
    if (format != "markdown" && format != "csv") return usageError("--format must be markdown or csv");
    const std::size_t dot = relation->find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == relation->size()) {
        return usageError("--relation is written as <type>.<field>");
    }
    const std::string type = relation->substr(0, dot);
    const std::string field = relation->substr(dot + 1);
    const std::filesystem::path root = resolvePath(*path);

    try {
        Library library(root);
        const RelationTrace trace = library.relation(type, field, std::nullopt, false, true);

        // 标题和状态按编号另取，一次取全（接口上分批的上限是给地址栏用的，这里不分批）。
        // 状态取持有方类型显式声明的生命周期字段。
        std::vector<std::string> ids;
        for (const RelationTrace::Group& group : trace.groups) {
            ids.push_back(group.id);
            ids.insert(ids.end(), group.holders.begin(), group.holders.end());
        }
        if (trace.uncoveredValid) ids.insert(ids.end(), trace.uncovered.begin(), trace.uncovered.end());
        if (trace.unreached) ids.insert(ids.end(), trace.unreached->begin(), trace.unreached->end());
        ids.insert(ids.end(), trace.unset.begin(), trace.unset.end());
        for (const RelationTrace::Missing& missing : trace.missing) ids.push_back(missing.id);
        std::map<std::string, TraceRow> looked;
        for (const TraceRow& row : library.traceRows(ids, std::nullopt, true)) looked.emplace(row.id, row);
        // 找不到的编号不在 looked 里：退回只写编号，没有标题也没有状态。
        const auto title = [&](const std::string& id) {
            const auto hit = looked.find(id);
            return hit != looked.end() ? hit->second.title : std::string();
        };
        const auto state = [&](const std::string& id) {
            const auto hit = looked.find(id);
            return hit != looked.end() ? hit->second.lifecycle : std::string();
        };
        // 条件的求值从行上取：link、unset、missing 行是持有方的，uncovered、unreached 行是被指向的那一篇的。
        // 类型里没有 judgment 字段、或者编号找不到时是空的，所以导出别的关系只是多一列表头和一列空格。
        const auto verdict = [&](const std::string& id) {
            const auto hit = looked.find(id);
            if (hit == looked.end() || !hit->second.judgment) return std::string();
            if (!hit->second.judgment->met) return std::string("unjudged");
            return std::string(*hit->second.judgment->met ? "true" : "false");
        };

        std::vector<ExportRow> rows;
        for (const RelationTrace::Group& group : trace.groups) {
            for (const std::string& holder : group.holders) {
                rows.push_back({"link", group.id, title(group.id), holder, state(holder), verdict(holder)});
            }
        }
        if (trace.uncoveredValid) {
            for (const std::string& id : trace.uncovered) {
                rows.push_back({"uncovered", id, title(id), std::string(), std::string(), verdict(id)});
            }
        }
        // 关系写在带 judgment 字段的类型上时，被指向的那一头里没到的：准则没有全部满足，或者一条都没有。
        if (trace.unreached) {
            for (const std::string& id : *trace.unreached) {
                rows.push_back({"unreached", id, title(id), std::string(), std::string(), verdict(id)});
            }
        }
        for (const std::string& id : trace.unset) {
            rows.push_back({"unset", id, title(id), std::string(), state(id), verdict(id)});
        }
        for (const RelationTrace::Missing& missing : trace.missing) {
            rows.push_back({"missing", missing.id, title(missing.id), missing.ref, state(missing.id), verdict(missing.id)});
        }
        const std::string kind = trace.trace ? std::string(traceName(*trace.trace)) : "directed";
        const std::string text = format == "csv" ? exportCsv(rows)
                                                 : exportMarkdown(rows, *relation, kind, platform::displayPath(root));

        if (!out) {
            // 原样写：CSV 自己带着 CRLF，文本模式下 Windows 会再翻一次。
            platform::useBinaryStdout();
            std::cout << text;
            return 0;
        }
        const std::error_code written = platform::createNewFile(platform::utf8ToPath(*out), text);
        if (written) {
            if (platform::isFileExistsError(written)) std::cerr << "tickink: error: " << *out << " already exists; export does not overwrite\n";
            else std::cerr << "tickink: error: cannot write " << *out << ": " << written.message() << '\n';
            return kFailed;
        }
        std::cout << "Exported " << *relation << " to " << *out << " (" << rows.size() << " rows)\n";
        return 0;
    } catch (const tickink::Error& e) {
        return failWith(e);
    }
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
    if (first == "check") return runCheck(rest);
    if (first == "export") return runExport(rest);

    // tickink <呈现> browser <path>
    std::vector<std::string> ignored;
    const PluginSet plugins = loadPlugins(exe / "plugins", ignored);
    if (rest.size() >= 2 && rest[0] == "browser" && plugins.byName(first) != nullptr) {
        return runBrowser(exe, std::vector<std::string>(rest.begin() + 1, rest.end()), first);
    }

    std::string names;
    for (const Plugin& plugin : plugins.plugins) names += names.empty() ? plugin.name : ", " + plugin.name;
    return usageError("unknown command '" + first + "'. Installed presentations: " + (names.empty() ? "none" : names));
}

}  // namespace tickink::host
