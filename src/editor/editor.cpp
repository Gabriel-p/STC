#include "editor.hpp"
#include "highlight.hpp"
#include "../theme.hpp"
#include "../tools/csv.hpp"

#include <algorithm>
#include <cstring>
#include <ILexer.h>
#include <LexerModule.h>
#include <SciLexer.h>

extern const Lexilla::LexerModule lmPython, lmLatex, lmBibTeX, lmProps, lmJSON, lmCss, lmCPP, lmHTML;

namespace stc {
namespace {
constexpr unsigned rgb(unsigned c) {
    return (c & 255) << 16 | (c & 0xff00) | (c >> 16);
}

std::string lower(std::string s) {
    for (auto &ch : s) ch = g_ascii_tolower(ch);
    return s;
}

// What a line of comment starts with and, in some languages, ends with.
std::pair<const char *, const char *> comment_signs(Language language) {
    switch (language) {
    case Language::Python:
    case Language::Yaml:
    case Language::Ini: return {"#", ""};
    case Language::LaTeX:
    case Language::BibTeX: return {"%", ""};
    case Language::Rst: return {"..", ""};
    case Language::Json:
    case Language::JavaScript:
    case Language::TypeScript: return {"//", ""};
    case Language::Css: return {"/*", "*/"};
    case Language::Html: return {"<!--", "-->"};
    default: return {nullptr, ""};
    }
}

// Python statement text without a trailing comment, ignoring '#' in strings.
std::string code_part(const std::string &line) {
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"') {
            quote = c;
        } else if (c == '#') {
            return line.substr(0, i);
        }
    }
    return line;
}
}  // namespace

Language language_for(const std::filesystem::path &path) {
    const auto ext = lower(path.extension().string());
    if (ext == ".py" || ext == ".pyi" || ext == ".pyw") return Language::Python;
    if (ext == ".tex" || ext == ".ltx" || ext == ".sty" || ext == ".cls") return Language::LaTeX;
    if (ext == ".bib") return Language::BibTeX;
    if (ext == ".md" || ext == ".markdown" || ext == ".mdown" || ext == ".mkd" || ext == ".mdx" || ext == ".rmd" || ext == ".qmd")
        return Language::Markdown;
    if (ext == ".rst" || ext == ".rest") return Language::Rst;
    if (ext == ".ini" || ext == ".cfg" || ext == ".conf" || ext == ".toml" || ext == ".desktop" ||
        ext == ".properties" || ext == ".stc")
        return Language::Ini;
    if (ext == ".csv" || ext == ".tsv" || ext == ".tab" || ext == ".psv" || ext == ".ecsv") return Language::Csv;
    const std::string name = path.filename().string();
    const auto any = [](const std::string &of, std::initializer_list<const char *> list) {
        return std::any_of(list.begin(), list.end(), [&](const char *one) { return of == one; });
    };
    if (any(ext, {".json", ".jsonc", ".json5", ".jsonl", ".ndjson", ".geojson", ".topojson", ".ipynb", ".webmanifest", ".har", ".code-workspace",
                  ".sublime-settings", ".sublime-keymap", ".sublime-mousemap", ".sublime-commands", ".sublime-menu", ".sublime-build",
                  ".sublime-project", ".sublime-completions", ".sublime-color-scheme", ".sublime-theme"}) ||
        any(name, {".babelrc", ".eslintrc", ".prettierrc", "composer.lock", "Pipfile.lock", "flake.lock"}))
        return Language::Json;
    if (any(ext, {".yaml", ".yml", ".cff", ".sublime-syntax"}) || any(name, {".clang-format", ".clang-tidy", ".clangd", ".condarc", ".yamllint"}))
        return Language::Yaml;
    if (any(ext, {".js", ".mjs", ".cjs", ".jsx"})) return Language::JavaScript;
    if (any(ext, {".ts", ".tsx", ".mts", ".cts"})) return Language::TypeScript;
    if (any(ext, {".html", ".htm", ".xhtml"})) return Language::Html;
    if (ext == ".css") return Language::Css;
    if (path.filename() == ".editorconfig" || path.filename() == ".gitconfig") return Language::Ini;
    return Language::Plain;
}

void Editor::configure(const Look &look, bool paper) {
    const theme::Page &page = page_for(paper);
    send(SCI_STYLESETFONT, STYLE_DEFAULT, look.font.c_str());
    send(SCI_STYLESETSIZE, STYLE_DEFAULT, look.size);
    send(SCI_STYLESETBACK, STYLE_DEFAULT, rgb(page.back));
    send(SCI_STYLESETFORE, STYLE_DEFAULT, rgb(page.text));
    send(SCI_SETEXTRAASCENT, 2);
    send(SCI_SETEXTRADESCENT, 2);
    send(SCI_SETMARGINTYPEN, change_margin, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, change_margin,
         1 << added_marker | 1 << modified_marker | 1 << removed_marker | 1 << removed_end_marker);
    send(SCI_SETMARGINMASKN, number_margin, 1 << bookmark_marker);
    ribbon = theme::mixed(page.numbers, page.text, 0.65);
    send(SCI_MARKERDEFINE, bookmark_marker, SC_MARK_VERTICALBOOKMARK);
    send(SCI_MARKERSETFORE, bookmark_marker, rgb(ribbon));
    send(SCI_MARKERSETBACK, bookmark_marker, rgb(ribbon));
    show_numbers(look.numbers, true);
    send(SCI_SETMARGINWIDTHN, symbol_margin, 0);
    send(SCI_SETMARGINSENSITIVEN, change_margin, 1);
    for (const int margin : {change_margin, fold_margin}) send(SCI_SETMARGINCURSORN, margin, SC_CURSORARROW);
    send(SCI_SETMARGINTYPEN, fold_margin, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, fold_margin, SC_MASK_FOLDERS);
    send(SCI_SETMARGINSENSITIVEN, fold_margin, 1);
    send(SCI_SETFOLDMARGINCOLOUR, 1, rgb(page.back));
    send(SCI_SETFOLDMARGINHICOLOUR, 1, rgb(page.back));
    send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CHANGE);
    send(SCI_SETDEFAULTFOLDDISPLAYTEXT, 0, std::string(" \u2026 "));
    send(SCI_FOLDDISPLAYTEXTSETSTYLE, SC_FOLDDISPLAYTEXT_BOXED);
    for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker) {
        send(SCI_MARKERDEFINE, marker, marker == SC_MARKNUM_FOLDER || marker == SC_MARKNUM_FOLDEREND ? SC_MARK_ARROW : SC_MARK_EMPTY);
        send(SCI_MARKERSETFORE, marker, rgb(page.numbers));
        send(SCI_MARKERSETBACK, marker, rgb(page.numbers));
    }
    show_folds(true, false);
    send(SCI_MARKERDEFINE, inline_marker, SC_MARK_BACKGROUND);
    send(SCI_MARKERSETBACK, inline_marker, rgb(theme::mixed(page.back, theme::now.green, page.light() ? 0.22 : 0.14)));
    send(SCI_SETMARGINRIGHT, 0, 10);
    send(SCI_SETCARETFORE, rgb(page.caret));
    send(SCI_SETCARETWIDTH, 2);
    send(SCI_SETCARETPERIOD, 0);
    send(SCI_SETADDITIONALCARETFORE, rgb(page.caret));
    send(SCI_SETADDITIONALCARETSBLINK, 0);
    send(SCI_SETCARETLINEVISIBLE, look.caret_line);
    send(SCI_SETCARETLINEVISIBLEALWAYS, 1);
    send(SCI_SETCARETLINEBACK, rgb(page.caret_line));
    send(SCI_SETSELBACK, 1, rgb(page.selected));
    send(SCI_SETADDITIONALSELBACK, rgb(page.selected));
    // The same while the find bar has the focus, and when another program has the
    // selection of the desktop: Scintilla's own greys hide the text.
    for (int part : {SC_ELEMENT_SELECTION_INACTIVE_BACK, SC_ELEMENT_SELECTION_INACTIVE_ADDITIONAL_BACK, SC_ELEMENT_SELECTION_SECONDARY_BACK})
        send(SCI_SETELEMENTCOLOUR, part, 0xff000000 | rgb(page.selected));
    // Scintilla has editing commands of its own on these keys, such as swapping
    // two lines with Ctrl+T. Only the keys that [keys] shows do something.
    for (const int key : std::initializer_list<int>{'T', 'U', 'L', 'D', '[', ']', '/', '\\', SCK_ADD, SCK_SUBTRACT, SCK_DIVIDE})
        for (const int mods : {SCMOD_CTRL, SCMOD_CTRL | SCMOD_SHIFT}) send(SCI_CLEARCMDKEY, static_cast<uptr_t>(key | mods << 16));
    send(SCI_SETMULTIPLESELECTION, 1);
    send(SCI_SETADDITIONALSELECTIONTYPING, 1);
    send(SCI_SETMULTIPASTE, SC_MULTIPASTE_EACH);
    send(SCI_SETEDGEMODE, look.ruler > 0 ? EDGE_LINE : EDGE_NONE);
    send(SCI_SETEDGECOLOUR, rgb(page.guides));
    send(SCI_SETEDGECOLUMN, look.ruler);
    send(SCI_SETINDENTATIONGUIDES, look.guides ? SC_IV_LOOKBOTH : SC_IV_NONE);
    send(SCI_SETLAYOUTCACHE, SC_CACHE_PAGE);
    send(SCI_SETIDLESTYLING, SC_IDLESTYLING_TOVISIBLE);
    send(SCI_SETSCROLLWIDTH, 1);
    send(SCI_SETSCROLLWIDTHTRACKING, 1);
    send(SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_INDENT);
    send(SCI_SETENDATLASTLINE, !look.past_end);
    send(SCI_INDICSETSTYLE, find_indicator, INDIC_ROUNDBOX);
    // As in Sublime Text: a line around each match, and the one the find bar is
    // at filled, with dark letters.
    send(SCI_INDICSETFORE, find_indicator, rgb(page.light() ? theme::mixed(theme::now.teal, 0, 0.25) : theme::now.teal));
    send(SCI_INDICSETALPHA, find_indicator, 0);
    send(SCI_INDICSETOUTLINEALPHA, find_indicator, 255);
    send(SCI_INDICSETUNDER, find_indicator, 1);
    send(SCI_INDICSETSTYLE, match_indicator, INDIC_ROUNDBOX);
    send(SCI_INDICSETFORE, match_indicator, rgb(page.found));
    send(SCI_INDICSETALPHA, match_indicator, 255);
    send(SCI_INDICSETOUTLINEALPHA, match_indicator, 255);
    send(SCI_INDICSETUNDER, match_indicator, 1);
    send(SCI_INDICSETSTYLE, scope_indicator, INDIC_FULLBOX);
    send(SCI_INDICSETFORE, scope_indicator, rgb(page.selected));
    send(SCI_INDICSETALPHA, scope_indicator, 170);
    send(SCI_INDICSETOUTLINEALPHA, scope_indicator, 170);
    send(SCI_INDICSETUNDER, scope_indicator, 1);
    send(SCI_INDICSETSTYLE, match_text_indicator, INDIC_TEXTFORE);
    send(SCI_INDICSETFORE, match_text_indicator, rgb(0x333333));
    send(SCI_INDICSETSTYLE, word_indicator, INDIC_ROUNDBOX);
    send(SCI_INDICSETFORE, word_indicator, rgb(page.word));
    send(SCI_INDICSETALPHA, word_indicator, 28);
    send(SCI_INDICSETOUTLINEALPHA, word_indicator, 150);
    send(SCI_INDICSETUNDER, word_indicator, 1);
    send(SCI_INDICSETSTYLE, name_indicator, INDIC_PLAIN);
    send(SCI_INDICSETFORE, name_indicator, rgb(theme::now.same));
    send(SCI_INDICSETSTYLE, bracket_indicator, INDIC_COMPOSITIONTHICK);
    send(SCI_INDICSETFORE, bracket_indicator, rgb(page.bracket));
    send(SCI_INDICSETOUTLINEALPHA, bracket_indicator, 255);
    send(SCI_BRACEHIGHLIGHTINDICATOR, 1, bracket_indicator);
    send(SCI_INDICSETSTYLE, result_indicator, INDIC_ROUNDBOX);
    send(SCI_INDICSETFORE, result_indicator, rgb(theme::now.gold));
    send(SCI_INDICSETALPHA, result_indicator, 70);
    send(SCI_INDICSETOUTLINEALPHA, result_indicator, 160);
    send(SCI_INDICSETUNDER, result_indicator, 1);
    send(SCI_INDICSETSTYLE, heading_indicator, INDIC_TEXTFORE);
    send(SCI_INDICSETFORE, heading_indicator, rgb(theme::now.teal));
    send(SCI_INDICSETSTYLE, dim_indicator, INDIC_TEXTFORE);
    send(SCI_INDICSETFORE, dim_indicator, rgb(theme::now.gutter));
    // Diagnostics: squiggles under the text and a mark in the symbol margin.
    send(SCI_INDICSETSTYLE, info_indicator, INDIC_DOTS);
    send(SCI_INDICSETFORE, info_indicator, rgb(theme::now.blue));
    send(SCI_INDICSETSTYLE, warning_indicator, INDIC_SQUIGGLEPIXMAP);
    send(SCI_INDICSETFORE, warning_indicator, rgb(theme::now.orange));
    send(SCI_INDICSETSTYLE, error_indicator, INDIC_SQUIGGLEPIXMAP);
    send(SCI_INDICSETFORE, error_indicator, rgb(theme::now.red));
    send(SCI_INDICSETSTYLE, spell_indicator, INDIC_SQUIGGLELOW);
    send(SCI_INDICSETFORE, spell_indicator, rgb(theme::now.red));
    send(SCI_INDICSETALPHA, spell_indicator, 180);
    const std::pair<int, unsigned> marks[] = {
        {added_marker, rgb(theme::now.green)}, {modified_marker, rgb(theme::now.orange)},
        {info_marker, rgb(theme::now.blue)}, {warning_marker, rgb(theme::now.orange)}, {error_marker, rgb(theme::now.red)}};
    for (const auto &[marker, shade] : marks) {
        send(SCI_MARKERDEFINE, marker, marker < info_marker ? SC_MARK_FULLRECT : SC_MARK_CIRCLE);
        send(SCI_MARKERSETFORE, marker, shade);
        send(SCI_MARKERSETBACK, marker, shade);
    }
    send(SCI_SETMARGINTYPEN, symbol_margin, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, symbol_margin, (1 << info_marker) | (1 << warning_marker) | (1 << error_marker));
    send(SCI_SETMOUSEDWELLTIME, 400);
    send(SCI_CALLTIPSETPOSITION, 1);  // Below the text.
}

void Editor::show_numbers(bool numbers, bool changes, bool bookmarks) {
    constexpr int width = 61, mark = 5, narrow = 14;
    send(SCI_SETMARGINWIDTHN, change_margin, changes ? mark : 0);
    // Bookmarks are to the left of the numbers, or have the margin to themselves.
    // Only if it is another: Scintilla works out all styles and lines again after it,
    // and this runs whenever a tab is shown.
    if (const int type = numbers ? SC_MARGIN_NUMBER : SC_MARGIN_SYMBOL; send(SCI_GETMARGINTYPEN, number_margin) != type)
        send(SCI_SETMARGINTYPEN, number_margin, type);
    send(SCI_SETMARGINWIDTHN, number_margin, numbers ? width - (changes ? mark : 0) : bookmarks ? narrow : 0);
    // Scintilla's own shape is as high as the line and as wide as it can be, which
    // is too much beside numbers. An image is centred, so this one is mostly empty.
    if (const int shape = numbers ? SC_MARK_RGBAIMAGE : SC_MARK_VERTICALBOOKMARK; send(SCI_MARKERSYMBOLDEFINED, bookmark_marker) != shape) {
        if (!numbers) return void(send(SCI_MARKERDEFINE, bookmark_marker, shape));
        constexpr int w = width - mark, h = 13, left = 8, across = 9;
        std::string pixels(static_cast<size_t>(w) * h * 4, '\0');
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < across; ++x) {
                if (std::abs(x - across / 2) <= y - (h - 1 - across / 2)) continue;  // Its notch.
                char *p = &pixels[static_cast<size_t>(y * w + left + x) * 4];
                p[0] = static_cast<char>(ribbon >> 16 & 255);
                p[1] = static_cast<char>(ribbon >> 8 & 255);
                p[2] = static_cast<char>(ribbon & 255);
                p[3] = static_cast<char>(255);
            }
        send(SCI_RGBAIMAGESETWIDTH, w);
        send(SCI_RGBAIMAGESETHEIGHT, h);
        send(SCI_MARKERDEFINERGBAIMAGE, bookmark_marker, pixels);
    }
}

// It takes its room from what is left of the text anyway, so that stays in place.
void Editor::show_folds(bool room, bool arrows) {
    constexpr int left = 12, width = 11;
    send(SCI_SETMARGINWIDTHN, fold_margin, room ? width : 0);
    // Scintilla makes all its styles anew for this one, also when it stays the same.
    if (const int rest = room ? left - width : left; send(SCI_GETMARGINLEFT) != rest) send(SCI_SETMARGINLEFT, 0, rest);
    for (const int marker : {SC_MARKNUM_FOLDEROPEN, SC_MARKNUM_FOLDEROPENMID}) {
        const int shape = room && arrows ? SC_MARK_ARROWDOWN : SC_MARK_EMPTY;
        if (send(SCI_MARKERSYMBOLDEFINED, marker) != shape) send(SCI_MARKERDEFINE, marker, shape);
    }
}

// Removed lines leave a red wedge between their neighbours: its upper half on
// the line above, its lower half on the line below. Scintilla centres an image
// on its line, so these are as high as a line.
void Editor::shape_removals() {
    const int h = static_cast<int>(send(SCI_TEXTHEIGHT, 0));
    if (h < 4 || h == removal_shape) return;
    removal_shape = h;
    const int w = 5, half = std::min(6, h / 2);
    for (int marker : {removed_marker, removed_end_marker}) {
        std::string pixels(static_cast<size_t>(w) * h * 4, '\0');
        for (int y = 0; y < half; ++y) {
            const int row = marker == removed_marker ? y : h - 1 - y;
            const int length = w * (half - y) / half;
            for (int x = 0; x < length; ++x) {
                char *p = &pixels[(static_cast<size_t>(row) * w + x) * 4];
                p[0] = static_cast<char>(theme::now.red >> 16 & 255);
                p[1] = static_cast<char>(theme::now.red >> 8 & 255);
                p[2] = static_cast<char>(theme::now.red & 255);
                p[3] = static_cast<char>(255);
            }
        }
        send(SCI_RGBAIMAGESETWIDTH, w);
        send(SCI_RGBAIMAGESETHEIGHT, h);
        send(SCI_MARKERDEFINERGBAIMAGE, marker, pixels);
    }
}

// Markdown on its page: the MarkdownEditor scheme of MarkdownEditing (MIT
// License), a page of Solarized, or what another theme says.
void Editor::markdown_colors(bool slant) {
    const theme::Markdown &m = theme::now.markdown;
    const unsigned page = theme::now.paper.back, text = theme::now.paper.text;
    const struct {
        int style;
        unsigned text, back;
        bool fill = false, line = false;
    } looks[] = {
        {md_text, text, page}, {md_heading, m.heading, page}, {md_heading_mark, m.heading_mark, page}, {md_mark, m.mark, page},
        {md_emphasis, m.emphasis, m.emphasis_back}, {md_strong, m.strong, page}, {md_strong_emphasis, m.strong, page},
        {md_strike, m.strike, page}, {md_code, m.code, m.code_back}, {md_code_mark, m.code_mark, m.code_back},
        {md_block, m.block, m.code_back, true}, {md_language, m.language, page}, {md_link, m.link, page},
        {md_url, m.url, page, false, true}, {md_plain_link, m.bare_link, page, false, true}, {md_quote, m.quote, page},
        {md_quote_strong, m.quote, page}, {md_quote_mark, m.quote_mark, m.quote_mark}, {md_list, m.list, page}, {md_bullet, m.bullet, page},
        {md_rule, m.rule, m.rule_back, true}, {md_break, text, m.break_back}, {md_escape, m.escape, m.escape_back},
        {md_tag, m.tag, page}, {md_entity, m.entity, page}, {md_comment, m.comment, page}, {md_key, m.key, page},
        {md_code_string_plain, m.value, page}, {md_code_comment_plain, m.note, page},
        {md_code_word, m.code_word, m.code_back}, {md_code_string, m.code_string, m.code_back}, {md_code_comment, m.code_comment, m.code_back},
        {md_code_number, m.code_number, m.code_back}, {md_code_call, m.code_call, m.code_back}, {md_code_operator, m.code_operator, m.code_back}};
    for (const auto &look : looks) {
        send(SCI_STYLESETFORE, look.style, rgb(look.text));
        send(SCI_STYLESETBACK, look.style, rgb(look.back));
        send(SCI_STYLESETEOLFILLED, look.style, look.fill);
        send(SCI_STYLESETUNDERLINE, look.style, look.line);
    }
    if (slant) italics(Language::Markdown);
}

// Also .txt files, but not those that are for programs.
bool on_paper(const std::filesystem::path &path, Language language) {
    if (language != Language::Plain) return language == Language::Markdown;
    const std::string name = path.filename().string();
    return lower(path.extension().string()) == ".txt" && name != "CMakeLists.txt" && !name.starts_with("requirements");
}

const theme::Page &page_for(bool paper) { return paper ? theme::now.paper : theme::now.page; }

void Editor::italics(Language language) {
    if (language == Language::Html) return;  // Its lexer has these numbers for other things.
    if (is_script(language)) send(SCI_STYLESETITALIC, SCE_C_WORD2, 1);
    for (int style : {md_heading, md_heading_mark, md_strong, md_quote_strong, md_strong_emphasis, md_bullet, md_escape}) send(SCI_STYLESETBOLD, style, 1);
    for (int style : {md_emphasis, md_strong_emphasis}) send(SCI_STYLESETITALIC, style, 1);
    for (int style : {ink_storage, ink_constant, ink_builtin, ink_base, ink_command, ink_package, ink_emphasis})
        send(SCI_STYLESETITALIC, style, 1);
}

void Editor::colors(Language language, bool paper, bool slant) {
    send(SCI_STYLECLEARALL);
    const theme::Page &page = page_for(paper);
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, rgb(page.back));
    send(SCI_STYLESETFORE, STYLE_LINENUMBER, rgb(page.numbers));
    send(SCI_STYLESETFORE, STYLE_INDENTGUIDE, rgb(page.guides));
    send(SCI_STYLESETFORE, STYLE_FOLDDISPLAYTEXT, rgb(page.numbers));
    for (const int style : {old_style, old_part_style}) {
        send(SCI_STYLESETBACK, style, rgb(theme::mixed(page.back, theme::now.red, (page.light() ? 0.16 : 0.2) + (style == old_part_style ? 0.2 : 0))));
        send(SCI_STYLESETFORE, style, rgb(theme::mixed(page.text, page.back, 0.15)));
    }
    send(SCI_STYLESETBACK, ghost_style, rgb(page.back));
    send(SCI_STYLESETFORE, ghost_style, rgb(theme::mixed(page.text, page.back, 0.5)));
    // Call tips keep the text font and size. A smaller size is one more font
    // for the first frame to load, about 8 ms of every launch.
    send(SCI_CALLTIPSETBACK, rgb(theme::now.chrome));
    send(SCI_CALLTIPSETFORE, rgb(theme::now.ink));
    send(SCI_SETMARGINWIDTHN, symbol_margin, language == Language::Python ? 12 : 0);
    auto color = [&](unsigned shade, std::initializer_list<int> styles) {
        for (int style : styles) send(SCI_STYLESETFORE, style, rgb(shade));
    };
    if (language == Language::Plain) return;
    if (language == Language::Markdown) return markdown_colors(slant);
    if (language == Language::Csv) {
        for (int i = 0; i < 10; ++i) color(theme::now.columns[i], {csv_first + i});
        color(theme::now.gutter, {ink_separator, ink_comment});
        return;
    }
    const theme::Palette &t = theme::now;
    const auto css_colors = [&](int first) {
        for (const int style : {SCE_CSS_TAG}) color(t.red, {first + style});
        for (const int style : {SCE_CSS_CLASS, SCE_CSS_ID, SCE_CSS_ATTRIBUTE, SCE_CSS_VARIABLE}) color(t.name, {first + style});
        for (const int style : {SCE_CSS_PSEUDOCLASS, SCE_CSS_UNKNOWN_PSEUDOCLASS, SCE_CSS_PSEUDOELEMENT, SCE_CSS_EXTENDED_PSEUDOCLASS, SCE_CSS_EXTENDED_PSEUDOELEMENT})
            color(t.call, {first + style});
        for (const int style : {SCE_CSS_IDENTIFIER, SCE_CSS_IDENTIFIER2, SCE_CSS_IDENTIFIER3, SCE_CSS_UNKNOWN_IDENTIFIER, SCE_CSS_EXTENDED_IDENTIFIER})
            color(t.definition, {first + style});
        for (const int style : {SCE_CSS_DIRECTIVE, SCE_CSS_GROUP_RULE, SCE_CSS_IMPORTANT}) color(t.keyword, {first + style});
        for (const int style : {SCE_CSS_DOUBLESTRING, SCE_CSS_SINGLESTRING}) color(t.string, {first + style});
        color(t.constant, {first + SCE_CSS_VALUE});
        color(t.comment, {first + SCE_CSS_COMMENT});
        color(t.operation, {first + SCE_CSS_OPERATOR});
    };
    if (language == Language::Html) {
        color(t.red, {SCE_H_TAG, SCE_H_TAGUNKNOWN, SCE_H_TAGEND});
        color(t.keyword, {SCE_H_ATTRIBUTE, SCE_H_ATTRIBUTEUNKNOWN, SCE_HJ_KEYWORD, SCE_HPHP_WORD, SCE_H_SGML_COMMAND});
        color(t.string, {SCE_H_DOUBLESTRING, SCE_H_SINGLESTRING, SCE_H_VALUE, SCE_H_CDATA, SCE_H_SGML_DOUBLESTRING, SCE_H_SGML_SIMPLESTRING, SCE_HJ_DOUBLESTRING,
                         SCE_HJ_SINGLESTRING, SCE_HJ_STRINGEOL, SCE_HJ_REGEX, SCE_HJ_TEMPLATELITERAL, SCE_HPHP_HSTRING, SCE_HPHP_SIMPLESTRING});
        color(t.number, {SCE_H_NUMBER, SCE_HJ_NUMBER, SCE_HPHP_NUMBER});
        color(t.constant, {SCE_H_ENTITY});
        color(t.name, {SCE_HPHP_VARIABLE, SCE_HPHP_HSTRING_VARIABLE, SCE_HPHP_COMPLEX_VARIABLE});
        color(t.operation, {SCE_H_OTHER, SCE_HJ_SYMBOLS, SCE_HPHP_OPERATOR});
        color(t.comment, {SCE_H_COMMENT, SCE_H_SGML_DEFAULT, SCE_H_SGML_COMMENT, SCE_H_XMLSTART, SCE_H_XMLEND, SCE_H_QUESTION, SCE_HJ_COMMENT,
                          SCE_HJ_COMMENTLINE, SCE_HJ_COMMENTDOC, SCE_HPHP_COMMENT, SCE_HPHP_COMMENTLINE});
        css_colors(css_in_page);
        color(t.number, {css_in_page + 24});
        color(t.bracket, {css_in_page + 25});
        color(t.comment, {css_in_page + 26});
        return;
    }
    if (language == Language::Rst) {
        color(t.definition, {md_heading});
        color(t.comment, {md_heading_mark, md_mark, md_code_mark, md_comment, md_rule, md_url, md_code_comment, md_strike, md_quote_mark});
        color(t.keyword, {md_tag, md_code_word});         // Directives.
        color(t.call, {md_entity, md_link, md_code_call, md_plain_link});  // Roles and links.
        color(t.string, {md_code, md_code_string});
        color(t.name, {md_language, md_key, md_break});   // Arguments, fields and substitutions.
        color(t.operation, {md_bullet, md_code_operator});
        color(t.number, {md_code_number});
        color(t.constant, {md_escape});
        for (int style : {md_url, md_plain_link}) send(SCI_STYLESETUNDERLINE, style, 1);
        if (slant) italics(language);
        return;
    }
    // The classes highlight.cpp adds, as Mariana shows them.
    color(t.keyword, {ink_storage, ink_control, ink_escape, ink_reference});
    color(t.operation, {ink_word_operator, ink_operator});
    color(t.constant, {ink_constant});
    color(t.call, {ink_call, ink_builtin, ink_command, ink_package});
    color(t.name, {ink_parameter, ink_name});
    color(t.number, {ink_number});
    color(t.mark, {ink_mark});
    color(t.definition, {ink_base, ink_key});
    color(t.bracket, {ink_bracket});
    color(t.comment, {ink_separator, ink_docstring, ink_docstring_single, ink_comment});
    color(t.string, {ink_string});
    if (slant) italics(language);
    switch (language) {
    case Language::Python:
        color(t.keyword, {SCE_P_WORD});
        color(t.definition, {SCE_P_DEFNAME});
        color(t.name, {SCE_P_CLASSNAME});
        color(t.number, {SCE_P_NUMBER});
        color(t.string, {SCE_P_STRING, SCE_P_CHARACTER, SCE_P_TRIPLE, SCE_P_TRIPLEDOUBLE, SCE_P_STRINGEOL,
                         SCE_P_FSTRING, SCE_P_FCHARACTER, SCE_P_FTRIPLE, SCE_P_FTRIPLEDOUBLE});
        color(t.comment, {SCE_P_COMMENTLINE, SCE_P_COMMENTBLOCK});
        color(t.operation, {SCE_P_OPERATOR});
        break;
    case Language::LaTeX:
        color(t.comment, {SCE_L_COMMENT, SCE_L_COMMENT2});
        color(t.string, {SCE_L_VERBATIM});
        color(t.red, {SCE_L_ERROR});
        break;
    case Language::BibTeX:
        color(t.keyword, {SCE_BIBTEX_ENTRY, SCE_BIBTEX_UNKNOWN_ENTRY});
        color(t.string, {SCE_BIBTEX_VALUE});
        color(t.name, {SCE_BIBTEX_KEY});
        color(t.definition, {SCE_BIBTEX_PARAMETER});
        color(t.comment, {SCE_BIBTEX_COMMENT});
        break;
    case Language::JavaScript:
    case Language::TypeScript:
        color(t.keyword, {SCE_C_WORD, SCE_C_WORD2, SCE_C_ESCAPESEQUENCE});
        color(t.constant, {SCE_C_GLOBALCLASS});
        color(t.number, {SCE_C_NUMBER});
        color(t.string, {SCE_C_STRING, SCE_C_CHARACTER, SCE_C_STRINGEOL, SCE_C_STRINGRAW, SCE_C_REGEX});
        color(t.comment, {SCE_C_COMMENT, SCE_C_COMMENTLINE, SCE_C_COMMENTDOC, SCE_C_COMMENTLINEDOC, SCE_C_COMMENTDOCKEYWORD, SCE_C_COMMENTDOCKEYWORDERROR});
        color(t.operation, {SCE_C_OPERATOR});
        break;
    case Language::Json:
        color(t.definition, {SCE_JSON_PROPERTYNAME});
        color(t.string, {SCE_JSON_STRING, SCE_JSON_STRINGEOL, SCE_JSON_URI, SCE_JSON_COMPACTIRI, SCE_JSON_LDKEYWORD});
        color(t.keyword, {SCE_JSON_ESCAPESEQUENCE});
        color(t.number, {SCE_JSON_NUMBER});
        color(t.constant, {SCE_JSON_KEYWORD});
        color(t.comment, {SCE_JSON_LINECOMMENT, SCE_JSON_BLOCKCOMMENT});
        color(t.red, {SCE_JSON_ERROR});
        break;
    case Language::Css:
        css_colors(0);
        break;
    default:
        break;
    }
}

void Editor::setup_document(Language language, bool lexer, int eol, int tab, bool spaces) {
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    send(SCI_SETUNDOCOLLECTION, 1);
    send(SCI_SETEOLMODE, eol);
    send(SCI_SETTABWIDTH, tab);
    send(SCI_SETINDENT, 0);
    send(SCI_SETUSETABS, !spaces);
    send(SCI_SETTABINDENTS, 1);
    send(SCI_SETBACKSPACEUNINDENTS, 1);
    if (!lexer) return;
    // Every lexer that folds asks for these.
    const auto folds = [&] {
        for (const auto &[key, value] : {std::pair{"fold", "1"}, {"fold.quotes.python", "1"}, {"fold.compact", "0"}})
            send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(key), std::string(value));
    };
    auto attach = [&](const Lexilla::LexerModule &module) {
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(highlighter(module.Create(), language)));
    };
    const auto options = [&](std::initializer_list<const char *> on) {
        for (const char *name : on) send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(name), std::string("1"));
    };
    // Without "get", "set" and "as", which are names as often as not.
    constexpr const char *script_words = "await break case catch continue debugger default delete do else export finally for from if import in instanceof "
                                         "new of return switch throw try typeof void while with yield";
    switch (language) {
    case Language::Python:
        attach(lmPython);
        send(SCI_SETKEYWORDS, 0,
             "False None True and as assert async await break case class continue def del "
             "elif else except finally for from global if import in is lambda match nonlocal "
             "not or pass raise return try while with yield");
        break;
    case Language::LaTeX: attach(lmLatex); break;
    case Language::BibTeX: attach(lmBibTeX); break;
    case Language::Ini:
    case Language::Markdown:  // These and those below only borrow its shell.
    case Language::Rst:
    case Language::Yaml:
    case Language::Csv: attach(lmProps); break;
    case Language::Json:
        attach(lmJSON);
        send(SCI_SETKEYWORDS, 0, "true false null");
        options({"lexer.json.allow.comments", "lexer.json.escape.sequence"});
        break;
    case Language::Css: attach(lmCss); break;
    case Language::JavaScript:
    case Language::TypeScript: {
        attach(lmCPP);
        std::string control = script_words, storage = "async class const extends function let static var";
        if (language == Language::TypeScript) {
            control += " as asserts infer is keyof satisfies";
            storage += " abstract any bigint boolean declare enum implements interface never number object override private protected public readonly string symbol type unknown";
        }
        send(SCI_SETKEYWORDS, 0, control);
        send(SCI_SETKEYWORDS, 1, storage);
        send(SCI_SETKEYWORDS, 3, "Infinity NaN arguments false globalThis null super this true undefined");
        send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("lexer.cpp.backquoted.strings"), std::string("2"));
        options({"lexer.cpp.escape.sequence", "fold.comment", "fold.at.else"});
        break;
    }
    case Language::Html:
        attach(lmHTML);
        send(SCI_SETKEYWORDS, 1, std::string(script_words) + " async class const extends function let static var Infinity NaN false null super this true undefined");
        options({"fold.html", "fold.hypertext.comment"});
        break;
    default:
        if (send(SCI_GETLEXER)) {  // A syntax change back to plain text.
            send(SCI_SETILEXER, 0, 0);
            send(SCI_CLEARDOCUMENTSTYLE);
        }
        break;
    }
    if (language != Language::Plain && language != Language::Csv) folds();
}

void Editor::set_dialect(const csv::Dialect &d) {
    auto set = [&](const char *key, const std::string &value) {
        send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(key), value);
    };
    set("separator", d.separator);
    set("comment", d.comment);
    set("quoted", d.quoted ? "1" : "0");
    set("multiline", d.multiline ? "1" : "0");
    // A tab between fields is a character of the table, whatever indents code.
    if (d.separator == "\t") {
        send(SCI_SETUSETABS, 1);
        send(SCI_SETTABINDENTS, 0);
    }
}

std::string Editor::text() const { return text_head(send(SCI_GETLENGTH)); }

std::string Editor::text_head(sptr_t limit) const {
    // Copies each side of the gap separately, so the gap does not move.
    const sptr_t length = std::min(send(SCI_GETLENGTH), std::max<sptr_t>(limit, 0));
    const sptr_t before = std::min(send(SCI_GETGAPPOSITION), length);
    std::string out(length, '\0');
    if (before > 0)
        std::memcpy(out.data(), reinterpret_cast<const char *>(send(SCI_GETRANGEPOINTER, 0, before)), before);
    if (length > before)
        std::memcpy(out.data() + before,
                    reinterpret_cast<const char *>(send(SCI_GETRANGEPOINTER, before, length - before)),
                    length - before);
    return out;
}

std::string Editor::range(sptr_t from, sptr_t to) const {
    if (to <= from) return {};
    return std::string(reinterpret_cast<const char *>(send(SCI_GETRANGEPOINTER, from, to - from)), static_cast<size_t>(to - from));
}

std::string Editor::selected() const {
    return range(send(SCI_GETSELECTIONSTART), send(SCI_GETSELECTIONEND));
}

int Editor::indent_width() const {
    const int width = static_cast<int>(send(SCI_GETINDENT));
    return width ? width : static_cast<int>(send(SCI_GETTABWIDTH));
}

std::vector<Editor::LineSpan> Editor::selected_lines() const {
    std::vector<LineSpan> spans;
    const sptr_t count = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t a = send(SCI_GETSELECTIONNANCHOR, i), c = send(SCI_GETSELECTIONNCARET, i);
        const sptr_t s = std::min(a, c), e = std::max(a, c);
        sptr_t first = line_of(s), last = line_of(e);
        if (last > first && e == send(SCI_POSITIONFROMLINE, last)) --last;
        spans.push_back({first, last});
    }
    std::sort(spans.begin(), spans.end(), [](auto &x, auto &y) { return x.first < y.first; });
    std::vector<LineSpan> merged;
    for (const auto &span : spans) {
        if (!merged.empty() && span.first <= merged.back().last + 1)
            merged.back().last = std::max(merged.back().last, span.last);
        else
            merged.push_back(span);
    }
    return merged;
}

bool Editor::whole_word(sptr_t from, sptr_t to) const {
    return to > from && send(SCI_ISRANGEWORD, from, to) && send(SCI_WORDENDPOSITION, from, 1) == to;
}

void Editor::check_words() {
    if (!word_spans.empty() && (send(SCI_GETSELECTIONS) != static_cast<sptr_t>(word_spans.size()) || spans() != word_spans)) word_spans.clear();
}

Editor::Spans Editor::spans() const {
    Spans all;
    for (sptr_t i = 0, n = send(SCI_GETSELECTIONS); i < n; ++i) all.emplace_back(send(SCI_GETSELECTIONNSTART, i), send(SCI_GETSELECTIONNEND, i));
    return all;
}

// What Ctrl+D and Alt+F3 take at a caret, as in Sublime Text: its word, or else
// the signs and blanks on both sides, with the end of the line if that is next.
Editor::Span Editor::around(sptr_t at) const {
    const auto reach = [&](unsigned way, bool words) { return send(way, static_cast<uptr_t>(at), words); };
    if (const Span word{reach(SCI_WORDSTARTPOSITION, true), reach(SCI_WORDENDPOSITION, true)}; word.first < word.second) return word;
    const sptr_t line = line_of(at), end = send(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line));
    const sptr_t from = at > send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)) ? reach(SCI_WORDSTARTPOSITION, false) : at;
    if (at < end) return {from, reach(SCI_WORDENDPOSITION, false)};
    return {from, from < at && line + 1 < send(SCI_GETLINECOUNT) ? send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line + 1)) : at};
}

bool Editor::parted(sptr_t at) const {
    return (send(SCI_WORDSTARTPOSITION, static_cast<uptr_t>(at), 1) < at) != (send(SCI_WORDENDPOSITION, static_cast<uptr_t>(at), 1) > at);
}

// The next place of a text that begins at pos or later and ends by end, or an
// empty one. As a whole it has a word on one side only of each of its ends.
Editor::Span Editor::next_match(const std::string &text, bool whole, bool match_case, sptr_t pos, sptr_t end) const {
    send(SCI_SETSEARCHFLAGS, match_case ? SCFIND_MATCHCASE : 0);
    while (pos < end) {
        send(SCI_SETTARGETRANGE, static_cast<uptr_t>(pos), end);
        if (send(SCI_SEARCHINTARGET, text.size(), text.c_str()) < 0) break;
        const Span found{send(SCI_GETTARGETSTART), send(SCI_GETTARGETEND)};
        if (found.first < found.second && (!whole || (parted(found.first) && parted(found.second)))) return found;
        pos = send(SCI_POSITIONAFTER, static_cast<uptr_t>(found.first));
    }
    return {end, end};
}

// As in Sublime Text: carets take their words first. Then the next place of the
// text of the newest selection comes, going round at the end. After a caret only
// whole words count, for as long as nothing else changes the selections.
void Editor::select_next(bool skip, bool match_case) {
    Spans all = spans();
    if (word_spans.empty() || all != word_spans) {
        word_mode = false;
        send(SCI_SETMAINSELECTION, static_cast<uptr_t>(std::max_element(all.begin(), all.end()) - all.begin()));
    }
    if (std::any_of(all.begin(), all.end(), [](const Span &s) { return s.first == s.second; })) {
        const bool last = std::max_element(all.begin(), all.end())->first == std::max_element(all.begin(), all.end())->second;
        std::vector<std::pair<Span, bool>> grown;  // And whether the caret is at the start.
        for (size_t i = 0; i < all.size(); ++i)
            grown.push_back(all[i].first == all[i].second ? std::pair(around(all[i].first), false)
                                : std::pair(all[i], send(SCI_GETSELECTIONNCARET, i) == all[i].first));
        std::sort(grown.begin(), grown.end());
        grown.erase(std::unique(grown.begin(), grown.end(), [](const auto &a, const auto &b) { return a.first == b.first; }), grown.end());
        const bool more = std::any_of(grown.begin(), grown.end(), [&](const auto &g) { return std::find(all.begin(), all.end(), g.first) == all.end(); });
        if (more) {
            for (size_t i = 0; i < grown.size(); ++i) {
                const auto &[span, back] = grown[i];
                send(i ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(back ? span.first : span.second), back ? span.second : span.first);
            }
            word_mode = last;
            all = spans();
        }
        if (more && !skip) {
            send(SCI_SCROLLCARET);
            word_spans = all;
            return;
        }
    }
    const sptr_t main = send(SCI_GETMAINSELECTION);
    const auto [from, to] = all[static_cast<size_t>(main)];
    const std::string text = range(from, to);
    if (text.empty()) return;
    const bool backwards = send(SCI_GETSELECTIONNCARET, static_cast<uptr_t>(main)) == from;
    std::sort(all.begin(), all.end());
    // The first place that shares nothing with a selection.
    const auto free = [&](sptr_t pos, sptr_t end) -> Span {
        for (;;) {
            const Span found = next_match(text, word_mode, match_case, pos, end);
            if (found.first == found.second) return found;
            const auto after = std::lower_bound(all.begin(), all.end(), Span{found.second, 0});
            if (after == all.begin() || std::prev(after)->second <= found.first) return found;
            pos = std::max(std::prev(after)->second, send(SCI_POSITIONAFTER, static_cast<uptr_t>(found.first)));
        }
    };
    Span next = free(to, send(SCI_GETLENGTH));
    if (next.first == next.second) next = free(0, from);
    const bool found = next.first < next.second;
    if (skip && all.size() > 1) send(SCI_DROPSELECTIONN, static_cast<uptr_t>(main));
    if (found) send(skip && all.size() == 1 ? SCI_SETSELECTION : SCI_ADDSELECTION, static_cast<uptr_t>(backwards ? next.first : next.second), backwards ? next.second : next.first);
    send(SCI_SCROLLCARET);
    word_spans = spans();
}

// What Select All Occurrences selects, which follows Sublime Text: the text of
// the last selection wherever it is, also inside of words, or what is at the
// last caret, where it is a whole one. The other selections do not count.
void Editor::each_match(bool match_case, const std::function<void(sptr_t, sptr_t)> &found) const {
    const Spans all = spans();
    Span last = *std::max_element(all.begin(), all.end());
    const bool caret = last.first == last.second;
    if (caret) last = around(last.first);
    const std::string text = range(last.first, last.second);
    if (text.empty()) return;
    for (sptr_t pos = 0, end = send(SCI_GETLENGTH);;) {
        const auto [start, stop] = next_match(text, caret, match_case, pos, end);
        if (start == stop) return;
        found(start, stop);
        pos = stop;
    }
}

void Editor::select_all_matches(bool match_case) {
    const sptr_t main = send(SCI_GETMAINSELECTION), from = send(SCI_GETSELECTIONNSTART, main), to = send(SCI_GETSELECTIONNEND, main);
    const bool backwards = send(SCI_GETSELECTIONNCARET, main) < send(SCI_GETSELECTIONNANCHOR, main);
    const Spans before = spans();
    const Span last = *std::max_element(before.begin(), before.end());
    word_mode = last.first == last.second;
    // Added in order, and the text stays where it is: Scintilla would scroll to
    // each and look through all others for it.
    sptr_t count = 0, chosen = -1;
    each_match(match_case, [&](sptr_t start, sptr_t end) {
        if (chosen < 0 && end >= from && start <= to) chosen = count;
        send(count++ ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(backwards ? start : end), backwards ? end : start);
    });
    if (count) send(SCI_SETMAINSELECTION, static_cast<uptr_t>(chosen < 0 ? count - 1 : chosen));
    word_spans.clear();
}

size_t Editor::matches_of_selection(bool match_case) const {
    size_t count = 0;
    each_match(match_case, [&](sptr_t, sptr_t) { ++count; });
    return count;
}

// As in Sublime Text the selections and carets go to the second copy. A copy is
// put in at the caret itself, so that Undo leaves it where it was.
void Editor::duplicate() {
    if (send(SCI_GETREADONLY)) return;
    struct Place {
        sptr_t anchor, caret;
        bool main;
    };
    std::vector<Place> places;
    for (sptr_t i = 0, n = send(SCI_GETSELECTIONS), main = send(SCI_GETMAINSELECTION); i < n; ++i)
        places.push_back({send(SCI_GETSELECTIONNANCHOR, i), send(SCI_GETSELECTIONNCARET, i), i == main});
    std::sort(places.begin(), places.end(), [](const Place &a, const Place &b) {
        return std::pair(std::min(a.anchor, a.caret), std::max(a.anchor, a.caret)) < std::pair(std::min(b.anchor, b.caret), std::max(b.anchor, b.caret));
    });
    const auto mode = send(SCI_GETEOLMODE);
    const char *eol = mode == SC_EOL_CRLF ? "\r\n" : mode == SC_EOL_CR ? "\r" : "\n";
    send(SCI_BEGINUNDOACTION);
    sptr_t moved = 0;
    for (Place &p : places) {
        const sptr_t start = std::min(p.anchor, p.caret) + moved, end = std::max(p.anchor, p.caret) + moved, line = line_of(start);
        const std::string copy = start < end ? range(start, end)
            : range(start, send(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line))) + eol + range(send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)), start);
        send(SCI_SETTARGETRANGE, static_cast<uptr_t>(end), end);
        send(SCI_REPLACETARGET, copy.size(), copy);
        moved += static_cast<sptr_t>(copy.size());
        p.anchor += moved;
        p.caret += moved;
    }
    send(SCI_ENDUNDOACTION);
    for (size_t i = 0; i < places.size(); ++i)
        send(i ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(places[i].caret), places[i].anchor);
    send(SCI_SETMAINSELECTION, static_cast<uptr_t>(std::find_if(places.begin(), places.end(), [](const Place &p) { return p.main; }) - places.begin()));
    send(SCI_SCROLLCARET);
    send(SCI_CHOOSECARETX);
}

size_t Editor::lines_selected() {
    size_t count = 0;
    for (const auto &span : selected_lines()) count += static_cast<size_t>(span.last - span.first + 1);
    return count;
}

void Editor::select(sptr_t caret, sptr_t anchor) const {
    const sptr_t end = send(SCI_GETLENGTH);
    // To the start of the character, in case the bytes there are others now.
    const auto within = [&](sptr_t p) { return p <= 0 ? 0 : p >= end ? end : send(SCI_POSITIONBEFORE, send(SCI_POSITIONAFTER, p)); };
    send(SCI_SETSELECTION, within(caret), within(anchor));
}

bool Editor::single_selection() {
    if (send(SCI_GETSELECTIONS) < 2) return false;
    const sptr_t main = send(SCI_GETMAINSELECTION);
    send(SCI_SETSELECTION, send(SCI_GETSELECTIONNCARET, main), send(SCI_GETSELECTIONNANCHOR, main));
    return true;
}

void Editor::toggle_comment(Language language) {
    if (language == Language::Html) {  // Its scripts and style sheets have their own.
        const sptr_t at = send(SCI_GETLINEINDENTPOSITION, line_of(send(SCI_GETSELECTIONSTART)));
        const auto style = send(SCI_GETSTYLEINDEXAT, at);
        if (style >= SCE_HJ_START && style <= SCE_HJ_TEMPLATELITERAL) language = Language::JavaScript;
        else if (style >= css_in_page) language = Language::Css;
    }
    const auto [prefix, suffix] = comment_signs(language);
    if (!prefix) return;
    const sptr_t length = std::strlen(prefix), tail = std::strlen(suffix);
    std::vector<sptr_t> lines, filled;
    for (const auto &span : selected_lines())
        for (sptr_t l = span.first; l <= span.last; ++l) lines.push_back(l);
    for (sptr_t l : lines)
        if (send(SCI_GETLINEINDENTPOSITION, l) < send(SCI_GETLINEENDPOSITION, l)) filled.push_back(l);
    const auto text_end = [&](sptr_t l) {  // Without the blanks at the end.
        sptr_t p = send(SCI_GETLINEENDPOSITION, l);
        while (p > send(SCI_POSITIONFROMLINE, l) && (send(SCI_GETCHARAT, p - 1) == ' ' || send(SCI_GETCHARAT, p - 1) == '\t')) --p;
        return p;
    };
    auto commented = [&](sptr_t l) {
        const sptr_t p = send(SCI_GETLINEINDENTPOSITION, l);
        for (sptr_t i = 0; i < length; ++i)
            if (send(SCI_GETCHARAT, p + i) != prefix[i]) return false;
        const sptr_t end = text_end(l) - tail;
        for (sptr_t i = 0; i < tail; ++i)
            if (end < p + length || send(SCI_GETCHARAT, end + i) != suffix[i]) return false;
        return true;
    };
    const bool remove = !filled.empty() && std::all_of(filled.begin(), filled.end(), commented);
    send(SCI_BEGINUNDOACTION);
    if (remove) {
        for (sptr_t l : filled) {
            const sptr_t p = send(SCI_GETLINEINDENTPOSITION, l);
            if (tail) {
                const sptr_t end = text_end(l) - tail, gap = end > p + length + 1 && send(SCI_GETCHARAT, end - 1) == ' ';
                send(SCI_DELETERANGE, end - gap, tail + gap);
            }
            const sptr_t n = length + (send(SCI_GETCHARAT, p + length) == ' ' ? 1 : 0);
            send(SCI_DELETERANGE, p, n);
        }
    } else {
        if (filled.empty() && !lines.empty()) filled.push_back(lines.front());
        sptr_t column = -1;
        for (sptr_t l : filled) {
            const sptr_t c = send(SCI_GETLINEINDENTATION, l);
            column = column < 0 ? c : std::min(column, c);
        }
        const std::string insert = std::string(prefix) + " ";
        for (sptr_t l : filled) {
            if (tail) send(SCI_INSERTTEXT, text_end(l), (std::string(" ") + suffix).c_str());
            send(SCI_INSERTTEXT, send(SCI_FINDCOLUMN, l, column), insert.c_str());
        }
    }
    send(SCI_ENDUNDOACTION);
}

void Editor::delete_lines() {
    auto spans = selected_lines();
    send(SCI_BEGINUNDOACTION);
    for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
        const sptr_t lines = send(SCI_GETLINECOUNT);
        sptr_t start = send(SCI_POSITIONFROMLINE, it->first);
        sptr_t end = it->last + 1 < lines ? send(SCI_POSITIONFROMLINE, it->last + 1) : send(SCI_GETLENGTH);
        if (it->last + 1 >= lines && it->first > 0) start = send(SCI_GETLINEENDPOSITION, it->first - 1);
        send(SCI_DELETERANGE, start, end - start);
    }
    send(SCI_ENDUNDOACTION);
}

void Editor::select_lines() {
    const sptr_t count = send(SCI_GETSELECTIONS), lines = send(SCI_GETLINECOUNT);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t a = send(SCI_GETSELECTIONNANCHOR, i), c = send(SCI_GETSELECTIONNCARET, i);
        const sptr_t first = line_of(std::min(a, c)), last = line_of(std::max(a, c));
        send(SCI_SETSELECTIONNANCHOR, i, send(SCI_POSITIONFROMLINE, first));
        send(SCI_SETSELECTIONNCARET, i,
             last + 1 < lines ? send(SCI_POSITIONFROMLINE, last + 1) : send(SCI_GETLENGTH));
    }
    send(SCI_SCROLLCARET);
}

void Editor::join_lines() {
    const sptr_t main = send(SCI_GETMAINSELECTION);
    const sptr_t a = send(SCI_GETSELECTIONNANCHOR, main), c = send(SCI_GETSELECTIONNCARET, main);
    sptr_t first = line_of(std::min(a, c)), last = line_of(std::max(a, c));
    if (last == first) last = first + 1;
    if (last >= send(SCI_GETLINECOUNT)) return;
    send(SCI_BEGINUNDOACTION);
    for (sptr_t l = last - 1; l >= first; --l) {
        const sptr_t end = send(SCI_GETLINEENDPOSITION, l);
        const sptr_t next = send(SCI_GETLINEINDENTPOSITION, l + 1);
        const bool empty = end == send(SCI_POSITIONFROMLINE, l)
            || next == send(SCI_GETLINEENDPOSITION, l + 1);
        send(SCI_SETTARGETRANGE, end, next);
        send(SCI_REPLACETARGET, empty ? 0 : 1, " ");
    }
    send(SCI_ENDUNDOACTION);
}

void Editor::indent(bool more) {
    const int width = indent_width();
    send(SCI_BEGINUNDOACTION);
    for (const auto &span : selected_lines()) {
        for (sptr_t l = span.first; l <= span.last; ++l) {
            const sptr_t current = send(SCI_GETLINEINDENTATION, l);
            const sptr_t target = more ? (current / width + 1) * width
                                       : std::max<sptr_t>(0, (current + width - 1) / width - 1) * width;
            if (more && send(SCI_GETLINEINDENTPOSITION, l) == send(SCI_GETLINEENDPOSITION, l)
                && span.first != span.last)
                continue;  // Leave blank lines blank inside a block.
            send(SCI_SETLINEINDENTATION, l, target);
        }
    }
    send(SCI_ENDUNDOACTION);
}

void Editor::split_into_lines() {
    std::vector<std::pair<sptr_t, sptr_t>> ranges;  // anchor, caret
    const sptr_t count = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t a = send(SCI_GETSELECTIONNANCHOR, i), c = send(SCI_GETSELECTIONNCARET, i);
        const sptr_t s = std::min(a, c), e = std::max(a, c);
        const sptr_t first = line_of(s), last = line_of(e);
        if (first == last) {
            ranges.emplace_back(a, c);
            continue;
        }
        for (sptr_t l = first; l <= last; ++l) {
            const sptr_t from = l == first ? s : send(SCI_POSITIONFROMLINE, l);
            const sptr_t to = l == last ? e : send(SCI_GETLINEENDPOSITION, l);
            if (l == last && to == send(SCI_POSITIONFROMLINE, l)) continue;
            ranges.emplace_back(from, to);
        }
    }
    if (ranges.empty()) return;
    send(SCI_SETSELECTION, ranges[0].second, ranges[0].first);
    for (size_t i = 1; i < ranges.size(); ++i) send(SCI_ADDSELECTION, ranges[i].second, ranges[i].first);
}

void Editor::add_caret(int direction) {
    const sptr_t count = send(SCI_GETSELECTIONS);
    sptr_t pick = 0;
    for (sptr_t i = 1; i < count; ++i) {
        const sptr_t a = send(SCI_GETSELECTIONNCARET, i), b = send(SCI_GETSELECTIONNCARET, pick);
        if (direction < 0 ? a < b : a > b) pick = i;
    }
    const sptr_t caret = send(SCI_GETSELECTIONNCARET, pick);
    const sptr_t target = line_of(caret) + direction;
    if (target < 0 || target >= send(SCI_GETLINECOUNT)) return;
    const sptr_t pos = send(SCI_FINDCOLUMN, target, send(SCI_GETCOLUMN, caret));
    send(SCI_ADDSELECTION, pos, pos);
    send(SCI_SCROLLCARET);
}

int Editor::wanted_indentation(sptr_t line, Language language) const {
    if (line == 0) return 0;
    const sptr_t previous = line - 1, width = indent_width();
    sptr_t indentation = send(SCI_GETLINEINDENTATION, previous);
    const sptr_t start = send(SCI_GETLINEINDENTPOSITION, previous);
    const sptr_t end = send(SCI_GETLINEENDPOSITION, previous);
    if (language == Language::Python && end > start) {
        std::string code(reinterpret_cast<const char *>(send(SCI_GETRANGEPOINTER, start, end - start)),
                         end - start);
        code = code_part(code);
        while (!code.empty() && (code.back() == ' ' || code.back() == '\t')) code.pop_back();
        auto starts = [&](const char *word) {
            const size_t n = std::strlen(word);
            return code.compare(0, n, word) == 0
                && (code.size() == n || code[n] == ' ' || code[n] == '(');
        };
        if (!code.empty() && std::strchr(":([{", code.back())) {
            indentation += width;
        } else if (starts("return") || starts("pass") || starts("raise") || starts("break")
                   || starts("continue")) {
            indentation = std::max<sptr_t>(0, indentation - width);
        }
    } else if ((is_web(language) || language == Language::Yaml) && end > start) {
        sptr_t last = end - 1;
        while (last > start && (send(SCI_GETCHARAT, last) == ' ' || send(SCI_GETCHARAT, last) == '\t')) --last;
        const auto sign = static_cast<char>(send(SCI_GETCHARAT, last));
        if (std::strchr("([{", sign) || (sign == ':' && language == Language::Yaml && send(SCI_GETCHARAT, start) != '#')) indentation += width;
    }
    return static_cast<int>(indentation);
}

void Editor::indent_new_line(size_t selection, Language language) {
    const sptr_t line = line_of(send(SCI_GETSELECTIONNCARET, selection));
    if (line == 0) return;
    const sptr_t previous = line - 1, indentation = wanted_indentation(line, language);
    const sptr_t end = send(SCI_GETLINEENDPOSITION, previous);
    if (end == send(SCI_GETLINEINDENTPOSITION, previous) && end > send(SCI_POSITIONFROMLINE, previous))
        send(SCI_SETLINEINDENTATION, previous, 0);  // Trim an automatic blank indent.
    send(SCI_SETLINEINDENTATION, line, indentation);
    const sptr_t pos = send(SCI_GETLINEINDENTPOSITION, line);
    send(SCI_SETSELECTIONNANCHOR, selection, pos);
    send(SCI_SETSELECTIONNCARET, selection, pos);
}

void Editor::newline(Language language, bool auto_indent, bool expand) {
    std::vector<bool> between;
    if (auto_indent && expand)
        for (sptr_t i = 0, n = send(SCI_GETSELECTIONS); i < n; ++i) {
            const sptr_t at = send(SCI_GETSELECTIONNCARET, i);
            const auto open = static_cast<char>(at > 0 ? send(SCI_GETCHARAT, at - 1) : 0);
            const auto close = static_cast<char>(send(SCI_GETCHARAT, at));
            between.push_back(at == send(SCI_GETSELECTIONNANCHOR, i) &&
                              ((open == '(' && close == ')') || (open == '[' && close == ']') || (open == '{' && close == '}')));
        }
    send(SCI_BEGINUNDOACTION);
    send(SCI_NEWLINE);
    if (auto_indent) {
        const sptr_t count = send(SCI_GETSELECTIONS);
        for (sptr_t i = 0; i < count; ++i) {
            indent_new_line(i, language);
            if (static_cast<sptr_t>(between.size()) != count || !between[static_cast<size_t>(i)]) continue;
            // The closing bracket goes to a line of its own, level with the opening one's.
            const sptr_t caret = send(SCI_GETSELECTIONNCARET, i), line = line_of(caret);
            const sptr_t outer = send(SCI_GETLINEINDENTATION, line - 1);
            const sptr_t eol = send(SCI_GETEOLMODE);
            send(SCI_INSERTTEXT, caret, std::string(eol == SC_EOL_CRLF ? "\r\n" : eol == SC_EOL_CR ? "\r" : "\n"));
            send(SCI_SETLINEINDENTATION, line + 1, outer);
            send(SCI_SETLINEINDENTATION, line, outer + indent_width());
            const sptr_t pos = send(SCI_GETLINEINDENTPOSITION, line);
            send(SCI_SETSELECTIONNANCHOR, i, pos);
            send(SCI_SETSELECTIONNCARET, i, pos);
        }
    }
    send(SCI_ENDUNDOACTION);
    send(SCI_SCROLLCARET);
}

void Editor::open_line(bool above, Language language, bool auto_indent) {
    single_selection();
    const sptr_t line = line_of(send(SCI_GETCURRENTPOS));
    send(SCI_BEGINUNDOACTION);
    if (above) {
        const sptr_t indentation = send(SCI_GETLINEINDENTATION, line);
        const sptr_t start = send(SCI_POSITIONFROMLINE, line);
        send(SCI_GOTOPOS, start);
        send(SCI_NEWLINE);
        send(SCI_SETLINEINDENTATION, line, auto_indent ? indentation : 0);
        send(SCI_GOTOPOS, send(SCI_GETLINEENDPOSITION, line));
    } else {
        send(SCI_GOTOPOS, send(SCI_GETLINEENDPOSITION, line));
        send(SCI_NEWLINE);
        if (auto_indent) indent_new_line(0, language);
    }
    send(SCI_ENDUNDOACTION);
    send(SCI_SCROLLCARET);
}

void Editor::insert(const std::string &text) {
    const sptr_t count = send(SCI_GETSELECTIONS);
    send(SCI_BEGINUNDOACTION);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t s = send(SCI_GETSELECTIONNSTART, i), e = send(SCI_GETSELECTIONNEND, i);
        send(SCI_SETTARGETRANGE, s, e);
        send(SCI_REPLACETARGET, text.size(), text.c_str());
        send(SCI_SETSELECTIONNANCHOR, i, s + static_cast<sptr_t>(text.size()));
        send(SCI_SETSELECTIONNCARET, i, s + static_cast<sptr_t>(text.size()));
    }
    send(SCI_ENDUNDOACTION);
    send(SCI_SCROLLCARET);
}

void Editor::trim_trailing_whitespace() {
    send(SCI_BEGINUNDOACTION);
    for (sptr_t l = send(SCI_GETLINECOUNT) - 1; l >= 0; --l) {
        const sptr_t start = send(SCI_POSITIONFROMLINE, l), end = send(SCI_GETLINEENDPOSITION, l);
        sptr_t p = end;
        while (p > start) {
            const auto c = send(SCI_GETCHARAT, p - 1);
            if (c != ' ' && c != '\t') break;
            --p;
        }
        if (p < end) send(SCI_DELETERANGE, p, end - p);
    }
    send(SCI_ENDUNDOACTION);
}

void Editor::ensure_newline(int eol) {
    const sptr_t length = send(SCI_GETLENGTH);
    if (!length) return;
    const auto last = send(SCI_GETCHARAT, length - 1);
    if (last == '\n' || last == '\r') return;
    const char *end = eol == SC_EOL_CRLF ? "\r\n" : eol == SC_EOL_CR ? "\r" : "\n";
    send(SCI_APPENDTEXT, std::strlen(end), end);
}

void Editor::change_case(bool upper) {
    send(upper ? SCI_UPPERCASE : SCI_LOWERCASE);
}

}  // namespace stc
