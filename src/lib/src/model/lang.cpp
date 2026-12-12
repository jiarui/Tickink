#include "tickink/model/lang.hpp"

#include <cctype>

namespace tickink {

namespace {

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::string normalizeLanguage(std::string_view tag) {
    // 只看主语言子标签，大小写不敏感；zh-TW、zh-HK、zh 都归到 zh-CN。
    const std::string loweredTag = lowered(tag);
    const std::size_t end = loweredTag.find_first_of("-_ ");
    const std::string_view primary =
        std::string_view(loweredTag).substr(0, end == std::string::npos ? loweredTag.size() : end);
    if (primary == "zh") return std::string(kLangChinese);
    return std::string(kLangEnglish);
}

std::optional<std::string> LocalizedText::resolve(std::string_view lang) const {
    if (plain) return plain;
    std::string_view wanted[] = {lang, kLangEnglish};
    for (const std::string_view language : wanted) {
        for (const auto& entry : entries) {
            if (entry.first == language) return entry.second;
        }
    }
    return std::nullopt;
}

}  // namespace tickink
