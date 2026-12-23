#pragma once

// STC's two themes: Mariana, Sublime Text's default colour scheme, with the
// greys of the Sublime theme around it, and Solarized Light by Ethan
// Schoonover, with an interface in its base tones. Every colour in STC comes
// from here; the names in the style sheet are the ones window.cpp defines.
namespace stc::theme {

// The colours of a page of text.
struct Page {
    unsigned back, text, caret, caret_line, selected, numbers, guides, found, word;
    unsigned overview_selected, overview_words;
    bool light;
};

struct Palette {
    bool light;
    // Text and the hues of signs: changes, problems, icons.
    unsigned ink;     // Text.
    unsigned canvas;  // Editor background.
    unsigned white;   // Text that stands out: a row under the pointer, what is typed in a field.
    unsigned blue, teal, grey, green, orange, gold, red;
    // Code.
    unsigned keyword, operation, constant, call, number, name, definition, string, comment, bracket;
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

    Page page, markdown;
    unsigned page_bar, page_bar_hover, page_edge, page_bracket;  // The scroll bar, edge and marked brackets of a light page.
};

// Markdown has the light page of the MarkdownEditing package's MarkdownEditor scheme.
constexpr Palette mariana = [] {
    Palette p{};
    p.ink = 0xd8dee9, p.canvas = 0x303841, p.white = 0xffffff;
    p.blue = 0x6699cc, p.teal = 0x5fb4b4, p.grey = 0xa6acb9, p.green = 0x99c794, p.orange = 0xf9ae58, p.gold = 0xfac761, p.red = 0xec5f66;
    p.keyword = 0xc695c6, p.operation = 0xf97b58, p.constant = p.red, p.call = p.blue, p.number = p.name = p.orange;
    p.definition = p.teal, p.string = p.green, p.comment = p.grey, p.bracket = p.white;
    const unsigned columns[] = {p.blue, p.orange, p.green, p.keyword, p.teal, p.red, p.ink, 0xe8dc79, 0xa593e0, 0xd6a77a};
    for (int i = 0; i < 10; ++i) p.columns[i] = columns[i];
    p.gutter = 0x848b95;
    p.chrome = 0x2e3238, p.sidebar = 0x22262a;
    p.strip = 0x4f565e, p.strip_hover = 0x5a626b, p.strip_line = 0x656c74, p.strip_current = 0x5f676f;
    p.raised = 0x3b4148, p.field = 0x3a3f46, p.field_focus = p.hover = 0x454b54, p.row = p.field;
    p.line = 0x1f2327, p.line_soft = 0x3b434c, p.bar = 0x596068, p.bar_hover = 0x7a828b;
    p.accent = 0x3a9086, p.accent_low = 0x2f6f69, p.accent_bright = 0x5fc4b8, p.on_accent = p.white, p.on_accent_soft = 0xc0c5ce;
    p.soft = 0xc0c5ce, p.faint = 0x8a919a, p.link = 0x7fb2e5, p.dim = 0x6c737c, p.problem = p.orange, p.shadow = 0x000000;
    p.page = {p.canvas, p.ink, p.orange, 0x37404a, 0x4d5b68, p.gutter, 0x434c56, p.gold, p.ink, 0x6f8aa3, 0xf2f5f9, false};
    p.markdown = {0xececec, 0x555555, 0x00bbff, 0xd3d3d3, 0xc2e8ff, 0x9a9a9a, 0xd6d6d6, 0xffd24d, 0x555555, 0x8fcdf0, 0x3c3c3c, true};
    p.page_bar = 0xb8b8b8, p.page_bar_hover = 0x989898, p.page_edge = 0xd6d6d6, p.page_bracket = 0xd08020;
    return p;
}();

// Solarized's own names for its tones.
namespace solar {
constexpr unsigned base02 = 0x073642, base01 = 0x586e75, base00 = 0x657b83, base1 = 0x93a1a1, base2 = 0xeee8d5, base3 = 0xfdf6e3;
constexpr unsigned yellow = 0xb58900, orange = 0xcb4b16, red = 0xdc322f, magenta = 0xd33682, violet = 0x6c71c4, blue = 0x268bd2,
                   cyan = 0x2aa198, green = 0x859900;
}  // namespace solar

constexpr Palette solarized = [] {
    using namespace solar;
    Palette p{};
    p.light = true;
    p.ink = base01, p.canvas = base3, p.white = base02;
    p.blue = blue, p.teal = cyan, p.grey = base00, p.green = green, p.orange = yellow, p.gold = 0xe0a800, p.red = red;
    p.keyword = p.operation = green, p.constant = yellow, p.call = blue, p.number = magenta, p.name = orange;
    p.definition = blue, p.string = cyan, p.comment = base1, p.bracket = base00;
    const unsigned columns[] = {blue, orange, green, magenta, cyan, red, base01, yellow, violet, 0x8a5a2b};
    for (int i = 0; i < 10; ++i) p.columns[i] = columns[i];
    p.gutter = base1;
    p.chrome = p.sidebar = base2;
    p.strip = 0xd9d2bf, p.strip_hover = 0xe4ddca, p.strip_line = 0xc6bfab, p.strip_current = 0xf6efdc;
    p.raised = 0xdfd8c4, p.field = 0xf8f1de, p.field_focus = base3, p.row = 0xd9d2bf, p.hover = 0xdcd5c1;
    p.line = 0xcdc6b2, p.line_soft = 0xe4ddca, p.bar = 0xc6bfab, p.bar_hover = 0xa8a290;
    p.accent = 0x2a8f86, p.accent_low = 0x23827a, p.accent_bright = 0x147f77, p.on_accent = 0xffffff, p.on_accent_soft = 0xdcebe6;
    p.soft = base01, p.faint = 0x7b8c90, p.link = 0x1f78b8, p.dim = 0xa7aea6, p.problem = 0x8f6c00, p.shadow = 0x8a7f60;
    p.page = {base3, base01, base02, base2, 0xcfe0dd, base1, 0xe6dfcb, 0xf2c230, base01, 0x9cc4cc, base02, true};
    p.markdown = p.page;
    p.page_bar = p.bar, p.page_bar_hover = p.bar_hover, p.page_edge = p.line_soft, p.page_bracket = 0xd08020;
    return p;
}();

// The theme shown. Window::apply_theme changes it, on the main thread, where
// everything is drawn.
inline Palette now = mariana;

// The hex text of a colour, for Pango markup and cell properties.
struct Hex {
    char text[8] = "#000000";
    constexpr explicit Hex(unsigned c) {
        for (int i = 6; i > 0; --i, c >>= 4) text[i] = "0123456789abcdef"[c & 15];
    }
};

}  // namespace stc::theme
