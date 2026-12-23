// Reads theme files: sections of name=#rrggbb.
#include "theme.hpp"
#include "app/settings.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace stc::theme {
namespace {
using Colours = std::vector<std::pair<std::pair<const char *, const char *>, unsigned *>>;

void page_colours(Colours &out, const char *section, Page &p) {
    const std::pair<const char *, unsigned *> names[] = {
        {"background", &p.back}, {"text", &p.text}, {"caret", &p.caret}, {"current_line", &p.caret_line}, {"selection", &p.selected},
        {"line_numbers", &p.numbers}, {"guides", &p.guides}, {"found", &p.found}, {"same_word", &p.word}, {"matched_bracket", &p.bracket},
        {"overview_selection", &p.overview_selected}, {"overview_words", &p.overview_words}};
    for (const auto &[key, colour] : names) out.push_back({{section, key}, colour});
}

// Every colour of a theme, by its name in a file.
Colours colours(Palette &p) {
    Colours out;
    auto section = [&](const char *name, std::initializer_list<std::pair<const char *, unsigned *>> keys) {
        for (const auto &[key, colour] : keys) out.push_back({{name, key}, colour});
    };
    section("interface", {{"text", &p.ink}, {"strong_text", &p.white}, {"soft_text", &p.soft}, {"faint_text", &p.faint},
        {"disabled_text", &p.dim}, {"problem_text", &p.problem}, {"link", &p.link}, {"panel", &p.chrome}, {"side_bar", &p.sidebar},
        {"selected_row", &p.row}, {"hover", &p.hover}, {"tab_bar", &p.strip}, {"tab_hover", &p.strip_hover}, {"tab_edge", &p.strip_line},
        {"tab_unfocused", &p.strip_current}, {"accent", &p.accent}, {"accent_pressed", &p.accent_low}, {"accent_bright", &p.accent_bright},
        {"on_accent", &p.on_accent}, {"on_accent_soft", &p.on_accent_soft}, {"button", &p.raised}, {"field", &p.field},
        {"field_focused", &p.field_focus}, {"edge", &p.line}, {"soft_edge", &p.line_soft}, {"scroll_bar", &p.bar},
        {"scroll_bar_hover", &p.bar_hover}, {"shadow", &p.shadow}});
    section("signs", {{"red", &p.red}, {"orange", &p.orange}, {"gold", &p.gold}, {"green", &p.green}, {"teal", &p.teal},
        {"blue", &p.blue}, {"grey", &p.grey}});
    page_colours(out, "page", p.page);
    section("code", {{"keyword", &p.keyword}, {"operator", &p.operation}, {"constant", &p.constant}, {"function", &p.call},
        {"number", &p.number}, {"name", &p.name}, {"definition", &p.definition}, {"string", &p.string}, {"comment", &p.comment},
        {"bracket", &p.bracket}, {"mark", &p.mark}, {"faded", &p.gutter}, {"same_name", &p.same}});
    static constexpr const char *columns[] = {"column_1", "column_2", "column_3", "column_4", "column_5",
                                              "column_6", "column_7", "column_8", "column_9", "column_10"};
    for (int i = 0; i < 10; ++i) out.push_back({{"table", columns[i]}, &p.columns[i]});
    page_colours(out, "markdown", p.paper);
    Markdown &m = p.markdown;
    section("markdown", {{"scroll_bar", &p.paper_bar}, {"scroll_bar_hover", &p.paper_bar_hover}, {"edge", &p.paper_edge},
        {"heading", &m.heading}, {"heading_mark", &m.heading_mark}, {"mark", &m.mark}, {"emphasis", &m.emphasis},
        {"emphasis_back", &m.emphasis_back}, {"strong", &m.strong}, {"strike", &m.strike}, {"code", &m.code}, {"code_back", &m.code_back},
        {"code_mark", &m.code_mark}, {"code_block", &m.block}, {"code_language", &m.language}, {"link", &m.link}, {"url", &m.url},
        {"bare_link", &m.bare_link}, {"quote", &m.quote}, {"quote_mark", &m.quote_mark}, {"list", &m.list}, {"bullet", &m.bullet},
        {"rule", &m.rule}, {"rule_back", &m.rule_back}, {"break_back", &m.break_back}, {"escape", &m.escape}, {"escape_back", &m.escape_back},
        {"tag", &m.tag}, {"entity", &m.entity}, {"comment", &m.comment}, {"front_key", &m.key}, {"front_value", &m.value},
        {"front_comment", &m.note}, {"code_keyword", &m.code_word}, {"code_string", &m.code_string}, {"code_comment", &m.code_comment},
        {"code_number", &m.code_number}, {"code_function", &m.code_call}, {"code_operator", &m.code_operator}});
    return out;
}

// #rrggbb or #rgb.
std::optional<unsigned> colour(const std::string &text) {
    if (text.size() != 7 && text.size() != 4) return {};
    if (text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return {};
    unsigned out = 0;
    for (size_t i = 1; i < text.size(); ++i) {
        const unsigned digit = static_cast<unsigned>(std::stoul(text.substr(i, 1), nullptr, 16));
        out = text.size() == 4 ? out << 8 | digit * 17 : out << 4 | digit;
    }
    return out;
}

void take(const std::string &text, Palette &into, std::vector<IniProblem> &problems) {
    std::map<std::pair<std::string, std::string>, unsigned *> known;
    std::set<std::string> sections;
    for (const auto &[name, at] : colours(into)) {
        known[{name.first, name.second}] = at;
        sections.insert(name.first);
    }
    const std::vector<IniLine> lines = ini_lines(text);
    for (size_t i = 0; i < lines.size(); ++i) {
        const IniLine &l = lines[i];
        if (l.comment || l.blank) continue;
        const auto it = known.find({l.section, l.key});
        if (l.head) {
            if (!sections.count(l.section)) problems.push_back({i, "There is no section [" + l.section + "] in a theme"});
        } else if (l.key.empty()) {
            problems.push_back({i, "This is not a colour: write name=#rrggbb"});
        } else if (it == known.end()) {
            if (l.section.empty()) problems.push_back({i, l.key + " is above the first [section]"});
            else if (sections.count(l.section)) problems.push_back({i, "[" + l.section + "] has no colour " + l.key});
        } else if (const auto c = colour(l.value)) {
            *it->second = *c;
        } else {
            problems.push_back({i, l.key + " must be a colour such as #6699cc, not " + (l.value.empty() ? "empty" : "\u201c" + l.value + "\u201d")});
        }
    }
}

const Palette &base(bool light) {
    const auto made = [](const Supplied &from) {
        Palette out{};
        std::vector<IniProblem> none;
        take(from.text, out, none);
        return out;
    };
    // A start needs only one of them.
    if (light) {
        static const Palette second = made(supplied[1]);
        return second;
    }
    static const Palette first = made(supplied[0]);
    return first;
}
}  // namespace

const Supplied *supplied_as(const std::string &name) {
    if (name == "dark") return &supplied[0];
    if (name == "light") return &supplied[1];
    for (const Supplied &s : supplied)
        if (name == s.name) return &s;
    return nullptr;
}

const Supplied &counterpart(const std::string &name, bool light) {
    static constexpr const char *pairs[][2] = {{"Solarized Dark", "Solarized Light"}, {"Catppuccin Mocha", "Catppuccin Latte"},
        {"Catppuccin Macchiato", "Catppuccin Latte"}, {"Catppuccin Frappe", "Catppuccin Latte"}, {"Gruvbox Dark", "Gruvbox Light"},
        {"One Dark", "One Light"}, {"Tokyo Night", "Tokyo Night Light"}};
    // Mariana is where Solarized Light goes back to, as it always was.
    for (const auto &[dark, pale] : pairs)
        if (name == (light ? pale : dark) && name != supplied[1].name) return *supplied_as(light ? dark : pale);
    return supplied[light ? 0 : 1];
}

unsigned unselected(unsigned page, unsigned window) {
    // Measured in Sublime Text 4 with its Default Dark theme. It mixes the page
    // with a shade of the window's own, darker for light pages.
    const auto channel = [&](int shift) {
        const double p = page >> shift & 255, w = window >> shift & 255;
        if (Page::bright(page)) return 0.85 * p + 0.12 * w;
        const int low = std::min({page >> 16 & 255, page >> 8 & 255, page & 255}), high = std::max({page >> 16 & 255, page >> 8 & 255, page & 255});
        return p + (low + high < 51 ? 0.04 : 0.0225) * (255 - p);
    };
    unsigned out = 0;
    for (const int shift : {16, 8, 0}) out |= static_cast<unsigned>(channel(shift) + 0.5) << shift;
    return out;
}

Palette read(const std::string &text, std::vector<IniProblem> &problems) {
    for (const bool second : {false, true})
        if (text == supplied[second].text) return base(second);
    Palette out = base(false);
    take(text, out, problems);
    if (!out.light()) return out;
    out = base(true);
    std::vector<IniProblem> again;
    take(text, out, again);
    return out;
}

}  // namespace stc::theme
