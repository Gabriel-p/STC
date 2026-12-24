#include "tools/texpreview.hpp"

#include <algorithm>
#include <iterator>

namespace stc::texpreview {
namespace {
using sv = std::string_view;
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Environments of maths, and whether each has a form without numbers.
struct Env {
    sv name;
    bool starred;
};
constexpr Env kMaths[] = {{"equation", true}, {"align", true}, {"gather", true}, {"multline", true}, {"eqnarray", true}, {"alignat", true},
                          {"flalign", true}, {"displaymath", false}, {"math", false}, {"dmath", true}};

const Env *maths(sv name) {
    if (name.ends_with('*')) name.remove_suffix(1);
    for (const Env &e : kMaths)
        if (e.name == name) return &e;
    return nullptr;
}

// Past the group that opens at `at`, or npos.
size_t group_end(sv t, size_t at) {
    size_t depth = 0;
    for (size_t i = at; i < t.size(); ++i) {
        if (t[i] == '\\') ++i;
        else if (t[i] == '%') i = std::min(t.find('\n', i), t.size());
        else if (t[i] == '{') ++depth;
        else if (t[i] == '}' && --depth == 0) return i + 1;
    }
    return sv::npos;
}

size_t skip_space(sv t, size_t at) {
    while (at < t.size() && (t[at] == ' ' || t[at] == '\t' || t[at] == '\n' || t[at] == '\r')) ++at;
    return at;
}

std::string without_labels(sv code) {
    std::string out;
    for (size_t i = 0; i < code.size();) {
        if (code.substr(i).starts_with("\\label{")) {
            const size_t end = group_end(code, i + 6);
            i = end == sv::npos ? i + 7 : end;
        } else if (code[i] == '\\' && i + 1 < code.size()) {
            out += code[i++];
            out += code[i++];
        } else if (code[i] == '%') {
            i = std::min(code.find('\n', i), code.size());
            if (i < code.size()) ++i;  // A comment also takes the end of its line.
        } else {
            out += code[i++];
        }
    }
    // TeX takes no blank lines in a formula.
    std::string kept;
    for (size_t from = 0; from < out.size();) {
        const size_t end = std::min(out.find('\n', from), out.size());
        if (sv(out).substr(from, end - from).find_first_not_of(" \t\r") != sv::npos) kept += out.substr(from, end - from) + "\n";
        from = end + 1;
    }
    if (!kept.empty()) kept.pop_back();
    return kept;
}
}  // namespace

std::optional<Formula> formula_at(sv t, size_t at) {
    const auto made = [&](size_t from, size_t to, std::string code) { return Formula{from, to, std::move(code)}; };
    size_t open = sv::npos, signs = 0;  // Of $ and $$.
    for (size_t i = 0; i < t.size();) {
        if (i > at && open == sv::npos) return {};
        const char c = t[i];
        if (c == '%') {
            i = std::min(t.find('\n', i), t.size());
        } else if (c == '$') {
            if (open == sv::npos) {
                open = i;
                signs = i + 1 < t.size() && t[i + 1] == '$' ? 2 : 1;
                i += signs;
                continue;
            }
            const size_t to = std::min(i + signs, t.size());
            if (at >= open && at < to) {
                const std::string body = without_labels(t.substr(open + signs, i - open - signs));
                if (body.find_first_not_of(" \t\n") == std::string::npos) return {};
                return made(open, to, "$\\displaystyle " + body + "$");
            }
            open = sv::npos;
            i = to;
        } else if (c == '\n' && open != sv::npos && i + 1 < t.size() && (t[i + 1] == '\n' || t[i + 1] == '\r')) {
            open = sv::npos;  // A stray sign: maths does not go past a blank line.
            ++i;
        } else if (c != '\\' || i + 1 >= t.size()) {
            ++i;
        } else if (open != sv::npos) {
            i += 2;
        } else if (t[i + 1] == '(' || t[i + 1] == '[') {
            const size_t end = t.find(t[i + 1] == '(' ? "\\)" : "\\]", i + 2);
            if (end == sv::npos) {
                i += 2;
                continue;
            }
            if (at >= i && at < end + 2) return made(i, end + 2, "$\\displaystyle " + without_labels(t.substr(i + 2, end - i - 2)) + "$");
            i = end + 2;
        } else if (t.substr(i).starts_with("\\begin{")) {
            const size_t z = t.find_first_of("}\n", i + 7);
            if (z == sv::npos || t[z] != '}') {
                i += 7;
                continue;
            }
            const sv name = t.substr(i + 7, z - i - 7);
            const Env *env = maths(name);
            const bool verbatim = name.starts_with("verbatim") || name.starts_with("lstlisting") || name.starts_with("minted");
            if (!env && !verbatim) {
                i = z + 1;
                continue;
            }
            const std::string stop = "\\end{" + std::string(name) + "}";
            const size_t end = t.find(stop, z);
            if (end == sv::npos) {
                i = z + 1;
                continue;
            }
            const size_t to = end + stop.size();
            if (at >= i && at < to) {
                if (!env) return {};
                const std::string star = std::string(env->name) + (env->starred ? "*" : "");
                return made(i, to, "\\begin{" + star + "}" + without_labels(t.substr(z + 1, end - z - 1)) + "\\end{" + star + "}");
            }
            i = to;
        } else {
            i += 2;
        }
    }
    return {};
}

sv preamble_of(sv tex) {
    for (size_t at = tex.find("\\begin{document}"); at != sv::npos; at = tex.find("\\begin{document}", at + 1)) {
        const size_t row = at ? tex.rfind('\n', at - 1) : sv::npos;
        if (tex.substr(row == sv::npos ? 0 : row, at - (row == sv::npos ? 0 : row)).find('%') == sv::npos) return tex.substr(0, at);
    }
    return {};
}

std::string document(const Formula &f, sv preamble, bool light) {
    std::string head;
    if (!light) {
        head = preamble;
    } else {
        head = "\\documentclass{article}\n\\usepackage{amsmath,amssymb}\n";
        static constexpr sv useful[] = {"bm", "mathtools", "physics", "siunitx", "cancel", "xcolor", "color", "upgreek", "mathrsfs", "dsfont", "bbm",
                                        "esint", "nicefrac", "units", "gensymb", "textcomp", "mathabx", "wasysym", "stmaryrd", "braket", "xspace",
                                        "ifthen", "xparse", "accents", "slashed", "tensor", "commath"};
        static constexpr sv macros[] = {"newcommand", "renewcommand", "providecommand", "DeclareMathOperator", "DeclareRobustCommand", "def", "let",
                                        "definecolor", "sisetup", "DeclareSIUnit", "NewDocumentCommand", "DeclareDocumentCommand", "gdef", "edef"};
        for (size_t i = 0; i < preamble.size();) {
            if (preamble[i] == '%') {
                i = std::min(preamble.find('\n', i), preamble.size());
                continue;
            }
            if (preamble[i] != '\\') {
                ++i;
                continue;
            }
            size_t j = i + 1;
            while (j < preamble.size() && letter(preamble[j])) ++j;
            const sv name = preamble.substr(i + 1, j - i - 1);
            if (name == "usepackage" || name == "RequirePackage") {
                size_t k = skip_space(preamble, j);
                if (k < preamble.size() && preamble[k] == '[') k = std::min(preamble.find(']', k), preamble.size() - 1) + 1;
                k = skip_space(preamble, k);
                const size_t end = k < preamble.size() && preamble[k] == '{' ? group_end(preamble, k) : sv::npos;
                if (end == sv::npos) {
                    i = std::max(j, i + 1);
                    continue;
                }
                std::string list(preamble.substr(k + 1, end - k - 2));
                for (size_t from = 0; from <= list.size();) {
                    const size_t to = std::min(list.find(',', from), list.size());
                    std::string one = list.substr(from, to - from);
                    std::erase_if(one, [](char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; });
                    if (std::find(std::begin(useful), std::end(useful), sv(one)) != std::end(useful))
                        head += "\\usepackage" + std::string(preamble.substr(j, k - j)) + "{" + one + "}\n";
                    from = to + 1;
                }
                i = end;
            } else if (std::find(std::begin(macros), std::end(macros), name) != std::end(macros)) {
                // To the end of its last group. The groups of one command follow each other.
                size_t k = j, groups = 0;
                const size_t wanted = name == "def" || name == "gdef" || name == "edef" || name == "sisetup" ? 1 : name == "definecolor" || name.ends_with("DocumentCommand") ? 3 : 2;
                if (k < preamble.size() && preamble[k] == '*') ++k;
                if (name == "let") {
                    k = std::min(preamble.find('\n', k), preamble.size());
                } else {
                    while (k < preamble.size() && groups < wanted) {
                        if (preamble[k] == '{') {
                            const size_t end = group_end(preamble, k);
                            if (end == sv::npos) break;
                            k = end;
                            ++groups;
                        } else if (preamble[k] == '\\' && !groups) {  // \newcommand\x{…} and \def\x#1{…}.
                            for (++k; k < preamble.size() && letter(preamble[k]); ++k) {}
                            if (wanted == 2) ++groups;
                        } else {
                            ++k;
                        }
                    }
                }
                head += std::string(preamble.substr(i, k - i)) + "\n";
                i = std::max(k, i + 1);
            } else {
                i = std::max(j, i + 1);
            }
        }
    }
    // amsmath and eqnarray print numbers through these two.
    head += "\\makeatletter\\def\\tagform@#1{}\\def\\@eqnnum{}\\makeatother\n";
    return head + "\\begin{document}\\pagestyle{empty}\\thispagestyle{empty}\\noindent\n" + f.code + "\n\\end{document}\n";
}

std::optional<Image> image_at(sv text, size_t at, Markup markup) {
    at = std::min(at, text.size());
    if (markup == Markup::LaTeX) {
        // Its options may take several lines, so it is looked for from before.
        const size_t from = at > 2000 ? at - 2000 : 0;
        for (size_t i = text.find("\\includegraphics", from); i != sv::npos && i <= at; i = text.find("\\includegraphics", i + 1)) {
            const size_t row = i ? text.rfind('\n', i - 1) : sv::npos;
            const sv before = text.substr(row == sv::npos ? 0 : row + 1, i - (row == sv::npos ? 0 : row + 1));
            if (before.find('%') != sv::npos && before.find("\\%") == sv::npos) continue;
            size_t j = i + 16;
            if (j < text.size() && text[j] == '*') ++j;
            j = skip_space(text, j);
            if (j < text.size() && text[j] == '[') {
                size_t depth = 0;
                for (; j < text.size(); ++j) {
                    if (text[j] == '{') ++depth;
                    else if (text[j] == '}') depth -= depth > 0;
                    else if (text[j] == ']' && !depth) break;
                }
                j = skip_space(text, std::min(j + 1, text.size()));
            }
            if (j >= text.size() || text[j] != '{') continue;
            const size_t end = group_end(text, j);
            if (end == sv::npos || at > end) continue;
            std::string file(text.substr(j + 1, end - j - 2));
            // {{name.with.dots}.png} is a way around TeX's idea of an extension.
            std::erase_if(file, [](char c) { return c == '{' || c == '}' || c == '"'; });
            const size_t a = file.find_first_not_of(" \t\n"), z = file.find_last_not_of(" \t\n");
            if (a == std::string::npos) return {};
            return Image{i, end, file.substr(a, z - a + 1)};
        }
        return {};
    }
    const size_t begin = at ? text.rfind('\n', at - 1) == sv::npos ? 0 : text.rfind('\n', at - 1) + 1 : 0;
    const size_t end = std::min(text.find('\n', at), text.size());
    const sv row = text.substr(begin, end - begin);
    if (markup == Markup::Rst) {
        for (sv head : {".. image::", ".. figure::", "|image::"}) {
            const size_t a = row.find(head);
            if (a == sv::npos) continue;
            const size_t from = row.find_first_not_of(" \t", a + head.size());
            if (from == sv::npos) return {};
            size_t to = row.size();
            while (to > from && (row[to - 1] == ' ' || row[to - 1] == '\r')) --to;
            return Image{begin + a, begin + to, std::string(row.substr(from, to - from))};
        }
        return {};
    }
    for (size_t i = row.find("!["); i != sv::npos; i = row.find("![", i + 1)) {
        const size_t mid = row.find("](", i), stop = mid == sv::npos ? sv::npos : row.find(')', mid);
        if (stop == sv::npos) break;
        if (begin + i > at || at > begin + stop) continue;
        std::string file(row.substr(mid + 2, stop - mid - 2));
        if (file.starts_with('<') && file.find('>') != std::string::npos) file = file.substr(1, file.find('>') - 1);
        else file = file.substr(0, file.find(' '));  // A title may follow.
        return Image{begin + i, begin + stop + 1, file};
    }
    // <img src="…">, as in a README.
    for (size_t i = row.find("<img"); i != sv::npos; i = row.find("<img", i + 1)) {
        const size_t stop = std::min(row.find('>', i), row.size());
        const size_t src = row.find("src=\"", i);
        if (begin + i > at || at > begin + stop || src == sv::npos || src > stop) continue;
        const size_t q = row.find('"', src + 5);
        if (q != sv::npos) return Image{begin + i, begin + std::min(stop + 1, row.size()), std::string(row.substr(src + 5, q - src - 5))};
    }
    return {};
}

std::vector<std::string> graphics_folders(sv tex) {
    std::vector<std::string> out;
    for (size_t at = tex.find("\\graphicspath"); at != sv::npos; at = tex.find("\\graphicspath", at + 1)) {
        const size_t row = at ? tex.rfind('\n', at - 1) : sv::npos;
        if (tex.substr(row == sv::npos ? 0 : row, at - (row == sv::npos ? 0 : row)).find('%') != sv::npos) continue;
        const size_t open = skip_space(tex, at + 13);
        const size_t end = open < tex.size() && tex[open] == '{' ? group_end(tex, open) : sv::npos;
        if (end == sv::npos) continue;
        for (size_t i = tex.find('{', open + 1); i < end; i = tex.find('{', i + 1)) {
            const size_t z = tex.find('}', i);
            if (z >= end) break;
            out.emplace_back(tex.substr(i + 1, z - i - 1));
        }
    }
    return out;
}

std::string first_error(sv output) {
    for (size_t from = 0; from < output.size();) {
        const size_t end = std::min(output.find('\n', from), output.size());
        sv row = output.substr(from, end - from);
        from = end + 1;
        if (!row.starts_with("! ")) continue;
        row.remove_prefix(2);
        if (row.starts_with("LaTeX Error: ")) row.remove_prefix(13);
        if (row.starts_with("Undefined control sequence")) {
            // The next line that has it ends with the name.
            const size_t l = output.find("\nl.", from ? from - 1 : 0);
            if (l != sv::npos) {
                const sv where = output.substr(l + 1, std::min(output.find('\n', l + 1), output.size()) - l - 1);
                if (const size_t slash = where.rfind('\\'); slash != sv::npos) {
                    size_t z = slash + 1;
                    while (z < where.size() && letter(where[z])) ++z;
                    return "Undefined command " + std::string(where.substr(slash, z - slash));
                }
            }
        }
        while (!row.empty() && (row.back() == '.' || row.back() == '\r')) row.remove_suffix(1);
        return std::string(row);
    }
    return {};
}

}  // namespace stc::texpreview
