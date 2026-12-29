#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Finds what is wrong in JSON and YAML. Without GTK or Scintilla, so it can be
// unit tested and run on another thread.
namespace stc::lint {

struct Problem {
    size_t from = 0, to = 0;  // In bytes.
    std::string text;
    bool warning = false;
    bool operator==(const Problem &) const = default;
};

enum class Json {
    strict,
    comments,  // With comments, and a comma after the last value: .jsonc, tsconfig.json and the settings of some editors.
    lines,     // A value in each line: .jsonl.
};
Json json_kind(std::string_view path);

constexpr size_t most_problems = 200;

// All of them, as it goes on after each.
std::vector<Problem> json(std::string_view text, Json kind);
// The first error, by libyaml, and every repeated key before it.
std::vector<Problem> yaml(std::string_view text);

}  // namespace stc::lint
