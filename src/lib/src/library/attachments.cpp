#include "tickink/library/attachments.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

namespace tickink {

namespace {

struct AttachmentType {
    const char* extension;
    const char* mime;
};

// 提供白名单，也是上传白名单。浏览器会把 svg、html、xhtml、xml 当文档执行，所以它们不在这里。
constexpr AttachmentType kTypes[] = {
    {"png", "image/png"},        {"jpg", "image/jpeg"},   {"jpeg", "image/jpeg"},
    {"gif", "image/gif"},        {"webp", "image/webp"},  {"avif", "image/avif"},
    {"mp3", "audio/mpeg"},       {"wav", "audio/wav"},    {"ogg", "audio/ogg"},
    {"m4a", "audio/mp4"},        {"opus", "audio/ogg"},   {"flac", "audio/flac"},
    {"mp4", "video/mp4"},        {"webm", "video/webm"},  {"mov", "video/quicktime"},
    {"ogv", "video/ogg"},        {"pdf", "application/pdf"},
};

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::optional<std::string_view> inlineAttachmentType(std::string_view extension) {
    const std::string name = lowered(extension);
    for (const AttachmentType& type : kTypes) {
        if (name == type.extension) return std::string_view(type.mime);
    }
    return std::nullopt;
}

bool isUploadableExtension(std::string_view extension) {
    return inlineAttachmentType(extension).has_value();
}

}  // namespace tickink
