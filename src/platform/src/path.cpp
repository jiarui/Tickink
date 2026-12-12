#include "tickink/platform/path.hpp"

#include <exception>
#include <stdexcept>

namespace tickink::platform {

#if defined(_WIN32)

namespace {

std::u8string_view asU8(std::string_view text) {
    return std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size());
}

std::string fromU8(const std::u8string& text) {
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

// Windows 上 canonical() 的结果是 \\?\D:\... 或 \\?\UNC\server\share\... 这样的原始路径。
std::filesystem::path withoutVerbatimPrefix(const std::filesystem::path& path) {
    const std::wstring native = path.native();
    const std::wstring_view text(native);
    constexpr std::wstring_view kUnc = L"\\\\?\\UNC\\";
    constexpr std::wstring_view kPlain = L"\\\\?\\";
    if (text.substr(0, kUnc.size()) == kUnc) {
        return std::filesystem::path(L"\\\\" + std::wstring(text.substr(kUnc.size())));
    }
    if (text.substr(0, kPlain.size()) == kPlain) {
        return std::filesystem::path(std::wstring(text.substr(kPlain.size())));
    }
    return path;
}

}  // namespace

std::filesystem::path utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(asU8(utf8));
}

std::optional<std::string> tryPathToUtf8(const std::filesystem::path& path) {
    try {
        return fromU8(path.u8string());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<std::string> tryGenericUtf8(const std::filesystem::path& path) {
    try {
        return fromU8(path.generic_u8string());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

#else

std::filesystem::path utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(std::string(utf8));
}

// POSIX 上路径的内部编码就是字节串，约定是 UTF-8。直接reinterpret，不经过随 locale 变化的 codecvt。
std::optional<std::string> tryPathToUtf8(const std::filesystem::path& path) {
    return path.native();
}

std::optional<std::string> tryGenericUtf8(const std::filesystem::path& path) {
    return path.native();
}

namespace {

std::filesystem::path withoutVerbatimPrefix(const std::filesystem::path& path) {
    return path;
}

}  // namespace

#endif

std::string pathToUtf8(const std::filesystem::path& path) {
    if (auto text = tryPathToUtf8(path)) return std::move(*text);
    throw std::invalid_argument("path is not valid UTF-16 and cannot be converted to UTF-8");
}

std::string genericUtf8(const std::filesystem::path& path) {
    if (auto text = tryGenericUtf8(path)) return std::move(*text);
    throw std::invalid_argument("path is not valid UTF-16 and cannot be converted to UTF-8");
}

std::string displayPath(const std::filesystem::path& path) {
    return pathToUtf8(withoutVerbatimPrefix(path));
}

}  // namespace tickink::platform
