#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace stc {

// Matches a glob against a slash-separated relative path. '*' and '?' stay
// within one segment, '**' crosses segments, [a-z] and [!a] are classes and a
// backslash escapes the next character.
bool glob_match(std::string_view pattern, std::string_view text);

// One line of a .gitignore file, or one exclude pattern from the settings,
// which use the same syntax.
struct IgnoreRule {
    std::string glob;
    bool negate = false, dir_only = false, anchored = false;
};
std::vector<IgnoreRule> parse_ignore(std::string_view text);

// The rules of one directory level, linked to the levels above it. Deeper
// levels are checked first, and the last matching rule of a level decides.
struct IgnoreLevel {
    std::shared_ptr<const IgnoreLevel> parent;
    std::string dir;  // Relative directory with a trailing slash, "" for the root.
    std::vector<IgnoreRule> rules;
};
using IgnoreChain = std::shared_ptr<const IgnoreLevel>;

// Returns 1 for ignored, 0 for re-included by a negated rule and -1 when no
// rule matched. rel is relative to the project root, without a trailing slash.
int ignore_state(const IgnoreLevel *level, std::string_view rel, bool is_dir);
inline bool ignored(const IgnoreChain &chain, std::string_view rel, bool is_dir) {
    return ignore_state(chain.get(), rel, is_dir) == 1;
}

// The project's file filter: settings patterns plus .gitignore files.
struct ProjectFilter {
    std::vector<IgnoreRule> exclude;  // Hidden everywhere: tree, Go to File and search.
    std::vector<IgnoreRule> binary;   // Shown in the tree only.
    bool gitignore = true;            // Honour .gitignore and .git/info/exclude.

    static ProjectFilter defaults(const std::vector<std::string> &extra_exclude = {},
                                  const std::vector<std::string> &extra_binary = {}, bool gitignore = true);
    bool excluded(std::string_view rel, bool is_dir) const;
    bool is_binary(std::string_view rel) const;
};

bool rules_match(const std::vector<IgnoreRule> &rules, std::string_view rel, bool is_dir);

}  // namespace stc
