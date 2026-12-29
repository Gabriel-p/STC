// Language servers for files that are not Python, as the [server NAME] sections
// of the settings have them. python.cpp keeps their text in step and shows what
// they say, as it does for ty and Ruff.
#include "app/window.hpp"

#include <algorithm>
#include <cstring>

namespace stc {
namespace {

constexpr guint kPauseMs = 120;  // Typing stops this long before STC asks for names.

bool word_char(int c) { return g_ascii_isalnum(c) || c == '_' || c >= 0x80; }

// The servers that "Set Up Language Servers" knows, with how to get them.
struct Known {
    const char *name, *command, *files, *about, *install;
};
constexpr Known kKnown[] = {
    {"texlab", "texlab", ".tex;.bib;.sty;.cls", "LaTeX and BibTeX", "https://github.com/latex-lsp/texlab/releases"},
    {"clangd", "clangd", ".c;.h;.cc;.cpp;.cxx;.hh;.hpp;.hxx", "C and C++", "sudo apt install clangd"},
    {"fortls", "fortls --hover_signature --use_signature_help", ".f;.for;.f77;.f90;.f95;.f03;.f08", "Fortran", "uv tool install fortls"},
    {"bash", "bash-language-server start", ".sh;.bash", "Shell scripts", "npm install -g bash-language-server"},
    {"json", "vscode-json-language-server --stdio", ".json;.jsonc", "JSON", "npm install -g vscode-langservers-extracted"},
    {"html", "vscode-html-language-server --stdio", ".html;.htm", "HTML", "npm install -g vscode-langservers-extracted"},
    {"css", "vscode-css-language-server --stdio", ".css;.scss;.less", "CSS", "npm install -g vscode-langservers-extracted"},
    {"marksman", "marksman server", ".md;.markdown", "Markdown", "https://github.com/artempyanykh/marksman/releases"},
    {"yaml", "yaml-language-server --stdio", ".yaml;.yml", "YAML", "npm install -g yaml-language-server"},
    {"taplo", "taplo lsp stdio", ".toml", "TOML", "cargo install --features lsp --locked taplo-cli"},
    {"rust-analyzer", "rust-analyzer", ".rs", "Rust", "rustup component add rust-analyzer"},
    {"gopls", "gopls", ".go", "Go", "go install golang.org/x/tools/gopls@latest"},
    {"typescript", "typescript-language-server --stdio", ".ts;.tsx;.js;.jsx;.mjs;.cjs", "JavaScript and TypeScript",
     "npm install -g typescript-language-server 'typescript@<7'"},
    {"lua", "lua-language-server", ".lua", "Lua", "https://github.com/LuaLS/lua-language-server/releases"},
};

// On PATH, or where the usual installers put a user's own programs: a desktop
// starts STC with a shorter PATH than a shell has.
fs::path program(const std::string &name) {
    const fs::path home = g_get_home_dir();
    const fs::path p = name.starts_with("~/") ? home / name.substr(2) : fs::path(name);
    if (p.is_absolute()) return is_executable(p) ? p : fs::path();
    if (const fs::path found = find_on_path(name); !found.empty()) return found;
    for (const auto &dir : {home / ".local/bin", home / ".cargo/bin", home / "go/bin"})
        if (is_executable(dir / name)) return dir / name;
    return {};
}

bool triggers(const LspClient *s, int ch) {
    const std::string one(1, static_cast<char>(ch));
    const auto &all = s->capabilities()["completionProvider"]["triggerCharacters"].a;
    return ch < 0x80 && std::any_of(all.begin(), all.end(), [&](const json::Value &t) { return t.str() == one; });
}

// The value of a dotted name such as texlab.chktex, as servers ask for them.
json::Value section_of(const json::Value &all, const std::string &name) {
    if (name.empty()) return all;
    if (all.has(name)) return all[name];
    const json::Value *at = &all;
    for (size_t from = 0; from <= name.size();) {
        const size_t end = std::min(name.find('.', from), name.size());
        at = &(*at)[std::string_view(name).substr(from, end - from)];
        from = end + 1;
    }
    return *at;
}

json::Value parsed(const std::string &text) {
    json::Value v;
    if (!text.empty()) json::parse(text, v);
    return v;
}

}  // namespace

// ── Which files and servers ─────────────────────────────────────────────

std::vector<ServerPrefs> Window::servers_for(const Buffer *b) const {
    std::vector<ServerPrefs> out;
    if (settings.servers.empty() || !b || b->path.empty() || b->lang == Language::Python || b->repl) return out;
    for (const auto &s : settings.servers)
        if (out.size() < 2 && s.serves(b->path)) out.push_back(s);
    return out;
}

bool Window::has_servers(const Buffer *b) const {
    return b && (b->lang == Language::Python || !servers_for(b).empty());
}

fs::path Window::server_root(const fs::path &file, const std::vector<ServerPrefs> &servers) const {
    const fs::path folder = file.parent_path(), project = project_folder(folder), home = g_get_home_dir();
    std::error_code ec;
    for (fs::path dir = folder; dir != home && dir != dir.root_path(); dir = dir.parent_path()) {
        for (const auto &s : servers)
            for (const auto &name : s.root_files)
                if (fs::exists(dir / name, ec)) return dir;
        if (dir == project || (project.empty() && fs::exists(dir / ".git", ec))) return dir;
    }
    return project.empty() ? folder : project;
}

PythonWorkspace &Window::general_workspace(const fs::path &root, std::vector<ServerPrefs> servers) {
    for (auto &ws : workspaces)
        if (ws->root == root && ws->general == servers) return *ws;
    workspaces.push_back(std::make_unique<PythonWorkspace>());
    PythonWorkspace &ws = *workspaces.back();
    ws.root = root;
    ws.general = std::move(servers);
    start_general_servers(ws);
    return ws;
}

void Window::start_general_servers(PythonWorkspace &ws) {
    for (int i = 0; i < 2; ++i) {
        ws.servers[i].reset();
        ws.opened[i].clear();
        ws.missing[i].clear();
        ws.tool_path[i].clear();
    }
    for (int i = 0; i < static_cast<int>(ws.general.size()); ++i) {
        const ServerPrefs &prefs = ws.general[static_cast<size_t>(i)];
        const fs::path tool = program(prefs.argv[0]);
        if (tool.empty()) {
            ws.missing[i] = prefs.name + ": there is no program " + prefs.argv[0] + ". “Set Up Language Servers” says how to install the known ones.";
            note(prefs.name, "There is no program " + prefs.argv[0] + ".", true);
            continue;
        }
        LspClient::Spec spec;
        spec.name = prefs.name;
        spec.process.argv = prefs.argv;
        spec.process.argv[0] = tool.string();
        spec.process.cwd = ws.root.string();
        spec.root_uri = file_uri(ws.root.string());
        spec.root_name = ws.root.filename().string();
        spec.init_options = parsed(prefs.init_options);
        spec.configuration = [all = parsed(prefs.settings)](const std::string &section) { return section_of(all, section); };
        launch_server(ws, i, tool, std::move(spec));
    }
    if (trace)
        std::fprintf(stderr, "servers root=%s first=%s second=%s\n", ws.root.c_str(), ws.tool_path[0].c_str(), ws.tool_path[1].c_str());
}

void Window::retrack_servers() {
    hide_signature();
    signature_server = completion_server = hover_server = nullptr;
    completion_id = hover_id = 0;
    for (auto &b : buffers)
        if (general(b.get())) python_untrack(b.get());
    std::erase_if(workspaces, [](const std::unique_ptr<PythonWorkspace> &ws) {
        if (ws->general.empty()) return false;
        for (auto &s : ws->servers)
            if (s) s->stop();  // Answers whoever still waits.
        return true;
    });
    for (auto &b : buffers) {
        python_track(b.get());
        if (b->doc) draw_diagnostics(b.get());  // With room for them, or without.
    }
}

LspClient *Window::server_for(const Buffer *b, const char *needs) {
    if (!b || !b->workspace) return nullptr;
    for (const auto &s : b->workspace->servers) {
        if (s && s->ready() && s->supports(needs)) return s.get();
        if (!general(b)) break;  // Ruff does not speak for the type checker.
    }
    return nullptr;
}

// ── Typing and saving ───────────────────────────────────────────────────

void Window::server_char_added(Group &g, int ch) {
    LspClient *s = server_for(g.shown, "completionProvider");
    if (!s) return;
    Editor &e = g.view->edit;
    const bool word = word_char(ch), trigger = triggers(s, ch);
    if (e.send(SCI_AUTOCACTIVE)) {
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
            e.send(SCI_AUTOCCANCEL);
        } else {
            completion_typed(g);  // Closes the list when nothing in it has this.
            if (e.send(SCI_AUTOCACTIVE) && !completion_incomplete) return;
        }
    }
    if (!word && !trigger) return;
    if (completion_timer) g_source_remove(completion_timer);
    completion_timer = g_timeout_add(trigger ? 1 : kPauseMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->completion_timer = 0;
        w->server_complete(false);
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::server_complete(bool asked) {
    Buffer *b = current().shown;
    Editor &e = current().view->edit;
    LspClient *s = server_for(b, "completionProvider");
    if (!s) {
        if (asked) python_buffer(&s, true, "completionProvider");  // Says why.
        return;
    }
    if (e.send(SCI_GETSELECTIONS) > 1) return;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    auto at = [&](sptr_t p) { return static_cast<int>(static_cast<unsigned char>(e.send(SCI_GETCHARAT, p))); };
    sptr_t start = pos;
    while (start > 0 && word_char(at(start - 1))) --start;
    const bool trigger = start == pos && pos > 0 && triggers(s, at(pos - 1));
    if (!asked) {
        const auto &ws = *b->workspace;
        if (!ws.general[s == ws.servers[0].get() ? 0 : 1].auto_complete) return;
        if (b->lang == Language::LaTeX && !latex_asks_server(e, pos)) return;
        if (!trigger && (start == pos || g_ascii_isdigit(at(start)))) return;
    }
    json::Value context = json::Value::object({{"triggerKind", 1}});
    if (trigger && !asked)
        context = json::Value::object({{"triggerKind", 2}, {"triggerCharacter", std::string(1, static_cast<char>(at(pos - 1)))}});
    lsp_flush(b);
    request_completion(b, s, start, asked, std::move(context));
}

// Some servers check a file only when it is saved.
void Window::server_saved(Buffer *b) {
    if (!general(b)) return;
    lsp_flush(b);
    if (!b->workspace) return;  // It is no longer valid UTF-8.
    PythonWorkspace &ws = *b->workspace;
    for (int i = 0; i < 2; ++i) {
        LspClient *s = ws.servers[i].get();
        if (!s || !ws.opened[i].count(b)) continue;
        const json::Value &sync = s->capabilities()["textDocumentSync"];
        if (!sync.is_number() && !sync["save"].truthy()) continue;
        json::Value params = json::Value::object({{"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})}});
        if (sync["save"]["includeText"].truthy()) with_doc(b, [&](Editor &e) { params.set("text", e.text()); });
        s->notify("textDocument/didSave", std::move(params));
    }
}

// ── Choosing them ───────────────────────────────────────────────────────

// What a click on their names at the bottom offers.
void Window::server_menu() {
    Buffer *b = current().shown;
    if (!general(b)) return;
    std::string names;
    for (const auto &s : b->workspace->general) names += (names.empty() ? "" : " and ") + s.name;
    palette_items.clear();
    palette_items.push_back({"Show problems in this file", names, [this] { show_diagnostic_list(); }});
    palette_items.push_back({"Restart " + names, "for " + display_path(b->workspace->root), [this, b] {
        if (current().shown != b || !general(b)) return;
        restart_python_servers(*b->workspace);
        message("Restarted the language servers.");
    }});
    palette_items.push_back({"Show their log", "what they said, for when they fail", [this] { show_python_log(); }});
    palette_items.push_back({"Set up language servers…", "add others or change these", [this] { set_up_servers(); }});
    show_items(names);
}

void Window::set_up_servers() {
    palette_items.clear();
    // Those for the file shown first.
    const Buffer *b = current().shown;
    std::vector<const Known *> all;
    for (const auto &k : kKnown) all.push_back(&k);
    if (b && !b->path.empty())
        std::stable_partition(all.begin(), all.end(), [&](const Known *k) {
            const std::string ending = b->path.extension().string();
            return !ending.empty() && (std::string(k->files) + ";").find(ending + ";") != std::string::npos;
        });
    for (const Known *k : all) {
        const std::string section = "server " + std::string(k->name), command = k->command, install = k->install;
        const std::string name = command.substr(0, command.find(' '));
        const auto mine = std::find_if(settings.servers.begin(), settings.servers.end(), [&](const ServerPrefs &s) { return s.name == k->name || fs::path(s.argv[0]).filename() == name; });
        const bool set = mine != settings.servers.end(), found = !program(set ? mine->argv[0] : name).empty();
        palette_items.push_back({std::string(k->about) + (set ? "  ✓" : ""), name + (set && found ? " · in your settings" : found ? " · installed" : " · not installed"),
                                 [this, k, section, command, install, name, set, found] {
            if (!found) {
                const bool link = install.starts_with("https://");
                if (ask(name + " is not installed", std::string("STC does not install it. ") +
                            (link ? "Download it for your system from this page and put the program in ~/.local/bin:\n\n    "
                                  : "Run this in a terminal:\n\n    ") + install +
                            "\n\nThen choose it here again.",
                        {{"_Cancel", 0}, {link ? "C_opy Address" : "C_opy Command", 1}}, 0) != 1)
                    return;
                gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), install.c_str(), -1);
                return message("Copied: " + install);
            }
            if (set) {  // It may have been installed since, or have failed.
                retrack_servers();
                return message(name + " is set up already: see [server …] in settings-user.ini.");
            }
            if (change_settings({{section, "command", command}, {section, "files", k->files}}))
                message(name + " is set up for " + k->about + ": see [" + section + "] in settings-user.ini.");
        }});
        palette_items.back().also = name;
    }
    palette_items.push_back({"Another one…", "write its [server NAME] section, explained at the end of the defaults", [this] { open_settings(""); }});
    show_items("Language servers: errors, names and definitions for other kinds of files");
}

}  // namespace stc
