// Brackets and quotes: closing them while typing and underlining the pair
// around the caret, with Sublime's rules for when to do so.
#include "app/window.hpp"
#include "editor/highlight.hpp"

#include <SciLexer.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace stc {
namespace {
constexpr sptr_t kFar = 64 << 10;   // Bytes searched each way for a partner.
constexpr sptr_t kNear = 4 << 10;   // The same inside strings and comments.

char closer_of(char open) {
    return open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' : 0;
}

bool is_closer(char c) {
    return c == ')' || c == ']' || c == '}';
}

// The quotes a language uses in pairs.
bool pairs_quote(Language language, char c) {
    switch (c) {
    case '"': return language != Language::LaTeX;
    case '\'': return language == Language::Python || language == Language::Yaml || (is_web(language) && language != Language::Json);
    case '`':
        return language == Language::Markdown || language == Language::Rst || language == Language::JavaScript || language == Language::TypeScript;
    case '$': return language == Language::LaTeX;
    default: return false;
    }
}

struct Place {
    const Editor &e;
    Language language;
    sptr_t pos;

    char at(sptr_t p) const { return p < 0 ? '\0' : static_cast<char>(e.send(SCI_GETCHARAT, p)); }
    char before() const { return at(pos - 1); }
    char after() const { return at(pos); }
    int style(sptr_t p) const { return p < 0 ? 0 : static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, p)); }
    TextKind kind(sptr_t p) const { return p < 0 ? TextKind::code : kind_of(language, style(p)); }

    bool escaped() const {
        sptr_t p = pos;
        while (p > 0 && at(p - 1) == '\\') --p;
        return (pos - p) % 2;
    }
    // Whether what follows leaves room for a closing sign.
    bool room() const {
        const char c = after();
        return pos >= e.send(SCI_GETLENGTH) || c == ' ' || c == '\t' || c == '\r' || c == '\n' || is_closer(c) ||
               c == '>' || (language == Language::LaTeX && c == '$');
    }
    // Whether the caret is inside text that this quote ends.
    bool quoted(char quote) const {
        if (before() == quote) return true;
        if (language == Language::Python) return kind(pos - 1) == TextKind::string;
        if (language == Language::LaTeX) return maths();
        size_t count = 0;
        for (sptr_t p = std::max(e.send(SCI_POSITIONFROMLINE, e.line_of(pos)), pos - kNear); p < pos; ++p) count += at(p) == quote;
        return count % 2;
    }
    bool maths() const {
        // Commands and digits inside maths have their own styles, so the dollar signs of the line count.
        size_t count = 0;
        for (sptr_t p = std::max(e.send(SCI_POSITIONFROMLINE, e.line_of(pos)), pos - kNear); p < pos; ++p)
            count += at(p) == '$' && !Place{e, language, p}.escaped();
        return count % 2;
    }
    bool opens_quote(char quote) const {
        if (!room() || quoted(quote)) return false;
        if (language == Language::Python && kind(pos - 1) == TextKind::comment) return false;
        if (language == Language::LaTeX) return !escaped() && kind(pos - 1) != TextKind::comment;
        // An apostrophe or a closing quote, unless it is the prefix of a Python string.
        sptr_t start = pos;
        auto word = [&](char c) { return g_ascii_isalnum(c) || c == '_' || (c & 0x80); };
        while (start > 0 && pos - start < 4 && word(at(start - 1))) --start;
        if (start == pos) return true;
        if (language != Language::Python || pos - start > 2) return false;
        std::string prefix;
        for (sptr_t p = start; p < pos; ++p) prefix += static_cast<char>(g_ascii_tolower(at(p)));
        for (const char *known : {"r", "b", "u", "f", "t", "br", "rb", "fr", "rf", "tr", "rt"})
            if (prefix == known) return true;
        return false;
    }
    // Whether the third quote just typed opens a docstring.
    bool opens_triple(char quote) const {
        if (language != Language::Python || before() != quote || at(pos - 2) != quote || at(pos - 3) == quote) return false;
        return room() && kind(pos - 3) == TextKind::code;
    }
};
}  // namespace

// Handles a typed bracket or quote for every caret. False leaves the key to
// Scintilla, which then types it as any other character.
bool Window::type_bracket(guint32 typed) {
    if (typed >= 0x80 || !typed || !std::strchr("()[]{}\"'`$", static_cast<int>(typed))) return false;
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready || b->results || !settings.get(b->lang).auto_match) return false;
    Editor &e = g.view->edit;
    if (e.send(SCI_GETREADONLY) || e.send(SCI_GETOVERTYPE) || e.send(SCI_SELECTIONISRECTANGLE)) return false;
    const char c = static_cast<char>(typed), close = closer_of(c);
    const Language lang = b->reduced || force_plain ? Language::Plain : b->lang;
    const bool quote = pairs_quote(lang, c);
    if (!close && !is_closer(c) && !quote) return false;

    enum class Do { type, pair, triple, skip, wrap };
    struct Step {
        sptr_t start, end;
        Do what;
    };
    std::vector<Step> steps;
    bool special = false;
    if (quote || lang == Language::LaTeX) {
        // The last characters typed may not be styled yet.
        const sptr_t styled = e.send(SCI_GETENDSTYLED), caret = e.send(SCI_GETCURRENTPOS);
        if (styled < caret && caret - styled < kFar) e.send(SCI_COLOURISE, styled, caret);
    }
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i) {
        Step s{e.send(SCI_GETSELECTIONNSTART, i), e.send(SCI_GETSELECTIONNEND, i), Do::type};
        const Place at{e, lang, s.start};
        const bool escaped = (lang == Language::LaTeX || quote) && at.escaped();
        if (s.start < s.end) {
            if ((close || quote) && !escaped) s.what = Do::wrap;
        } else if (escaped) {
        } else if (close) {
            if (at.room()) s.what = Do::pair;
        } else if (at.after() == c && (is_closer(c) || at.quoted(c))) {
            s.what = Do::skip;
        } else if (quote && at.opens_quote(c)) {
            s.what = Do::pair;
        } else if (quote && at.opens_triple(c)) {
            s.what = Do::triple;
        }
        special |= s.what != Do::type;
        steps.push_back(s);
    }
    if (!special) return false;

    if (e.send(SCI_AUTOCACTIVE)) e.send(SCI_AUTOCCANCEL);
    e.send(SCI_BEGINUNDOACTION);
    for (size_t i = 0; i < steps.size(); ++i) {
        // Earlier insertions have moved this selection along.
        const sptr_t start = e.send(SCI_GETSELECTIONNSTART, i), end = e.send(SCI_GETSELECTIONNEND, i);
        const Do what = steps[i].what;
        if (what == Do::skip) {
            e.send(SCI_SETSELECTIONNANCHOR, i, start + 1);
            e.send(SCI_SETSELECTIONNCARET, i, start + 1);
            continue;
        }
        const char last = close ? close : c;
        if (what == Do::wrap) {
            const bool backwards = e.send(SCI_GETSELECTIONNCARET, i) == start;
            e.send(SCI_SETTARGETRANGE, end, end);
            e.send(SCI_REPLACETARGET, 1, std::string(1, last));
            e.send(SCI_SETTARGETRANGE, start, start);
            e.send(SCI_REPLACETARGET, 1, std::string(1, c));
            e.send(SCI_SETSELECTIONNANCHOR, i, backwards ? end + 1 : start + 1);
            e.send(SCI_SETSELECTIONNCARET, i, backwards ? start + 1 : end + 1);
            continue;
        }
        std::string text(1, c);
        if (what == Do::pair) text += last;
        if (what == Do::triple) text += std::string(3, c);
        e.send(SCI_SETTARGETRANGE, start, end);
        e.send(SCI_REPLACETARGET, text.size(), text);
        e.send(SCI_SETSELECTIONNANCHOR, i, start + 1);
        e.send(SCI_SETSELECTIONNCARET, i, start + 1);
    }
    e.send(SCI_ENDUNDOACTION);
    e.send(SCI_SCROLLCARET);
    e.send(SCI_CHOOSECARETX);
    if (b->hard_wrap) hard_wrap_typed(b, e, c);
    if (b->lang == Language::LaTeX && settings.latex.auto_complete) latex_char_added(g, c);
    return true;
}

// Backspace between the two halves of an empty pair deletes both.
bool Window::erase_pair() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready || !settings.get(b->lang).auto_match) return false;
    Editor &e = g.view->edit;
    if (e.send(SCI_GETREADONLY) || e.send(SCI_AUTOCACTIVE)) return false;
    const Language lang = b->reduced || force_plain ? Language::Plain : b->lang;
    const sptr_t count = e.send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const Place at{e, lang, e.send(SCI_GETSELECTIONNSTART, i)};
        const char open = at.before(), close = at.after();
        if (e.send(SCI_GETSELECTIONNEND, i) != at.pos || !open) return false;
        if (closer_of(open) ? close != closer_of(open) : !(pairs_quote(lang, open) && close == open)) return false;
        if (Place{e, lang, at.pos - 1}.escaped()) return false;
    }
    e.send(SCI_BEGINUNDOACTION);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t at = e.send(SCI_GETSELECTIONNSTART, i);
        e.send(SCI_DELETERANGE, at - 1, 2);
    }
    e.send(SCI_ENDUNDOACTION);
    e.send(SCI_SCROLLCARET);
    e.send(SCI_CHOOSECARETX);
    return true;
}

namespace {
// Finds the partners of brackets near the caret. Only brackets of the same
// kind of text count: those in strings and comments do not close code.
class Matcher {
public:
    Matcher(const Editor &editor, Language lang, sptr_t caret) : e(editor), language(lang) {
        const sptr_t end = e.send(SCI_GETLENGTH);
        caret = std::min(caret, end);
        first = std::max<sptr_t>(0, caret - kFar);
        last = std::min(end, caret + kFar);
        // Asked for in two parts, as the text has its gap at the caret after typing.
        left = reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, first, caret - first));
        middle = caret;
        head.assign(left, static_cast<size_t>(caret - first));
        right = reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, caret, last - caret));
    }

    char at(sptr_t p) const { return p < first || p >= last ? '\0' : p < middle ? head[static_cast<size_t>(p - first)] : right[p - middle]; }

    // 0 to 2 for code, strings and comments, 3 for \{ and the like in LaTeX.
    int kind(sptr_t p) const {
        if (language == Language::LaTeX) {
            sptr_t q = p;
            while (at(q - 1) == '\\') --q;
            if ((p - q) % 2) return 3;
        } else if (language != Language::Python && language != Language::Yaml && !is_web(language)) {
            return 0;
        }
        return static_cast<int>(kind_of(language, static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, p))));
    }

    // The bracket that belongs to the one at p, or -1.
    sptr_t partner(sptr_t p) const {
        const char c = at(p);
        const bool forward = closer_of(c);
        const char other = forward ? closer_of(c) : c == ')' ? '(' : c == ']' ? '[' : '{';
        const int own = kind(p);
        const sptr_t reach = own == 1 || own == 2 ? kNear : kFar;
        int depth = 0;
        for (sptr_t q = p; q >= first && q < last && std::abs(q - p) <= reach; q += forward ? 1 : -1) {
            const char d = at(q);
            if ((d != c && d != other) || kind(q) != own) continue;
            depth += d == c ? 1 : -1;
            if (!depth) return q;
        }
        return -1;
    }

    std::pair<sptr_t, sptr_t> around(sptr_t caret) const {
        // Beside the caret first, and then the closest pair around it.
        for (const sptr_t p : {caret, caret - 1})
            if (closer_of(at(p)) || is_closer(at(p)))
                if (const sptr_t q = partner(p); q >= 0) return std::minmax(p, q);
        std::array<std::array<int, 3>, 4> depth{};
        int tries = 0;
        for (sptr_t p = caret - 1; p >= first; --p) {
            const char c = at(p);
            const int type = c == '(' || c == ')' ? 0 : c == '[' || c == ']' ? 1 : c == '{' || c == '}' ? 2 : -1;
            if (type < 0) continue;
            int &open = depth[static_cast<size_t>(kind(p))][static_cast<size_t>(type)];
            if (is_closer(c)) {
                ++open;
            } else if (open) {
                --open;
            } else {
                if (const sptr_t q = partner(p); q >= caret) return {p, q};
                if (++tries == 8) break;
            }
        }
        return {-1, -1};
    }

private:
    const Editor &e;
    Language language;
    sptr_t first, last, middle;
    const char *left, *right;
    std::string head;
};
}  // namespace

void Window::match_brackets(View &v) {
    std::pair<sptr_t, sptr_t> found{-1, -1};
    const Buffer *b = v.buf;
    const Editor &e = v.edit;
    if (b && b->ready && !b->results && settings.get(b->lang).match_brackets && e.send(SCI_GETSELECTIONEMPTY)) {
        const sptr_t caret = e.send(SCI_GETCURRENTPOS);
        found = Matcher(e, b->reduced || force_plain ? Language::Plain : b->lang, caret).around(caret);
    }
    if (found == v.brackets) return;
    v.brackets = found;
    e.send(SCI_BRACEHIGHLIGHT, static_cast<uptr_t>(found.first), found.second);
    if (trace) std::fprintf(stderr, "brackets %ld %ld\n", long(found.first), long(found.second));
}

}  // namespace stc
