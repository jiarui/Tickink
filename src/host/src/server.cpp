#include "tickink/host/http.hpp"

#include <cctype>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "tickink/host/serialize.hpp"
#include "tickink/library/attachments.hpp"
#include "tickink/library/paths.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/platform/network.hpp"
#include "tickink/platform/path.hpp"

namespace tickink::host {

const char* const kTickinkVersion = TICKINK_VERSION;

// 附件和 /api/* 同源，SVG 里的脚本能读写所有文档，所以静态资源带 CSP：脚本只能来自本站，页面不能被嵌进别人的框架。
// base-uri 和 form-action 不受 default-src 约束，要单独关掉：这个应用不用 <base>，也不靠表单提交，关掉没有代价，
// 却堵住了用 <base> 改写相对地址、用表单往站外送数据这两条路。
const char* const kContentSecurityPolicy =
    "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; "
    "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'";

namespace {

// 单个请求体的上限。附件是 20 MB，留一点余量给 multipart 之外的封装。
constexpr std::size_t kPayloadLimit = 21u * 1024u * 1024u;

std::string lowered(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string trimmed(std::string text) {
    const auto space = [](unsigned char c) { return c == ' ' || c == '\t'; };
    while (!text.empty() && space(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
    while (!text.empty() && space(static_cast<unsigned char>(text.back()))) text.pop_back();
    return text;
}

// Content-Type 里的媒体类型：分号之前的部分，去掉空白，不分大小写。
std::string mediaType(std::string value) {
    const std::size_t cut = value.find(';');
    if (cut != std::string::npos) value.resize(cut);
    return lowered(trimmed(std::move(value)));
}

// 插件 web/ 的类型表。扩展名不分大小写。
std::string webContentType(const std::filesystem::path& file) {
    std::string ext = lowered(platform::pathToUtf8(file.extension()));
    if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());  // 去掉开头的点
    static const struct {
        const char* extension;
        const char* mime;
    } table[] = {
        {"html", "text/html; charset=utf-8"},
        {"js", "text/javascript; charset=utf-8"},
        {"mjs", "text/javascript; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},
        {"json", "application/json"},
        {"webmanifest", "application/json"},
        {"map", "application/json"},
        {"txt", "text/plain; charset=utf-8"},
        {"svg", "image/svg+xml"},
        {"png", "image/png"},
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"gif", "image/gif"},
        {"webp", "image/webp"},
        {"avif", "image/avif"},
        {"ico", "image/x-icon"},
        {"woff", "font/woff"},
        {"woff2", "font/woff2"},
        {"ttf", "font/ttf"},
        {"otf", "font/otf"},
    };
    for (const auto& entry : table) {
        if (ext == entry.extension) return entry.mime;
    }
    return "application/octet-stream";
}

// 下载时用的文件名：浏览器不认 UTF-8 文件名时用前一个，认的话用后一个。
std::string attachmentDisposition(const std::filesystem::path& file) {
    const std::string name = platform::pathToUtf8(file.filename());
    std::string ascii;
    for (const char c : name) {
        const auto x = static_cast<unsigned char>(c);
        ascii.push_back(x >= 0x20 && x < 0x7F && c != '"' && c != '\\' ? c : '_');
    }
    static const char* kHex = "0123456789ABCDEF";
    std::string encoded;
    for (const char c : name) {
        const auto x = static_cast<unsigned char>(c);
        const bool safe = std::isalnum(x) != 0 || c == '-' || c == '.' || c == '_' || c == '~';
        if (safe) {
            encoded.push_back(c);
        } else {
            encoded.push_back('%');
            encoded.push_back(kHex[x >> 4]);
            encoded.push_back(kHex[x & 15]);
        }
    }
    return "attachment; filename=\"" + ascii + "\"; filename*=UTF-8''" + encoded;
}

}  // namespace

// 请求带的 If-None-Match 里有没有当前的标签。按 RFC 9110 的弱比较：GET 用它判断时 W/"x" 和 "x" 算相等，* 对谁都成立。
bool etagMatches(std::string_view header, std::string_view etag) {
    if (header == "*") return true;
    const auto space = [](char c) { return c == ' ' || c == '\t'; };
    std::size_t start = 0;
    while (start < header.size()) {
        std::size_t end = header.find(',', start);
        if (end == std::string_view::npos) end = header.size();
        std::string_view tag = header.substr(start, end - start);
        while (!tag.empty() && space(tag.front())) tag.remove_prefix(1);
        while (!tag.empty() && space(tag.back())) tag.remove_suffix(1);
        if (tag.starts_with("W/")) tag.remove_prefix(2);
        if (tag == etag) return true;
        start = end + 1;
    }
    return false;
}

// 一个文件的校验器：大小加修改时间。文件只在落盘时变，换过内容两者至少有一个会变，不必读内容算哈希。
// 取不到大小或修改时间时没有校验器，调用方就不给协商缓存，照常整包发。
std::optional<std::string> etagOf(const std::filesystem::path& file) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return std::nullopt;
    const auto modified = std::filesystem::last_write_time(file, ec);
    if (ec) return std::nullopt;
    return '"' + std::to_string(size) + '-' + std::to_string(modified.time_since_epoch().count()) + '"';
}

// 续传的请求带 Range 的同时带 If-Range，写着手里那半截的校验器：对得上才给那一段，对不上说明文件已经换了，
// 必须回整包，否则接上去的是新旧两截（RFC 9110 的 If-Range）。HTTP 库只在它自己管静态目录的那条路上查这个头，
// 处理函数给的响应不查；而它把 Range 套上去的前提是处理函数没写过状态，所以对不上时把状态写死成 200。
// 校验器只认强比较的实体标签：写的是日期或者弱标签的一律当对不上，多传一遍整包不会出错。
void honourIfRange(const httplib::Request& req, httplib::Response& res, std::string_view etag) {
    if (!req.has_header("Range") || !req.has_header("If-Range")) return;
    // 头的值是按值取出来的，先接住再切视图：直接拿视图去接，接的是马上就没的临时量。
    const std::string header = req.get_header_value("If-Range");
    std::string_view validator = header;
    const auto space = [](char c) { return c == ' ' || c == '\t'; };
    while (!validator.empty() && space(validator.front())) validator.remove_prefix(1);
    while (!validator.empty() && space(validator.back())) validator.remove_suffix(1);
    if (validator != etag) res.status = 200;
}

void handleRaw(const httplib::Request& req, httplib::Response& res, Library& library) {
    try {
        // 路径校验、附件目录的限制和真实路径的比较都在库里。
        const std::filesystem::path real = library.attachmentPath(std::string(req.matches[1]));

        // 附件和 web/ 一样只在落盘时变：给一个校验器，带着它来的请求对得上就回 304，图片多的文档不必每次打开都整包重传。
        if (std::optional<std::string> etag = etagOf(real)) {
            res.set_header("Cache-Control", "no-cache");
            res.set_header("ETag", *etag);
            if (etagMatches(req.get_header_value("If-None-Match"), *etag)) {
                res.status = 304;
                return;
            }
            honourIfRange(req, res, *etag);
        }
        std::string extension = lowered(platform::pathToUtf8(real.extension()));
        if (!extension.empty()) extension.erase(extension.begin());  // 去掉开头的点
        if (const std::optional<std::string_view> type = inlineAttachmentType(extension)) {
            // 提供白名单里的按类型内联提供。
            res.set_file_content(platform::pathToUtf8(real), std::string(*type));
            return;
        }
        // 其余的照样取得到，但只能下载：浏览器会把 svg、html 当文档执行。
        res.set_header("Content-Disposition", attachmentDisposition(real.filename()));
        res.set_file_content(platform::pathToUtf8(real), "application/octet-stream");
    } catch (const tickink::Error& e) {
        sendError(res, e);
    } catch (const std::exception& e) {
        sendError(res, 500, errors::kInternal, e.what());
    }
}

struct HttpServer::Impl {
    Library& library;
    PluginSet plugins;
    int port = 0;
    // HTTP 库的服务对象在绑定失败一次之后就会拒绝再绑定，所以试下一个端口时要重建它。
    std::unique_ptr<httplib::Server> server;

    Impl(Library& lib, PluginSet set)
        : library(lib), plugins(std::move(set)), server(std::make_unique<httplib::Server>()) {
        wire();
    }

    void rebuild() {
        server = std::make_unique<httplib::Server>();
        wire();
    }

    std::string hostWithPort() const { return "127.0.0.1:" + std::to_string(port); }

    // 只接受 127.0.0.1 和 localhost 加当前端口。别的域名过不了这一关，DNS 重绑定的请求也就进不来。
    // 端口是协议的默认端口时浏览器不发端口那一截（Host: 127.0.0.1），这时也不带端口地比。
    bool hostAllowed(const std::string& value) const {
        const std::string withPort = hostWithPort();
        if (asciiEqualIgnoreCase(value, withPort) || asciiEqualIgnoreCase(value, "localhost:" + std::to_string(port))) {
            return true;
        }
        if (port == 80 || port == 443) return asciiEqualIgnoreCase(value, "127.0.0.1") || asciiEqualIgnoreCase(value, "localhost");
        return false;
    }

    // web/ 里的文件只在升级时才换，大小加修改时间就能认出换了没有：换过内容两者至少有一个会变。
    // assets/ 下的文件名带内容哈希，内容变了名字就变，可以一直缓存；其余的（index.html、图标）每次来协商。
    // 每次打开页面都把几百 KB 的脚本整包重传一遍是浪费：no-cache 让浏览器每次来协商，协商靠 ETag，
    // 对得上就回 304 不带正文，浏览器接着用它缓存的那份。
    bool sendFile(const std::filesystem::path& file, const httplib::Request& req, httplib::Response& res, bool immutable) {
        std::error_code ec;
        const auto status = std::filesystem::status(file, ec);
        if (ec || !std::filesystem::is_regular_file(status)) return false;
        const std::optional<std::string> etag = etagOf(file);
        if (!etag) return false;
        res.set_header("Cache-Control", immutable ? "public, max-age=31536000, immutable" : "no-cache");
        res.set_header("ETag", *etag);
        if (etagMatches(req.get_header_value("If-None-Match"), *etag)) {
            res.status = 304;
            return true;
        }
        honourIfRange(req, res, *etag);
        res.set_file_content(platform::pathToUtf8(file), webContentType(file));
        return true;
    }

    void serveStatic(const Plugin& plugin, const httplib::Request& req, httplib::Response& res) {
        const std::string requested = req.matches[1];
        const std::optional<std::string> rel = normalizeConfigPath(requested);
        if (rel) {
            // 构建产物里带哈希文件名的脚本和样式都在 assets/ 下，别的文件名不带哈希。
            const bool immutable = rel->starts_with("assets/");
            if (sendFile(plugin.web / platform::utf8ToPath(*rel), req, res, immutable)) return;
        }
        // 单页应用的回退：没有扩展名的路径都交给 index.html，由前端路由接手。
        // 带扩展名的找不到就是真没有，回 index.html 会让浏览器把 HTML 当脚本执行。
        const std::size_t dot = requested.rfind('.');
        const std::size_t slash = requested.rfind('/');
        if (dot != std::string::npos && dot > slash + 1) {  // 点开头的文件名不算有扩展名
            res.status = 404;
            return;
        }
        if (!sendFile(plugin.web / "index.html", req, res, false)) res.status = 404;
    }

    // 所有请求先过这一关。
    httplib::Server::HandlerResponse guard(const httplib::Request& req, httplib::Response& res) {
        if (!hostAllowed(req.get_header_value("Host"))) {
            sendError(res, 403, errors::kRequestRejected, "the Host header is not allowed");
            return httplib::Server::HandlerResponse::Handled;
        }

        const bool writing =
            req.method == "POST" || req.method == "PUT" || req.method == "PATCH" || req.method == "DELETE";
        if (writing) {
            // 别的网页发的跨站请求会带 Origin，必须和 Host 同源。
            // 带请求体的写请求还必须是下面两种类型之一，它们都会让浏览器先发预检，跨站的网页过不了。
            // 空请求体（DELETE）不要求：浏览器不会给它带 Content-Type。
            // 注意这一关跑在 pre-routing 阶段，那时 req.body 还没读，只能看头。
            const std::string origin = req.get_header_value("Origin");
            if (!origin.empty() && !asciiEqualIgnoreCase(origin, "http://" + req.get_header_value("Host"))) {
                sendError(res, 403, errors::kRequestRejected, "the request comes from another origin");
                return httplib::Server::HandlerResponse::Handled;
            }
            const std::string length = req.get_header_value("Content-Length");
            const bool hasBody = (!length.empty() && length != "0") || req.has_header("Transfer-Encoding");
            if (hasBody) {
                const char* expected = req.path == "/api/files" ? "application/octet-stream" : "application/json";
                if (!asciiEqualIgnoreCase(mediaType(req.get_header_value("Content-Type")), expected)) {
                    sendError(res, 403, errors::kRequestRejected, std::string("write requests must use ") + expected);
                    return httplib::Server::HandlerResponse::Handled;
                }
            }
        }
        return httplib::Server::HandlerResponse::Unhandled;
    }

    std::string escaped(const std::string& prefix) const {
        std::string out;
        for (const char c : prefix) {
            if (c == '.') out += '\\';
            out.push_back(c);
        }
        return out;
    }

    void wire() {
        server->set_default_headers({
            {"Content-Security-Policy", kContentSecurityPolicy},
            {"X-Content-Type-Options", "nosniff"},
            {"Cross-Origin-Resource-Policy", "same-origin"},
            {"Referrer-Policy", "no-referrer"},
        });
        server->set_payload_max_length(kPayloadLimit);
        // 回环上关掉 Nagle：响应头和正文分开发时，Nagle 和对端的延迟 ACK 叠起来能让小响应多等几十到两百毫秒。
        server->set_tcp_nodelay(true);
        // 监听套接字按平台的要求设选项：Windows 上必须独占，否则“端口被占用”探测不出来。
        server->set_socket_options([](auto sock) {
            platform::prepareListeningSocket(static_cast<std::uintptr_t>(sock));
        });
        server->set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res) { return guard(req, res); });

        // 真抛了异常也别让进程倒在一次请求上。
        server->set_exception_handler([](const httplib::Request&, httplib::Response& res, std::exception_ptr ep) {
            std::string message = "unexpected error";
            try {
                if (ep) std::rethrow_exception(ep);
            } catch (const std::exception& e) {
                message = e.what();
            }
            sendError(res, 500, errors::kInternal, std::move(message));
        });

        // 没有路由接的请求，以及处理函数自己标成 4xx、5xx 的响应，都到这里收尾。
        server->set_error_handler([this](const httplib::Request& req, httplib::Response& res) {
            // 响应里已经有内容：是请求守卫或者处理函数写好的错误，原样发出去。
            if (!res.body.empty()) return;
            if (res.status == 413) {
                sendError(res, 413, errors::kPayloadTooLarge, "the request body is too large");
                return;
            }
            const bool api = req.path == "/api" || req.path.compare(0, 5, "/api/") == 0 || req.path == "/raw" ||
                             req.path.compare(0, 5, "/raw/") == 0;
            if (api) {
                sendError(res, res.status == 400 ? 400 : 404, res.status == 400 ? errors::kBadRequest : errors::kNotFound,
                          res.status == 400 ? "the request is malformed" : "there is no such endpoint");
            }
        });

        const httplib::Server::Handler api = [this](const httplib::Request& req, httplib::Response& res) {
            handleApi(req, res, library);
        };
        server->Get("/api/presentations", [this](const httplib::Request& req, httplib::Response& res) {
            handlePresentations(req, res, plugins);
        });
        for (const char* path : {"/api/ping", "/api/library", "/api/types", "/api/collection", "/api/collection/docs",
                                 "/api/collection/facets", "/api/collection/titles", "/api/doc", "/api/doc/backlinks",
                                 "/api/doc/trace", "/api/doc/traces", "/api/trace", "/api/trace/rows"}) {
            server->Get(path, api);
        }
        server->Post("/api/render", api);
        server->Post("/api/collection/docs", api);
        server->Post("/api/collection/folders", api);
        server->Post("/api/collections", api);
        server->Post("/api/files", api);
        server->Post("/api/query/docs", api);
        server->Post("/api/query/facets", api);
        server->Post("/api/projection", api);
        server->Patch("/api/doc", api);
        server->Post("/api/doc/move", api);
        server->Delete("/api/doc", api);
        server->Get(R"(/raw/(.*))", [this](const httplib::Request& req, httplib::Response& res) { handleRaw(req, res, library); });

        // 根路径不归任何呈现：重定向到默认呈现的入口。
        server->Get("/", [this](const httplib::Request&, httplib::Response& res) {
            if (const Plugin* plugin = plugins.defaultPlugin()) {
                res.set_redirect(plugin->prefix + "/");
            } else {
                res.status = 404;
                res.set_content("No presentation is installed. Put one under plugins/ next to tickink.", "text/plain; charset=utf-8");
            }
        });

        // 每个呈现的 web/ 挂在它自己的前缀下。它是随 exe 发布的可信内容，不套用附件的两套名单。
        for (const Plugin& plugin : plugins.plugins) {
            server->Get(plugin.prefix, [prefix = plugin.prefix](const httplib::Request&, httplib::Response& res) {
                res.set_redirect(prefix + "/");
            });
            server->Get(escaped(plugin.prefix) + R"(/(.*))", [this, &plugin](const httplib::Request& req, httplib::Response& res) {
                serveStatic(plugin, req, res);
            });
        }
    }
};

HttpServer::HttpServer(Library& library, PluginSet plugins) : impl_(std::make_unique<Impl>(library, std::move(plugins))) {}
HttpServer::~HttpServer() = default;

httplib::Server& HttpServer::raw() { return *impl_->server; }

bool HttpServer::bindPort(int port) {
    if (impl_->server->bind_to_port("127.0.0.1", port)) return true;
    // 绑定失败之后这个服务对象不能再绑定别的端口，换一个新的。
    impl_->rebuild();
    return false;
}

void HttpServer::setPort(int port) { impl_->port = port; }

std::string HttpServer::entryUrl() const {
    const Plugin* plugin = impl_->plugins.defaultPlugin();
    return plugin != nullptr ? plugin->prefix + "/" : std::string("/api/library");
}

}  // namespace tickink::host
