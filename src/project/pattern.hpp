#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct pcre2_real_code_8;
struct pcre2_real_match_context_8;
struct pcre2_real_match_data_8;
struct pcre2_real_jit_stack_8;

namespace stc {

// What to find, as the find bar and Find in Files both read it. It is PCRE2,
// which keeps its place on the heap and gives up at a limit, where std::regex
// calls itself for every letter and ends the program in a long line.
class Pattern {
public:
    Pattern(const std::string &text, bool regex, bool case_sensitive, bool whole_word);
    ~Pattern();
    Pattern(const Pattern &) = delete;

    const std::string &error() const { return error_; }  // Why it cannot be used.
    int groups() const { return groups_; }
    bool may_be_empty() const { return empty_; }  // A match can have no letters, as of ^ or a*.
    int group(const std::string &name) const;  // Its number, or -1.

private:
    friend class Finder;
    pcre2_real_code_8 *code = nullptr;     // As fast as it goes.
    pcre2_real_code_8 *watched = nullptr;  // The same, calling back at each of its parts.
    int groups_ = 0;
    bool empty_ = false;
    bool lines = false;  // It asks for the start of a line.
    std::string error_;
};

// What to put in the place of a match: \1, \g<name>, \n, \U and the like.
class Replacement {
public:
    Replacement(const std::string &text, const Pattern &pattern);
    const std::string &error() const { return error_; }
    bool uses_groups() const;  // Other ones than the whole match.

private:
    friend class Finder;
    enum class Case : uint8_t { Keep, Upper, Lower };
    struct Part {
        int group = -1;    // Or the text, if there is none.
        std::string text;
        Case first = Case::Keep, all = Case::Keep;  // Of its first letter, and of the others.
    };
    std::vector<Part> parts;
    std::string error_;
};

// One thread's search with a pattern, which must outlive it.
class Finder {
public:
    // Watched, it looks at the clock while it matches, so it never goes far
    // over its time. That makes a simple search up to seven times as slow.
    // Otherwise it does so between a few places and the next, and is watched
    // from the first that is slow until rest().
    explicit Finder(const Pattern &pattern, bool always_watched = false);
    void rest() { watch = always; }
    ~Finder();
    Finder(const Finder &) = delete;

    enum class Result { Found, None, TooHard };
    struct Limits {
        int64_t us = 1000000;                      // Gives up some time after this.
        const std::atomic<bool> *stop = nullptr;   // Or once this is set.
    };
    // The first match that starts from `from` to `until`. The text around them
    // counts for ^, \b and what looks behind. An empty match may be refused,
    // anywhere or only at `from`.
    enum class Empty { Allowed, NotAtStart, Never };
    Result first(std::string_view text, size_t from, const Limits &limits, Empty empty = Empty::Allowed, size_t until = SIZE_MAX);
    // The last match that ends at `to` or before, looking back by lines.
    Result last(std::string_view text, size_t to, const Limits &limits);

    // Of the match found.
    size_t from() const { return from_; }
    size_t to() const { return to_; }
    std::string expand(std::string_view text, const Replacement &replacement) const;

private:
    const Pattern &pattern;
    pcre2_real_match_context_8 *context = nullptr;
    pcre2_real_match_data_8 *data = nullptr;
    pcre2_real_jit_stack_8 *stack = nullptr;
    size_t from_ = 0, to_ = 0;
    const bool always;
    bool watch;
};

}  // namespace stc
