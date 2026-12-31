#include "tickink/library/library.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>

#include "tickink/library/attachments.hpp"
#include "tickink/library/validate.hpp"
#include "tickink/model/error.hpp"
#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"
#include "tickink/platform/process.hpp"

namespace tickink {

namespace {

// 单个附件的上限。上传白名单和提供白名单在 attachments.cpp 里，是同一份。
constexpr std::size_t kMaxUploadBytes = 20u * 1024u * 1024u;
constexpr int kMaxNameAttempts = 1000;
constexpr std::size_t kMaxNameBytes = 120;

std::atomic<unsigned long long> g_tempCounter{0};

bool isAsciiAlnum(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

std::size_t utf8SequenceLength(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 0;
}

// 文件名会原样进 Markdown 链接，所以只保留不会破坏链接语法的字符：
// 字母数字、-、_、.，以及合法的 UTF-8 序列。路径分隔符、冒号和控制字符直接去掉
// （目录按文档所属类型定，名字里的路径没有意义）；其余会破坏链接的字符（空格、括号、# 等）换成 -。
// 空格也换掉：Markdown 的链接目标里有空格就不再是一个链接，除非用 <> 包起来。
std::string sanitizeName(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c < 0x80) {
            if (c == '/' || c == '\\' || c == ':' || c < 0x20 || c == 0x7F) {
                // 去掉，不占位。
            } else if (isAsciiAlnum(c) || c == '-' || c == '_' || c == '.') {
                out.push_back(static_cast<char>(c));
            } else {
                out.push_back('-');
            }
            ++i;
            continue;
        }
        const std::size_t length = utf8SequenceLength(c);
        bool valid = length != 0 && i + length <= raw.size();
        for (std::size_t k = 1; valid && k < length; ++k) {
            valid = (static_cast<unsigned char>(raw[i + k]) & 0xC0) == 0x80;
        }
        if (!valid) {
            out.push_back('-');
            ++i;
            continue;
        }
        out.append(raw.substr(i, length));
        i += length;
    }

    // 连续替换出来的 - 合并成一个，名字不至于太碎。
    std::string collapsed;
    for (const char c : out) {
        if (c == '-' && !collapsed.empty() && collapsed.back() == '-') continue;
        collapsed.push_back(c);
    }
    out.swap(collapsed);

    // 扩展名前面不留替换出来的 -：截图 (1).png 变成 截图-1.png。
    const std::size_t dot = out.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        std::size_t end = dot;
        while (end > 0 && out[end - 1] == '-') --end;
        if (end != dot) out.erase(end, dot - end);
    }

    // 开头的 - 都去掉。点只在前面的部分还带得动扩展名时才剥：../../etc.png 变成 etc.png，
    // 而 .png 这种只剩扩展名的名字保留原样，调用方认得出它没有名字，不会落成隐藏文件。
    while (!out.empty() && out.front() == '-') out.erase(out.begin());
    while (!out.empty() && out.front() == '.' && out.find('.', 1) != std::string::npos) out.erase(out.begin());
    while (!out.empty() && (out.back() == '.' || out.back() == '-')) out.pop_back();
    return out;
}

// 截到不超过 limit 字节，不切断 UTF-8 序列，并保住扩展名。
std::string truncateName(const std::string& name, std::size_t limit) {
    if (name.size() <= limit) return name;
    const std::size_t dot = name.rfind('.');
    std::string extension = dot == std::string::npos ? std::string() : name.substr(dot);
    if (extension.size() > 16) extension.clear();
    std::size_t keep = limit > extension.size() ? limit - extension.size() : 0;
    while (keep > 0 && (static_cast<unsigned char>(name[keep]) & 0xC0) == 0x80) --keep;
    if (keep == 0) return extension;  // 极端情况：扩展名太长，宁可只剩扩展名
    return name.substr(0, keep) + extension;
}

// Windows 上的设备名带着扩展名也不行：CON.png 仍然是 CON。改成 _CON.png。
std::string avoidDeviceName(const std::string& name) {
    static const char* const kReserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4",
                                            "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2",
                                            "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const std::size_t dot = name.find('.');
    std::string stem = name.substr(0, dot);
    for (char& c : stem) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const char* reserved : kReserved) {
        if (stem == reserved) return "_" + name;
    }
    return name;
}

// 小写扩展名，不带点。没有扩展名时返回空。
std::string extensionOf(std::string_view name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size()) return {};
    std::string extension(name.substr(dot + 1));
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return extension;
}

std::string tempName() {
    const auto pid = static_cast<unsigned long long>(platform::currentProcess().pid);
    return ".upload-" + std::to_string(pid) + "-" + std::to_string(g_tempCounter.fetch_add(1)) + ".tmp";
}

}  // namespace

std::string Library::uploadAttachment(const DocId& id, std::string_view name, std::string_view data) {
    std::lock_guard<std::mutex> writeLock(writeMutex_);

    // 快照按节流取，最多是两秒前的。上传不分配编号、不带 rev，要从索引里读的只有这篇属于哪个集合、哪个类型；
    // 写出去的又不是 .md，上传前后都不需要新快照。外部刚建出来或者挪过来的文档可能还不在快照里，找不到再强制重扫。
    std::shared_ptr<const LibraryState> state = fresh(false);
    if (!state->skeleton->byId.contains(id)) state = fresh(true);
    const auto found = state->skeleton->byId.find(id);
    if (found == state->skeleton->byId.end()) {
        throwError(errors::kDocNotFound, "document does not exist: " + id, {{"id", id}});
    }
    const std::shared_ptr<const DocumentData> doc = state->docs[found->second];
    const CollectionDef* collection = state->collection(doc->collection);
    if (collection == nullptr) throwError(errors::kInternal, "the document's collection is gone: " + id);
    if (collection->configError) {
        throwError(errors::kConfigInvalid, "the collection has configuration errors, it is read-only",
                   {{"collection", collection->name}});
    }
    const TypeDef* type = state->type(collection->typeName);
    if (type == nullptr) {
        throwError(errors::kConfigInvalid, "the collection's type is missing", {{"type", collection->typeName}});
    }

    if (data.size() > kMaxUploadBytes) {
        throwError(errors::kPayloadTooLarge, "the attachment is larger than 20 MB",
                   {{"limit", std::to_string(kMaxUploadBytes)}});
    }

    std::string clean = truncateName(avoidDeviceName(sanitizeName(name)), kMaxNameBytes);
    if (clean.empty()) throwError(errors::kBadRequest, "the attachment needs a file name", {{"param", "name"}});

    const std::string extension = extensionOf(clean);
    if (!isUploadableExtension(extension)) {
        throwError(errors::kFileTypeNotAllowed, "this file type cannot be uploaded", {{"extension", extension}});
    }

    // 只剩扩展名的名字（.png）落盘会是隐藏文件：按没有名字拒绝，目录也不能建。
    const std::string suffix = "." + extension;
    const std::string base = clean.substr(0, clean.size() - suffix.size());
    if (base.empty()) throwError(errors::kBadRequest, "the attachment needs a file name", {{"param", "name"}});

    // 类型声明了 attachments 就存那里，否则存知识库根的 files/。
    const std::string dir = type->attachments ? *type->attachments : std::string("files");
    std::error_code ec;
    std::filesystem::create_directories(absolutePath(dir), ec);
    if (ec) {
        throwError(errors::kWriteFailed, "cannot create the attachment directory: " + errorText(ec),
                   {{"path", dir}});
    }

    for (int attempt = 0; attempt < kMaxNameAttempts; ++attempt) {
        const std::string candidate =
            attempt == 0 ? clean : base + "-" + std::to_string(attempt) + suffix;
        const std::filesystem::path target = absolutePath(dir) / platform::utf8ToPath(candidate);

        // 先写点开头的临时文件，再用“不覆盖的改名”落盘：目标刚被别的进程建出来时，
        // 改名会失败，换下一个序号，而不是覆盖它。
        const std::filesystem::path temp = absolutePath(dir) / platform::utf8ToPath(tempName());
        if (std::error_code write = platform::createNewFile(temp, data); write) {
            if (platform::isFileExistsError(write)) continue;  // 临时文件名撞了，换一个重来
            throwError(errors::kWriteFailed, "cannot write the attachment: " + errorText(write),
                       {{"path", dir}});
        }

        const std::error_code renamed = platform::renameNoReplace(temp, target);
        if (!renamed) return "/" + dir + "/" + candidate;

        platform::removeFile(temp);
        if (!platform::isFileExistsError(renamed)) {
            throwError(errors::kWriteFailed, "cannot write the attachment: " + errorText(renamed),
                       {{"path", dir}});
        }
    }

    throwError(errors::kWriteFailed, "cannot find a free attachment name after " +
                                         std::to_string(kMaxNameAttempts) + " attempts",
               {{"path", dir}});
}

}  // namespace tickink
