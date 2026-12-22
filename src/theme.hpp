#pragma once

// Mariana, Sublime Text's default colour scheme, and the greys of the Sublime
// theme around it. Every colour in STC comes from here; the names in the
// style sheet are the ones window.cpp defines from this table.
namespace stc::theme {

constexpr unsigned ink = 0xd8dee9;      // Text.
constexpr unsigned canvas = 0x303841;   // Editor background.
constexpr unsigned white = 0xffffff;
constexpr unsigned blue = 0x6699cc;     // Calls, built-ins, commands.
constexpr unsigned teal = 0x5fb4b4;     // Definitions, quotes, LaTeX braces.
constexpr unsigned grey = 0xa6acb9;     // Comments, separators.
constexpr unsigned green = 0x99c794;    // Strings.
constexpr unsigned orange = 0xf9ae58;   // Numbers, parameters, the caret.
constexpr unsigned gold = 0xfac761;     // Search matches.
constexpr unsigned pink = 0xc695c6;     // Keywords.
constexpr unsigned red = 0xec5f66;      // Constants, self, errors.
constexpr unsigned coral = 0xf97b58;    // Operators.

// The columns of a table, in turn: neighbours differ in hue and brightness.
constexpr unsigned columns[10] = {blue, orange, green, pink, teal, red, ink, 0xe8dc79, 0xa593e0, 0xd6a77a};

constexpr unsigned selection = 0x4d5b68;
constexpr unsigned caret_line = 0x37404a;
constexpr unsigned gutter = 0x848b95;
constexpr unsigned guide = 0x434c56;
constexpr unsigned overview = canvas;             // Minimap: the editor's own background.
constexpr unsigned overview_selection = 0x6f8aa3;
constexpr unsigned overview_word = 0xf2f5f9;

constexpr unsigned chrome = 0x2e3238;    // Panels, status bar, menus.
constexpr unsigned sidebar = 0x22262a;
constexpr unsigned strip = 0x4f565e;     // Tab bars.
constexpr unsigned strip_hover = 0x5a626b;
constexpr unsigned strip_line = 0x656c74;     // Between two tabs.
constexpr unsigned strip_current = 0x5f676f;  // The shown tab of a pane without the focus.
constexpr unsigned raised = 0x3b4148;    // Buttons.
constexpr unsigned field = 0x3a3f46;     // Entries.
constexpr unsigned hover = 0x454b54;
constexpr unsigned line = 0x1f2327;      // Edges between parts of the window.
constexpr unsigned line_soft = 0x3b434c;
constexpr unsigned bar = 0x596068;       // Scroll bars.
constexpr unsigned bar_hover = 0x7a828b;
constexpr unsigned accent = 0x3a9086;    // The selected tab.
constexpr unsigned accent_low = 0x2f6f69;   // Pressed buttons.
constexpr unsigned accent_bright = 0x5fc4b8;
constexpr unsigned soft = 0xc0c5ce;      // Text in panels.
constexpr unsigned faint = 0x8a919a;     // Hints.
constexpr unsigned link = 0x7fb2e5;
constexpr unsigned dim = 0x6c737c;       // Disabled and ignored.

// The colours of a page of text. Markdown has the light ones of the
// MarkdownEditing package's MarkdownEditor scheme.
struct Page {
    unsigned back, text, caret, caret_line, selected, numbers, guides, found, word;
    unsigned overview_selected, overview_words;
    bool light;
};
constexpr Page dark_page{canvas, ink, orange, caret_line, selection, gutter, guide, gold, ink, overview_selection, overview_word, false};
constexpr Page light_page{0xececec, 0x555555, 0x00bbff, 0xd3d3d3, 0xc2e8ff, 0x9a9a9a, 0xd6d6d6, 0xffd24d, 0x555555, 0x8fcdf0, 0x3c3c3c, true};

// The hex text of a colour, for Pango markup and cell properties.
struct Hex {
    char text[8] = "#000000";
    constexpr explicit Hex(unsigned c) {
        for (int i = 6; i > 0; --i, c >>= 4) text[i] = "0123456789abcdef"[c & 15];
    }
};

}  // namespace stc::theme
