#include "encoding.hpp"

#include <cstdint>
#include <cstring>
#include <glib.h>
#include <mutex>

namespace stc {
namespace {
constexpr const char *western = "Windows-1252";
std::mutex fallback_mutex;
std::string fallback = western;

// 0x80 to 0x9F. The five bytes that Windows-1252 leaves undefined stand for the
// control characters of the same number, so that every file can be written back.
constexpr uint16_t kWestern[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D,
    0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A,
    0x0153, 0x009D, 0x017E, 0x0178};

bool is_western(const std::string &charset) {
    return !g_ascii_strcasecmp(charset.c_str(), western) || !g_ascii_strcasecmp(charset.c_str(), "CP1252");
}

std::string from_western(std::string_view data) {
    std::string out;
    out.reserve(data.size() + data.size() / 16);
    for (const unsigned char c : data) {
        if (c < 0x80) {
            out += static_cast<char>(c);
            continue;
        }
        char bytes[6];
        out.append(bytes, static_cast<size_t>(g_unichar_to_utf8(c < 0xA0 ? kWestern[c - 0x80] : c, bytes)));
    }
    return out;
}

bool to_western(std::string_view text, std::string &out) {
    out.reserve(text.size());
    for (const char *p = text.data(), *end = p + text.size(); p < end; p = g_utf8_next_char(p)) {
        const gunichar c = static_cast<unsigned char>(*p) < 0x80 ? static_cast<gunichar>(*p) : g_utf8_get_char(p);
        if (c < 0x80 || (c >= 0xA0 && c <= 0xFF)) {
            out += static_cast<char>(c);
            continue;
        }
        size_t i = 0;
        while (i < 32 && kWestern[i] != c) ++i;
        if (i == 32) return false;
        out += static_cast<char>(0x80 + i);
    }
    return true;
}

bool convert(std::string_view in, const char *to, const char *from, std::string &out) {
    if (in.empty()) return out.clear(), true;
    gsize read = 0, written = 0;
    char *result = g_convert(in.data(), static_cast<gssize>(in.size()), to, from, &read, &written, nullptr);
    if (!result) return false;
    const bool whole = read == in.size();
    if (whole) out.assign(result, written);
    g_free(result);
    return whole;
}

bool has_nul(std::string_view text) {
    return !text.empty() && std::memchr(text.data(), 0, text.size());
}
}  // namespace

bool tidy(std::string &text, bool trim, std::string_view last) {
    const size_t before = text.size();
    if (trim) {
        size_t to = 0, kept = 0;  // Written so far, and up to the last letter that is no blank.
        for (const char c : text) {
            if (c == '\n' || c == '\r') to = kept;
            text[to++] = c;
            if (c != ' ' && c != '\t') kept = to;
        }
        text.resize(kept);
    }
    const bool trimmed = text.size() != before;
    if (last.empty() || text.empty() || text.back() == '\n' || text.back() == '\r') return trimmed;
    text += last;
    return true;
}

bool is_ascii(std::string_view text) {
    const char *p = text.data(), *end = p + text.size();
    for (; end - p >= 64; p += 64) {
        uint64_t words[8], any = 0;
        std::memcpy(words, p, sizeof words);
        for (const uint64_t w : words) any |= w;
        if (any & 0x8080808080808080ull) return false;
    }
    for (; p < end; ++p)
        if (*p & 0x80) return false;
    return true;
}

std::optional<std::string> to_utf8(std::string &data) {
    std::string out;
    for (const auto &[mark, charset] : {std::pair{"\xff\xfe", "UTF-16LE"}, std::pair{"\xfe\xff", "UTF-16BE"}}) {
        if (!data.starts_with(mark)) continue;
        // Odd bytes or half a surrogate pair: not text after all.
        if (!convert(data, "UTF-8", charset, out) || has_nul(out)) break;
        data = std::move(out);
        return charset;
    }
    if (g_utf8_validate(data.data(), static_cast<gssize>(data.size()), nullptr)) return "";  // Also free of NULs.
    if (has_nul(data)) return std::nullopt;
    std::string charset;
    {
        std::lock_guard lock(fallback_mutex);
        charset = fallback;
    }
    if (!is_western(charset) && convert(data, "UTF-8", charset.c_str(), out) && !has_nul(out)) {
        std::string back;
        if (convert(out, charset.c_str(), "UTF-8", back) && back == data) {
            data = std::move(out);
            return charset;
        }
    }
    data = from_western(data);
    return western;
}

bool from_utf8(std::string &text, const std::string &charset) {
    if (charset.empty()) return true;
    if (!g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) return false;
    std::string out;
    if (is_western(charset) ? !to_western(text, out) : !convert(text, charset.c_str(), "UTF-8", out)) return false;
    text = std::move(out);
    return true;
}

std::string charset_label(const std::string &charset, bool bom) {
    if (charset.empty()) return bom ? "UTF-8 with BOM" : "UTF-8";
    if (charset == "UTF-16LE") return "UTF-16 LE";
    if (charset == "UTF-16BE") return "UTF-16 BE";
    return charset;
}

bool charset_known(const std::string &name) {
    if (name.empty() || is_western(name)) return true;
    const GIConv cd = g_iconv_open("UTF-8", name.c_str());
    if (cd == reinterpret_cast<GIConv>(-1)) return false;
    g_iconv_close(cd);
    return true;
}

void set_fallback_charset(const std::string &name) {
    const bool plain = name.empty() || is_western(name) || !charset_known(name);
    std::lock_guard lock(fallback_mutex);
    fallback = plain ? western : name;
}

}  // namespace stc
