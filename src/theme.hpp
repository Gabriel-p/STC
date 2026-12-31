#pragma once

#include <string>
#include <vector>

// STC's colours. Every colour in STC comes from the theme that is shown: a file
// of names and colours in the themes folder, or one of those that come with STC,
// which are data/themes in the source and part of the program.
namespace stc {
struct IniProblem;
}
namespace stc::theme {

// The colours of a page of text.
struct Page {
    unsigned back, text, caret, caret_line, selected, numbers, guides, found, word, bracket;
    unsigned overview_selected, overview_words;
    bool operator==(const Page &) const = default;
    bool light() const { return bright(back); }
    static bool bright(unsigned c) { return 299 * (c >> 16 & 255) + 587 * (c >> 8 & 255) + 114 * (c & 255) > 127500; }
};

// Markdown on its page. The names ending in _back are of what is behind the text.
struct Markdown {
    unsigned heading, heading_mark, mark, emphasis, emphasis_back, strong, strike;
    unsigned code, code_back, code_mark, block, language, link, url, bare_link;
    unsigned quote, quote_mark, list, bullet, rule, rule_back, break_back, escape, escape_back;
    unsigned tag, entity, comment, key, value, note;  // Key, value and comment of the front matter.
    unsigned code_word, code_string, code_comment, code_number, code_call, code_operator;
    bool operator==(const Markdown &) const = default;
};

struct Palette {
    // Text and the hues of signs: changes, problems, icons.
    unsigned ink;     // Text.
    unsigned white;   // Text that stands out: a row under the pointer, what is typed in a field.
    unsigned blue, teal, grey, green, orange, gold, red;
    // Code.
    unsigned keyword, operation, constant, call, number, name, definition, string, comment, bracket, mark;
    unsigned same;    // The line under the other places of a name.
    unsigned columns[10];  // Of a table, in turn: neighbours differ in hue and brightness.
    unsigned gutter;

    unsigned chrome;  // Panels, status bar, menus.
    unsigned sidebar;
    unsigned strip;   // Tab bars.
    unsigned strip_hover;
    unsigned strip_line;     // Between two tabs.
    unsigned strip_current;  // The shown tab of a pane without the focus.
    unsigned raised;         // Buttons.
    unsigned field, field_focus;  // Entries.
    unsigned row;            // The selected row of the side bar.
    unsigned hover;
    unsigned line;           // Edges between parts of the window.
    unsigned line_soft;
    unsigned bar, bar_hover;  // Scroll bars.
    unsigned accent;          // The selected tab.
    unsigned accent_low;      // Pressed buttons.
    unsigned accent_bright;
    unsigned on_accent, on_accent_soft;  // Text on the three.
    unsigned soft;            // Text in panels.
    unsigned faint;           // Hints.
    unsigned link;
    unsigned dim;             // Disabled and ignored.
    unsigned problem;         // Text of a problem.
    unsigned shadow;          // Of cards.

    Page page, paper;         // Of code, and of Markdown and .txt files.
    unsigned paper_bar, paper_bar_hover, paper_edge;  // The scroll bar and edge of the second.
    Markdown markdown;

    bool operator==(const Palette &) const = default;
    bool light() const { return page.light(); }
};

// The themes that come with STC. The first is the default, and it and the second
// complete the files that leave colours out.
struct Supplied {
    const char *name, *text;
};
extern const Supplied supplied[16];
// The one with a name, also by the names of 0.7.8 and before, dark and light. Or null.
const Supplied *supplied_as(const std::string &name);

// The one that "Switch between Dark and Light" goes to from a theme: the other of
// its family, such as Gruvbox Light for Gruvbox Dark, or one of the first two.
const Supplied &counterpart(const std::string &name, bool light);

// The colours in the text of a theme file. What it does not say, or says
// wrongly, is as in Mariana or Solarized Light, whichever is as light.
Palette read(const std::string &text, std::vector<IniProblem> &problems);

// The theme shown. Window::apply_theme changes it, on the main thread, where
// everything is drawn.
inline Palette now{};

// What a page looks like in a pane that is not the selected one: as in Sublime
// Text, light pages are darker, more so in a dark window, and dark ones a
// trace lighter. `window` is the page of code.
unsigned unselected(unsigned page, unsigned window);

// The hex text of a colour, for Pango markup and cell properties.
struct Hex {
    char text[8] = "#000000";
    constexpr explicit Hex(unsigned c) {
        for (int i = 6; i > 0; --i, c >>= 4) text[i] = "0123456789abcdef"[c & 15];
    }
};

// The first colour with a share of the second.
inline unsigned mixed(unsigned a, unsigned b, double share) {
    unsigned out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const double x = a >> shift & 255, y = b >> shift & 255;
        out |= static_cast<unsigned>(x + (y - x) * share + 0.5) << shift;
    }
    return out;
}

}  // namespace stc::theme
