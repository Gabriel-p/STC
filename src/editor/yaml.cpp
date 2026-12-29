// Highlights YAML a line at a time.
#include "markup.hpp"

#include <string>

namespace stc {
namespace {
using namespace markup;

struct State {
    unsigned quote = 0;   // 1 in "text", 2 in 'text' that goes on in the next line.
    unsigned flow = 0;    // How many { and [ are open, up to 15.
    unsigned least = 0;   // In a text after | or >, how far its lines are indented at least, plus one.

    static State unpack(uint32_t s) { return {s & 3, s >> 2 & 15, s >> 6 & 4095}; }
    uint32_t packed() const { return quote | flow << 2 | least << 6; }
};

constexpr bool flow_sign(char c) { return c == ',' || c == '[' || c == ']' || c == '{' || c == '}'; }

// One past the end of quoted text that began before `i`, with its escapes. `quote` stays set when it does not end here.
size_t quoted(const Line &l, size_t i, unsigned &quote) {
    const char sign = quote == 1 ? '"' : '\'';
    size_t j = i;
    for (; j < l.size(); ++j) {
        if (sign == '"' && l.text[j] == '\\') {
            l.ink(j, j + 2, ink_escape);
            ++j;
        } else if (l.text[j] == sign && sign == '\'' && l.at(j + 1) == '\'') {
            l.ink(j, j + 2, ink_escape);
            ++j;
        } else if (l.text[j] == sign) {
            l.ink(j, j + 1, ink_mark);
            quote = 0;
            return j + 1;
        } else {
            l.ink(j, j + 1, ink_string);
        }
    }
    return l.size();
}

int plain(std::string_view w) {
    std::string low = " ";
    for (char c : w) low += static_cast<char>(c >= 'A' && c <= 'Z' ? c | 32 : c);
    if (std::string_view(" true false null yes no on off ~ .nan .inf -.inf +.inf ").find(low + " ") != std::string_view::npos) return ink_constant;
    const bool sign = w[0] == '-' || w[0] == '+';
    const std::string_view n = w.substr(sign);
    if (!n.empty() && (digit(n[0]) || (n[0] == '.' && n.size() > 1 && digit(n[1])))) {
        const std::string_view letters = n.starts_with("0x") || n.starts_with("0o") ? "0123456789abcdefABCDEFxo_" : "0123456789.eE+-_:";
        if (n.find_first_not_of(letters) == std::string_view::npos) return ink_number;
        if (n.size() >= 10 && n[4] == '-' && n[7] == '-' && n.find_first_not_of("0123456789-:.TtZz+ ") == std::string_view::npos) return ink_number;  // A date.
    }
    return ink_string;
}
}  // namespace

uint32_t style_yaml(std::string_view line, uint32_t before, char *style) {
    const Line l{line_end_cut(line), style};
    State s = State::unpack(before);
    size_t i = l.skip(0);
    if (s.least) {
        if (i == l.size() || i + 1 >= s.least) {
            if (!(i == 0 && (l.text.starts_with("---") || l.text.starts_with("...")))) {
                l.ink(i, l.size(), ink_string);
                return before;
            }
        }
        s.least = 0;
    }
    if (s.quote) i = quoted(l, 0, s.quote);
    else if (!i && !s.flow) {
        if (l.at(0) == '%') {
            l.ink(0, l.size(), ink_control);
            return 0;
        }
        if ((l.text.starts_with("---") || l.text.starts_with("...")) && (l.size() == 3 || blank(l.text[3]))) {
            l.ink(0, 3, ink_mark);
            i = 3;
        }
    }
    size_t node = 0;       // Where the last - or key starts, plus one: a text after | is deeper than that.
    bool start = true;     // Whether a key can be here.
    while (i < l.size()) {
        const char c = l.text[i];
        const char next = l.at(i + 1);
        const bool ends = !next || blank(next);
        size_t j = i + 1;
        if (blank(c)) {
        } else if (c == '#' && (!i || blank(l.text[i - 1]))) {
            l.ink(i, l.size(), ink_comment);
            break;
        } else if ((c == '-' || c == '?') && ends && !s.flow) {
            l.ink(i, j, ink_operator);
            node = i + 1;
        } else if (c == ':' && (ends || s.flow)) {
            l.ink(i, j, ink_separator);
            start = s.flow > 0;
        } else if (flow_sign(c) && (s.flow || c == '[' || c == '{')) {
            l.ink(i, j, c == ',' ? ink_separator : ink_bracket);
            if (c == '[' || c == '{') s.flow = std::min(15u, s.flow + 1);
            else if (c != ',' && s.flow) --s.flow;
            start = true;
        } else if (c == '&' || c == '*' || c == '!') {
            while (j < l.size() && !blank(l.text[j]) && !(s.flow && flow_sign(l.text[j]))) ++j;
            l.ink(i, j, c == '!' ? ink_builtin : ink_name);
        } else if ((c == '|' || c == '>') && !s.flow) {
            while (j < l.size() && (digit(l.text[j]) || l.text[j] == '+' || l.text[j] == '-')) ++j;
            l.ink(i, j, ink_operator);
            s.least = static_cast<unsigned>(std::min<size_t>(4094, node + 1));
            j = l.skip(j);
            if (l.at(j) == '#') l.ink(j, l.size(), ink_comment);
            break;
        } else if (c == '"' || c == '\'') {
            l.ink(i, j, ink_mark);
            s.quote = c == '"' ? 1 : 2;
            j = quoted(l, j, s.quote);
            const size_t colon = l.skip(j);
            if (start && !s.quote && l.at(colon) == ':') {
                for (size_t k = i; k < j; ++k)
                    if (static_cast<unsigned char>(style[k]) == ink_string) style[k] = static_cast<char>(ink_key);
                node = i + 1;
            }
        } else {
            // Up to ": ", " #" or, between brackets, one of their signs.
            bool key = false;
            for (j = i; j < l.size(); ++j) {
                const char d = l.text[j];
                if (d == ':' && (j + 1 == l.size() || blank(l.text[j + 1]) || (s.flow && flow_sign(l.text[j + 1])))) {
                    key = true;
                    break;
                }
                if ((d == '#' && j > i && blank(l.text[j - 1])) || (s.flow && flow_sign(d))) break;
            }
            size_t end = j;
            while (end > i && blank(l.text[end - 1])) --end;
            if (key && start) {
                l.ink(i, end, ink_key);
                node = i + 1;
            } else if (end > i) {
                l.ink(i, end, plain(l.text.substr(i, end - i)));
            }
            j = std::max(j, i + 1);
        }
        i = j;
    }
    return s.packed();
}

}  // namespace stc
