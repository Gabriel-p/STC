#include "csv.hpp"

#include <algorithm>
#include <cstdlib>
#include <glib.h>

namespace stc::csv {
namespace {
constexpr bool blank(char c) { return c == ' ' || c == '\t'; }

size_t skip(std::string_view s, size_t i) {
    while (i < s.size() && blank(s[i])) ++i;
    return i;
}

// Past the quote that closes a field whose text goes on at i, or npos.
size_t closing(std::string_view s, size_t i) {
    while ((i = s.find('"', i)) != std::string_view::npos) {
        if (i + 1 < s.size() && s[i + 1] == '"') i += 2;
        else return i + 1;
    }
    return std::string_view::npos;
}

// Lines with their place and without their ends.
template <typename F> void each_line(std::string_view text, F &&f) {
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find_first_of("\r\n", at);
        if (end == std::string_view::npos) end = text.size();
        size_t next = end < text.size() ? end + 1 : end;
        if (next < text.size() && text[end] == '\r' && text[next] == '\n') ++next;
        if (!f(at, end, next)) return;
        at = next;
    }
}

bool number(std::string_view s) {
    const std::string t(trimmed(s));
    if (t.empty() || !(g_ascii_isdigit(t[0]) || std::string_view("+-.nN").find(t[0]) != std::string_view::npos)) return false;
    char *end = nullptr;
    g_ascii_strtod(t.c_str(), &end);
    return end == t.c_str() + t.size();
}
}  // namespace

Dialect dialect_for(std::string separator) {
    Dialect d;
    d.quoted = separator == "," || separator == ";";
    d.separator = std::move(separator);
    return d;
}

std::string separator_name(const std::string &s) {
    if (s == ",") return "comma";
    if (s == ";") return "semicolon";
    if (s == "\t") return "tab";
    if (s == "|") return "bar";
    if (s == " ") return "spaces";
    if (s == ":") return "colon";
    return s;
}

bool split(std::string_view line, const Dialect &d, State &state, std::vector<Field> &out) {
    out.clear();
    uint32_t column = state.column;
    size_t at = 0;
    bool sound = true;
    if (d.blanks()) {
        for (at = skip(line, 0); at < line.size(); at = skip(line, at)) {
            size_t end = at;
            while (end < line.size() && !blank(line[end])) ++end;
            out.push_back({at, end, column++});
            at = end;
        }
        state = {};
        return true;
    }
    bool open = state.open;
    state = {};
    for (;; ++column) {
        const size_t first = skip(line, at);
        size_t end = std::string_view::npos;
        if (open || (d.quoted && first < line.size() && line[first] == '"')) {
            const size_t shut = closing(line, open ? 0 : first + 1);
            if (shut == std::string_view::npos && d.multiline) {
                out.push_back({at, line.size(), column});
                state = {column, true};
                return sound;
            }
            if (shut != std::string_view::npos) {
                const size_t after = skip(line, shut);
                if (after == line.size() || line.substr(after).starts_with(d.separator)) end = after;
            }
            if (end == std::string_view::npos) sound = false;  // Read as if its quotes were text.
            open = false;
        }
        if (end == std::string_view::npos) {
            end = d.separator.empty() ? line.size() : std::min(line.find(d.separator, at), line.size());
            if (d.quoted && line.substr(at, end - at).find('"') != std::string_view::npos) sound = false;
        }
        out.push_back({at, end, column});
        if (end >= line.size()) return sound;
        at = end + d.separator.size();
    }
}

std::optional<Dialect> detect(std::string_view head, bool cut, Kind kind) {
    if (cut) {  // The last line may not be whole.
        const size_t end = head.rfind('\n');
        if (end != std::string_view::npos) head = head.substr(0, end);
    }
    std::vector<std::string_view> lines;
    each_line(head, [&](size_t at, size_t end, size_t) {
        const std::string_view line = head.substr(at, end - at);
        if (!trimmed(line).empty() && line[0] != '#') lines.push_back(line);
        return lines.size() < 20;
    });
    const std::string candidates[] = {"\t", ",", ";", "|"};
    std::vector<Field> fields;
    auto fits = [&](const Dialect &d) {
        size_t count = 0;
        for (const auto &line : lines) {
            State s;
            if (!split(line, d, s, fields) || fields.size() < 2 || (count && fields.size() != count)) return false;
            count = fields.size();
        }
        return count > 0;
    };
    if (kind == Kind::tsv) return dialect_for("\t");
    if (lines.size() >= (kind == Kind::csv ? 2 : 5))
        for (const auto &separator : candidates)
            if (const Dialect d = dialect_for(separator); fits(d)) return d;
    if (kind == Kind::other) return std::nullopt;
    // A .csv file with uneven lines: the separator it has most of.
    const std::string *best = &candidates[1];
    size_t most = 0;
    for (const auto &separator : candidates) {
        size_t n = 0;
        for (const auto &line : lines) n += static_cast<size_t>(std::count(line.begin(), line.end(), separator[0]));
        if (n > most) most = n, best = &separator;
    }
    return dialect_for(*best);
}

std::vector<Record> records(std::string_view text, const Dialect &d) {
    std::vector<Record> out;
    std::vector<Field> fields;
    State state;
    size_t line = 0, field_start = 0;
    each_line(text, [&](size_t at, size_t end, size_t) {
        const std::string_view whole = text.substr(at, end - at);
        const bool goes_on = state.open;
        if (!goes_on) {
            out.emplace_back();
            out.back().line = line;
            out.back().comment = d.is_comment(whole);
            out.back().blank = trimmed(whole).empty() && (d.blanks() || whole.find(d.separator) == std::string_view::npos);
        }
        Record &r = out.back();
        r.end = end;
        ++line;
        if (r.comment || r.blank) {
            r.fields.push_back(whole);
            return true;
        }
        if (!split(whole, d, state, fields)) r.broken = true;
        for (size_t i = 0; i < fields.size(); ++i) {
            const size_t from = !i && goes_on ? field_start : at + fields[i].begin;
            const std::string_view field = text.substr(from, at + fields[i].end - from);
            if (!i && goes_on) r.fields.back() = field;
            else r.fields.push_back(field);
            field_start = from;
        }
        return true;
    });
    if (state.open && !out.empty()) out.back().broken = true;
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

std::string unquoted(std::string_view field, const Dialect &d) {
    std::string_view s = trimmed(field);
    if (!d.quoted || s.size() < 2 || s.front() != '"' || s.back() != '"') return std::string(s);
    s = s.substr(1, s.size() - 2);
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        out += s[i];
        if (s[i] == '"' && i + 1 < s.size() && s[i + 1] == '"') ++i;
    }
    return out;
}

std::string quoted(const std::string &value, const Dialect &d) {
    if (!d.quoted) return value;
    const bool needs = value.find(d.separator) != std::string::npos || value.find_first_of("\"\r\n") != std::string::npos ||
                       trimmed(value).size() != value.size();
    if (!needs) return value;
    std::string out = "\"";
    for (char c : value) {
        out += c;
        if (c == '"') out += c;
    }
    return out + "\"";
}

size_t width(std::string_view s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        if (!(s[i] & 0x80)) {
            ++n, ++i;
            continue;
        }
        const gunichar c = g_utf8_get_char_validated(&s[i], static_cast<gssize>(s.size() - i));
        if (c >= static_cast<gunichar>(-2)) {
            ++n, ++i;
            continue;
        }
        n += g_unichar_iszerowidth(c) ? 0 : g_unichar_iswide(c) ? 2 : 1;
        i += static_cast<size_t>(g_unichar_to_utf8(c, nullptr));
    }
    return n;
}

namespace {
// A field as it is written back. A first one that would turn its line into a
// comment keeps a space before it.
std::string_view tidy(const Record &r, size_t i, const Dialect &d) {
    std::string_view f = trimmed(r.fields[i]);
    if (!i && d.is_comment(f)) f = {f.data() - 1, f.size() + 1};
    return f;
}

std::optional<std::string> rebuilt(std::string_view text, const Dialect &d, bool pad, size_t &bad) {
    const std::vector<Record> all = records(text, d);
    std::vector<size_t> widths;
    for (const Record &r : all) {
        if (r.broken) {
            bad = r.line;
            return std::nullopt;
        }
        if (r.comment || r.blank || !pad) continue;
        if (widths.size() < r.fields.size()) widths.resize(r.fields.size(), 0);
        for (size_t i = 0; i < r.fields.size(); ++i) {
            // A field with line ends in it cannot be lined up.
            const std::string_view f = tidy(r, i, d);
            if (f.find('\n') == std::string_view::npos) widths[i] = std::max(widths[i], width(f));
        }
    }
    std::string out;
    out.reserve(text.size() + (pad ? text.size() / 2 : 0));
    size_t from = 0;  // Where the record's text starts.
    for (size_t k = 0; k < all.size(); ++k) {
        const Record &r = all[k];
        if (r.comment || r.blank) {
            out += text.substr(from, r.end - from);
        } else {
            for (size_t i = 0; i < r.fields.size(); ++i) {
                const std::string_view f = tidy(r, i, d);
                out += f;
                if (i + 1 == r.fields.size()) break;
                // Before the separator: a space after it would come between
                // it and an opening quote, which other programs trip over.
                if (const size_t w = width(f); pad && w < widths[i]) out.append(widths[i] - w, ' ');
                out += d.separator;
            }
        }
        size_t next = r.end;
        while (next < text.size() && (text[next] == '\r' || text[next] == '\n')) {
            ++next;
            if (text[next - 1] == '\n' || next == text.size() || text[next] != '\n') break;
        }
        out += text.substr(r.end, next - r.end);
        from = next;
    }
    return out;
}
}  // namespace

std::optional<std::string> aligned(std::string_view text, const Dialect &d, size_t &bad) { return rebuilt(text, d, true, bad); }
std::optional<std::string> shrunk(std::string_view text, const Dialect &d, size_t &bad) { return rebuilt(text, d, false, bad); }

Report check(std::string_view text, const Dialect &d) {
    Report out;
    size_t first = 0;
    for (const Record &r : records(text, d)) {
        if (r.comment || r.blank) continue;
        if (!out.rows++) {
            out.columns = r.fields.size();
            first = r.line;
        }
        if (r.broken) out.problems.push_back({r.line, "its double quotes do not match"});
        else if (r.fields.size() != out.columns)
            out.problems.push_back({r.line, "it has " + std::to_string(r.fields.size()) + " fields and line " +
                                                std::to_string(first + 1) + " has " + std::to_string(out.columns)});
    }
    return out;
}

std::vector<std::string> column_names(std::string_view head, const Dialect &d) {
    const std::vector<Record> all = records(head, d);
    const auto first = std::find_if(all.begin(), all.end(), [](const Record &r) { return !r.comment && !r.blank; });
    if (first == all.end()) return {};
    std::vector<std::string> names;
    if (first != all.begin() && (first - 1)->comment) {
        std::string_view above = (first - 1)->fields[0].substr(d.comment.size());
        std::vector<Field> fields;
        State s;
        if (split(above, d, s, fields) && fields.size() == first->fields.size() && fields.size() > 1) {
            for (const auto &f : fields) names.push_back(unquoted(above.substr(f.begin, f.end - f.begin), d));
            return names;
        }
    }
    if (std::any_of(first->fields.begin(), first->fields.end(), number)) return {};
    for (const auto &f : first->fields) names.push_back(unquoted(f, d));
    return names;
}

}  // namespace stc::csv
