#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace stc {

// Words and characters of a text in UTF-8, which may come in parts. A word is
// what has white space around it, and the two bytes that end a line in Windows
// files are one character.
struct TextCount {
    size_t words = 0, chars = 0;
    unsigned char last = ' ';

    void add(std::string_view text) {
        const auto *p = reinterpret_cast<const unsigned char *>(text.data());
        const auto space = [](unsigned char c) { return static_cast<uint8_t>((c == ' ') | (static_cast<unsigned char>(c - 9) < 5)); };
        if (text.empty()) return;
        const auto one = [&](unsigned char before, unsigned char c) {
            words += space(before) & (space(c) ^ 1);
            chars += (c & 0xC0) != 0x80;
            chars -= (before == '\r') & (c == '\n');
        };
        one(last, p[0]);
        // Sums of bytes, few enough not to overflow, which the compiler does many at a time.
        for (size_t i = 1; i < text.size();) {
            const size_t end = text.size() - i < 255 ? text.size() : i + 255;
            uint8_t w = 0, c = 0, pairs = 0;
            for (; i < end; ++i) {
                w = static_cast<uint8_t>(w + (space(p[i - 1]) & (space(p[i]) ^ 1)));
                c = static_cast<uint8_t>(c + ((p[i] & 0xC0) != 0x80));
                pairs = static_cast<uint8_t>(pairs + ((p[i - 1] == '\r') & (p[i] == '\n')));
            }
            words += w;
            chars += c;
            chars -= pairs;
        }
        last = p[text.size() - 1];
    }
};

}  // namespace stc
