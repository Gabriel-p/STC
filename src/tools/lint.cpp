#include "tools/lint.hpp"

#include <glib.h>
#include <yaml.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <memory>
#include <set>
#include <unordered_set>

namespace stc::lint {
namespace {
std::string lower(std::string_view s) {
    std::string out(s);
    for (char &c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || (c & 0x80); }

class JsonChecker {
public:
    JsonChecker(std::string_view t, Json k) : text(t), kind(k) {}

    std::vector<Problem> run() {
        while (!full()) {
            blanks();
            if (at >= text.size()) break;
            token();
        }
        // Those still open, the innermost first.
        for (auto it = open.rbegin(); it != open.rend() && !full(); ++it)
            say(it->at, it->at + 1, std::string("This ") + it->sign + " is never closed.");
        std::stable_sort(out.begin(), out.end(), [](const Problem &a, const Problem &b) { return a.from < b.from; });
        return std::move(out);
    }

private:
    enum State { first, key, colon, value, comma };  // What was last in the brackets.
    struct Open {
        char sign;
        size_t at;
        State last = first;
        size_t comma_at = 0;
        std::unordered_set<std::string_view> keys{};
    };

    bool full() const { return out.size() >= most_problems; }
    void say(size_t from, size_t to, std::string what, bool warning = false) {
        if (!full()) out.push_back({from, std::max(from, to), std::move(what), warning});
    }
    bool blank(char c) const { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

    void blanks() {
        while (at < text.size() && !full()) {
            if (blank(text[at])) {
                ++at;
            } else if (text[at] == '/' && at + 1 < text.size() && (text[at + 1] == '/' || text[at + 1] == '*')) {
                const size_t from = at;
                const bool block = text[at + 1] == '*';
                const size_t end = text.find(block ? "*/" : "\n", at + 2);
                at = end == std::string_view::npos ? text.size() : block ? end + 2 : end;
                if (block && end == std::string_view::npos) say(from, from + 2, "This comment is never closed.");
                else if (kind != Json::comments) say(from, std::min(at, line_end(from)), "JSON has no comments.");
            } else {
                return;
            }
        }
    }
    size_t line_end(size_t i) const { return std::min(text.size(), text.find_first_of("\r\n", i)); }

    void token() {
        const char c = text[at];
        const size_t from = at;
        if (c == '{' || c == '[') {
            before_value(from, from + 1, false);
            open.push_back({c, from});
            ++at;
        } else if (c == '}' || c == ']') {
            ++at;
            close(c, from);
        } else if (c == ',') {
            ++at;
            if (open.empty()) return say(from, at, "A comma is not expected here.");
            Open &o = open.back();
            o.comma_at = from;
            if (o.last == key) say(from, at, "This key has no value.");
            else if (o.last != value) {
                say(from, at, "A value is missing before this comma.");
                o.comma_at = std::string_view::npos;  // Told already.
            }
            o.last = comma;
        } else if (c == ':') {
            ++at;
            if (open.empty() || open.back().last != key) return say(from, at, "A colon is not expected here.");
            open.back().last = colon;
        } else if (c == '"' || c == '\'') {
            const std::string_view s = string(c);
            before_value(from, at, true, s);
        } else {
            word(from);
        }
    }

    // Something that can be a value starts here. A text can be a key as well.
    void before_value(size_t from, size_t to, bool is_text, std::string_view s = {}) {
        if (open.empty()) {
            if (done) say(from, to, kind == Json::lines ? "Each line holds one value." : "Only one value can be at the top: this is a second one.");
            done = true;
            return;
        }
        Open &o = open.back();
        if (o.last == value) say(from, to, "A comma is missing before this.");
        if (o.sign == '[') {
            o.last = value;
            return;
        }
        if (o.last == colon) {
            o.last = value;
        } else if (o.last == key) {
            say(from, to, "A colon is missing before this.");
            o.last = value;
        } else if (!is_text) {
            say(from, to, "A key in double quotes is expected here.");
            o.last = value;
        } else {
            o.last = key;
            if (s.find('\\') != std::string_view::npos) s = decoded.emplace_back(meant(s));
            if (!o.keys.insert(s).second) say(from, to, "This key is in the object already: only the last one counts.", true);
        }
    }

    void close(char c, size_t from) {
        const char wanted = c == '}' ? '{' : '[';
        size_t i = open.size();
        while (i && open[i - 1].sign != wanted) --i;
        if (!i) return say(from, from + 1, std::string("Nothing is open that this ") + c + " closes.");
        while (open.size() > i) {
            say(open.back().at, open.back().at + 1, std::string("This ") + open.back().sign + " is never closed.");
            open.pop_back();
        }
        const Open &o = open.back();
        if (o.last == comma && kind != Json::comments && o.comma_at != std::string_view::npos) say(o.comma_at, o.comma_at + 1, "JSON has no comma after the last value.");
        else if (o.last == key) say(from, from + 1, "The key before this has no value.");
        else if (o.last == colon) say(from, from + 1, "A value is missing before this.");
        open.pop_back();
        if (!open.empty()) open.back().last = value;
    }

    std::string_view string(char quote) {
        const size_t from = at++;
        if (quote == '\'') {
            const size_t end = std::min(line_end(at), text.find('\'', at));
            at = end < text.size() && text[end] == '\'' ? end + 1 : end;
            say(from, at, "JSON takes text in double quotes.");
            return text.substr(from, at - from);
        }
        while (at < text.size() && !full()) {
            const char c = text[at];
            if (c == '"') return text.substr(from, ++at - from);
            if (c == '\n' || c == '\r') break;
            if (c == '\\') {
                const char next = at + 1 < text.size() ? text[at + 1] : '\0';
                size_t n = 2;
                bool good = next && std::strchr("\"\\/bfnrt", next);
                if (next == 'u') {
                    while (n < 6 && at + n < text.size() && std::isxdigit(static_cast<unsigned char>(text[at + n]))) ++n;
                    good = n == 6;
                }
                if (next == '\n' || next == '\r' || !next) {
                    ++at;
                    continue;
                }
                if (!good) say(at, at + n, next == 'u' ? "\\u takes four digits from 0 to 9 and a to f." : "JSON has no such escape: a backslash is written \\\\.");
                at += n;
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20) say(at, at + 1, c == '\t' ? "A tab in a text is written \\t." : "This sign cannot be in a text as it is.");
            ++at;
        }
        say(from, at, "The closing quote is missing.");
        return text.substr(from, at - from);
    }

    // A key in its quotes with each escape as the letter it stands for.
    static std::string meant(std::string_view s) {
        std::string t;
        const auto unit = [&](size_t i) -> unsigned {  // Of \uXXXX at i, or 0x10000.
            if (i + 6 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return 0x10000;
            unsigned n = 0;
            for (size_t k = i + 2; k < i + 6; ++k) {
                const char c = s[k];
                if (!std::isxdigit(static_cast<unsigned char>(c))) return 0x10000;
                n = n * 16 + static_cast<unsigned>(digit(c) ? c - '0' : (c | 32) - 'a' + 10);
            }
            return n;
        };
        for (size_t i = 0; i < s.size();) {
            if (s[i] != '\\' || i + 1 >= s.size()) {
                t += s[i++];
                continue;
            }
            static constexpr std::string_view signs = "\"\\/bfnrt", letters = "\"\\/\b\f\n\r\t";
            if (const size_t k = signs.find(s[i + 1]); k != std::string_view::npos) {
                t += letters[k];
                i += 2;
                continue;
            }
            unsigned c = unit(i);
            if (c > 0xffff) {  // No escape: it stays as it is.
                t += s[i++];
                continue;
            }
            i += 6;
            if (c >= 0xd800 && c < 0xdc00)
                if (const unsigned low = unit(i); low >= 0xdc00 && low < 0xe000) {
                    c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
                    i += 6;
                }
            if (c < 0x80) {
                t += static_cast<char>(c);
            } else {
                const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
                t += static_cast<char>((0xf00 >> (more + 1) & 0xff) | c >> (6 * more));
                for (int k = more; k-- > 0;) t += static_cast<char>(0x80 | (c >> (6 * k) & 0x3f));
            }
        }
        return t;
    }

    void word(size_t from) {
        while (at < text.size() && !blank(text[at]) && !std::strchr(",:{}[]\"", text[at]) && !(text[at] == '/' && at + 1 < text.size() && std::strchr("/*", text[at + 1]))) ++at;
        if (at == from) ++at;
        const std::string_view w = text.substr(from, at - from);
        const bool as_key = !open.empty() && open.back().sign == '{' && open.back().last != colon && open.back().last != key;
        std::string wrong;
        if (as_key) {
            wrong = "A key is written in double quotes.";
        } else if (digit(w[0]) || std::strchr("+-.", w[0])) {
            if (w == "-Infinity" || w == "+Infinity") wrong = "JSON has no infinity.";
            else if (!is_number(w)) wrong = "This is not a number as JSON writes them.";
        } else if (w != "true" && w != "false" && w != "null") {
            if (w == "NaN" || w == "nan") wrong = "JSON has no NaN.";
            else if (w == "Infinity" || w == "inf") wrong = "JSON has no infinity.";
            else if (w == "True" || w == "False" || w == "TRUE" || w == "FALSE") wrong = "This is written in small letters.";
            else if (w == "None" || w == "Null" || w == "NULL" || w == "nil" || w == "undefined") wrong = "This is written null.";
            else wrong = letter(w[0]) ? "Text is written in double quotes." : "This is not JSON.";
        }
        if (!wrong.empty()) say(from, at, std::move(wrong));
        const size_t before = out.size();
        before_value(from, at, as_key, w);
        if (!digit(w[0]) && !letter(w[0]) && !std::strchr("+-.", w[0]) && out.size() > before) out.pop_back();  // One for a stray sign is enough.
    }
    static bool is_number(std::string_view n) {
        size_t i = n[0] == '-';
        const auto digits = [&] {
            const size_t from = i;
            while (i < n.size() && digit(n[i])) ++i;
            return i > from;
        };
        if (i < n.size() && n[i] == '0') ++i;
        else if (!digits()) return false;
        if (i < n.size() && n[i] == '.' && (++i, !digits())) return false;
        if (i < n.size() && (n[i] == 'e' || n[i] == 'E')) {
            if (++i < n.size() && (n[i] == '+' || n[i] == '-')) ++i;
            if (!digits()) return false;
        }
        return i == n.size();
    }

    std::string_view text;
    Json kind;
    size_t at = 0;
    bool done = false;
    std::vector<Open> open;
    std::deque<std::string> decoded;  // Keys with escapes, which `keys` point to.
    std::vector<Problem> out;
};

// ------------------------------------------------------------------- YAML

// libyaml counts characters. They are asked for in rising order, mostly.
class Offsets {
public:
    explicit Offsets(std::string_view t) : text(t) {}
    size_t of(size_t index) {
        if (index < seen) seen = at = 0;
        while (seen < index && at < text.size()) {
            ++at;
            while (at < text.size() && (text[at] & 0xc0) == 0x80) ++at;
            ++seen;
        }
        return at;
    }

private:
    std::string_view text;
    size_t seen = 0, at = 0;
};

// What a value without quotes is to every version of YAML: "int 1", "float 0.5",
// "bool true", "null", or its own text. A value that is text to one version and a
// number, a date or a truth value to another has a kind of its own, "other", so
// that it is the same as no other way of writing it.
std::string plain_value(const std::string &s) {
    const auto text = [&] { return std::string("text") + '\0' + s; };
    const auto other = [&] { return std::string("other") + '\0' + s; };
    std::string w = lower(s);
    if (w.empty() || w == "~" || w == "null") return "null";
    if (w == "true" || w == "false") return "bool " + w;
    for (const char *one : {"yes", "no", "on", "off", "y", "n"})
        if (w == one) return other();
    const bool minus = w[0] == '-';
    if (minus || w[0] == '+') w.erase(0, 1);
    if (w == ".inf") return minus ? "float -.inf" : "float .inf";
    if (w == ".nan") return w.size() == s.size() ? "float .nan" : text();
    if (w.empty() || !(digit(w[0]) || (w[0] == '.' && w.size() > 1 && digit(w[1])))) return text();
    size_t at = 0;
    const auto digits = [&] {
        const size_t from = at;
        while (at < w.size() && (digit(w[at]) || w[at] == '_')) ++at;
        return at - from;
    };
    const auto based = [&](size_t from, int base) {
        size_t used = 0;
        unsigned long long n = 0;
        try {
            n = std::stoull(w.substr(from), &used, base);
        } catch (const std::exception &) {
            return text();
        }
        return used == w.size() - from && w[from] != '+' && w[from] != '-' ? "int " + std::string(minus && n ? "-" : "") + std::to_string(n) : text();
    };
    if (w.starts_with("0x") && w.size() > 2) return w.find('_') == w.npos ? based(2, 16) : other();
    if ((w.starts_with("0o") || w.starts_with("0b")) && w.size() > 2) return other();
    const size_t whole = digits();
    if (at == w.size()) {
        if (w.find('_') != w.npos || (whole > 1 && w[0] == '0')) return other();  // Octal to some.
        return "int " + std::string(minus && w != "0" ? "-" : "") + w;
    }
    // 12:30 is a number to base 60, and 2026-01-31 a date with or without a time.
    if (whole && w[at] == ':') {
        while (at < w.size() && w[at] == ':' && (++at, digits())) {}
        if (at < w.size() && w[at] == '.') ++at, digits();
        return at == w.size() ? other() : text();
    }
    if (whole == 4 && w[4] == '-' && w.size() == s.size()) {
        const auto part = [&] {
            const size_t from = ++at;
            const size_t n = digits();
            return n && n < 3 && w.find('_', from) >= at;
        };
        if (part() && at < w.size() && w[at] == '-' && part() && (at == w.size() || std::strchr("t \t", w[at]))) return other();
        return text();
    }
    if (w[at] == '.') ++at, digits();
    if (at < w.size() && w[at] == 'e') {
        ++at;
        if (at < w.size() && (w[at] == '+' || w[at] == '-')) ++at;
        else if (at < w.size()) return digits() && at == w.size() ? other() : text();  // 1e3 is text to some.
        if (!digits()) return text();
    }
    if (at != w.size()) return text();
    if (w.find('_') != w.npos) return other();
    char out[48];
    std::snprintf(out, sizeof out, "float %.17g", g_ascii_strtod(w.c_str(), nullptr) * (minus ? -1 : 1));
    return out;
}

// The key 1 is not the key "1", so what kind of value it is goes first.
std::string as_key(const yaml_event_t &event) {
    const auto &s = event.data.scalar;
    const std::string value(reinterpret_cast<const char *>(s.value), s.length);
    if (s.tag) {
        const std::string tag(reinterpret_cast<const char *>(s.tag));
        if (tag == "!" || tag == "tag:yaml.org,2002:str") return std::string("text") + '\0' + value;
        for (const char *kind : {"int", "float", "bool", "null"})
            if (tag == std::string("tag:yaml.org,2002:") + kind)
                if (const std::string known = plain_value(value); known.starts_with(kind)) return known;
        return tag + '\0' + value;
    }
    return s.style == YAML_PLAIN_SCALAR_STYLE ? plain_value(value) : std::string("text") + '\0' + value;
}

std::string explained(const yaml_parser_t &p, char c) {
    const std::string_view what = p.problem ? p.problem : "", around = p.context ? p.context : "";
    const std::string line = std::to_string(p.context_mark.line + 1);
    const auto has = [&](const char *s) { return what.find(s) != std::string_view::npos; };
    if (has("cannot start any token"))
        return c == '\t' ? "YAML is indented with spaces: a tab cannot be here." : std::string("Text that starts with ") + c + " has to be in quotes.";
    if (has("mapping values are not allowed")) return "A colon is not expected here. Check the indentation, or put a text with a colon in quotes.";
    if (has("could not find expected ':'")) return "The colon after this key is missing, or a text goes on with too little indentation.";
    if (has("unexpected end of stream") && around.find("quoted") != std::string_view::npos) return "The closing quote is missing.";
    if (has("did not find expected ',' or ']'")) return "A comma or the ] of the list that starts in line " + line + " is missing.";
    if (has("did not find expected ',' or '}'")) return "A comma or the } of the group that starts in line " + line + " is missing.";
    if (has("did not find expected key")) return "This does not fit the keys that start in line " + line + ". Check the indentation.";
    if (has("did not find expected '-' indicator")) return "This does not fit the list that starts in line " + line + ". Check the indentation.";
    if (has("block sequence entries are not allowed")) return "A list cannot start here: put it on a line of its own.";
    if (has("unknown escape character")) return "There is no such escape in double quotes. A backslash is written \\\\, or put the text in 'single quotes'.";
    if (has("undefined tag handle")) return "This tag is not known.";
    if (has("found a tab character")) return "YAML is indented with spaces: a tab cannot be here.";
    if (has("did not find expected <document start>")) return "A new document starts with ---. Check the indentation, or a bracket or quote closed too early.";
    std::string s = what.empty() ? "This is not YAML." : std::string(what) + ".";
    if (s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 32);
    return s;
}
}  // namespace

Json json_kind(std::string_view given) {
    const std::string small = lower(given);
    const std::string_view path = small;
    const size_t slash = path.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1), folder = slash == std::string_view::npos ? "" : path.substr(0, slash);
    if (name.ends_with(".jsonl") || name.ends_with(".ndjson")) return Json::lines;
    if (name.ends_with(".jsonc") || name.ends_with(".code-workspace") || name.find(".sublime-") != std::string_view::npos || name == ".babelrc" ||
        name == ".eslintrc" || name == ".eslintrc.json" || name == "devcontainer.json" || name == ".devcontainer.json" || name == ".jshintrc" ||
        name == "pyrightconfig.json" || name == "deno.json" || folder.ends_with("/.vscode") || folder.ends_with("/.zed") ||
        ((name.starts_with("tsconfig") || name.starts_with("jsconfig")) && name.ends_with(".json")))
        return Json::comments;
    return Json::strict;
}

std::vector<Problem> json(std::string_view text, Json kind) {
    if (kind != Json::lines) return JsonChecker(text, kind).run();
    // Each line by itself, so that one that is cut off does not go on in the next.
    std::vector<Problem> out;
    for (size_t at = 0; at < text.size() && out.size() < most_problems;) {
        const size_t end = std::min(text.size(), text.find('\n', at));
        for (Problem &p : JsonChecker(text.substr(at, end - at), kind).run()) {
            if (out.size() >= most_problems) break;
            p.from += at;
            p.to += at;
            out.push_back(std::move(p));
        }
        at = end + 1;
    }
    return out;
}

std::vector<Problem> yaml(std::string_view text) {
    std::vector<Problem> out;
    yaml_parser_t parser;
    if (!yaml_parser_initialize(&parser)) return out;
    const std::unique_ptr<yaml_parser_t, void (*)(yaml_parser_t *)> end(&parser, yaml_parser_delete);
    yaml_parser_set_encoding(&parser, YAML_UTF8_ENCODING);
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char *>(text.data()), text.size());
    Offsets offsets(text);
    struct Open {
        bool mapping, key = true;  // Whether a key is next.
        std::set<std::string, std::less<>> keys{};
    };
    std::vector<Open> open;
    std::set<std::string, std::less<>> anchors;
    // A node of any kind takes the place of a key or of a value.
    const auto node = [&] {
        if (!open.empty() && open.back().mapping) open.back().key = !open.back().key;
    };
    const auto named = [&](const yaml_char_t *anchor) {
        if (anchor) anchors.insert(reinterpret_cast<const char *>(anchor));
    };
    for (bool more = true; more && out.size() < most_problems;) {
        yaml_event_t event;
        if (!yaml_parser_parse(&parser, &event)) {
            // Templates of other programs, as Helm's and Jinja's, are YAML only once filled in.
            for (size_t i = text.find('{'); i != std::string_view::npos; i = text.find('{', i + 1))
                if (i + 1 < text.size() && ((text[i + 1] == '{' && (!i || text[i - 1] != '$')) || text[i + 1] == '%')) return {};
            size_t from = 0;
            if (parser.error == YAML_READER_ERROR) {
                from = std::min(parser.problem_offset, text.size());
            } else {
                const bool quote = parser.context && std::strstr(parser.context, "quoted") && parser.problem && std::strstr(parser.problem, "end of stream");
                from = offsets.of(quote ? parser.context_mark.index : parser.problem_mark.index);
            }
            // An end is told where the last text is.
            while (from && (from >= text.size() || text[from] == '\n' || text[from] == '\r') && std::strchr(" \r\n", text[from - 1])) --from;
            size_t to = std::min(text.size(), text.find_first_of("\r\n", from));
            while (to > from + 1 && (text[to - 1] == ' ' || text[to - 1] == '\t')) --to;
            if (from == to && from) from = to - 1;
            out.push_back({from, to, explained(parser, from < text.size() ? text[from] : '\0')});
            break;
        }
        const size_t start = event.start_mark.index, stop = event.end_mark.index;
        switch (event.type) {
        case YAML_STREAM_END_EVENT: more = false; break;
        case YAML_DOCUMENT_START_EVENT: anchors.clear(); break;
        case YAML_MAPPING_START_EVENT:
        case YAML_SEQUENCE_START_EVENT:
            named(event.type == YAML_MAPPING_START_EVENT ? event.data.mapping_start.anchor : event.data.sequence_start.anchor);
            node();
            open.push_back({event.type == YAML_MAPPING_START_EVENT});
            break;
        case YAML_MAPPING_END_EVENT:
        case YAML_SEQUENCE_END_EVENT:
            if (!open.empty()) open.pop_back();
            break;
        case YAML_ALIAS_EVENT:
            if (!anchors.contains(reinterpret_cast<const char *>(event.data.alias.anchor))) {
                const size_t from = offsets.of(start);
                out.push_back({from, offsets.of(stop), std::string("Nothing above is called &") + reinterpret_cast<const char *>(event.data.alias.anchor) + "."});
            }
            node();
            break;
        case YAML_SCALAR_EVENT: {
            named(event.data.scalar.anchor);
            if (!open.empty() && open.back().mapping && open.back().key) {
                const std::string_view name(reinterpret_cast<const char *>(event.data.scalar.value), event.data.scalar.length);
                if (name != "<<" && !open.back().keys.insert(as_key(event)).second) {
                    const size_t from = offsets.of(start);
                    out.push_back({from, offsets.of(stop), "This key is in the group already: most programs take only one of them.", true});
                }
            }
            node();
            break;
        }
        default: break;
        }
        yaml_event_delete(&event);
    }
    return out;
}

}  // namespace stc::lint
