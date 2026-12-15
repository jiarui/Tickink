#include "tickink/model/utf8.hpp"

#include <cctype>
#include <cstdint>

namespace tickink {

bool isValidUtf8(std::string_view text) {
    const auto* s = reinterpret_cast<const unsigned char*>(text.data());
    const std::size_t size = text.size();

    for (std::size_t i = 0; i < size;) {
        const unsigned char lead = s[i];
        if (lead < 0x80) {
            ++i;
            continue;
        }

        std::size_t length = 0;
        std::uint32_t codePoint = 0;
        std::uint32_t lowest = 0;
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
            codePoint = lead & 0x1F;
            lowest = 0x80;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            codePoint = lead & 0x0F;
            lowest = 0x800;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            codePoint = lead & 0x07;
            lowest = 0x10000;
        } else {
            return false;
        }
        if (i + length > size) return false;

        for (std::size_t k = 1; k < length; ++k) {
            const unsigned char c = s[i + k];
            if ((c & 0xC0) != 0x80) return false;
            codePoint = (codePoint << 6) | (c & 0x3F);
        }
        // 过长编码、代理区、超出上限的码点。
        if (codePoint < lowest || codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF)) {
            return false;
        }
        i += length;
    }
    return true;
}

bool hasUnprintableChar(std::string_view text) {
    const auto* s = reinterpret_cast<const unsigned char*>(text.data());
    const std::size_t size = text.size();

    for (std::size_t i = 0; i < size;) {
        const unsigned char lead = s[i];
        if (lead < 0x80) {
            // 制表符能原样写进 YAML，别的 ASCII 控制字符和 DEL 不能。
            if ((lead < 0x20 && lead != '\t') || lead == 0x7F) return true;
            ++i;
            continue;
        }

        std::size_t length = 0;
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
        }
        // 不是合法的 UTF-8：调用处负责先校验，这里不去猜它想表达什么。
        if (length == 0 || length > size - i) return false;
        std::uint32_t codePoint = lead & (0xFF >> (length + 1));
        for (std::size_t k = 1; k < length; ++k) codePoint = (codePoint << 6) | (s[i + k] & 0x3F);
        // C1 控制字符里只有 U+0085 在 YAML 里算可打印的；U+FFFE 和 U+FFFF 不是字符。
        if ((codePoint >= 0x80 && codePoint <= 0x9F && codePoint != 0x85) || codePoint == 0xFFFE ||
            codePoint == 0xFFFF) {
            return true;
        }
        i += length;
    }
    return false;
}

bool asciiContainsIgnoreCase(std::string_view text, std::string_view part) {
    if (part.empty()) return true;
    if (part.size() > text.size()) return false;
    for (std::size_t start = 0; start + part.size() <= text.size(); ++start) {
        if (asciiEqualIgnoreCase(text.substr(start, part.size()), part)) return true;
    }
    return false;
}

}  // namespace tickink
