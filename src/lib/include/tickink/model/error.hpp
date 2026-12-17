#pragma once

#include <exception>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "tickink/model/issue.hpp"

namespace tickink {

// 系统错误码的说明文字，可以直接放进错误对象和问题里。系统给的文字用的是系统的语言和代码页，
// 不一定是 UTF-8；放不进 JSON 的话只报错误码，总比整个响应序列化不出来强。
std::string errorText(const std::error_code& ec);

namespace errors {
inline constexpr std::string_view kBadRequest = "BAD_REQUEST";
inline constexpr std::string_view kNotFound = "NOT_FOUND";
inline constexpr std::string_view kLibraryNotFound = "LIBRARY_NOT_FOUND";
inline constexpr std::string_view kTypeNotFound = "TYPE_NOT_FOUND";
inline constexpr std::string_view kCollectionNotFound = "COLLECTION_NOT_FOUND";
inline constexpr std::string_view kDocNotFound = "DOC_NOT_FOUND";
inline constexpr std::string_view kConfigInvalid = "CONFIG_INVALID";
// 新建集合时编号前缀已经被别的集合用了，或者和一个编号带文件夹的集合重叠。
inline constexpr std::string_view kCollectionPrefixTaken = "COLLECTION_PREFIX_TAKEN";
inline constexpr std::string_view kDocInvalid = "DOC_INVALID";
inline constexpr std::string_view kDocNotEditable = "DOC_NOT_EDITABLE";
inline constexpr std::string_view kRevConflict = "REV_CONFLICT";
inline constexpr std::string_view kEncodingError = "ENCODING_ERROR";
inline constexpr std::string_view kPathInvalid = "PATH_INVALID";
// 附件上传的扩展名不在白名单里。
inline constexpr std::string_view kFileTypeNotAllowed = "FILE_TYPE_NOT_ALLOWED";
inline constexpr std::string_view kRequestRejected = "REQUEST_REJECTED";
inline constexpr std::string_view kPayloadTooLarge = "PAYLOAD_TOO_LARGE";
inline constexpr std::string_view kRenderError = "RENDER_ERROR";
inline constexpr std::string_view kWriteFailed = "WRITE_FAILED";
inline constexpr std::string_view kInternal = "INTERNAL";
}  // namespace errors

// 一次请求没能完成。code 给前端翻译，message 是给日志和命令行看的英文。
// HTTP 状态码由宿主按 code 决定，库不知道 HTTP。
struct Error : std::exception {
    std::string code;
    std::string message;
    std::vector<Issue::Param> params;
    std::vector<Issue> details;

    Error(std::string code_, std::string message_, std::vector<Issue::Param> params_ = {},
          std::vector<Issue> details_ = {});
    const char* what() const noexcept override { return message.c_str(); }
};

[[noreturn]] void throwError(std::string_view code, std::string message,
                             std::vector<Issue::Param> params = {}, std::vector<Issue> details = {});

}  // namespace tickink
