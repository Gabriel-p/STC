#include "project/pattern.hpp"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <algorithm>
#include <glib.h>
#include <new>
#include <utility>

namespace stc {
namespace {
constexpr uint32_t kMostSteps = 2000000;    // From one place in the text.
constexpr size_t kQuickSteps = 10000, kQuickWork = 200000000;  // Before it is watched. A step may go through all the text.
constexpr uint32_t kMostMemory = 128 << 10;  // KiB.
constexpr size_t kStack = 16 << 20;
constexpr size_t kFirstStep = 16, kLastStep = 64 << 10, kPlaces = 1000000000;  // Places tried before looking at the clock.

PCRE2_SPTR bytes(std::string_view text) {
    return reinterpret_cast<PCRE2_SPTR>(text.empty() ? "" : text.data());
}

bool inside_letter(std::string_view text, size_t at) {
    return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80;
}

struct Watch {
    gint64 end;
    const std::atomic<bool> *stop;
    unsigned calls = 0;
};

int look(pcre2_callout_block *, void *data) {
    auto *w = static_cast<Watch *>(data);
    if (++w->calls & 31) return 0;
    return g_get_monotonic_time() > w->end || (w->stop && *w->stop) ? PCRE2_ERROR_CALLOUT : 0;
}
}  // namespace

Pattern::Pattern(const std::string &text, bool regex, bool case_sensitive, bool whole_word) {
    std::string source = text;
    if (!regex) {
        gchar *escaped = g_regex_escape_string(text.c_str(), -1);
        source = escaped;
        g_free(escaped);
    }
    // Text that is not UTF-8 matches nothing where it is wrong.
    uint32_t options = PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF | PCRE2_MULTILINE | PCRE2_USE_OFFSET_LIMIT
        | PCRE2_NEVER_BACKSLASH_C;
    if (!case_sensitive) options |= PCRE2_CASELESS;
    pcre2_compile_context *settings = pcre2_compile_context_create(nullptr);
    if (!settings) throw std::bad_alloc();
    pcre2_set_newline(settings, PCRE2_NEWLINE_ANYCRLF);  // What ends a line in the editor.
    if (whole_word) pcre2_set_compile_extra_options(settings, PCRE2_EXTRA_MATCH_WORD);
    int problem = 0;
    PCRE2_SIZE at = 0;
    code = pcre2_compile(bytes(source), source.size(), options, &problem, &at, settings);
    if (code) watched = pcre2_compile(bytes(source), source.size(), options | PCRE2_AUTO_CALLOUT, &problem, &at, settings);
    pcre2_compile_context_free(settings);
    if (!code || !watched) {
        PCRE2_UCHAR reason[200] = {};
        pcre2_get_error_message(problem, reason, sizeof reason);
        error_ = reinterpret_cast<const char *>(reason);
        const long letters = g_utf8_strlen(source.data(), static_cast<gssize>(std::min(at, source.size())));
        if (letters > 0) error_ += ", after character " + std::to_string(letters);
        return;
    }
    // Without it the search is slower, and finds the same.
    pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    pcre2_jit_compile(watched, PCRE2_JIT_COMPLETE);
    uint32_t count = 0;
    pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &count);
    groups_ = static_cast<int>(count);
    uint32_t empty = 0;
    pcre2_pattern_info(code, PCRE2_INFO_MATCHEMPTY, &empty);
    empty_ = empty;
    lines = regex && text.find('^') != text.npos;
}

Pattern::~Pattern() {
    pcre2_code_free(code);
    pcre2_code_free(watched);
}

int Pattern::group(const std::string &name) const {
    if (!name.empty() && name.find_first_not_of("0123456789") == name.npos) {
        const int number = name.size() > 5 ? INT32_MAX : std::stoi(name);
        return number > groups_ ? -1 : number;
    }
    const int number = code ? pcre2_substring_number_from_name(code, reinterpret_cast<PCRE2_SPTR>(name.c_str())) : -1;
    return number > 0 ? number : -1;
}

Replacement::Replacement(const std::string &text, const Pattern &pattern) {
    static const std::string unknown = "Replacement: unknown backslash sequence. For a backslash type \\\\.";
    static const std::string zero = "Replacement: a text file cannot hold the character U+0000.";
    Case first = Case::Keep, all = Case::Keep;
    auto add = [&](int group, std::string_view literal) {
        if (group < 0 && first == Case::Keep && !parts.empty() && parts.back().group < 0 && parts.back().all == all) {
            parts.back().text += literal;
            return;
        }
        parts.push_back({group, std::string(literal), std::exchange(first, Case::Keep), all});
    };
    auto digits = [&](size_t from, size_t most, auto accepts) {
        size_t n = 0;
        while (n < most && from + n < text.size() && accepts(text[from + n])) ++n;
        return n;
    };
    auto letter = [&](const std::string &number, int base) {
        char out[6];
        const auto c = static_cast<gunichar>(std::stoul(number, nullptr, base));
        if (!c || !g_unichar_validate(c)) return false;
        add(-1, {out, static_cast<size_t>(g_unichar_to_utf8(c, out))});
        return true;
    };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            const size_t end = std::min(text.find('\\', i), text.size());
            add(-1, std::string_view(text).substr(i, end - i));
            i = end - 1;
            continue;
        }
        const char c = ++i < text.size() ? text[i] : '\0';
        static constexpr std::string_view names = "abfnrtv\\", codes = "\a\b\f\n\r\t\v\\";
        if (const size_t plain = names.find(c); c && plain != names.npos) {
            add(-1, codes.substr(plain, 1));
        } else if (c == 'u' || c == 'l') {
            first = c == 'u' ? Case::Upper : Case::Lower;
        } else if (c == 'U' || c == 'L' || c == 'E') {
            all = c == 'U' ? Case::Upper : c == 'L' ? Case::Lower : Case::Keep;
        } else if (c == 'x') {
            const bool open = i + 1 < text.size() && text[i + 1] == '{';
            const size_t n = digits(i + 1 + open, open ? 6 : 2, [](char d) { return g_ascii_isxdigit(d); });
            const size_t end = i + 1 + open + n;
            if (!n || (open && (end >= text.size() || text[end] != '}')) || !letter(text.substr(i + 1 + open, n), 16)) {
                error_ = unknown;
                if (n && text.find_first_not_of('0', i + 1 + open) >= i + 1 + open + n) error_ = zero;
                return;
            }
            i = end - !open;
        } else if (const size_t octal = c == '0' ? digits(i + 1, 2, [](char d) { return d >= '0' && d <= '7'; }) : 0) {
            if (!letter(text.substr(i + 1, octal), 8)) {
                error_ = zero;
                return;
            }
            i += octal;
        } else if (g_ascii_isdigit(c) || (c == 'g' && i + 1 < text.size() && text[i + 1] == '<')) {
            std::string name;
            if (c == 'g') {
                const size_t end = text.find('>', i);
                if (end == text.npos) {
                    error_ = unknown;
                    return;
                }
                name = text.substr(i + 2, end - i - 2);
                i = end;
            } else {
                const size_t n = digits(i, 5, [](char d) { return g_ascii_isdigit(d); });
                name = text.substr(i, n);
                i += n - 1;
            }
            const int group = pattern.group(name);
            if (group < 0) {
                error_ = "Replacement: the pattern has no group " + name + ".";
                return;
            }
            add(group, {});
        } else {
            error_ = unknown;
            return;
        }
    }
}

Finder::Finder(const Pattern &what, bool always_watched) : pattern(what), always(always_watched), watch(always_watched) {
    if (!pattern.error_.empty()) return;
    context = pcre2_match_context_create(nullptr);
    data = pcre2_match_data_create_from_pattern(pattern.code, nullptr);
    stack = pcre2_jit_stack_create(32 << 10, kStack, nullptr);
    if (!context || !data) {
        pcre2_match_context_free(context);
        pcre2_match_data_free(data);
        pcre2_jit_stack_free(stack);
        throw std::bad_alloc();
    }
    pcre2_set_heap_limit(context, kMostMemory);
    if (stack) pcre2_jit_stack_assign(context, nullptr, stack);
}

Finder::~Finder() {
    pcre2_match_context_free(context);
    pcre2_match_data_free(data);
    pcre2_jit_stack_free(stack);
}

Finder::Result Finder::first(std::string_view text, size_t from, const Limits &limits, Empty empty, size_t until) {
    until = std::min(until, text.size());
    if (!pattern.error_.empty() || from > until) return Result::None;
    gint64 before = g_get_monotonic_time();
    Watch watcher{before + limits.us, limits.stop};
    pcre2_set_callout(context, look, &watcher);
    uint32_t options = 0;
    auto match = [&](std::string_view in, size_t start, size_t most, uint32_t more) {
        const pcre2_code *code = watch ? pattern.watched : pattern.code;
        pcre2_set_match_limit(context, watch ? kMostSteps : static_cast<uint32_t>(std::clamp<size_t>(kQuickWork / (text.size() + 1), 100, kQuickSteps)));
        pcre2_set_offset_limit(context, most);
        int found = pcre2_match(code, bytes(in), in.size(), start, options | more, data, context);
        if (found == PCRE2_ERROR_JIT_STACKLIMIT) {
            watch = true;
            pcre2_set_match_limit(context, kMostSteps);
            found = pcre2_match(pattern.watched, bytes(in), in.size(), start, options | more | PCRE2_NO_JIT, data, context);
        }
        return found;
    };
    const size_t most_places = std::clamp<size_t>(kPlaces / (text.size() + 1), kFirstStep, kLastStep);
    for (size_t step = kFirstStep;;) {
        options = empty == Empty::Never ? PCRE2_NOTEMPTY : empty == Empty::NotAtStart ? PCRE2_NOTEMPTY_ATSTART : 0;
        const size_t tried = watch ? until : std::min(until, from + step);
        const int found = match(text, from, tried, 0);
        if (found >= 0) {
            const PCRE2_SIZE *place = pcre2_get_ovector_pointer(data);
            from_ = std::min(place[0], place[1]);
            to_ = place[1];
            // The library starts a line between \r and \n too, if the \n is asked for.
            if (!pattern.lines || !from_ || from_ >= text.size() || text[from_ - 1] != '\r' || text[from_] != '\n') return Result::Found;
            if (match(text.substr(from_), 0, 0, PCRE2_NOTBOL) >= 0) {
                match(text, from, tried, 0);  // For its groups, which are counted from the start of the text.
                return Result::Found;
            }
            from = from_ + 1;
            if (empty == Empty::NotAtStart) empty = Empty::Allowed;
            if (from > until) return Result::None;
            continue;
        }
        const bool was_watched = std::exchange(watch, watch || found != PCRE2_ERROR_NOMATCH);
        if (found != PCRE2_ERROR_NOMATCH) {
            if (was_watched || (watcher.stop && *watcher.stop)) return Result::TooHard;
            continue;  // The same places again, watched.
        }
        if (tried >= until) return Result::None;
        const gint64 now = g_get_monotonic_time();
        if (now > watcher.end || (watcher.stop && *watcher.stop)) return Result::TooHard;
        if (now - before < 5000) step = std::min(step * 4, most_places);
        else if (now - before > 20000) watch = true;
        before = now;
        from = tried;
        while (inside_letter(text, from)) ++from;
        if (empty == Empty::NotAtStart) empty = Empty::Allowed;
    }
}

Finder::Result Finder::last(std::string_view text, size_t to, const Limits &limits) {
    const gint64 began = g_get_monotonic_time();
    auto left = [&] { return Limits{limits.us - (g_get_monotonic_time() - began), limits.stop}; };
    // The line first, and then twice as much each time.
    size_t end = to + 1, size = 1;
    while (end > 0) {
        size_t start = end - 1 > size ? end - 1 - size : 0;
        start = start ? text.rfind('\n', start - 1) + 1 : 0;
        size_t at = start, best = std::string_view::npos;
        Empty empty = Empty::Allowed, best_empty = empty;
        while (at < end) {
            const Result result = first(text, at, left(), empty, end - 1);
            if (result == Result::TooHard) return result;
            if (result == Result::None || to_ > to) break;
            best = at;
            best_empty = empty;
            at = std::max(at, to_);
            empty = from_ == to_ ? Empty::NotAtStart : Empty::Allowed;
            if (left().us < 0) return Result::TooHard;
        }
        if (best != std::string_view::npos) return first(text, best, left(), best_empty);  // Once more, for its groups.
        end = start;
        size *= 2;
    }
    return Result::None;
}

bool Replacement::uses_groups() const {
    for (const Part &part : parts)
        if (part.group > 0) return true;
    return false;
}

std::string Finder::expand(std::string_view text, const Replacement &replacement) const {
    using Case = Replacement::Case;
    auto change = [](std::string_view what, Case to) {
        if (to == Case::Keep) return std::string(what);
        gchar *changed = (to == Case::Upper ? g_utf8_strup : g_utf8_strdown)(what.data(), static_cast<gssize>(what.size()));
        std::string out = changed;
        g_free(changed);
        return out;
    };
    const PCRE2_SIZE *place = pcre2_get_ovector_pointer(data);
    std::string out;
    Case first = Case::Keep;
    for (const auto &part : replacement.parts) {
        std::string_view what = part.text;
        if (part.group >= 0) {
            const PCRE2_SIZE a = place[2 * part.group], z = place[2 * part.group + 1];
            what = a == PCRE2_UNSET || z < a ? std::string_view() : text.substr(a, z - a);
        }
        if (part.first != Case::Keep) first = part.first;
        if (what.empty()) continue;
        size_t letter = 0;
        if (first != Case::Keep) {
            do ++letter;
            while (inside_letter(what, letter));
            out += change(what.substr(0, letter), std::exchange(first, Case::Keep));
        }
        out += change(what.substr(letter), part.all);
    }
    return out;
}

}  // namespace stc
