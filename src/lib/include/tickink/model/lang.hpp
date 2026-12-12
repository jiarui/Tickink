#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tickink {

inline constexpr std::string_view kLangChinese = "zh-CN";
inline constexpr std::string_view kLangEnglish = "en";

// 把浏览器报告的语言标签归到两种界面语言之一：zh-* 归到 zh-CN，其余归到 en。
std::string normalizeLanguage(std::string_view tag);

// 本地化文本：要么是一个字符串（所有语言都用它），要么是“语言 → 文本”的表。
struct LocalizedText {
    std::optional<std::string> plain;
    std::vector<std::pair<std::string, std::string>> entries;

    bool empty() const { return !plain && entries.empty(); }

    // 回退顺序：当前语言、英文。都没有时返回空，由调用处决定拿什么顶上。
    std::optional<std::string> resolve(std::string_view lang) const;
};

}  // namespace tickink
