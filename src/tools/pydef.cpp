#include "tools/pydef.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace stc::pydef {
namespace {
constexpr size_t kSignature = 4000, kDoc = 6000;

constexpr bool word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c & 0x80);
}
constexpr bool blank(char c) { return c == ' ' || c == '\t'; }

size_t skip_blank(std::string_view t, size_t p) {
    while (p < t.size() && blank(t[p])) ++p;
    return p;
}

size_t line_end(std::string_view t, size_t p) { return std::min(t.find('\n', p), t.size()); }

bool takes(std::string_view t, size_t &p, std::string_view w) {
    if (t.substr(p, w.size()) != w || p + w.size() >= t.size() || !blank(t[p + w.size()])) return false;
    p = skip_blank(t, p + w.size());
    return true;
}

// Past a string literal that starts at p, or p + 1.
size_t past_string(std::string_view t, size_t p) {
    const char q = t[p];
    const bool triple = t.substr(p, 3) == std::string(3, q);
    size_t i = p + (triple ? 3 : 1);
    for (; i < t.size(); ++i) {
        if (t[i] == '\\') ++i;
        else if (triple ? t.substr(i, 3) == std::string(3, q) : t[i] == q) return i + (triple ? 3 : 1);
        else if (!triple && t[i] == '\n') return i;
    }
    return t.size();
}

// The colon that ends a def or class header, or npos.
size_t header_end(std::string_view t, size_t p) {
    const size_t limit = std::min(t.size(), p + kSignature);
    int depth = 0;
    while (p < limit) {
        const char c = t[p];
        if (c == '"' || c == '\'') {
            p = past_string(t, p);
            continue;
        }
        if (c == '#') {
            p = line_end(t, p);
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth <= 0 && (c == ':' || c == '\n')) return c == ':' ? p : std::string_view::npos;
        ++p;
    }
    return std::string_view::npos;
}

// Removes `indent` columns of indentation from the lines after the first.
std::string dedent(std::string_view t, size_t indent) {
    std::string out;
    for (size_t p = 0; p <= t.size();) {
        const size_t end = line_end(t, p);
        std::string_view l = t.substr(p, end - p);
        if (p) {
            size_t n = 0;
            while (n < indent && n < l.size() && blank(l[n])) ++n;
            l.remove_prefix(n);
            out += '\n';
        }
        while (!l.empty() && (blank(l.back()) || l.back() == '\r')) l.remove_suffix(1);
        out += l;
        p = end + 1;
    }
    return out;
}

// The docstring of the block after the colon at p.
std::string docstring(std::string_view t, size_t p) {
    ++p;
    for (;;) {  // Over comments and blank lines.
        while (p < t.size() && (blank(t[p]) || t[p] == '\n' || t[p] == '\r')) ++p;
        if (p >= t.size() || t[p] != '#') break;
        p = line_end(t, p);
    }
    while (p < t.size() && std::strchr("rRuU", t[p])) ++p;
    if (p >= t.size() || (t[p] != '"' && t[p] != '\'')) return {};
    const size_t end = past_string(t, p);
    const size_t q = t.substr(p, 3) == std::string(3, t[p]) ? 3 : 1;
    if (end < p + 2 * q) return {};
    std::string_view body = t.substr(p + q, std::min(end - p - 2 * q, kDoc));
    // The indentation the later lines share.
    size_t shared = std::string_view::npos;
    for (size_t l = line_end(body, 0); l < body.size(); l = line_end(body, l + 1)) {
        const size_t text = skip_blank(body, l + 1);
        if (text < body.size() && body[text] != '\n' && body[text] != '\r') shared = std::min(shared, text - l - 1);
    }
    std::string out = dedent(body, shared == std::string_view::npos ? 0 : shared);
    const size_t a = out.find_first_not_of(" \t\n");
    if (a == std::string::npos) return {};
    return out.substr(a, out.find_last_not_of(" \t\n") - a + 1);
}

// `def __init__(…)` of the class whose colon is at p and whose keyword is at `column`.
std::string constructor(std::string_view t, size_t p, size_t column) {
    for (size_t at = line_end(t, p) + 1; at < t.size(); at = line_end(t, at) + 1) {
        const size_t text = skip_blank(t, at);
        if (text >= t.size() || t[text] == '\n' || t[text] == '\r' || t[text] == '#') continue;
        if (text - at <= column && t[text] != ')' && t[text] != '"' && t[text] != '\'') return {};
        if (t.substr(text, 13) != "def __init__(") continue;
        const size_t end = header_end(t, text);
        return end == std::string_view::npos ? std::string() : dedent(t.substr(text, end - text), text - at);
    }
    return {};
}
}  // namespace

std::vector<Definition> find(std::string_view t, std::string_view name, size_t most) {
    std::vector<Definition> out;
    if (name.empty()) return out;
    size_t line = 0, counted = 0;
    for (size_t at = t.find(name); at != std::string_view::npos && out.size() < most; at = t.find(name, at + 1)) {
        const size_t after = at + name.size();
        if ((at && word(t[at - 1])) || (after < t.size() && word(t[after]))) continue;
        const size_t before = at ? t.rfind('\n', at - 1) : std::string_view::npos;
        const size_t start = before == std::string_view::npos ? 0 : before + 1;
        size_t p = skip_blank(t, start);
        const size_t column = p - start, head = p;
        takes(t, p, "async");
        const bool cls = takes(t, p, "class");
        const bool def = !cls && takes(t, p, "def");
        Definition d;
        if ((cls || def) && p == at) {
            const size_t end = header_end(t, after);
            if (end == std::string_view::npos) {
                d.signature = std::string(t.substr(head, line_end(t, head) - head));
            } else {
                d.signature = dedent(t.substr(head, end - head), column);
                d.doc = docstring(t, end);
                if (cls)
                    if (const std::string init = constructor(t, end, column); !init.empty()) d.signature += "\n    " + init;
            }
        } else if (at == start) {
            const size_t eq = skip_blank(t, after);
            const bool typed = eq < t.size() && t[eq] == ':';
            if (!typed && !(eq + 1 < t.size() && t[eq] == '=' && t[eq + 1] != '=')) continue;
            d.signature = std::string(t.substr(start, std::min<size_t>(line_end(t, start) - start, 200)));
        } else {
            continue;
        }
        while (!d.signature.empty() && (blank(d.signature.back()) || d.signature.back() == '\r')) d.signature.pop_back();
        line += static_cast<size_t>(std::count(t.begin() + static_cast<std::ptrdiff_t>(counted), t.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
        counted = at;
        d.line = line;
        d.column = at - start;
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<Word> words(std::string_view text, size_t caret) {
    auto part = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c & 0x80); };
    std::vector<Word> out;
    std::unordered_map<std::string_view, size_t> place;
    for (size_t i = 0; i < text.size();) {
        if (!part(text[i])) {
            ++i;
            continue;
        }
        size_t end = i + 1;
        while (end < text.size() && part(text[end])) ++end;
        const std::string_view word = text.substr(i, end - i);
        const size_t at = i;
        i = end;
        const bool attribute = at && text[at - 1] == '.';
        if ((word[0] >= '0' && word[0] <= '9') || word.size() > 100 || (word.size() < 3 && !attribute) || (caret >= at && caret < end)) continue;
        const size_t distance = caret == std::string_view::npos ? 0 : at > caret ? at - caret : caret - at;
        const auto [it, fresh] = place.try_emplace(word, out.size());
        if (fresh) out.push_back({std::string(word), distance, attribute});
        Word &w = out[it->second];
        w.distance = std::min(w.distance, distance);
        w.attribute |= attribute;
    }
    return out;
}

}  // namespace stc::pydef
