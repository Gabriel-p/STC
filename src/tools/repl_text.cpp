#include "tools/repl_text.hpp"

#include <glib.h>

#include <algorithm>

namespace stc {
namespace {
// Bytes at the end of `s` that begin a UTF-8 character without finishing it.
size_t unfinished(std::string_view s) {
    for (size_t n = 1; n <= 3 && n <= s.size(); ++n) {
        const auto c = static_cast<unsigned char>(s[s.size() - n]);
        if ((c & 0xC0) == 0x80) continue;
        const size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        return length > n ? n : 0;
    }
    return 0;
}

// The end of the escape sequence at `i`, or npos if the rest has not arrived.
size_t escape_end(std::string_view s, size_t i) {
    constexpr size_t npos = std::string_view::npos;
    if (i + 1 >= s.size()) return npos;
    const char kind = s[i + 1];
    if (kind == '[') {
        for (size_t j = i + 2; j < s.size(); ++j) {
            const auto c = static_cast<unsigned char>(s[j]);
            if (c >= 0x40 && c <= 0x7E) return j + 1;
            if (c < 0x20 || c > 0x7E) return j;  // Not a sequence after all.
        }
        return npos;
    }
    if (kind == ']' || kind == 'P') {  // Titles, links and the like, up to BEL or ESC backslash.
        for (size_t j = i + 2; j < s.size(); ++j) {
            if (s[j] == '\a') return j + 1;
            if (s[j] == '\x1b') return j + 1 < s.size() ? j + (s[j + 1] == '\\' ? 2 : 0) : npos;
        }
        return npos;
    }
    if (kind >= ' ' && kind <= '/') return i + 2 < s.size() ? i + 3 : npos;  // Character sets.
    return i + 2;
}
}  // namespace

ReplText::Edit ReplText::feed(std::string_view chunk, bool last) {
    constexpr size_t longest_escape = 4096;
    Edit out;
    std::string data = std::move(carry);
    carry.clear();
    data += chunk;
    std::string tail;
    if (const size_t n = last ? 0 : unfinished(data)) {
        tail = data.substr(data.size() - n);
        data.resize(data.size() - n);
    }
    for (size_t i = 0; i < data.size();) {
        const char c = data[i];
        if (c == '\x1b') {
            const size_t end = escape_end(data, i);
            if (end == std::string::npos) {
                if (!last && data.size() - i < longest_escape) {
                    carry = data.substr(i);
                    break;
                }
                ++i;  // Never finished: drop only the escape character.
                continue;
            }
            i = end;
        } else if (c == '\r') {
            size_t j = i;
            while (j < data.size() && data[j] == '\r') ++j;
            if (j == data.size()) {
                if (!last) carry = "\r";  // A newline may follow.
                break;
            }
            if (data[j] != '\n') {
                const size_t line = out.text.rfind('\n');
                if (line == std::string::npos) {
                    out.restart_line = true;
                    out.text.clear();
                } else {
                    out.text.resize(line + 1);
                }
            }
            i = j;
        } else if (c == '\b') {
            if (out.text.empty()) {
                if (!out.restart_line) ++out.back;
            } else if (out.text.back() != '\n') {
                while (out.text.size() > 1 && (static_cast<unsigned char>(out.text.back()) & 0xC0) == 0x80)
                    out.text.pop_back();
                out.text.pop_back();
            }
            ++i;
        } else {
            if (static_cast<unsigned char>(c) >= 0x20 ? c != 0x7F : c == '\n' || c == '\t') out.text += c;
            ++i;
        }
    }
    carry += tail;
    if (!g_utf8_validate(out.text.data(), static_cast<gssize>(out.text.size()), nullptr)) {
        char *valid = g_utf8_make_valid(out.text.data(), static_cast<gssize>(out.text.size()));
        out.text = valid;
        g_free(valid);
    }
    return out;
}

void ReplHistory::push(std::string command) {
    stepping = false;
    while (!command.empty() && g_ascii_isspace(command.back())) command.pop_back();
    if (command.empty() || (!commands.empty() && commands.back() == command)) return;
    commands.push_back(std::move(command));
}

std::string ReplHistory::step(const std::string &input, int direction) {
    if (stepping && input != shown()) stepping = false;  // Edited since.
    if (!stepping) {
        stepping = true;
        prefix = input;
        matches.clear();
        for (const auto &c : commands)
            if (c.starts_with(prefix)) matches.push_back(c);
        at = matches.size();
    }
    if (direction < 0) at = at ? at - 1 : 0;
    else at = std::min(at + 1, matches.size());
    return shown();
}

std::vector<std::string> parse_environment(const std::string &output) {
    std::vector<std::string> out;
    for (size_t start = 0; start < output.size();) {
        size_t end = output.find('\0', start);
        if (end == std::string::npos) end = output.size();
        std::string entry = output.substr(start, end - start);
        start = end + 1;
        const size_t eq = entry.find('=');
        if (eq == std::string::npos) continue;
        // Scripts print before the first entry, so the name is what follows the last newline.
        const size_t line = entry.rfind('\n', eq);
        if (line != std::string::npos) entry.erase(0, line + 1);
        if (entry[0] != '=') out.push_back(std::move(entry));
    }
    return out;
}

}  // namespace stc
