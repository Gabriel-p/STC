// LaTeX: main document detection, latexmk builds, the build panel, problems
// as diagnostics, SyncTeX with an external viewer, completion of citations,
// labels and environments, snippets and spellchecking.
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "editor/highlight.hpp"

#include <SciLexer.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <fstream>

namespace stc {
namespace {

constexpr int kBuildServer = 2;       // Diagnostic::server for build problems.
constexpr int kSpellList = 7;         // Scintilla user list type for suggestions.
constexpr size_t kOutputLimit = 8 << 20;
constexpr size_t kReadLimit = 16 << 20;
constexpr gint64 kSpellBudgetUs = 6000;  // Per idle slice.
constexpr gint64 kStatusDelayMs = 200;   // After the first frame.

std::optional<std::string> read_disk(const fs::path &p) {
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || static_cast<size_t>(st.st_size) > kReadLimit)
        return std::nullopt;
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text(static_cast<size_t>(st.st_size), '\0');
    in.read(text.data(), st.st_size);
    text.resize(static_cast<size_t>(in.gcount()));
    to_utf8(text);
    return text;
}

gint64 mtime_us(const fs::path &p) {
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0) return 0;
    return static_cast<gint64>(st.st_mtim.tv_sec) * G_USEC_PER_SEC + st.st_mtim.tv_nsec / 1000;
}

gint64 wall_us() {
    return g_get_real_time();
}

bool is_file(const fs::path &p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::string engine_name(const std::string &engine) {
    return engine == "xelatex" ? "XeLaTeX" : engine == "lualatex" ? "LuaLaTeX" : "pdfLaTeX";
}

std::string normal_engine(std::string e) {
    for (auto &c : e) c = static_cast<char>(g_ascii_tolower(c));
    if (e == "xelatex" || e == "xetex") return "xelatex";
    if (e == "lualatex" || e == "luatex") return "lualatex";
    if (e == "pdflatex" || e == "pdftex" || e == "latex") return "pdflatex";
    return {};
}

std::string quote_arg(const std::string &a) {
    char *q = g_shell_quote(a.c_str());
    std::string out = q;
    g_free(q);
    return out;
}

std::string first_line(const std::string &s) {
    const auto cut = s.find('\n');
    return cut == std::string::npos ? s : s.substr(0, cut);
}

std::string seconds(gint64 us) {
    char text[G_ASCII_DTOSTR_BUF_SIZE];
    return std::string(g_ascii_formatd(text, sizeof text, "%.1f", static_cast<double>(us) / 1e6)) + " s";
}

bool cite_command(std::string_view name) {
    return name.find("cite") != std::string_view::npos || name == "nocite";
}

bool ref_command(std::string_view name) {
    static const char *names[] = {"ref", "eqref", "pageref", "autoref", "cref", "Cref", "nameref", "vref",
                                  "Vref", "cpageref", "labelcref", "crefrange", "Crefrange", "hyperref"};
    for (const char *n : names)
        if (name == n) return true;
    return false;
}

// Environments offered after \begin{, with snippet bodies. ${N} and ${N:text}
// are fields visited with Tab, ${0} is where Tab leaves the snippet, and a tab
// stands for one indentation step.
struct EnvSnippet {
    const char *name, *body;
};
const EnvSnippet kEnvironments[] = {
    {"figure", "[htbp]\n\t\\centering\n\t\\includegraphics[width=${1:\\linewidth}]{${2}}\n\t\\caption{${3}}\n\t\\label{fig:${4}}\n"},
    {"table", "[htbp]\n\t\\centering\n\t\\caption{${1}}\n\t\\label{tab:${2}}\n\t\\begin{tabular}{${3:ll}}\n\t\t${0}\n\t\\end{tabular}\n"},
    {"tabular", "{${1:ll}}\n\t${0}\n"},
    {"equation", "\n\t${1}\n\t\\label{eq:${2}}\n"},
    {"equation*", "\n\t${0}\n"},
    {"align", "\n\t${1}\n\t\\label{eq:${2}}\n"},
    {"align*", "\n\t${0}\n"},
    {"gather", "\n\t${0}\n"},
    {"multline", "\n\t${0}\n"},
    {"itemize", "\n\t\\item ${0}\n"},
    {"enumerate", "\n\t\\item ${0}\n"},
    {"description", "\n\t\\item[${1}] ${0}\n"},
    {"center", "\n\t${0}\n"},
    {"minipage", "{${1:0.48\\linewidth}}\n\t${0}\n"},
    {"abstract", "\n\t${0}\n"},
    {"quote", "\n\t${0}\n"},
    {"verbatim", "\n${0}\n"},
    {"theorem", "\n\t${0}\n"},
    {"lemma", "\n\t${0}\n"},
    {"proof", "\n\t${0}\n"},
    {"definition", "\n\t${0}\n"},
    {"frame", "{${1}}\n\t${0}\n"},
    {"document", "\n${0}\n"},
    {"tikzpicture", "\n\t${0}\n"},
    {"subfigure", "{${1:0.48\\linewidth}}\n\t\\centering\n\t${0}\n"},
    {"cases", "\n\t${0}\n"},
    {"matrix", "\n\t${0}\n"},
    {"pmatrix", "\n\t${0}\n"},
    {"bmatrix", "\n\t${0}\n"},
    {"array", "{${1:cc}}\n\t${0}\n"},
    {"lstlisting", "\n${0}\n"},
};

// Commands offered after a backslash, with snippet arguments.
const std::pair<const char *, const char *> kCommands[] = {
    {"section", "section{${1}}"}, {"subsection", "subsection{${1}}"}, {"subsubsection", "subsubsection{${1}}"},
    {"chapter", "chapter{${1}}"}, {"paragraph", "paragraph{${1}}"}, {"label", "label{${1}}"},
    {"ref", "ref{${1}}"}, {"eqref", "eqref{${1}}"}, {"autoref", "autoref{${1}}"}, {"cref", "cref{${1}}"},
    {"cite", "cite{${1}}"}, {"citep", "citep{${1}}"}, {"citet", "citet{${1}}"}, {"parencite", "parencite{${1}}"},
    {"textcite", "textcite{${1}}"}, {"begin", "begin{${1}}"}, {"emph", "emph{${1}}"},
    {"textbf", "textbf{${1}}"}, {"textit", "textit{${1}}"}, {"texttt", "texttt{${1}}"},
    {"footnote", "footnote{${1}}"}, {"item", "item ${0}"}, {"frac", "frac{${1}}{${2}}"}, {"sqrt", "sqrt{${1}}"},
    {"sum", "sum_{${1}}^{${2}}"}, {"prod", "prod_{${1}}^{${2}}"}, {"int", "int_{${1}}^{${2}}"},
    {"left(", "left( ${1} \\right)"}, {"left[", "left[ ${1} \\right]"}, {"mathbb", "mathbb{${1}}"},
    {"mathrm", "mathrm{${1}}"}, {"mathbf", "mathbf{${1}}"}, {"mathcal", "mathcal{${1}}"},
    {"text", "text{${1}}"}, {"includegraphics", "includegraphics[width=${1:\\linewidth}]{${2}}"},
    {"usepackage", "usepackage{${1}}"}, {"input", "input{${1}}"}, {"include", "include{${1}}"},
    {"caption", "caption{${1}}"}, {"centering", "centering"}, {"url", "url{${1}}"},
    {"href", "href{${1}}{${2}}"}, {"alpha", "alpha"}, {"beta", "beta"}, {"gamma", "gamma"}, {"delta", "delta"},
    {"epsilon", "epsilon"}, {"lambda", "lambda"}, {"mu", "mu"}, {"sigma", "sigma"}, {"omega", "omega"},
    {"partial", "partial"}, {"infty", "infty"}, {"cdot", "cdot"}, {"ldots", "ldots"}, {"quad", "quad"},
};

json::Value completion_item(const std::string &label, const std::string &filter, const std::string &insert) {
    return json::Value::object({{"label", label}, {"filterText", filter}, {"insertText", insert}});
}

}  // namespace

// ── State ───────────────────────────────────────────────────────────────

void Window::load_latex_state() {
    if (latex_state_loaded) return;
    latex_state_loaded = true;
    GKeyFile *key = g_key_file_new();
    if (g_key_file_load_from_file(key, (state_dir / "latex.ini").c_str(), G_KEY_FILE_NONE, nullptr)) {
        gsize count = 0;
        char **files = g_key_file_get_groups(key, &count);
        for (gsize i = 0; i < count; ++i) {
            for (const char *name : {"root", "engine", "trusted"}) {
                if (char *value = g_key_file_get_string(key, files[i], name, nullptr)) {
                    latex_choices[std::string(files[i]) + "|" + name] = value;
                    g_free(value);
                }
            }
        }
        g_strfreev(files);
    }
    g_key_file_free(key);
}

void Window::save_latex_choice(const fs::path &file, const std::string &name, const std::string &value) {
    load_latex_state();
    if (value.empty()) latex_choices.erase(file.string() + "|" + name);
    else latex_choices[file.string() + "|" + name] = value;
    GKeyFile *key = g_key_file_new();
    const auto path = state_dir / "latex.ini";
    g_key_file_load_from_file(key, path.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    if (value.empty()) g_key_file_remove_key(key, file.c_str(), name.c_str(), nullptr);
    else g_key_file_set_string(key, file.c_str(), name.c_str(), value.c_str());
    std::error_code ec;
    fs::create_directories(state_dir, ec);
    GError *error = nullptr;
    if (!g_key_file_save_to_file(key, path.c_str(), &error)) {
        message(std::string("Could not save the LaTeX choice: ") + error->message);
        g_clear_error(&error);
    }
    g_key_file_free(key);
}

std::string Window::latex_choice(const fs::path &file, const std::string &name) {
    load_latex_state();
    auto it = latex_choices.find(file.string() + "|" + name);
    return it == latex_choices.end() ? "" : it->second;
}

std::optional<std::string> Window::latex_read(const fs::path &path) {
    if (BufferPtr b = find_buffer(path); b && b->ready && b->doc) {
        std::string text;
        with_doc(b.get(), [&](Editor &e) { text = e.text(); });
        return text;
    }
    return read_disk(path);
}

// Which document a file belongs to is decided by its start: TeX editors read
// % !TEX root in the first lines, and \documentclass opens the preamble.
// Copying and scanning a whole 10 MiB file took 36 ms on the main thread, so
// only the first 64 KiB are read. A \documentclass further on (rare) still
// counts, through a full scan.
std::optional<tex::FileFacts> Window::latex_head_facts(const fs::path &path) {
    constexpr size_t kHead = 64 * 1024;
    std::string head;
    size_t size = 0;
    if (BufferPtr b = find_buffer(path); b && b->ready && b->doc) {
        with_doc(b.get(), [&](Editor &e) {
            size = static_cast<size_t>(e.send(SCI_GETLENGTH));
            head = e.text_head(static_cast<sptr_t>(kHead));
        });
    } else {
        struct stat st {};
        if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || static_cast<size_t>(st.st_size) > kReadLimit)
            return std::nullopt;
        std::ifstream in(path, std::ios::binary);
        if (!in) return std::nullopt;
        size = static_cast<size_t>(st.st_size);
        head.resize(std::min(size, kHead));
        in.read(head.data(), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<size_t>(in.gcount()));
    }
    if (head.size() >= size) return tex::scan(head);
    // Stop at the last full line, so a cut command is not misread.
    if (const size_t nl = head.rfind('\n'); nl != std::string::npos) head.resize(nl + 1);
    tex::FileFacts facts = tex::scan(head);
    if (!facts.document) {
        auto text = latex_read(path);
        if (text && text->find("\\documentclass", head.size()) != std::string::npos) facts = tex::scan(*text);
    }
    return facts;
}

// ── Main document ───────────────────────────────────────────────────────

LatexLookup Window::latex_lookup(const fs::path &file) {
    LatexLookup out;
    // 1. A choice made in STC.
    if (const std::string chosen = latex_choice(file, "root"); !chosen.empty() && is_file(chosen)) {
        out.root = chosen;
        out.how = "chosen with LaTeX: Set Main Document";
        return out;
    }
    const auto head = latex_head_facts(file);
    if (!head) {
        out.problem = "Could not read " + file.filename().string() + ".";
        return out;
    }
    const tex::FileFacts &facts = *head;
    // 2. % !TEX root comments, followed until a file without one.
    if (!facts.magic_root.empty()) {
        std::vector<fs::path> chain{file};
        fs::path at = file;
        std::string magic = facts.magic_root;
        for (;;) {
            fs::path next = (at.parent_path() / magic).lexically_normal();
            if (!is_file(next) && next.extension().empty()) next += ".tex";
            if (std::find(chain.begin(), chain.end(), next) != chain.end()) {
                std::string names;
                for (const auto &c : chain) names += c.filename().string() + " → ";
                out.problem = "The !TEX root comments form a cycle: " + names + next.filename().string() + ".";
                return out;
            }
            const auto next_facts = latex_head_facts(next);
            if (!next_facts) {
                out.problem = "The !TEX root of " + at.filename().string() + " names " + magic + ", which was not found.";
                return out;
            }
            chain.push_back(next);
            if (next_facts->document || next_facts->magic_root.empty() || chain.size() > 8) {
                out.root = next;
                out.how = "from the !TEX root comment";
                return out;
            }
            at = next;
            magic = next_facts->magic_root;
        }
    }
    // 3. The file is a document itself.
    if (facts.document) {
        out.root = file;
        out.how = "it has \\documentclass";
        return out;
    }
    // 4. Documents in this folder and the folders above that include the file.
    std::vector<fs::path> folders;
    for (fs::path dir = file.parent_path(); !dir.empty() && folders.size() < 4; dir = dir.parent_path()) {
        folders.push_back(dir);
        if (project_folder(dir) == dir) break;
        if (dir == dir.parent_path()) break;
    }
    size_t checked = 0;
    for (const auto &dir : folders) {
        std::error_code ec;
        std::vector<fs::path> candidates;
        for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator() && candidates.size() < 200;
             it.increment(ec)) {
            const auto &p = it->path();
            if (p.extension() == ".tex" && p != file && it->is_regular_file(ec)) candidates.push_back(p.lexically_normal());
        }
        std::sort(candidates.begin(), candidates.end());
        for (const auto &c : candidates) {
            if (++checked > 400) break;
            const auto candidate = latex_head_facts(c);
            if (!candidate || !candidate->document) continue;
            const tex::Graph graph = tex::include_graph(c, [this](const fs::path &p) { return latex_read(p); });
            if (std::find(graph.files.begin(), graph.files.end(), file) != graph.files.end()) out.options.push_back(c);
        }
        if (!out.options.empty()) break;  // The nearest folder with documents wins.
    }
    if (out.options.size() == 1) {
        out.root = out.options.front();
        out.how = "it includes this file";
        out.options.clear();
    } else if (out.options.empty()) {
        out.problem = "No main document includes " + file.filename().string() +
                      ". Add \"% !TEX root = main.tex\" or use LaTeX: Set Main Document.";
    }
    return out;
}

LatexRoot &Window::latex_root_object(const fs::path &main) {
    for (auto &r : latex_roots)
        if (r->main == main) return *r;
    auto r = std::make_unique<LatexRoot>();
    r->main = main;
    latex_roots.push_back(std::move(r));
    return *latex_roots.back();
}

void Window::latex_with_root(Buffer *b, bool ask, std::function<void(LatexRoot &)> then) {
    if (!b || (b->lang != Language::LaTeX && b->lang != Language::BibTeX)) {
        if (ask) message("Not a LaTeX file.");
        return;
    }
    if (b->path.empty()) {
        if (ask) message("Save the file first, so the build can find it.");
        return;
    }
    if (b->lang == Language::BibTeX) {
        // A bibliography belongs to the documents built with it.
        LatexRoot *best = nullptr;
        for (auto &r : latex_roots)
            if (std::find(r->files.begin(), r->files.end(), b->path) != r->files.end() &&
                (!best || r->started_us > best->started_us))
                best = r.get();
        if (!best && last_latex_root) best = last_latex_root;
        if (!best) {
            for (auto &other : buffers)
                if (other->lang == Language::LaTeX && !other->latex_root.empty()) {
                    best = &latex_root_object(other->latex_root);
                    break;
                }
        }
        if (!best) {
            if (ask) message("Build the main document once from a .tex file, then Ctrl+B works here too.");
            return;
        }
        then(*best);
        return;
    }
    LatexLookup found = latex_lookup(b->path);
    b->latex_root_known = true;
    b->latex_root = found.root;
    if (!found.root.empty()) {
        then(latex_root_object(found.root));
        return;
    }
    if (!found.options.empty()) {
        if (!ask) return;
        palette_items.clear();
        const fs::path file = b->path;
        for (const auto &option : found.options) {
            palette_items.push_back({display_path(option), "includes " + file.filename().string(),
                                     [this, file, option, then] {
                save_latex_choice(file, "root", option.string());
                if (BufferPtr buf = find_buffer(file)) {
                    buf->latex_root = option;
                    buf->latex_root_known = true;
                }
                then(latex_root_object(option));
            }});
        }
        show_palette(PaletteMode::Items);
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "Several documents include this file: choose the main one");
        return;
    }
    if (ask) message(found.problem);
    schedule_python_status();
}

void Window::latex_choose_root() {
    Buffer *b = current().shown;
    if (!b || b->lang != Language::LaTeX || b->path.empty()) {
        message("Open a saved .tex file to choose its main document.");
        return;
    }
    const fs::path file = b->path;
    palette_items.clear();
    std::vector<fs::path> options;
    // Documents near the file, and the file itself.
    for (fs::path dir = file.parent_path(); !dir.empty() && options.size() < 200; dir = dir.parent_path()) {
        std::error_code ec;
        for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            const auto p = it->path().lexically_normal();
            if (p.extension() != ".tex") continue;
            if (const auto facts = latex_head_facts(p); facts && facts->document) options.push_back(p);
        }
        if (project_folder(dir) == dir || dir == dir.parent_path()) break;
    }
    palette_items.push_back({"Automatic", "from !TEX root comments and includes", [this, file] {
        save_latex_choice(file, "root", "");
        if (BufferPtr buf = find_buffer(file)) buf->latex_root_known = false;
        message("The main document of " + file.filename().string() + " is found automatically.");
        schedule_python_status();
    }});
    for (const auto &option : options) {
        palette_items.push_back({display_path(option), option == file ? "this file" : "", [this, file, option] {
            save_latex_choice(file, "root", option.string());
            if (BufferPtr buf = find_buffer(file)) {
                buf->latex_root = option;
                buf->latex_root_known = true;
            }
            message("Main document for " + file.filename().string() + ": " + display_path(option));
            schedule_python_status();
        }});
    }
    show_palette(PaletteMode::Items);
    gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), ("Main document for " + file.filename().string()).c_str());
}

void Window::latex_choose_engine() {
    latex_with_root(current().shown, true, [this](LatexRoot &r) {
        palette_items.clear();
        const fs::path main = r.main;
        for (const char *engine : {"pdflatex", "xelatex", "lualatex"}) {
            palette_items.push_back({engine_name(engine), main.filename().string(), [this, main, engine] {
                save_latex_choice(main, "engine", engine);
                message(main.filename().string() + " builds with " + engine_name(engine) + ".");
                schedule_python_status();
            }});
        }
        show_palette(PaletteMode::Items);
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "TeX engine (a % !TEX program comment overrides this)");
    });
}

void Window::latex_trust() {
    latex_with_root(current().shown, true, [this](LatexRoot &r) {
        const fs::path dir = r.dir();
        const bool trusted = latex_choice(dir, "trusted") == "true";
        save_latex_choice(dir, "trusted", trusted ? "" : "true");
        message(trusted ? "Builds in " + display_path(dir) + " ignore its latexmkrc again."
                        : "Builds in " + display_path(dir) + " now read its latexmkrc. It can run any command.");
    });
}

// Files that take part in a build: the include graph and the bibliographies.
std::vector<fs::path> Window::latex_participants(const LatexRoot &r, tex::FileFacts *merged,
                                                 std::vector<std::string> *missing) {
    const tex::Graph graph = tex::include_graph(r.main, [this](const fs::path &p) { return latex_read(p); });
    std::vector<fs::path> files = graph.files;
    if (missing) *missing = graph.missing;
    for (const auto &f : graph.files) {
        auto text = latex_read(f);
        if (!text) continue;
        tex::FileFacts facts = tex::scan(*text);
        for (const auto &bib : facts.bibliographies) {
            fs::path p = bib;
            if (p.extension() != ".bib") p += ".bib";
            p = p.is_absolute() ? p : (r.dir() / p).lexically_normal();
            if (std::find(files.begin(), files.end(), p) == files.end()) files.push_back(p);
        }
        if (merged) {
            if (f == r.main) {
                merged->magic_program = facts.magic_program;
                merged->document = facts.document;
            }
            merged->biblatex |= facts.biblatex;
            if (!facts.bib_backend.empty()) merged->bib_backend = facts.bib_backend;
            for (auto &b : facts.bibliographies) merged->bibliographies.push_back(b);
        }
    }
    return files;
}

// ── Builds ──────────────────────────────────────────────────────────────

void Window::latex_build() {
    Buffer *b = current().shown;
    const uint64_t from = b ? b->serial : 0;
    latex_with_root(b, true, [this, from](LatexRoot &r) {
        r.view_from = from;
        latex_request_build(r);
    });
}

void Window::latex_request_build(LatexRoot &r) {
    last_latex_root = &r;
    const bool running = r.process && r.process->running();
    if (running || r.saving) {
        if (!r.again) message("A build of " + r.main.filename().string() + " is running; it will run again when it ends.");
        r.again = true;
        schedule_python_status();
    }
    // Save the files that take part now, so a build that runs later uses the
    // text as it was when it was asked for, not text typed since.
    const auto files = latex_participants(r, nullptr, nullptr);
    std::vector<BufferPtr> to_save;
    for (auto &b : buffers)
        if (b->dirty && b->ready && !b->preview && std::find(files.begin(), files.end(), b->path) != files.end())
            to_save.push_back(b);
    if (to_save.empty()) {
        if (!running && !r.saving) latex_start(r);
        return;
    }
    if (!r.saving) r.save_failed = false;
    r.saving += static_cast<int>(to_save.size());
    LatexRoot *root = &r;
    for (auto &b : to_save) {
        b->after_save.push_back([this, root, name = b->name()](bool ok) {
            if (!ok) {
                root->save_failed = true;
                message("Not building: " + name + " was not saved.");
            }
            if (--root->saving > 0 || closed) return;
            if (root->save_failed) {
                root->again = false;
                schedule_python_status();
            } else if (!(root->process && root->process->running())) {
                root->again = false;
                latex_start(*root);
            }  // Otherwise the running build starts the next one when it ends.
        });
        save(b);
    }
}

void Window::latex_start(LatexRoot &r) {
    if (closed) return;
    std::vector<BuildProblem> early;
    auto stop = [&](const std::string &text) {
        r.state = LatexRoot::State::Missing;
        r.problems = {{r.main, 0, 0, 1, text, "", "STC"}};
        r.output_text = text + "\n";
        r.finished_us = g_get_monotonic_time();
        message(text);
        latex_show_results(r, true);
    };
    // latexmk and the engine.
    fs::path latexmk = settings.latex.latexmk_command.empty() ? find_on_path("latexmk")
                                                               : fs::path(settings.latex.latexmk_command);
    if (latexmk.empty() || !is_executable(latexmk)) {
        stop(settings.latex.latexmk_command.empty()
                 ? "latexmk was not found on PATH. Install it (for example the latexmk package) or set "
                   "latexmk_command in the [LaTeX] settings."
                 : "latexmk_command " + settings.latex.latexmk_command + " is not an executable file.");
        return;
    }
    tex::FileFacts facts;
    std::vector<std::string> missing;
    r.files = latex_participants(r, &facts, &missing);
    if (!facts.document) {
        stop(r.main.filename().string() + " has no \\documentclass, so it cannot be built on its own.");
        return;
    }
    std::string engine = normal_engine(facts.magic_program);
    if (engine.empty()) engine = normal_engine(latex_choice(r.main, "engine"));
    if (engine.empty()) engine = normal_engine(settings.latex.engine);
    if (engine.empty()) engine = "pdflatex";
    r.engine = engine;
    if (settings.latex.latexmk_command.empty() && find_on_path(engine).empty()) {
        stop(engine + " was not found on PATH. Install it, or choose another engine with LaTeX: Choose Engine.");
        return;
    }
    for (const auto &name : missing)
        early.push_back({r.main, 0, 0, 2, "Included file not found: " + name, "", "STC"});
    // Bibliography tools that the document needs.
    if (facts.biblatex && facts.bib_backend == "biber" && find_on_path("biber").empty()) {
        early.push_back({r.main, 0, 0, 1,
                         "This document uses biblatex with Biber, but biber is not installed. Install biber, or "
                         "load biblatex with backend=bibtex.",
                         "", "STC"});
    } else if (!facts.bibliographies.empty() && !facts.biblatex && find_on_path("bibtex").empty()) {
        early.push_back({r.main, 0, 0, 1, "This document has a bibliography, but bibtex is not installed.", "", "STC"});
    }
    const bool trusted = latex_choice(r.dir(), "trusted") == "true";
    bool project_rc = false;
    for (const char *rc : {"latexmkrc", ".latexmkrc"}) project_rc |= is_file(r.dir() / rc);
    if (project_rc && !trusted)
        early.push_back({r.main, 0, 0, 3,
                         "Ignored this project's latexmkrc, which can run any command. Use LaTeX: Trust Project "
                         "Build Configuration to use it.",
                         "", "STC"});
    SpawnOptions options;
    options.argv = {latexmk.string()};
    if (!trusted) options.argv.push_back("-norc");
    options.argv.push_back(engine == "xelatex" ? "-pdfxe" : engine == "lualatex" ? "-pdflua" : "-pdf");
    for (const char *a : {"-interaction=nonstopmode", "-file-line-error", "-synctex=1", "-no-shell-escape"})
        options.argv.push_back(a);
    options.argv.push_back(r.main.filename().string());
    // Long log lines, so messages and file names are not wrapped at 79 columns.
    options.env = {{"max_print_line", "10000"}, {"error_line", "254"}, {"half_error_line", "238"}};
    options.cwd = r.dir().string();
    r.revisions.clear();
    for (auto &b : buffers)
        if (std::find(r.files.begin(), r.files.end(), b->path) != r.files.end()) r.revisions[b->path] = b->revision;
    r.early = std::move(early);
    r.output_text.clear();
    r.cancelled = false;
    r.started_us = g_get_monotonic_time();
    r.started_wall_us = wall_us();
    r.state = LatexRoot::State::Running;
    r.process = std::make_unique<Process>();
    LatexRoot *root = &r;
    r.process->on_output = [this, root](const std::string &chunk) {
        if (root->output_text.size() < kOutputLimit) {
            root->output_text += chunk;
            if (build_shown == root && build_view) build_append(chunk);
        }
    };
    r.process->on_exit = [this, root](int status) {
        root->exit_status = status;
        // The process object stays alive until its callbacks return.
        g_idle_add([](gpointer data) -> gboolean {
            auto *pair = static_cast<std::pair<Window *, LatexRoot *> *>(data);
            Window *w = pair->first;
            LatexRoot *rr = pair->second;
            delete pair;
            if (!w->closed) w->latex_finished(*rr);
            return G_SOURCE_REMOVE;
        }, new std::pair<Window *, LatexRoot *>(this, root));
    };
    std::string error;
    if (trace) {
        std::string line;
        for (const auto &a : options.argv) line += " " + a;
        std::fprintf(stderr, "latex build start root=%s argv=%s\n", r.main.c_str(), line.c_str());
    }
    if (!r.process->start(options, error)) {
        r.process.reset();
        stop("Could not start latexmk: " + error);
        return;
    }
    // Show the run in the panel when it is open or always wanted.
    if (build_shown == nullptr || build_shown == root || !panel_showing(build_box)) {
        build_shown = root;
        if (build_view) build_fill(r);
    }
    if (settings.latex.build_panel == "always") show_build_panel(true, false);
    message("Building " + r.main.filename().string() + " with " + engine_name(engine) + "…");
    schedule_python_status();
}

void Window::latex_cancel() {
    LatexRoot *running = nullptr;
    for (auto &r : latex_roots)
        if (r->process && r->process->running()) running = r.get();
    if (!running) {
        message("No build is running.");
        return;
    }
    running->cancelled = true;
    running->again = false;
    running->process->kill(SIGTERM);
    if (trace) std::fprintf(stderr, "latex build cancel root=%s\n", running->main.c_str());
    message("Cancelling the build…");
}

void Window::latex_finished(LatexRoot &r) {
    r.process.reset();
    r.finished_us = g_get_monotonic_time();
    const gint64 took = r.finished_us - r.started_us;
    if (r.cancelled) {
        r.state = LatexRoot::State::Cancelled;
        message("Build cancelled. The last PDF is unchanged" +
                std::string(is_file(r.output(".pdf")) ? " where latexmk had not yet rewritten it." : "."));
        if (build_shown == &r && build_view) build_append("\n[Build cancelled]\n");
        if (trace) std::fprintf(stderr, "latex build cancelled root=%s us=%ld\n", r.main.c_str(), long(took));
        schedule_python_status();
        return;
    }
    // Problems from the TeX log and the bibliography log of this run.
    std::vector<tex::Problem> found;
    const fs::path log = r.output(".log"), blg = r.output(".blg");
    const gint64 since = r.started_wall_us - 2 * G_USEC_PER_SEC;  // File systems with coarse times.
    if (mtime_us(log) >= since)
        if (auto text = read_disk(log)) found = tex::parse_log(*text);
    std::vector<tex::Problem> bib;
    bool biber = false;
    if (mtime_us(blg) >= since) {
        if (auto text = read_disk(blg)) {
            biber = text->find("biber") != std::string::npos && text->find("This is BibTeX") == std::string::npos;
            bib = tex::parse_blg(*text);
        }
    }
    r.problems = std::move(r.early);
    r.early.clear();
    auto absolute = [&](const std::string &file) -> fs::path {
        if (file.empty()) return {};
        fs::path p = file;
        return p.is_absolute() ? p.lexically_normal() : (r.dir() / p).lexically_normal();
    };
    for (auto &p : found) {
        BuildProblem q{absolute(p.file), p.line, 0, p.severity, p.message, p.context, "LaTeX"};
        if (q.file.empty() && q.severity == 1) q.file = r.main;
        r.problems.push_back(std::move(q));
    }
    for (auto &p : bib) {
        BuildProblem q{absolute(p.file), p.line, 0, p.severity, p.message, p.context, biber ? "Biber" : "BibTeX"};
        r.problems.push_back(std::move(q));
    }
    // Errors first, then warnings, then notes, each in log order.
    std::stable_sort(r.problems.begin(), r.problems.end(),
                     [](const BuildProblem &a, const BuildProblem &b) { return a.severity < b.severity; });
    const bool exited = WIFEXITED(r.exit_status);
    const int code = exited ? WEXITSTATUS(r.exit_status) : -1;
    int errors = 0, warnings = 0, boxes = 0;
    for (const auto &p : r.problems) {
        if (p.severity == 1) ++errors;
        else if (p.severity == 2) ++warnings;
        else ++boxes;
    }
    if (code != 0 && errors == 0) {
        std::string why = exited ? "latexmk stopped with status " + std::to_string(code) + "."
                                 : "latexmk was ended by signal " + std::to_string(WTERMSIG(r.exit_status)) + ".";
        r.problems.insert(r.problems.begin(), BuildProblem{r.main, 0, 0, 1, why + " See the build output.", "", "STC"});
        ++errors;
    }
    const bool ok = code == 0 && errors == 0;
    r.state = ok ? LatexRoot::State::Ok : LatexRoot::State::Failed;
    const fs::path pdf = r.output(".pdf");
    if (ok) {
        r.last_success_us = r.finished_us;
        r.pdf_from_failure = false;
    } else {
        r.pdf_from_failure = is_file(pdf) && mtime_us(pdf) >= since;
    }
    if (trace) {
        std::fprintf(stderr, "latex build done root=%s status=%d errors=%d warnings=%d boxes=%d us=%ld\n",
                     r.main.c_str(), code, errors, warnings, boxes, long(took));
        for (const auto &p : r.problems)
            std::fprintf(stderr, "latex problem severity=%d source=%s at=%s:%d message=%s\n", p.severity,
                         p.source.c_str(), p.file.c_str(), p.line, first_line(p.message).c_str());
    }
    for (auto &b : buffers)
        if (b->lang == Language::LaTeX || b->lang == Language::BibTeX) latex_mark(b.get());
    step_build = !r.problems.empty();
    build_cursor = std::string::npos;  // F4 starts at the first problem.
    latex_show_results(r, !ok);
    std::string summary = ok ? "Built " + pdf.filename().string() + " in " + seconds(took)
                             : "Build failed with " + std::to_string(errors) + (errors == 1 ? " error" : " errors");
    if (warnings) summary += ", " + std::to_string(warnings) + (warnings == 1 ? " warning" : " warnings");
    if (!ok) summary += ". " + keymap.label("next_result") + " goes to the next problem.";
    else summary += ".";
    message(summary);
    if (ok && settings.latex.view_after_build && r.view_from) {
        Buffer *b = current().shown;
        if (b && b->serial == r.view_from && b->lang == Language::LaTeX) latex_forward_search(true);
    }
    schedule_python_status();
    if (r.again && !r.saving) {
        // Its files were saved when the build was asked for; edits since are not.
        r.again = false;
        latex_start(r);
    }
}

void Window::latex_show_results(LatexRoot &r, bool failed) {
    if (!panel_showing(build_box) || build_shown == &r || build_shown == nullptr) {
        build_shown = &r;
        if (build_view) build_fill(r);
    }
    const std::string &when = settings.latex.build_panel;
    if (when == "always" || (failed && when == "errors")) show_build_panel(true, false);
    schedule_python_status();
}

// Puts the build problems that point into b on its text.
void Window::latex_mark(Buffer *b) {
    if (!b->doc || !b->ready) return;
    const size_t before = b->diagnostics.size();
    std::erase_if(b->diagnostics, [](const Diagnostic &d) { return d.server == kBuildServer; });
    bool any = b->diagnostics.size() != before;
    if (!b->path.empty()) {
        with_doc(b, [&](Editor &e) {
            for (auto &r : latex_roots) {
                for (size_t i = 0; i < r->problems.size(); ++i) {
                    const BuildProblem &p = r->problems[i];
                    if (p.file != b->path || p.line <= 0) continue;
                    const sptr_t line = std::min<sptr_t>(p.line - 1, e.send(SCI_GETLINECOUNT) - 1);
                    const sptr_t start = e.send(SCI_POSITIONFROMLINE, line);
                    const sptr_t end = e.send(SCI_GETLINEENDPOSITION, line);
                    std::string text(static_cast<size_t>(end - start), '\0');
                    if (end > start) std::memcpy(text.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, start, end - start)), text.size());
                    sptr_t from = start, to = end;
                    // Skip the indentation.
                    while (from < to && (text[from - start] == ' ' || text[from - start] == '\t')) ++from;
                    // A quoted key in the message, such as `sec:intro', marks just that key.
                    const auto open = p.message.find('`');
                    const auto close = open == std::string::npos ? open : p.message.find('\'', open + 1);
                    if (close != std::string::npos && close > open + 1) {
                        const std::string key = p.message.substr(open + 1, close - open - 1);
                        const auto at = text.find(key);
                        if (at != std::string::npos) {
                            from = start + static_cast<sptr_t>(at);
                            to = from + static_cast<sptr_t>(key.size());
                        }
                    }
                    // TeX's "l.N text" context ends where it stopped reading: mark the last token.
                    const std::string marker = "l." + std::to_string(p.line) + " ";
                    const auto ctx = p.context.find(marker);
                    if (ctx != std::string::npos) {
                        std::string seen = first_line(p.context.substr(ctx + marker.size()));
                        if (seen.starts_with("...")) seen = seen.substr(3);
                        const std::string tail = seen.size() > 40 ? seen.substr(seen.size() - 40) : seen;
                        const auto at = tail.empty() ? std::string::npos : text.find(tail);
                        if (at != std::string::npos) {
                            const size_t stop = at + tail.size();
                            size_t token = stop;
                            while (token > 0 && g_ascii_isalpha(text[token - 1])) --token;
                            if (token > 0 && text[token - 1] == '\\') --token;
                            if (token == stop && token > 0) --token;
                            from = start + static_cast<sptr_t>(token);
                            to = start + static_cast<sptr_t>(stop);
                        }
                    }
                    Diagnostic d;
                    d.start = from;
                    d.end = std::max(from, to);
                    d.severity = p.severity;
                    d.message = p.message;
                    d.source = p.source;
                    d.server = kBuildServer;
                    d.raw = json::Value::object({{"build", static_cast<int64_t>(i)}, {"root", r->main.string()}});
                    b->diagnostics.push_back(std::move(d));
                    any = true;
                }
            }
        });
    }
    std::stable_sort(b->diagnostics.begin(), b->diagnostics.end(), [](const Diagnostic &x, const Diagnostic &y) {
        return x.start != y.start ? x.start < y.start : x.severity < y.severity;
    });
    if (!any) return;
    draw_diagnostics(b);
    if (trace) {
        std::string at;
        for (const auto &d : b->diagnostics)
            if (d.server == kBuildServer) at += " " + std::to_string(d.start) + "-" + std::to_string(d.end);
        std::fprintf(stderr, "latex marks %s at=%s\n", b->name().c_str(), at.c_str());
    }
}

bool Window::latex_stale(const LatexRoot &r) const {
    for (const auto &b : buffers) {
        if (std::find(r.files.begin(), r.files.end(), b->path) == r.files.end()) continue;
        auto it = r.revisions.find(b->path);
        if (b->dirty || (it != r.revisions.end() && it->second != b->revision)) return true;
    }
    return false;
}

void Window::latex_status() {
    latex_fresh_shown = false;
    if (!latex_label || closed) return;
    // Showing the label lays out the status bar again. Right after the first
    // frame that delayed the window's first text by about 4 ms, so it waits,
    // as the Python servers do.
    const gint64 settle_us = kStatusDelayMs * 1000 - (g_get_monotonic_time() - first_paint_us);
    if (!first_paint || settle_us > 0) {
        if (!latex_settle_timer)
            latex_settle_timer = g_timeout_add(static_cast<guint>(first_paint ? settle_us / 1000 + 1 : kStatusDelayMs),
                                               [](gpointer data) -> gboolean {
                auto *w = static_cast<Window *>(data);
                w->latex_settle_timer = 0;
                w->schedule_python_status();
                return G_SOURCE_REMOVE;
            }, this);
        return;
    }
    Buffer *b = current().shown;
    if (!b || (b->lang != Language::LaTeX && b->lang != Language::BibTeX) || b->path.empty() || b->preview) {
        gtk_widget_set_visible(latex_label, false);
        return;
    }
    start_inverse_watch();  // A Shift+click in the viewer can come at any time.
    LatexRoot *r = nullptr;
    if (b->lang == Language::LaTeX) {
        if (!b->latex_root_known) {
            // Look it up once the window is idle; reading other files can take a moment.
            if (!latex_idle) {
                latex_idle = g_idle_add_full(G_PRIORITY_LOW, [](gpointer data) -> gboolean {
                    auto *w = static_cast<Window *>(data);
                    w->latex_idle = 0;
                    Buffer *cur = w->current().shown;
                    if (cur && cur->lang == Language::LaTeX && !cur->latex_root_known && cur->ready) {
                        w->latex_with_root(cur, false, [](LatexRoot &) {});
                        w->latex_status();
                    }
                    return G_SOURCE_REMOVE;
                }, this, nullptr);
            }
            // Until then the last known main document stays on show.
            if (b->latex_root.empty()) {
                gtk_widget_set_visible(latex_label, false);
                return;
            }
        }
        if (!b->latex_root.empty()) r = &latex_root_object(b->latex_root);
    } else {
        r = last_latex_root;
    }
    std::string text, tip;
    if (!r) {
        text = "No main document";
        tip = "No main document includes this file. Add \"% !TEX root = main.tex\" or use LaTeX: Set Main Document.";
    } else {
        text = r->main.filename().string();
        std::string engine = r->engine.empty() ? "" : engine_name(r->engine);
        tip = "Main document: " + r->main.string();
        int errors = 0, warnings = 0;
        for (const auto &p : r->problems) {
            if (p.severity == 1) ++errors;
            else if (p.severity == 2) ++warnings;
        }
        switch (r->state) {
        case LatexRoot::State::None: break;
        case LatexRoot::State::Running: text += r->again ? "  building… (again after)" : "  building…"; break;
        case LatexRoot::State::Ok: text += "  ✓"; break;
        case LatexRoot::State::Failed: text += "  ✕ " + std::to_string(errors) + "  ⚠ " + std::to_string(warnings); break;
        case LatexRoot::State::Cancelled: text += "  cancelled"; break;
        case LatexRoot::State::Missing: text += "  cannot build"; break;
        }
        if (r->state == LatexRoot::State::Ok && warnings) text += "  ⚠ " + std::to_string(warnings);
        const bool finished = r->state != LatexRoot::State::None && r->state != LatexRoot::State::Running;
        if (finished && latex_stale(*r)) {
            text += "  · PDF stale";
            tip += "\nThe text changed since the last build. Ctrl+B builds again.";
        } else if (finished) {
            latex_fresh_shown = true;  // The next edit refreshes this.
        }
        if (r->pdf_from_failure) tip += "\nThe PDF was written by a failed build and may be incomplete.";
        if (!engine.empty()) tip += "\nEngine: " + engine;
        if (r->finished_us && r->state != LatexRoot::State::Running) tip += "\nLast build took " + seconds(r->finished_us - r->started_us) + ".";
        tip += "\nClick to show the build output.";
    }
    GtkWidget *label = gtk_bin_get_child(GTK_BIN(latex_label));
    if (text != gtk_label_get_text(GTK_LABEL(label))) gtk_label_set_text(GTK_LABEL(label), text.c_str());
    gtk_widget_set_tooltip_text(latex_label, tip.c_str());
    gtk_widget_set_visible(latex_label, true);
    if (trace) std::fprintf(stderr, "latex status %s%s\n", text.c_str(), r && r->pdf_from_failure ? " [pdf from failed build]" : "");
}

// ── Bottom panel and build output ──────────────────────────────────────

void Window::ensure_panel() {
    if (panel_stack) return;
    panel_stack = gtk_stack_new();
    gtk_widget_set_name(panel_stack, "panel");
    gtk_widget_set_no_show_all(panel_stack, true);
    gtk_paned_pack2(GTK_PANED(body_paned), panel_stack, false, true);
}

bool Window::panel_showing(GtkWidget *child) const {
    return child && panel_stack && gtk_widget_get_visible(panel_stack) &&
           gtk_stack_get_visible_child(GTK_STACK(panel_stack)) == child;
}

void Window::show_panel(GtkWidget *child, bool visible) {
    if (!child || !panel_stack) return;
    if (!visible) {
        if (panel_showing(child)) {
            gtk_widget_hide(panel_stack);
            if (trace) std::fprintf(stderr, "panel hidden\n");
            gtk_widget_grab_focus(current().view->edit.widget);
        }
        return;
    }
    gtk_widget_show_all(child);
    gtk_stack_set_visible_child(GTK_STACK(panel_stack), child);
    gtk_widget_show(panel_stack);
    if (trace) std::fprintf(stderr, "panel shown\n");
    GtkAllocation a;
    gtk_widget_get_allocation(body_paned, &a);
    const int height = a.height > 100 ? a.height : 600;
    if (gtk_paned_get_position(GTK_PANED(body_paned)) <= 0 || gtk_paned_get_position(GTK_PANED(body_paned)) >= height - 40)
        gtk_paned_set_position(GTK_PANED(body_paned), height * 62 / 100);
}

void Window::ensure_build_panel() {
    if (build_box) return;
    ensure_panel();
    build_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(build_box, "build-panel");
    auto *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(header, "panel-bar");
    build_title = gtk_label_new("Build");
    gtk_label_set_xalign(GTK_LABEL(build_title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(build_title), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(header), build_title, true, true, 0);
    auto *hint = gtk_label_new(("Double-click or " + keymap.label("next_result") + " to go to a problem · Ctrl+Break cancel").c_str());
    gtk_widget_set_name(hint, "panel-hint");
    gtk_box_pack_end(GTK_BOX(header), hint, false, false, 0);
    gtk_box_pack_start(GTK_BOX(build_box), header, false, false, 0);
    build_view = std::make_unique<Editor>();
    Editor &e = *build_view;
    Look look = settings.base.look;
    look.numbers = false;
    look.ruler = 0;
    look.guides = false;
    look.past_end = false;
    e.configure(look);
    e.colors(Language::Plain);
    e.send(SCI_SETZOOM, zoom);
    e.show_numbers(false, false);
    e.send(SCI_SETMARGINWIDTHN, symbol_margin, 0);
    e.send(SCI_SETUNDOCOLLECTION, 0);
    e.send(SCI_SETREADONLY, 1);
    e.send(SCI_SETCARETLINEVISIBLE, 1);
    e.send(SCI_SETCARETLINEVISIBLEALWAYS, 1);
    g_signal_connect(e.widget, SCINTILLA_NOTIFY, callback([](GtkWidget *, gint, SCNotification *n, Window *w) {
        if (n->nmhdr.code == SCN_DOUBLECLICK) w->build_jump_line(n->line);
    }), this);
    g_signal_connect(e.widget, "key-press-event", callback([](GtkWidget *, GdkEventKey *ev, Window *w) -> gboolean {
        if (ev->keyval == GDK_KEY_Return || ev->keyval == GDK_KEY_KP_Enter) {
            w->build_jump_line(w->build_view->line_of(w->build_view->send(SCI_GETCURRENTPOS)));
            return true;
        }
        if (ev->keyval == GDK_KEY_Escape) {
            w->show_build_panel(false, false);
            return true;
        }
        return false;
    }), this);
    if (trace) {
        // Where the text is on the screen, so tests can click a line.
        g_signal_connect(e.widget, "size-allocate", callback([](GtkWidget *widget, GdkRectangle *, Window *w) {
            int x = 0, y = 0, root_x = 0, root_y = 0;
            gtk_widget_translate_coordinates(widget, w->window, 0, 0, &x, &y);
            if (GdkWindow *top = gtk_widget_get_window(w->window)) gdk_window_get_origin(top, &root_x, &root_y);
            std::fprintf(stderr, "latex panel at x=%d y=%d line=%ld\n", x + root_x, y + root_y,
                         long(w->build_view->send(SCI_TEXTHEIGHT, 0)));
        }), this);
    }
    gtk_box_pack_start(GTK_BOX(build_box), e.widget, true, true, 0);
    gtk_stack_add_named(GTK_STACK(panel_stack), build_box, "build");
}

void Window::show_build_panel(bool visible, bool focus) {
    if (!visible) {
        show_panel(build_box, false);
        return;
    }
    ensure_build_panel();
    if (!build_shown && last_latex_root) build_shown = last_latex_root;
    if (build_shown) build_fill(*build_shown);
    // Showing the panel keeps the keyboard where it was.
    GtkWidget *had = gtk_window_get_focus(GTK_WINDOW(window));
    show_panel(build_box, true);
    if (focus) gtk_widget_grab_focus(build_view->widget);
    else if (had) gtk_widget_grab_focus(had);
    if (trace) std::fprintf(stderr, "latex panel shown focus=%d\n", focus ? 1 : 0);
}

void Window::toggle_build_panel() {
    if (panel_showing(build_box)) {
        show_build_panel(false, false);
        return;
    }
    if (!last_latex_root && !build_shown) {
        message("No build yet. Ctrl+B builds the main document.");
        return;
    }
    show_build_panel(true, false);
}

void Window::build_set_text(const std::string &text) {
    Editor &e = *build_view;
    e.send(SCI_SETREADONLY, 0);
    e.send(SCI_SETTEXT, 0, text);
    e.send(SCI_SETREADONLY, 1);
}

void Window::build_append(const std::string &chunk) {
    Editor &e = *build_view;
    const sptr_t length = e.send(SCI_GETLENGTH);
    const bool at_end = e.send(SCI_GETCURRENTPOS) == length;
    e.send(SCI_SETREADONLY, 0);
    e.send(SCI_APPENDTEXT, chunk.size(), reinterpret_cast<sptr_t>(chunk.data()));
    e.send(SCI_SETREADONLY, 1);
    if (at_end) {
        e.send(SCI_GOTOPOS, e.send(SCI_GETLENGTH));
    }
}

void Window::build_fill(LatexRoot &r) {
    ensure_build_panel();
    std::string title = r.main.filename().string();
    if (!r.engine.empty()) title += " · " + engine_name(r.engine);
    std::string text;
    build_lines.clear();
    int errors = 0, warnings = 0, boxes = 0;
    for (const auto &p : r.problems) {
        if (p.severity == 1) ++errors;
        else if (p.severity == 2) ++warnings;
        else ++boxes;
    }
    auto count = [](int n, const char *one, const char *many) {
        return std::to_string(n) + " " + (n == 1 ? one : many);
    };
    switch (r.state) {
    case LatexRoot::State::Running: title += " · building…"; break;
    case LatexRoot::State::Ok: title += " · built in " + seconds(r.finished_us - r.started_us); break;
    case LatexRoot::State::Failed: title += " · failed after " + seconds(r.finished_us - r.started_us); break;
    case LatexRoot::State::Cancelled: title += " · cancelled"; break;
    case LatexRoot::State::Missing: title += " · cannot build"; break;
    case LatexRoot::State::None: break;
    }
    if (r.state != LatexRoot::State::Running) {
        title += " · " + count(errors, "error", "errors") + ", " + count(warnings, "warning", "warnings") + ", " +
                 count(boxes, "note", "notes");
        for (size_t i = 0; i < r.problems.size(); ++i) {
            const BuildProblem &p = r.problems[i];
            std::string where;
            if (!p.file.empty()) {
                auto rel = p.file.lexically_relative(r.dir()).string();
                where = rel.empty() || rel.starts_with("..") ? display_path(p.file) : rel;
                if (p.line > 0) where += ":" + std::to_string(p.line);
                where += ": ";
            }
            std::string message = p.message;
            std::replace(message.begin(), message.end(), '\n', ' ');
            text += std::string(p.severity == 1 ? "✕ " : p.severity == 2 ? "⚠ " : "· ") + where + message +
                    (p.source == "LaTeX" ? "" : "  [" + p.source + "]") + "\n";
            build_lines.push_back({static_cast<int>(i)});
        }
        if (r.problems.empty() && r.state == LatexRoot::State::Ok) {
            text += "No problems.\n";
            build_lines.push_back({});
        }
        text += "\n";
        build_lines.push_back({});
        text += "──── latexmk output ────\n";
        build_lines.push_back({});
    }
    text += r.output_text;
    build_set_text(text);
    // Colour the locations and the separator.
    Editor &e = *build_view;
    const sptr_t length = e.send(SCI_GETLENGTH);
    for (int ind : {dim_indicator, error_indicator, warning_indicator}) {
        e.send(SCI_SETINDICATORCURRENT, ind);
        e.send(SCI_INDICATORCLEARRANGE, 0, length);
    }
    for (size_t line = 0; line < build_lines.size(); ++line) {
        const sptr_t start = e.send(SCI_POSITIONFROMLINE, line), end = e.send(SCI_GETLINEENDPOSITION, line);
        if (build_lines[line].problem < 0) {
            e.send(SCI_SETINDICATORCURRENT, dim_indicator);
            e.send(SCI_INDICATORFILLRANGE, start, end - start);
            continue;
        }
        const BuildProblem &p = r.problems[build_lines[line].problem];
        const sptr_t mark = e.send(SCI_POSITIONAFTER, start);
        e.send(SCI_SETINDICATORCURRENT, p.severity == 1 ? error_indicator : p.severity == 2 ? warning_indicator : dim_indicator);
        e.send(SCI_INDICATORFILLRANGE, start, mark - start);
    }
    gtk_label_set_text(GTK_LABEL(build_title), title.c_str());
    e.send(SCI_GOTOPOS, 0);
    if (trace) std::fprintf(stderr, "latex panel %s lines=%zu\n", title.c_str(), build_lines.size());
}

void Window::build_jump_line(sptr_t line) {
    if (line < 0 || static_cast<size_t>(line) >= build_lines.size() || build_lines[line].problem < 0 || !build_shown)
        return;
    build_cursor = static_cast<size_t>(line);
    latex_jump(*build_shown, build_lines[line].problem);
}

void Window::latex_jump(LatexRoot &r, int index) {
    if (index < 0 || static_cast<size_t>(index) >= r.problems.size()) return;
    const BuildProblem p = r.problems[index];
    if (p.file.empty()) {
        message(first_line(p.message));
        return;
    }
    if (trace) std::fprintf(stderr, "latex jump %s:%d\n", p.file.c_str(), p.line);
    // Follow the mark when the file is open: it moved with any edits since the build.
    if (BufferPtr b = find_buffer(p.file); b && b->ready) {
        for (const auto &d : b->diagnostics) {
            if (d.server != kBuildServer || d.raw["build"].integer(-1) != index || d.raw["root"].str() != r.main.string())
                continue;
            open_path(p.file);
            if (Group *g = group_showing(b.get())) {
                Editor &e = g->view->edit;
                e.send(SCI_SETSEL, d.start, d.end);
                e.send(SCI_VERTICALCENTRECARET);
                if (g->active >= 0) g->tabs[g->active].placed = true;
                gtk_widget_grab_focus(e.widget);
                if (trace) {
                    // Where the mark is on screen, for the hover test.
                    int x = 0, y = 0, root_x = 0, root_y = 0;
                    gtk_widget_translate_coordinates(e.widget, window, 0, 0, &x, &y);
                    if (GdkWindow *top = gtk_widget_get_window(window)) gdk_window_get_origin(top, &root_x, &root_y);
                    std::fprintf(stderr, "latex mark at x=%ld y=%ld line=%ld\n",
                                 long(x + root_x + e.send(SCI_POINTXFROMPOSITION, 0, d.start)),
                                 long(y + root_y + e.send(SCI_POINTYFROMPOSITION, 0, d.start)),
                                 long(e.send(SCI_TEXTHEIGHT, 0)));
                }
            }
            message(std::string(p.severity == 1 ? "error" : p.severity == 2 ? "warning" : "note") + ": " + first_line(p.message));
            return;
        }
    }
    if (!is_file(p.file)) {
        message(p.file.filename().string() + " is not a file: " + first_line(p.message));
        return;
    }
    open_path(p.file, std::max(1, p.line), 1);
    if (BufferPtr b = find_buffer(p.file)) {
        std::weak_ptr<Buffer> weak = b;
        auto focus = [this, weak] {
            if (auto buf = weak.lock())
                if (Group *g = group_showing(buf.get())) gtk_widget_grab_focus(g->view->edit.widget);
        };
        if (b->ready) focus();
        else b->when_ready.push_back(focus);
    }
    message(std::string(p.severity == 1 ? "error" : p.severity == 2 ? "warning" : "note") + ": " + first_line(p.message));
}

void Window::latex_step_problem(int direction) {
    LatexRoot *r = build_shown ? build_shown : last_latex_root;
    if (!r || r->problems.empty()) {
        message("No build problems.");
        return;
    }
    ensure_build_panel();
    if (build_shown != r) {
        build_shown = r;
        build_fill(*r);
    }
    const size_t n = build_lines.size();
    if (n == 0) return;
    size_t at = build_cursor < n ? build_cursor : direction > 0 ? n - 1 : 0;
    bool found = false;
    for (size_t step = 0; step < n; ++step) {
        at = (at + n + static_cast<size_t>(direction)) % n;
        // Errors and warnings first: notes are visited only when nothing else is left.
        if (build_lines[at].problem >= 0 && r->problems[build_lines[at].problem].severity <= 2) {
            found = true;
            break;
        }
    }
    if (!found) {
        for (size_t step = 0; step < n; ++step) {
            at = (at + n + static_cast<size_t>(direction)) % n;
            if (build_lines[at].problem >= 0) {
                found = true;
                break;
            }
        }
    }
    if (!found) return;
    build_cursor = at;
    if (panel_showing(build_box)) {
        build_view->send(SCI_GOTOLINE, static_cast<sptr_t>(at));
        build_view->send(SCI_SCROLLCARET);
    }
    latex_jump(*r, build_lines[at].problem);
}

// ── SyncTeX and the viewer ──────────────────────────────────────────────

namespace {
bool flatpak_app(const char *id) {
    const fs::path user = fs::path(g_get_home_dir()) / ".local/share/flatpak/app" / id;
    const fs::path system = fs::path("/var/lib/flatpak/app") / id;
    std::error_code ec;
    return fs::is_directory(user, ec) || fs::is_directory(system, ec);
}
}  // namespace

std::string Window::latex_viewer_kind() const {
    const std::string &v = settings.latex.viewer;
    if (!settings.latex.viewer_command.empty() && (v == "auto" || v == "command")) return "command";
    if (v != "auto") return v;
    if (!find_on_path("okular").empty()) return "okular";
    if (!find_on_path("flatpak").empty() && flatpak_app("org.kde.okular")) return "okular-flatpak";
    if (!find_on_path("zathura").empty()) return "zathura";
    return "default";
}

void Window::latex_forward_search(bool after_build) {
    Buffer *b = current().shown;
    if (!b || b->lang != Language::LaTeX) {
        if (!after_build) message("Forward search starts from a .tex file.");
        return;
    }
    const sptr_t line = current().view->edit.line_of(current().view->edit.send(SCI_GETCURRENTPOS)) + 1;
    const fs::path tex = b->path;
    latex_with_root(b, !after_build, [this, line, tex, after_build](LatexRoot &r) {
        const fs::path pdf = r.output(".pdf");
        if (!is_file(pdf)) {
            message("No PDF yet. Ctrl+B builds " + r.main.filename().string() + ".");
            return;
        }
        const bool synctex = is_file(r.output(".synctex.gz")) || is_file(r.output(".synctex"));
        const std::string kind = latex_viewer_kind();
        std::vector<std::string> argv;
        const std::string src = pdf.string() + "#src:" + std::to_string(line) + tex.string();
        std::string note;
        if (kind == "command") {
            gint count = 0;
            char **parts = nullptr;
            GError *error = nullptr;
            if (!g_shell_parse_argv(settings.latex.viewer_command.c_str(), &count, &parts, &error)) {
                message(std::string("viewer_command: ") + error->message);
                g_clear_error(&error);
                return;
            }
            for (gint i = 0; i < count; ++i) {
                std::string a = parts[i];
                auto replace = [&](const std::string &from, const std::string &to) {
                    for (size_t at = a.find(from); at != std::string::npos; at = a.find(from, at + to.size()))
                        a.replace(at, from.size(), to);
                };
                replace("{pdf}", pdf.string());
                replace("{line}", std::to_string(line));
                replace("{column}", "1");
                replace("{tex}", tex.string());
                argv.push_back(a);
            }
            g_strfreev(parts);
        } else if (kind == "okular") {
            argv = {"okular", "--unique", "--noraise", src};
        } else if (kind == "okular-flatpak") {
            argv = {"flatpak", "run", "org.kde.okular", "--unique", "--noraise", src};
        } else if (kind == "zathura") {
            argv = {"zathura", "--synctex-forward", std::to_string(line) + ":1:" + tex.string(), pdf.string()};
        } else {
            argv = {"gio", "open", pdf.string()};
            note = " Opened without SyncTeX: install Okular or zathura, or set viewer_command.";
        }
        if (argv.empty()) return;
        if (!synctex && kind != "default") note = " There is no SyncTeX data yet; build again to get it.";
        std::vector<char *> args;
        for (auto &a : argv) args.push_back(a.data());
        args.push_back(nullptr);
        GError *error = nullptr;
        const std::string cwd = r.dir().string();
        // The viewer runs in its own session, so it outlives STC and ignores its terminal.
        const bool ok = g_spawn_async(cwd.c_str(), args.data(), nullptr,
                                      static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                                                               G_SPAWN_STDERR_TO_DEV_NULL),
                                      [](gpointer) { setsid(); }, nullptr, nullptr, &error);
        if (trace) {
            std::string joined;
            for (const auto &a : argv) joined += " " + a;
            std::fprintf(stderr, "latex viewer kind=%s ok=%d argv=%s\n", kind.c_str(), ok ? 1 : 0, joined.c_str());
        }
        if (!ok) {
            message("Could not start the PDF viewer: " + std::string(error->message));
            g_clear_error(&error);
            return;
        }
        if (!after_build || !note.empty()) message("Showing line " + std::to_string(line) + " in " + pdf.filename().string() + "." + note);
        start_inverse_watch();
    });
}

fs::path Window::inverse_file() const {
    return state_dir / "inverse-search";
}

void Window::latex_inverse_setup() {
    const std::string kind = latex_viewer_kind();
    std::string command, where;
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    const std::string self = n > 0 ? std::string(exe, static_cast<size_t>(n)) : "stc";
    if (kind == "okular-flatpak") {
        // The sandbox cannot start STC; it appends the request to a file STC watches.
        command = "sh -c 'echo \"$1:$2\" >> " + quote_arg(inverse_file().string()) + "' sh %f %l";
        where = "Okular (Flatpak): Settings → Configure Okular → Editor → Editor: Custom Text Editor, and paste it "
                "as the Command.";
    } else if (kind == "okular") {
        command = quote_arg(self) + " %f:%l";
        where = "Okular: Settings → Configure Okular → Editor → Editor: Custom Text Editor, and paste it as the Command.";
    } else if (kind == "zathura") {
        command = "zathura -x " + quote_arg(quote_arg(self) + " %{input}:%{line}");
        where = "zathura: start it with -x and this command, or add set synctex-editor-command to zathurarc.";
    } else {
        command = quote_arg(self) + " FILE:LINE";
        where = "Your viewer: set its editor command to run STC with the file and line.";
    }
    GtkClipboard *clip = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(clip, command.c_str(), -1);
    start_inverse_watch();
    ensure_build_panel();
    build_shown = nullptr;
    build_lines.assign(8, {});
    build_set_text("Inverse search: Shift+click in the PDF to jump to the source line in STC.\n\n"
                   "1. Copy this command (it is already on the clipboard):\n\n    " + command + "\n\n2. In " + where +
                   "\n\nSTC does not change other programs' settings.\n");
    gtk_label_set_text(GTK_LABEL(build_title), "Inverse search setup");
    show_build_panel(true, false);
    if (trace) std::fprintf(stderr, "latex inverse setup kind=%s command=%s\n", kind.c_str(), command.c_str());
    message("Inverse search command copied to the clipboard; see the panel below.");
}

void Window::start_inverse_watch() {
    if (inverse_monitor) return;
    std::error_code ec;
    fs::create_directories(state_dir, ec);
    const fs::path path = inverse_file();
    // Requests written while STC was not running are old news.
    if (is_file(path) && wall_us() - mtime_us(path) > 30 * G_USEC_PER_SEC) fs::remove(path, ec);
    GFile *file = g_file_new_for_path(path.c_str());
    inverse_monitor = g_file_monitor_file(file, G_FILE_MONITOR_NONE, nullptr, nullptr);
    g_object_unref(file);
    if (!inverse_monitor) return;
    g_signal_connect(inverse_monitor, "changed", callback([](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent event, Window *w) {
        if (event != G_FILE_MONITOR_EVENT_CREATED && event != G_FILE_MONITOR_EVENT_CHANGED &&
            event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
            return;
        if (w->inverse_timer) return;
        // A moment for the writer to finish its line.
        w->inverse_timer = g_timeout_add(40, [](gpointer data) -> gboolean {
            auto *win = static_cast<Window *>(data);
            win->inverse_timer = 0;
            win->inverse_requests();
            return G_SOURCE_REMOVE;
        }, w);
    }), this);
    if (is_file(path)) inverse_requests();
}

void Window::inverse_requests() {
    const fs::path path = inverse_file();
    const fs::path taken = path.string() + ".reading-" + std::to_string(getpid());
    std::error_code ec;
    fs::rename(path, taken, ec);
    if (ec) return;
    auto text = read_disk(taken);
    fs::remove(taken, ec);
    if (!text) return;
    // The last complete request wins; earlier ones were passed by.
    std::string last;
    size_t pos = 0;
    while (pos < text->size()) {
        size_t end = text->find('\n', pos);
        if (end == std::string::npos) end = text->size();
        std::string line = text->substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) last = line;
        pos = end + 1;
    }
    const auto colon = last.rfind(':');
    if (colon == std::string::npos || colon == 0) return;
    fs::path file = last.substr(0, colon);
    const long line = std::strtol(last.c_str() + colon + 1, nullptr, 10);
    if (file.is_relative()) return;
    file = file.lexically_normal();
    if (trace) std::fprintf(stderr, "latex inverse %s:%ld\n", file.c_str(), line);
    // Every window watches for requests, and this one may be another's.
    if (is_file(file) && project_folder(file).empty() && !find_buffer(file)) {
        bool other = project_file::owner_of(state_dir, file).has_value();
        if (GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(app)); !other && bus && !project_file.empty()) {
            GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                          "org.freedesktop.DBus", "NameHasOwner",
                                                          g_variant_new("(s)", "io.github.stc.Editor"), nullptr,
                                                          G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
            if (reply) {
                gboolean owned = false;
                g_variant_get(reply, "(b)", &owned);
                other = owned;
                g_variant_unref(reply);
            }
        }
        if (other && launch({file.string() + ":" + std::to_string(std::max(1L, line))})) return;
    }
    if (!is_file(file)) {
        message("Inverse search: " + file.filename().string() + " was not found.");
        return;
    }
    open_path(file, std::max(1L, line), 1);
    gtk_window_present(GTK_WINDOW(window));
}

// ── Navigation ──────────────────────────────────────────────────────────

namespace {
// The command and argument around pos on its line: \name[...]{arg,arg2|...}.
struct ArgContext {
    std::string command;
    sptr_t start = -1;  // Start of the item being typed.
    sptr_t open = -1;   // The { position.
    std::string typed;
};

ArgContext arg_context(Editor &e, sptr_t pos) {
    ArgContext c;
    const sptr_t line = e.line_of(pos);
    const sptr_t line_start = e.send(SCI_POSITIONFROMLINE, line);
    const sptr_t from = std::max(line_start, pos - 400);
    std::string text(static_cast<size_t>(pos - from), '\0');
    if (pos > from) std::memcpy(text.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, from, pos - from)), text.size());
    // The innermost unclosed { before the caret.
    int depth = 0;
    sptr_t open = -1;
    for (sptr_t i = static_cast<sptr_t>(text.size()) - 1; i >= 0; --i) {
        const char ch = text[i];
        if (ch == '}') ++depth;
        else if (ch == '{') {
            if (depth == 0) {
                open = i;
                break;
            }
            --depth;
        }
    }
    if (open < 0) return c;
    // Back over optional arguments and a star to the command name.
    sptr_t k = open;
    while (k > 0 && (text[k - 1] == ' ')) --k;
    while (k > 0 && text[k - 1] == ']') {
        int d = 0;
        sptr_t j = k - 1;
        for (; j >= 0; --j) {
            if (text[j] == ']') ++d;
            else if (text[j] == '[' && --d == 0) break;
        }
        if (j < 0) return c;
        k = j;
        while (k > 0 && text[k - 1] == ' ') --k;
    }
    if (k > 0 && text[k - 1] == '*') --k;
    sptr_t name_end = k;
    while (k > 0 && g_ascii_isalpha(text[k - 1])) --k;
    if (k == 0 || text[k - 1] != '\\' || k == name_end) return c;
    c.command = text.substr(k, name_end - k);
    c.open = from + open;
    // The item: after the last comma.
    sptr_t item = static_cast<sptr_t>(text.size());
    while (item > open + 1 && text[item - 1] != ',') --item;
    while (item < static_cast<sptr_t>(text.size()) && text[item] == ' ') ++item;
    c.start = from + item;
    c.typed = text.substr(item);
    return c;
}

// The key under the caret inside \ref{…} or \cite{…}.
std::string key_at(Editor &e, sptr_t pos, std::string &command) {
    ArgContext c = arg_context(e, pos);
    if (c.open < 0) return {};
    command = c.command;
    sptr_t end = pos;
    const sptr_t length = e.send(SCI_GETLENGTH);
    while (end < length) {
        const char ch = static_cast<char>(e.send(SCI_GETCHARAT, end));
        if (ch == ',' || ch == '}' || ch == '\n' || ch == ' ') break;
        ++end;
    }
    std::string key;
    for (sptr_t p = c.start; p < end; ++p) key += static_cast<char>(e.send(SCI_GETCHARAT, p));
    return key;
}
}  // namespace

LatexIndex Window::latex_index(const LatexRoot &r) {
    LatexIndex index;
    const tex::Graph graph = tex::include_graph(r.main, [this](const fs::path &p) { return latex_read(p); });
    std::vector<fs::path> bibs;
    for (const auto &f : graph.files) {
        auto text = latex_read(f);
        if (!text) continue;
        tex::FileFacts facts = tex::scan(*text);
        for (auto &l : facts.labels) index.labels.push_back({std::move(l), f});
        for (auto &env : facts.environments) index.environments.push_back(env);
        for (const auto &bib : facts.bibliographies) {
            fs::path p = bib;
            if (p.extension() != ".bib") p += ".bib";
            p = p.is_absolute() ? p : (r.dir() / p).lexically_normal();
            if (std::find(bibs.begin(), bibs.end(), p) == bibs.end()) bibs.push_back(p);
        }
    }
    for (const auto &bib : bibs) {
        // Bibliographies can be large; parse each version once.
        BufferPtr open = find_buffer(bib);
        const std::string stamp = open && open->ready ? "r" + std::to_string(open->revision) + "-" + std::to_string(open->serial)
                                                      : "m" + std::to_string(mtime_us(bib));
        auto &cached = bib_cache[bib];
        if (cached.first != stamp) {
            auto text = latex_read(bib);
            cached = {stamp, text ? tex::scan_bib(*text) : std::vector<tex::BibEntry>{}};
        }
        for (const auto &entry : cached.second) index.entries.push_back({entry, bib});
    }
    return index;
}

void Window::latex_goto_definition() {
    Group &g = current();
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    std::string command;
    const std::string key = key_at(e, e.send(SCI_GETCURRENTPOS), command);
    if (key.empty() || (!cite_command(command) && !ref_command(command))) {
        message("Put the caret on a key in \\ref{…} or \\cite{…}.");
        return;
    }
    latex_with_root(b, true, [this, key, command](LatexRoot &r) {
        const LatexIndex index = latex_index(r);
        if (cite_command(command)) {
            for (const auto &[entry, file] : index.entries)
                if (entry.key == key) {
                    open_path(file, static_cast<sptr_t>(entry.line) + 1, 1);
                    return;
                }
            message("No bibliography entry " + key + ".");
        } else {
            for (const auto &[label, file] : index.labels)
                if (label.key == key) {
                    open_path(file, static_cast<sptr_t>(label.line) + 1, 1);
                    return;
                }
            message("No \\label{" + key + "}.");
        }
    });
}

// ── Completion and snippets ─────────────────────────────────────────────

void Window::latex_char_added(Group &g, int ch) {
    Editor &e = g.view->edit;
    if (e.send(SCI_AUTOCACTIVE) && completion_native && completion_buffer == g.shown) {
        if (ch == '}' || ch == ' ' || ch == '\n') {
            e.send(SCI_AUTOCCANCEL);
            return;
        }
        if (ch != ',') {
            completion_typed(g, nullptr);
            return;
        }
    }
    if (ch != '{' && ch != ',') return;
    const ArgContext c = arg_context(e, e.send(SCI_GETCURRENTPOS));
    if (c.open < 0) return;
    if (!cite_command(c.command) && !ref_command(c.command) && c.command != "begin" && c.command != "end") return;
    if (ch == ',' && (c.command == "begin" || c.command == "end")) return;
    // After this keystroke's frame.
    if (completion_timer) g_source_remove(completion_timer);
    completion_timer = g_timeout_add(1, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->completion_timer = 0;
        w->latex_complete(false);
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::latex_complete(bool asked) {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || b->lang != Language::LaTeX) return;
    Editor &e = g.view->edit;
    if (e.send(SCI_GETSELECTIONS) > 1) return;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    const gint64 asked_at = g_get_monotonic_time();
    std::vector<json::Value> items;
    sptr_t start = pos;
    // A command name being typed after a backslash.
    sptr_t word = pos;
    while (word > 0 && g_ascii_isalpha(static_cast<char>(e.send(SCI_GETCHARAT, word - 1)))) --word;
    const ArgContext c = arg_context(e, pos);
    auto finish = [&](const char *empty) {
        completion_items = std::move(items);
        completion_native = true;
        completion_server = nullptr;
        completion_buffer = b;
        completion_start = start;
        if (trace) std::fprintf(stderr, "completion items=%zu us=%ld\n", completion_items.size(),
                                long(g_get_monotonic_time() - asked_at));
        completion_typed(g, nullptr);
        if (asked && completion_shown.empty()) message(empty);
    };
    if (word > 0 && e.send(SCI_GETCHARAT, word - 1) == '\\' && (c.open < 0 || word > c.open)) {
        start = word;
        for (const auto &[name, body] : kCommands) items.push_back(completion_item(std::string("\\") + name, name, body));
        finish("No matching commands.");
        return;
    }
    if (c.open < 0) {
        if (asked) message("Completion works after \\ and inside \\cite{…}, \\ref{…} and \\begin{…}.");
        return;
    }
    start = c.start;
    if (c.command == "begin" || c.command == "end") {
        start = c.open + 1;
        if (c.command == "end") {
            // The innermost open environment first.
            const sptr_t from = std::max<sptr_t>(0, pos - 20000);
            std::string before(static_cast<size_t>(pos - from), '\0');
            std::memcpy(before.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, from, pos - from)), before.size());
            std::vector<std::string> open;
            for (size_t at = before.find('\\'); at != std::string::npos; at = before.find('\\', at + 1)) {
                const bool begins = before.compare(at, 7, "\\begin{") == 0, ends = before.compare(at, 5, "\\end{") == 0;
                if (!begins && !ends) continue;
                const size_t name = at + (begins ? 7 : 5);
                const size_t close = before.find('}', name);
                if (close == std::string::npos) break;
                const std::string env = before.substr(name, close - name);
                if (begins) open.push_back(env);
                else if (!open.empty() && open.back() == env) open.pop_back();
            }
            for (auto it = open.rbegin(); it != open.rend(); ++it) items.push_back(completion_item(*it, *it, "\x02" + *it));
        } else {
            std::set<std::string> seen;
            for (const auto &env : kEnvironments) {
                seen.insert(env.name);
                items.push_back(completion_item(env.name, env.name, std::string("\x01") + env.name));
            }
            // Environments the document defines.
            latex_with_root(b, false, [&](LatexRoot &r) {
                for (const auto &env : latex_index(r).environments)
                    if (seen.insert(env).second) items.push_back(completion_item(env, env, "\x01" + env));
            });
        }
        finish("No environments.");
        return;
    }
    if (!cite_command(c.command) && !ref_command(c.command)) {
        if (asked) message("No completions for \\" + c.command + ".");
        return;
    }
    bool rooted = false;
    latex_with_root(b, false, [&](LatexRoot &r) {
        rooted = true;
        const LatexIndex index = latex_index(r);
        if (cite_command(c.command)) {
            for (const auto &[entry, file] : index.entries) {
                std::string label = entry.key;
                std::string detail;
                if (!entry.author.empty()) {
                    std::string author = entry.author.substr(0, entry.author.find(" and "));
                    if (auto comma = author.find(','); comma != std::string::npos) author = author.substr(0, comma);
                    else if (auto space = author.rfind(' '); space != std::string::npos) author = author.substr(space + 1);
                    detail += author;
                }
                if (!entry.year.empty()) detail += (detail.empty() ? "" : " ") + entry.year;
                if (!entry.title.empty()) detail += (detail.empty() ? "" : ": ") + entry.title.substr(0, 60);
                if (!detail.empty()) label += "  — " + detail;
                json::Value item = completion_item(label, entry.key + " " + detail, entry.key);
                items.push_back(std::move(item));
            }
        } else {
            for (const auto &[l, file] : index.labels) {
                std::string label = l.key + "  — " + file.filename().string() + ":" + std::to_string(l.line + 1);
                items.push_back(completion_item(label, l.key, l.key));
            }
        }
    });
    if (!rooted) {
        if (asked) {
            LatexLookup found = latex_lookup(b->path);
            message(!found.options.empty() ? "Several documents include this file: use LaTeX: Set Main Document."
                                           : found.problem);
        }
        return;
    }
    finish(cite_command(c.command) ? "No bibliography entries found." : "No labels found.");
}

void Window::latex_completion_selected(Group &g) {
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    const sptr_t index = e.send(SCI_AUTOCGETCURRENT);
    if (!b || b != completion_buffer || index < 0 || static_cast<size_t>(index) >= completion_shown.size()) return;
    const json::Value item = completion_items[completion_shown[index]];
    e.send(SCI_AUTOCCANCEL);
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    sptr_t end = caret;
    const sptr_t length = e.send(SCI_GETLENGTH);
    std::string insert = item["insertText"].str();
    if (!insert.empty() && insert[0] == '\x02') {
        // \end{name}: finish the name and its brace.
        while (end < length && g_ascii_isalpha(static_cast<char>(e.send(SCI_GETCHARAT, end)))) ++end;
        if (end < length && e.send(SCI_GETCHARAT, end) == '}') ++end;
        insert = insert.substr(1) + "}";
    } else if (!insert.empty() && insert[0] == '\x01') {
        // An environment: finish \begin{name} and add its body and \end.
        const std::string env = insert.substr(1);
        while (end < length && g_ascii_isalpha(static_cast<char>(e.send(SCI_GETCHARAT, end)))) ++end;
        if (end < length && e.send(SCI_GETCHARAT, end) == '}') ++end;
        std::string body = "\n\t${0}\n";
        for (const auto &s : kEnvironments)
            if (env == s.name) body = s.body;
        insert = env + "}" + body + "\\end{" + env + "}";
    } else {
        // Replace the rest of the key or name under the caret.
        while (end < length) {
            const char ch = static_cast<char>(e.send(SCI_GETCHARAT, end));
            if (ch == ',' || ch == '}' || ch == ' ' || ch == '\n' || ch == '{' || ch == '[') break;
            ++end;
        }
    }
    insert_snippet(e, b, completion_start, end, insert);
    completion_items.clear();
    completion_shown.clear();
    completion_native = false;
    // \cite{ from a command completion goes straight on to the keys.
    const ArgContext c = arg_context(e, e.send(SCI_GETCURRENTPOS));
    if (c.open >= 0 && c.typed.empty() && (cite_command(c.command) || ref_command(c.command) || c.command == "begin")) {
        if (completion_timer) g_source_remove(completion_timer);
        completion_timer = g_timeout_add(1, [](gpointer data) -> gboolean {
            auto *w = static_cast<Window *>(data);
            w->completion_timer = 0;
            w->latex_complete(false);
            return G_SOURCE_REMOVE;
        }, this);
    }
}

void Window::insert_snippet(Editor &e, Buffer *b, sptr_t start, sptr_t end, const std::string &snippet) {
    // Indentation: the current line's, plus one step per tab in the snippet.
    const sptr_t line = e.line_of(start);
    const sptr_t line_start = e.send(SCI_POSITIONFROMLINE, line);
    std::string indent;
    for (sptr_t p = line_start; p < start; ++p) {
        const char ch = static_cast<char>(e.send(SCI_GETCHARAT, p));
        if (ch != ' ' && ch != '\t') break;
        indent += ch;
    }
    const std::string step = e.send(SCI_GETUSETABS) ? std::string("\t") : std::string(static_cast<size_t>(e.send(SCI_GETTABWIDTH)), ' ');
    std::string text;
    std::map<int, SnippetField> fields;
    for (size_t i = 0; i < snippet.size(); ++i) {
        const char ch = snippet[i];
        if (ch == '$' && i + 2 < snippet.size() && snippet[i + 1] == '{' && g_ascii_isdigit(snippet[i + 2])) {
            size_t j = i + 2;
            int number = 0;
            while (j < snippet.size() && g_ascii_isdigit(snippet[j])) number = number * 10 + (snippet[j++] - '0');
            std::string fallback;
            if (j < snippet.size() && snippet[j] == ':') {
                const size_t close = snippet.find('}', j);
                fallback = snippet.substr(j + 1, close - j - 1);
                j = close;
            }
            if (j < snippet.size() && snippet[j] == '}') {
                SnippetField f;
                f.start = static_cast<sptr_t>(text.size());
                text += fallback;
                f.end = static_cast<sptr_t>(text.size());
                fields.emplace(number, f);
                i = j;
                continue;
            }
        }
        if (ch == '\n') text += "\n" + indent;
        else if (ch == '\t') text += step;
        else text += ch;
    }
    e.send(SCI_BEGINUNDOACTION);
    e.send(SCI_SETTARGETRANGE, start, end);
    e.send(SCI_REPLACETARGET, text.size(), reinterpret_cast<sptr_t>(text.data()));
    e.send(SCI_ENDUNDOACTION);
    b->fields.clear();
    b->field = 0;
    for (const auto &[number, f] : fields)
        if (number > 0) b->fields.push_back({start + f.start, start + f.end});
    if (auto zero = fields.find(0); zero != fields.end()) b->fields.push_back({start + zero->second.start, start + zero->second.end});
    else if (!b->fields.empty()) b->fields.push_back({start + static_cast<sptr_t>(text.size()), start + static_cast<sptr_t>(text.size())});
    if (b->fields.empty()) {
        e.send(SCI_GOTOPOS, start + static_cast<sptr_t>(text.size()));
        return;
    }
    e.send(SCI_SETSEL, b->fields[0].start, b->fields[0].end);
    if (b->fields.size() == 1) b->fields.clear();  // Only an exit point: nothing to visit.
}

bool Window::next_field(int direction) {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || b->fields.empty()) return false;
    Editor &e = g.view->edit;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    sptr_t low = b->fields[0].start, high = b->fields[0].end;
    for (const auto &f : b->fields) {
        low = std::min(low, f.start);
        high = std::max(high, f.end);
    }
    // Left the snippet: Tab is a Tab again.
    if (caret < low || caret > high) {
        b->fields.clear();
        return false;
    }
    if (direction < 0 && b->field == 0) return true;
    b->field = direction > 0 ? b->field + 1 : b->field - 1;
    if (b->field >= b->fields.size()) {
        b->fields.clear();
        return true;
    }
    const SnippetField f = b->fields[b->field];
    e.send(SCI_SETSEL, f.start, f.end);
    if (b->field + 1 == b->fields.size()) b->fields.clear();  // The exit point ends the snippet.
    return true;
}

void Window::shift_positions(Buffer *b, const SCNotification *n) {
    const bool insert = n->modificationType & SC_MOD_INSERTTEXT;
    const sptr_t pos = n->position, length = n->length;
    auto move = [&](sptr_t &p, bool is_start) {
        if (insert) {
            if (p > pos || (p == pos && !is_start)) p += length;
        } else if (p >= pos + length) {
            p -= length;
        } else if (p > pos) {
            p = pos;
        }
    };
    for (auto &d : b->diagnostics) {
        move(d.start, true);
        move(d.end, false);
    }
    for (auto &f : b->fields) {
        move(f.start, true);
        move(f.end, false);
    }
}

// ── Spelling ────────────────────────────────────────────────────────────

Speller *Window::speller_for(Buffer *b) {
    std::string language = settings.latex.spell_language;
    // % !TEX spellcheck = de_DE in the first lines.
    if (b->doc) {
        with_doc(b, [&](Editor &e) {
            const sptr_t lines = std::min<sptr_t>(e.send(SCI_GETLINECOUNT), 20);
            for (sptr_t l = 0; l < lines; ++l) {
                const sptr_t s = e.send(SCI_POSITIONFROMLINE, l), t = e.send(SCI_GETLINEENDPOSITION, l);
                std::string text(static_cast<size_t>(t - s), '\0');
                if (t > s) std::memcpy(text.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, s, t - s)), text.size());
                std::string low = text;
                for (auto &c : low) c = static_cast<char>(g_ascii_tolower(c));
                const auto at = low.find("!tex spellcheck");
                if (low.find('%') == std::string::npos || at == std::string::npos) continue;
                const auto eq = text.find('=', at);
                if (eq == std::string::npos) continue;
                std::string value = text.substr(eq + 1);
                value.erase(0, value.find_first_not_of(" \t"));
                value.erase(value.find_last_not_of(" \t\r") + 1);
                if (!value.empty()) language = value;
                break;
            }
        });
    }
    if (language.empty()) return nullptr;
    auto it = spellers.find(language);
    if (it != spellers.end()) return it->second.get();
    std::string error;
    const gint64 t0 = g_get_monotonic_time();
    auto speller = Speller::open(language, error);
    if (trace) std::fprintf(stderr, "spell open %s ok=%d us=%ld\n", language.c_str(), speller ? 1 : 0,
                            long(g_get_monotonic_time() - t0));
    if (!speller) {
        message("Spellcheck is off: " + error);
    } else {
        // The personal word list, one word per line.
        if (auto words = read_disk(config_dir / "dictionary.txt")) {
            size_t pos = 0;
            while (pos < words->size()) {
                size_t end = words->find('\n', pos);
                if (end == std::string::npos) end = words->size();
                std::string w = words->substr(pos, end - pos);
                if (!w.empty() && w.back() == '\r') w.pop_back();
                if (!w.empty() && w[0] != '#') speller->accept(w);
                pos = end + 1;
            }
        }
    }
    return (spellers[language] = std::move(speller)).get();
}

void Window::schedule_spell(guint delay_ms) {
    if (!settings.latex.spellcheck || closed) return;
    if (spell_timer) g_source_remove(spell_timer);
    spell_timer = g_timeout_add_full(G_PRIORITY_LOW, delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->spell_timer = 0;
        w->spell_visible();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::spell_visible() {
    if (closed) return;
    if (!first_paint) {
        schedule_spell(50);
        return;
    }
    // Typing goes first: wait for a pause.
    if (g_get_monotonic_time() - last_typed_us < 250000) {
        schedule_spell(250);
        return;
    }
    const gint64 t0 = g_get_monotonic_time();
    size_t checked = 0, marked = 0;
    bool more = false;
    for (int gi = 0; gi < columns && gi < static_cast<int>(groups.size()); ++gi) {
        Group &g = *groups[gi];
        Buffer *b = g.shown;
        if (!b || b->lang != Language::LaTeX || !b->ready || b->reduced || b->results) continue;
        Speller *speller = speller_for(b);
        if (!speller) continue;
        Editor &e = g.view->edit;
        const sptr_t count = e.send(SCI_GETLINECOUNT);
        if (static_cast<sptr_t>(b->spell_lines.size()) != count || b->spell_generation != spell_generation) {
            b->spell_lines.assign(static_cast<size_t>(count), 0);
            b->spell_generation = spell_generation;
        }
        const sptr_t first = e.send(SCI_DOCLINEFROMVISIBLE, e.send(SCI_GETFIRSTVISIBLELINE));
        const sptr_t last = std::min<sptr_t>(count - 1, first + e.send(SCI_LINESONSCREEN) + 2);
        e.send(SCI_COLOURISE, 0, e.send(SCI_GETLINEENDPOSITION, last));
        // Environments whose contents are code rather than prose.
        static const char *const code_envs[] = {"minted", "comment", "Verbatim", "tikzpicture", "lstlisting",
                                                "verbatim", "alltt", "filecontents", "luacode", "pycode"};
        auto env_change = [&](const std::string &text, bool &inside) {
            for (const char *env : code_envs) {
                if (text.find(std::string("\\begin{") + env + "}") != std::string::npos) inside = true;
                if (text.find(std::string("\\end{") + env + "}") != std::string::npos) inside = false;
            }
        };
        auto line_text = [&](sptr_t l) {
            const sptr_t s = e.send(SCI_POSITIONFROMLINE, l), t = e.send(SCI_GETLINEENDPOSITION, l);
            std::string text(static_cast<size_t>(t - s), '\0');
            if (t > s) std::memcpy(text.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, s, t - s)), text.size());
            return text;
        };
        bool inside = false;
        for (sptr_t l = std::max<sptr_t>(0, first - 300); l < first; ++l) env_change(line_text(l), inside);
        e.send(SCI_SETINDICATORCURRENT, spell_indicator);
        for (sptr_t l = first; l <= last; ++l) {
            const std::string text = line_text(l);
            const bool was_inside = inside;
            env_change(text, inside);
            const uint64_t hash = (std::hash<std::string>{}(text) ^ (was_inside ? 0x9e3779b97f4a7c15ull : 0)) | 1;
            if (b->spell_lines[l] == hash) continue;
            if (g_get_monotonic_time() - t0 > kSpellBudgetUs) {
                more = true;
                break;
            }
            ++checked;
            const sptr_t s = e.send(SCI_POSITIONFROMLINE, l);
            e.send(SCI_INDICATORCLEARRANGE, s, static_cast<sptr_t>(text.size()));
            b->spell_lines[l] = hash;
            if (was_inside && inside) continue;
            std::vector<bool> skip(text.size(), false);
            for (size_t i = 0; i < text.size(); ++i) {
                const int style = static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, s + static_cast<sptr_t>(i)));
                skip[i] = style == SCE_L_MATH || style == SCE_L_MATH2 || style == SCE_L_COMMENT ||
                          style == SCE_L_COMMENT2 || style == SCE_L_VERBATIM || style == SCE_L_COMMAND ||
                          style == SCE_L_TAG || style == SCE_L_TAG2 ||
                          (style >= ink_first && style < ink_end && style != ink_emphasis &&
                           !(style == ink_mark && std::strchr("{}[]", text[i])));
            }
            for (const auto &w : tex::prose_words(text, skip)) {
                if (speller->check(std::string_view(text).substr(w.start, w.length))) continue;
                e.send(SCI_INDICATORFILLRANGE, s + static_cast<sptr_t>(w.start), static_cast<sptr_t>(w.length));
                ++marked;
            }
        }
    }
    if (trace && checked)
        std::fprintf(stderr, "spell lines=%zu marked=%zu us=%ld\n", checked, marked, long(g_get_monotonic_time() - t0));
    if (more) schedule_spell(10);
}

void Window::spell_suggest() {
    Group &g = current();
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    sptr_t at = caret;
    if (!e.send(SCI_INDICATORVALUEAT, spell_indicator, at) && at > 0 && e.send(SCI_INDICATORVALUEAT, spell_indicator, at - 1))
        --at;
    if (!b || !e.send(SCI_INDICATORVALUEAT, spell_indicator, at)) {
        message("No spelling problem at the caret.");
        return;
    }
    const sptr_t start = e.send(SCI_INDICATORSTART, spell_indicator, at);
    const sptr_t end = e.send(SCI_INDICATOREND, spell_indicator, at);
    std::string word(static_cast<size_t>(end - start), '\0');
    std::memcpy(word.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, start, end - start)), word.size());
    Speller *speller = speller_for(b);
    if (!speller) return;
    spell_target = {b->serial, start, end, word};
    spell_choices = speller->suggest(word);
    std::string list;
    for (const auto &s : spell_choices) list += s + "\n";
    list += "Add \"" + word + "\" to the dictionary\nIgnore \"" + word + "\"";
    e.send(SCI_AUTOCSETSEPARATOR, '\n');
    e.send(SCI_AUTOCSETORDER, SC_ORDER_CUSTOM);
    e.send(SCI_AUTOCSETMAXHEIGHT, 10);
    e.send(SCI_GOTOPOS, start);
    e.send(SCI_USERLISTSHOW, kSpellList, reinterpret_cast<sptr_t>(list.c_str()));
    if (trace) std::fprintf(stderr, "spell suggest word=%s count=%zu\n", word.c_str(), spell_choices.size());
}

void Window::spell_selected(Group &g, const SCNotification *n) {
    if (n->listType != kSpellList || !n->text) return;
    Buffer *b = g.shown;
    if (!b || b->serial != spell_target.serial) return;
    Editor &e = g.view->edit;
    const std::string choice = n->text;
    const std::string &word = spell_target.word;
    if (choice.starts_with("Add \"")) {
        std::error_code ec;
        fs::create_directories(config_dir, ec);
        std::ofstream out(config_dir / "dictionary.txt", std::ios::app);
        out << word << "\n";
        for (auto &[lang, s] : spellers)
            if (s) s->accept(word);
        ++spell_generation;
        message("Added \"" + word + "\" to " + display_path(config_dir / "dictionary.txt") + ".");
    } else if (choice.starts_with("Ignore \"")) {
        for (auto &[lang, s] : spellers)
            if (s) s->accept(word);
        ++spell_generation;
    } else {
        // The word must still be where it was.
        const sptr_t len = spell_target.end - spell_target.start;
        std::string now(static_cast<size_t>(std::max<sptr_t>(0, len)), '\0');
        if (len > 0 && spell_target.end <= e.send(SCI_GETLENGTH))
            std::memcpy(now.data(), reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, spell_target.start, len)), now.size());
        if (now != word) return;
        e.send(SCI_SETTARGETRANGE, spell_target.start, spell_target.end);
        e.send(SCI_REPLACETARGET, choice.size(), reinterpret_cast<sptr_t>(choice.data()));
        e.send(SCI_GOTOPOS, spell_target.start + static_cast<sptr_t>(choice.size()));
    }
    schedule_spell(1);
}

// ── Buffers ─────────────────────────────────────────────────────────────

void Window::latex_loaded(Buffer *b) {
    if (b->lang != Language::LaTeX && b->lang != Language::BibTeX) return;
    latex_mark(b);
    if (b->lang == Language::LaTeX) schedule_spell(50);
}

void Window::latex_saved(Buffer *b) {
    if (b->lang != Language::LaTeX) return;
    // Includes and root comments may have changed.
    for (auto &other : buffers)
        if (other->lang == Language::LaTeX && other->latex_root_known && latex_choice(other->path, "root").empty())
            other->latex_root_known = false;
    schedule_python_status();
}

}  // namespace stc
