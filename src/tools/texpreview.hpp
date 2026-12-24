#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What to show when the pointer rests on a formula or a figure. Without GTK, so
// it can be unit tested.
namespace stc::texpreview {

struct Formula {
    size_t from = 0, to = 0;  // In the text, with its signs or its \begin and \end.
    std::string code;         // What to typeset: without numbers and labels.
};
std::optional<Formula> formula_at(std::string_view tex, size_t at);

// A document with the formula alone. `preamble` is the text before
// \begin{document}. light: only its macros and packages for maths, in the plain
// article class, which is quicker and does without the journal's class.
std::string document(const Formula &formula, std::string_view preamble, bool light);
std::string_view preamble_of(std::string_view tex);

struct Image {
    size_t from = 0, to = 0;
    std::string file;  // As written.
};
enum class Markup { LaTeX, Markdown, Rst };
std::optional<Image> image_at(std::string_view text, size_t at, Markup markup);
// The folders of \graphicspath.
std::vector<std::string> graphics_folders(std::string_view tex);

// The first error in what TeX printed.
std::string first_error(std::string_view output);

}  // namespace stc::texpreview
