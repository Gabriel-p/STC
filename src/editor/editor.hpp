#pragma once

#include <concepts>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <gtk/gtk.h>
#include <Scintilla.h>
#include <ScintillaWidget.h>

namespace stc {

namespace csv { struct Dialect; }

enum class Language { Plain, Python, LaTeX, BibTeX, Ini, Markdown, Rst, Csv, Json, Yaml, JavaScript, TypeScript, Html, Css };

// Indicators shared by every view.
constexpr int find_indicator = 8;     // Find bar matches.
constexpr int result_indicator = 9;   // Matches in Find Results.
constexpr int heading_indicator = 10;  // File names in Find Results.
constexpr int dim_indicator = 11;      // Line numbers and summaries in Find Results.
constexpr int info_indicator = 12, warning_indicator = 13, error_indicator = 14;  // Diagnostics.
constexpr int spell_indicator = 15;  // Misspelled words.
constexpr int word_indicator = 16;   // Where the selected word appears.
constexpr int bracket_indicator = 17;  // The brackets around the caret.
constexpr int name_indicator = 18;     // Where the name at the caret is used.
constexpr int match_indicator = 19, match_text_indicator = 20;  // The match the find bar is at, and its letters.
constexpr int scope_indicator = 21;  // The text that the find bar keeps to.
// Lines that differ from the saved or committed text.
constexpr int added_marker = 16, modified_marker = 17, removed_marker = 18, removed_end_marker = 19;
constexpr int change_marks = 0xf << added_marker;  // Any of the four, as a mask.
constexpr int bookmark_marker = 14;  // In the margin of the numbers.
constexpr int inline_marker = 15;  // Lines whose change is shown in the text (hunks.cpp).
constexpr int change_margin = 0, number_margin = 1, symbol_margin = 2, fold_margin = 3;
constexpr int old_style = 200, old_part_style = 201;  // What such a line was before.
constexpr int ghost_style = 202;  // Suggested lines that are not in the file (copilot.cpp).
// Of patches/scintilla-tell-copies.patch.
constexpr unsigned kCopied = 2900;    // Scintilla tells what was copied, and in lParam the parts it came from.
constexpr unsigned kPasting = 2902, kPasted = 2903;  // Before and after a paste, inside its undo step.
constexpr unsigned kSetParts = 2901;  // The parts, in lParam, of the text in wParam, for when that is pasted.

// A change of the line ends in the undo history.
struct LineEndStep {
    int from, to;
    uptr_t token() const { return static_cast<uptr_t>(from | to << 4); }
    static LineEndStep of(sptr_t token) { return {static_cast<int>(token & 15), static_cast<int>(token >> 4 & 15)}; }
};
constexpr int info_marker = 20, warning_marker = 21, error_marker = 22;
const char *language_name(Language language);
namespace theme { struct Page; }
const theme::Page &page_for(bool paper);  // The page of code, or that of Markdown and .txt files.
bool on_paper(const std::filesystem::path &path, Language language);  // Whether a file has the second.
Language language_for(const std::filesystem::path &path);

// View appearance that can vary by language.
struct Look {
    std::string font = "DejaVu Sans Mono";  // Bundled in data/fonts.
    int size = 11;
    int ruler = 88;
    bool caret_line = true, guides = true, numbers = true, past_end = true;
    bool operator==(const Look &) const = default;
};

// Thin adapter over one Scintilla view. Document-level state (text, undo,
// lexer, indentation) moves with the document between views.
struct Editor {
    GtkWidget *widget = scintilla_object_new();
    using Span = std::pair<sptr_t, sptr_t>;
    using Spans = std::vector<Span>;
    bool word_mode = false;  // Whether the selections in word_spans were looked for as whole words.
    Spans word_spans;
    unsigned ribbon = 0;  // The colour of bookmarks.
    int removal_shape = 0;  // Line height the marks were made for.

    sptr_t send(unsigned msg, uptr_t w = 0, sptr_t l = 0) const {
        return scintilla_object_send_message(SCINTILLA_OBJECT(widget), msg, w, l);
    }
    // Puts back a remembered selection. The text may have become shorter since:
    // SCI_SETSELECTION takes positions beyond its end as they are.
    void select(sptr_t caret, sptr_t anchor) const;
    sptr_t send(unsigned msg, uptr_t w, const std::string &text) const {
        return send(msg, w, reinterpret_cast<sptr_t>(text.c_str()));
    }
    // As it is: a std::string made of it would end at its first zero, and the length in w would go past that.
    template <std::same_as<const char *> T> sptr_t send(unsigned msg, uptr_t w, T text) const {
        return send(msg, w, reinterpret_cast<sptr_t>(text));
    }

    // View level.
    void configure(const Look &look, bool paper = false);
    void colors(Language language, bool paper = false, bool slant = true);
    void shape_removals();  // Fits the marks for removed lines to the line height.
    void show_numbers(bool numbers, bool changes, bool bookmarks = false);
    void show_folds(bool room, bool arrows);  // The arrows of blocks that are open come with the pointer.
    void markdown_colors(bool slant);
    void italics(Language language);  // Slants the styles Mariana shows in italics.
    // Document level. Run once per document while it is attached.
    void setup_document(Language language, bool lexer, int eol, int tab, bool spaces);
    void set_dialect(const csv::Dialect &d);  // Of a table, before it is first shown.

    std::string text() const;
    std::string text_head(sptr_t limit) const;  // The first bytes, up to limit.
    std::string range(sptr_t from, sptr_t to) const;
    std::string selected() const;
    sptr_t line_of(sptr_t pos) const { return send(SCI_LINEFROMPOSITION, pos); }

    // Editing commands. Each is a single undo step.
    void select_next(bool skip, bool match_case);
    void select_all_matches(bool match_case);
    size_t matches_of_selection(bool match_case) const;  // How many that selects.
    // Calls found with the start and the end of each, in order. They are not
    // listed, as there can be millions.
    void each_match(bool match_case, const std::function<void(sptr_t, sptr_t)> &found) const;
    Span around(sptr_t at) const;
    bool parted(sptr_t at) const;  // Whether a word is on one side only.
    Span next_match(const std::string &text, bool whole, bool match_case, sptr_t pos, sptr_t end) const;
    void duplicate();  // The selections, and the lines of carets.
    Spans spans() const;  // Start and end of each selection.
    bool whole_word(sptr_t from, sptr_t to) const;  // As the marks of a selected word have it.
    void check_words();       // Forgets it once the selections are others.
    size_t lines_selected();
    bool single_selection();
    void toggle_comment(Language language);
    void delete_lines();
    void select_lines();
    void join_lines();
    void indent(bool more);
    void split_into_lines();
    void add_caret(int direction);
    void newline(Language language, bool auto_indent, bool expand = false);  // expand: Enter between brackets.
    void open_line(bool above, Language language, bool auto_indent);
    void insert(const std::string &text);
    void trim_trailing_whitespace();
    void ensure_newline(int eol);
    // The indentation that a new line would get there, from the code above.
    int wanted_indentation(sptr_t line, Language language) const;
    void change_case(bool upper);

private:
    struct LineSpan {
        sptr_t first, last;
    };
    std::vector<LineSpan> selected_lines() const;
    int indent_width() const;
    void indent_new_line(size_t selection, Language language);
};

}  // namespace stc
