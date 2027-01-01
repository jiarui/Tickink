#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "tickink/host/plugin.hpp"
#include "tickink/library/library.hpp"

namespace tickink::host {

extern const char* const kTickinkVersion;

// 呈现资源的安全响应头，所有响应都带。代价是正文里引用的外站图片加载不出来。
extern const char* const kContentSecurityPolicy;

// 库的错误码 → HTTP 状态码。
int httpStatusFor(std::string_view errorCode);

// 请求出错时返回的错误对象：code、英文的 message、params、details。前端按 code 和 params 翻译。
void sendError(httplib::Response& res, const tickink::Error& error);
void sendError(httplib::Response& res, int status, std::string_view code, std::string message);

// 请求带的 If-None-Match 里有没有当前的标签。按 RFC 9110 的弱比较：GET 用它判断时 W/"x" 和 "x" 算相等，* 对谁都成立。
bool etagMatches(std::string_view header, std::string_view etag);

// 发一个 JSON 响应。放不进 JSON 的字节换成替换字符：请求已经做完了，不能让序列化的异常把它报成失败。
void sendJson(httplib::Response& res, int status, const nlohmann::json& body);
// 正文已经是 JSON 文本时用这个（投影这种几 MB 的响应直接写正文，不建树）。
void sendJsonText(httplib::Response& res, int status, std::string body);

// 库的接口：/api/*。path 是 req.path，方法已经由路由分好了。
void handleApi(const httplib::Request& req, httplib::Response& res, Library& library);

// 宿主的接口：呈现清单来自插件目录，不属于库。
void handlePresentations(const httplib::Request& req, httplib::Response& res, const PluginSet& plugins);

// 附件：/raw/<相对知识库根的路径>。
void handleRaw(const httplib::Request& req, httplib::Response& res, Library& library);

// 装配好的 HTTP 服务：请求校验、库的接口、附件、呈现的静态资源和单页应用回退。
// 调用处负责绑定端口、监听和退出。
class HttpServer {
public:
    HttpServer(Library& library, PluginSet plugins);
    ~HttpServer();
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    httplib::Server& raw();

    // 在 127.0.0.1 上绑定一个端口。端口被占用时返回 false；之后还能接着试别的端口。
    bool bindPort(int port);

    // 绑定成功之后调用：Host 和 Origin 校验要知道该比较哪个端口。
    void setPort(int port);

    // 入口的路径：默认呈现的前缀，没有呈现时是库的接口。
    std::string entryUrl() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace tickink::host
