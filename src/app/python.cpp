// Python language services: environments, ty or Pyright, Ruff, document sync,
// diagnostics, completion, hover, navigation, formatting and code actions.
#include "app/window.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace stc {
namespace {

constexpr size_t kCompletionLimit = 300;
constexpr int kRequestTimeoutMs = 10000;
constexpr int kHoverFixesMs = 400;
constexpr size_t kMostHoverFixes = 6;
// didChange waits this long after an edit, and at most kSyncMaxDelayMs in a burst.
constexpr guint kSyncDelayMs = 80;
constexpr gint64 kSyncMaxDelayMs = 400;
// Language servers start this long after the first frame.
constexpr gint64 kServerStartDelayMs = 200;
// New diagnostics are drawn once typing has paused this long.
constexpr gint64 kDiagnosticsQuietMs = 300;

int indicator_for(int severity) {
    return severity <= 1 ? error_indicator : severity == 2 ? warning_indicator : info_indicator;
}

int marker_for(int severity) {
    return severity <= 1 ? error_marker : severity == 2 ? warning_marker : info_marker;
}

const char *severity_name(int severity) {
    return severity <= 1 ? "error" : severity == 2 ? "warning" : severity == 3 ? "info" : "hint";
}

// Markdown from a server, reduced to readable plain text for a card.
std::string plain_text(const std::string &markdown) {
    std::string out;
    std::string line;
    size_t start = 0;
    while (start <= markdown.size()) {
        size_t end = markdown.find('\n', start);
        if (end == std::string::npos) end = markdown.size();
        line = markdown.substr(start, end - start);
        start = end + 1;
        if (line.rfind("```", 0) == 0) continue;  // Code fences.
        if (line == "---") line = "";
        while (!line.empty() && line[0] == '#') line.erase(0, 1);
        std::string clean;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size() && std::strchr("\\`*_{}[]()#+-.!<>&", line[i + 1])) {
                clean += line[++i];
            } else if (line.compare(i, 2, "**") == 0) {
                ++i;  // Bold markers.
            } else if (line[i] == '`') {
                // Inline code markers.
            } else if (line.compare(i, 6, "&nbsp;") == 0) {
                clean += ' ';
                i += 5;
            } else if (line.compare(i, 4, "&lt;") == 0 || line.compare(i, 4, "&gt;") == 0) {
                clean += line[i + 1] == 'l' ? '<' : '>';
                i += 3;
            } else if (line.compare(i, 5, "&amp;") == 0) {
                clean += '&';
                i += 4;
            } else {
                clean += line[i];
            }
        }
        out += clean + "\n";
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    while (out.find("\n\n\n") != std::string::npos) out.replace(out.find("\n\n\n"), 3, "\n\n");
    return out;
}

// The code a hover answer opens with, and the text after it.
struct HoverText {
    std::string code, docs;
};

HoverText hover_text(const json::Value &contents) {
    std::string text;
    auto add = [&](const std::string &part) { text += (text.empty() ? "" : "\n") + part; };
    auto one = [&](const json::Value &v) {
        if (v.is_string()) add(v.str());
        else if (v.has("language")) add("```" + v["language"].str() + "\n" + v["value"].str() + "\n```");
        else add(v["value"].str());
    };
    if (contents.is_array()) for (const auto &part : contents.a) one(part);
    else one(contents);
    HoverText out;
    size_t p = 0;
    while (p < text.size()) {
        const size_t from = text.find_first_not_of(" \n\r", p);
        if (from == std::string::npos || text.compare(from, 3, "```") != 0) break;
        const size_t body = text.find('\n', from);
        const size_t end = body == std::string::npos ? body : text.find("\n```", body);
        if (end == std::string::npos) break;
        if (end > body) out.code += (out.code.empty() ? "" : "\n") + text.substr(body + 1, end - body - 1);
        const size_t next = text.find('\n', end + 1);
        p = next == std::string::npos ? text.size() : next + 1;
    }
    out.docs = plain_text(text.substr(p));
    out.docs.erase(0, std::min(out.docs.find_first_not_of("\n "), out.docs.size()));
    return out;
}

std::string version_of(const fs::path &python, const fs::path &cfg) {
    std::ifstream in(cfg);
    std::string line;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        key.erase(key.find_last_not_of(" \t") + 1);
        if (key != "version" && key != "version_info") continue;
        std::string value = line.substr(eq + 1);
        value.erase(0, value.find_first_not_of(" \t"));
        // Keep major.minor.
        const auto dot = value.find('.');
        const auto second = dot == std::string::npos ? std::string::npos : value.find('.', dot + 1);
        return second == std::string::npos ? value : value.substr(0, second);
    }
    std::error_code ec;
    const std::string name = fs::canonical(python, ec).filename().string();
    if (name.rfind("python", 0) == 0 && name.size() > 6) return name.substr(6);
    return "";
}

// Not a problem of a build, which stays while the servers restart.
bool from_server(const Diagnostic &d) { return d.server < 2; }

bool word_char(int c) {
    return g_ascii_isalnum(c) || c == '_' || c >= 0x80;
}

std::string lower(std::string s) {
    for (auto &c : s) c = g_ascii_tolower(c);
    return s;
}

// Case-insensitive subsequence match, with prefix matches ranked first.
int match_rank(const std::string &candidate, const std::string &typed) {
    if (typed.empty()) return 1;
    const std::string c = lower(candidate), t = lower(typed);
    if (candidate == typed) return 4;
    if (c.rfind(t, 0) == 0) return candidate.rfind(typed, 0) == 0 ? 3 : 2;
    size_t at = 0;
    for (char ch : t) {
        at = c.find(ch, at);
        if (at == std::string::npos) return 0;
        ++at;
    }
    return 1;
}

}  // namespace

std::string Window::doc_text(const json::Value &documentation) {
    std::string text = documentation.is_string() ? documentation.str()
                       : documentation["kind"].str() == "markdown" ? plain_text(documentation["value"].str()) : documentation["value"].str();
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    return text;
}

std::string PythonEnv::label(const fs::path &root) const {
    std::string where;
    if (venv) {
        std::error_code ec;
        const auto rel = fs::relative(prefix, root, ec);
        where = !ec && !rel.empty() && rel.native()[0] != '.' ? rel.string()
                : !ec && rel.string().rfind(".venv", 0) == 0 ? rel.string()
                : prefix.filename().string();
    } else {
        where = "system";
    }
    return "Python" + (version.empty() ? std::string() : " " + version) + " · " + where;
}

// ── Environments and servers ────────────────────────────────────────────

void Window::load_python_state() {
    if (python_state_loaded) return;
    python_state_loaded = true;
    GKeyFile *key = g_key_file_new();
    if (g_key_file_load_from_file(key, (state_dir / "python.ini").c_str(), G_KEY_FILE_NONE, nullptr)) {
        gsize groups_count = 0;
        char **roots = g_key_file_get_groups(key, &groups_count);
        for (gsize i = 0; i < groups_count; ++i) {
            for (const char *name : {"interpreter", "checker", "trusted", "copilot"}) {
                if (char *value = g_key_file_get_string(key, roots[i], name, nullptr)) {
                    python_choices[std::string(roots[i]) + "|" + name] = value;
                    g_free(value);
                }
            }
        }
        g_strfreev(roots);
    }
    g_key_file_free(key);
}

void Window::save_python_choice(const fs::path &root, const std::string &name, const std::string &value) {
    load_python_state();
    python_choices[root.string() + "|" + name] = value;
    GKeyFile *key = g_key_file_new();
    const auto file = state_dir / "python.ini";
    g_key_file_load_from_file(key, file.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    if (value.empty()) g_key_file_remove_key(key, root.c_str(), name.c_str(), nullptr);
    else g_key_file_set_string(key, root.c_str(), name.c_str(), value.c_str());
    std::error_code ec;
    fs::create_directories(state_dir, ec);
    GError *error = nullptr;
    if (!g_key_file_save_to_file(key, file.c_str(), &error)) {
        message(std::string("Could not save the Python choice: ") + error->message);
        g_clear_error(&error);
    }
    g_key_file_free(key);
}

fs::path Window::python_root(const fs::path &file) const {
    const fs::path folder = file.parent_path();
    if (const fs::path root = project_folder(folder); !root.empty()) {
        // A part of the project with its own environment is a root itself,
        // so the language servers use the interpreter that F5 does.
        for (fs::path dir = folder; dir != root && dir.has_relative_path(); dir = dir.parent_path())
            if (is_executable(dir / ".venv/bin/python")) return dir;
        return root;
    }
    const char *home = g_get_home_dir();
    std::error_code ec;
    for (fs::path dir = folder; !dir.empty(); dir = dir.parent_path()) {
        if (dir == home || dir == dir.root_path()) break;
        for (const char *marker : {"pyproject.toml", "setup.py", "setup.cfg", ".git", ".venv", "ty.toml", "ruff.toml"})
            if (fs::exists(dir / marker, ec)) return dir;
        if (dir.parent_path() == dir) break;
    }
    return folder;
}

namespace {
bool inside(const fs::path &path, const fs::path &root) {
    const auto rel = path.lexically_normal().lexically_relative(root.lexically_normal());
    return !rel.empty() && rel.native().rfind("..", 0) != 0;
}
}  // namespace

// A choice made for this root, or for the open project it is in.
std::string Window::python_choice(const fs::path &root, const std::string &name) const {
    for (const fs::path &r : {root, project_folder(root)}) {
        if (r.empty() || (r != root && !inside(root, r))) continue;
        auto it = python_choices.find(r.string() + "|" + name);
        if (it != python_choices.end() && !it->second.empty()) return it->second;
    }
    return {};
}

// The order is the pythonREPL package's, after a choice made for the project:
// the python_venv_path setting, the nearest .venv in the folder or above it,
// then python3 on PATH.
PythonEnv Window::resolve_python(const fs::path &folder, const std::string &search_path) {
    load_python_state();
    std::string problem;
    auto make = [&](const fs::path &python, const char *origin) {
        PythonEnv env;
        env.python = python;
        env.origin = origin;
        env.problem = problem;
        std::error_code ec;
        const fs::path cfg = python.parent_path().parent_path() / "pyvenv.cfg";
        if (fs::exists(cfg, ec)) {
            env.venv = true;
            env.prefix = python.parent_path().parent_path();
        } else {
            env.prefix = fs::canonical(python, ec).parent_path().parent_path();
        }
        env.version = version_of(python, cfg);
        return env;
    };
    if (!folder.empty()) {
        const std::string chosen = python_choice(python_root(folder / "x.py"), "interpreter");
        if (!chosen.empty() && is_executable(chosen)) return make(chosen, "selected for this project");
    }
    if (const std::string &set = settings.python.python_venv_path; !set.empty()) {
        const fs::path venv = set[0] == '~' ? fs::path(g_get_home_dir()) / set.substr(std::min<size_t>(2, set.size()))
                                            : fs::path(set);
        // The environment's folder, or the Python in it.
        for (const fs::path &python : {venv / "bin/python", venv})
            if (venv.is_absolute() && is_executable(python)) {
                PythonEnv env = make(python, "python_venv_path setting");
                env.named = true;
                return env;
            }
        problem = "python_venv_path: " + (venv / "bin/python").string() + " is not an executable file; it was ignored.";
    }
    for (fs::path dir = folder; !dir.empty(); dir = dir.parent_path()) {
        if (is_executable(dir / ".venv/bin/python")) {
            PythonEnv env = make(dir / ".venv/bin/python", "auto-detected");
            env.detected = true;
            return env;
        }
        if (dir == dir.root_path()) break;
    }
    for (const char *name : {"python3", "python"}) {
        fs::path found;
        for (size_t start = 0; start < search_path.size() && found.empty();) {
            const size_t end = std::min(search_path.find(':', start), search_path.size());
            const fs::path dir = search_path.substr(start, end - start);
            if (dir.is_absolute() && is_executable(dir / name)) found = dir / name;
            start = end + 1;
        }
        if (search_path.empty()) found = find_on_path(name);
        if (!found.empty()) return make(found, "from PATH");
    }
    PythonEnv none;
    none.origin = "missing";
    none.problem = problem;
    return none;
}

bool Window::python_trusted(const fs::path &root) const {
    return settings.python.venv_tools == "always" || python_choice(root, "trusted") == "true";
}

fs::path Window::find_tool(const std::string &name, PythonWorkspace &ws, const std::string &setting) const {
    if (!setting.empty()) {
        const fs::path p = setting.starts_with("~/") ? fs::path(g_get_home_dir()) / setting.substr(2) : fs::path(setting);
        if (p.is_absolute()) return is_executable(p) ? p : fs::path();
        return find_on_path(setting);
    }
    std::vector<fs::path> candidates;
    if (ws.env.venv) candidates.push_back(ws.env.prefix / "bin" / name);
    candidates.push_back(ws.root / ".venv/bin" / name);
    // A cloned project could ship any program under these names. Its own tools
    // run only after the user picks an interpreter for it.
    const bool trusted = python_trusted(ws.root);
    for (const auto &c : candidates) {
        if (!is_executable(c)) continue;
        const bool detected = ws.env.detected && c.parent_path().parent_path() == ws.env.prefix;
        // Naming an environment in the settings allows what is in it.
        const bool named = ws.env.named && c.parent_path().parent_path() == ws.env.prefix;
        if (trusted || named || !(detected || inside(c, ws.root))) return c;
        if (ws.untrusted.find(c.string()) == std::string::npos)
            ws.untrusted += (ws.untrusted.empty() ? "" : ", ") + display_path(c);
    }
    if (auto found = find_on_path(name); !found.empty()) return found;
    const fs::path home = g_get_home_dir();
    for (const auto &c : {home / ".local/bin" / name, home / ".cargo/bin" / name})
        if (is_executable(c)) return c;
    return {};
}

PythonWorkspace &Window::python_workspace(const fs::path &root) {
    for (auto &ws : workspaces)
        if (ws->root == root && ws->general.empty()) return *ws;
    auto ws = std::make_unique<PythonWorkspace>();
    ws->root = root;
    workspaces.push_back(std::move(ws));
    PythonWorkspace &w = *workspaces.back();
    start_python_servers(w);
    return w;
}

// Starts it and has its news arrive where they belong.
void Window::launch_server(PythonWorkspace &ws, int which, const fs::path &tool, LspClient::Spec spec) {
    ws.tool_path[which] = tool;
    auto client = std::make_unique<LspClient>(std::move(spec));
    LspClient *raw = client.get();
    PythonWorkspace *w = &ws;
    client->on_note = [this, raw, root = ws.root.filename().string()](const std::string &line) {
        // A failure is also said at the bottom, in the same words.
        if (line == raw->problem()) return;
        const std::string said = line.starts_with("Started") ? line.substr(0, line.size() - 1) + " for " + root + "." : line;
        note(raw->name(), said, line.find("exited") != std::string::npos || line.find("killed") != std::string::npos);
    };
    client->on_ready = [this, w, which, raw] {
        w->opened[which].clear();
        if (!w->general.empty() && !w->general[static_cast<size_t>(which)].settings.empty()) {
            json::Value all;
            json::parse(w->general[static_cast<size_t>(which)].settings, all);
            raw->notify("workspace/didChangeConfiguration", json::Value::object({{"settings", all}}));
        }
        for (auto &b : buffers)
            if (b->workspace == w) open_in_server(*w, which, b.get());
        schedule_python_status();
    };
    client->on_state = [this, w, which, raw] {
        if (!raw->ready()) w->opened[which].clear();
        if (raw->state() == LspClient::State::Failed || raw->state() == LspClient::State::Off)
            clear_diagnostics(*w, which);
        if (raw->state() == LspClient::State::Failed && !raw->problem().empty()) message(raw->problem());
        schedule_python_status();
    };
    client->on_notification = [this, w, which, raw](const std::string &method, const json::Value &params) {
        if (method == "textDocument/publishDiagnostics") {
            publish_diagnostics(*w, which, params);
        } else if (method == "window/showMessage" && params["type"].integer() <= 2) {
            message(raw->name() + ": " + first_line(params["message"].str()));
        } else if (method == "window/showMessage" || (method == "window/logMessage" && params["type"].integer() <= 2)) {
            note(raw->name(), first_line(params["message"].str()), params["type"].integer() == 1);
        }
    };
    client->on_apply_edit = [this, raw](const json::Value &edit) { return apply_workspace_edit(edit, raw->utf8()); };
    ws.servers[which] = std::move(client);
    raw->start();
}

void Window::start_python_servers(PythonWorkspace &ws) {
    if (!ws.general.empty()) return start_general_servers(ws);
    load_python_state();
    ws.env = resolve_python(ws.root);
    const std::string checker_choice = python_choice(ws.root, "checker");
    ws.checker = checker_choice.empty() ? settings.python.type_checker : checker_choice;
    for (int i = 0; i < 2; ++i) {
        ws.servers[i].reset();
        ws.opened[i].clear();
        ws.missing[i].clear();
        ws.blocked[i] = false;
        ws.tool_path[i].clear();
    }
    ws.untrusted.clear();
    const PythonEnv env = ws.env;
    const std::string checker = ws.checker;
    // Pyright runs the interpreter it is given to learn its search paths.
    const bool run_env = python_trusted(ws.root) || env.named || !(env.detected || inside(env.python, ws.root));
    if (checker == "pyright" && !run_env) ws.untrusted = display_path(env.python);
    auto launch = [&](int which, const std::string &name, const fs::path &tool, std::vector<std::string> args) {
        LspClient::Spec spec;
        spec.name = name;
        spec.process.argv.push_back(tool.string());
        for (auto &a : args) spec.process.argv.push_back(std::move(a));
        spec.process.cwd = ws.root.string();
        if (which == PythonWorkspace::types) {
            // STC's own resolution decides the environment.
            spec.process.unset = {"VIRTUAL_ENV", "CONDA_PREFIX", "PYTHONHOME"};
        }
        spec.root_uri = file_uri(ws.root.string());
        spec.root_name = ws.root.filename().string();
        spec.configuration = [env, checker, which, run_env](const std::string &section) -> json::Value {
            if (which != PythonWorkspace::types || env.python.empty()) return json::Value::object();
            if (checker == "ty" && section == "ty") {
                return json::Value::object({{"pythonExtension", json::Value::object({
                    {"activeEnvironment", json::Value::object({
                        {"executable", json::Value::object({
                            {"uri", file_uri(env.python.string())},
                            {"sysPrefix", env.prefix.string()},
                        })},
                    })},
                })}});
            }
            if (checker == "pyright" && section == "python")
                return run_env ? json::Value::object({{"pythonPath", env.python.string()}}) : json::Value::object();
            if (checker == "pyright" && (section == "python.analysis" || section == "basedpyright.analysis"))
                return json::Value::object({{"diagnosticMode", "openFilesOnly"}});
            return json::Value::object();
        };
        launch_server(ws, which, tool, std::move(spec));
    };
    if (checker == "ty") {
        const fs::path tool = find_tool("ty", ws, settings.python.ty_command);
        if (tool.empty()) ws.missing[0] = "ty not found. Install it with “uv tool install ty” or set ty_command in settings-user.ini.";
        else launch(PythonWorkspace::types, "ty", tool, {"server"});
    } else if (checker == "pyright") {
        fs::path tool = find_tool("pyright-langserver", ws, settings.python.pyright_command);
        if (tool.empty() && settings.python.pyright_command.empty()) tool = find_tool("basedpyright-langserver", ws, "");
        if (tool.empty()) ws.missing[0] = "Pyright not found. Install it with “npm install -g pyright” or set pyright_command in settings-user.ini.";
        else launch(PythonWorkspace::types, "Pyright", tool, {"--stdio"});
    }
    if (settings.python.ruff) {
        const fs::path tool = find_tool("ruff", ws, settings.python.ruff_command);
        if (tool.empty()) ws.missing[1] = "Ruff not found. Install it with “uv tool install ruff” or set ruff_command in settings-user.ini.";
        else launch(PythonWorkspace::lint, "Ruff", tool, {"server"});
    }
    // A copy in the project's .venv waits for the user to allow it.
    std::string waiting;
    for (int i = 0; i < 2; ++i) {
        const std::string name = i == PythonWorkspace::lint ? "ruff" : checker == "pyright" ? "pyright-langserver" : "ty";
        if (ws.missing[i].empty() || ws.untrusted.find("/" + name) == std::string::npos) continue;
        ws.blocked[i] = true;
        const std::string shown = i == PythonWorkspace::lint ? "Ruff" : checker == "pyright" ? "Pyright" : "ty";
        ws.missing[i] = shown + " is in the project's .venv, and STC runs a project's own programs only once you allow it: "
                        "click the Python status, then “Use this project's tools”.";
        waiting += (waiting.empty() ? "" : " and ") + shown;
    }
    if (!waiting.empty() && first_paint)
        message(waiting + " in .venv: click the Python status to allow " + (waiting.find(" and ") == std::string::npos ? "it" : "them") + ".");
    if (trace)
        std::fprintf(stderr, "python root=%s python=%s checker=%s types=%s ruff=%s\n", ws.root.c_str(),
                     ws.env.python.c_str(), ws.checker.c_str(), ws.tool_path[0].c_str(), ws.tool_path[1].c_str());
}

void Window::restart_python_servers(const fs::path &root) {
    for (auto &w : workspaces)
        if (w->root == root && w->general.empty()) restart_python_servers(*w);
}

void Window::restart_python_servers(PythonWorkspace &ws) {
    for (auto &b : buffers) {
        if (b->workspace != &ws) continue;
        b->lsp_changes.clear();
        b->lsp_reset = false;
        if (std::erase_if(b->diagnostics, from_server)) draw_diagnostics(b.get());
    }
    hide_signature();
    signature_server = completion_server = hover_server = nullptr;
    completion_id = hover_id = 0;
    // Answers whoever still waits, such as a save that is being formatted.
    for (auto &s : ws.servers)
        if (s) s->stop();
    start_python_servers(ws);
    schedule_python_status();
}

// ── Document sync ───────────────────────────────────────────────────────

void Window::python_track(Buffer *b) {
    if (closed || b->workspace || !has_servers(b) || b->path.empty() || b->preview || b->reduced ||
        b->results || !b->ready || !b->doc)
        return;
    // Language tools start after the first usable frame, off the startup path.
    if (std::find(track_queue.begin(), track_queue.end(), b->serial) == track_queue.end())
        track_queue.push_back(b->serial);
    if (!first_paint || track_idle) return;
    // Starting servers loads every CPU for a moment. Let the display server put
    // the first frame on screen before that.
    const gint64 since_ms = (g_get_monotonic_time() - first_paint_us) / 1000;
    const guint delay = since_ms < kServerStartDelayMs ? static_cast<guint>(kServerStartDelayMs - since_ms) : 0;
    track_idle = g_timeout_add_full(G_PRIORITY_LOW, delay, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->track_idle = 0;
        for (uint64_t serial : std::exchange(w->track_queue, {}))
            for (auto &buffer : w->buffers)
                if (buffer->serial == serial) w->python_track_now(buffer.get());
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::python_track_now(Buffer *b) {
    if (b->workspace || !has_servers(b) || b->path.empty() || b->preview || b->reduced ||
        b->results || !b->ready || !b->doc)
        return;
    auto servers = servers_for(b);
    const fs::path root = servers.empty() ? python_root(b->path) : server_root(b->path, servers);
    PythonWorkspace &ws = servers.empty() ? python_workspace(root) : general_workspace(root, std::move(servers));
    b->workspace = &ws;
    b->lsp_version = 1;
    b->lsp_changes.clear();
    b->lsp_reset = false;
    for (int i = 0; i < 2; ++i)
        if (ws.servers[i] && ws.servers[i]->ready()) open_in_server(ws, i, b);
    watch_configs_soon();
    schedule_python_status();
}

void Window::python_untrack(Buffer *b) {
    std::erase(track_queue, b->serial);
    if (!b->workspace) return;
    PythonWorkspace &ws = *b->workspace;
    for (int i = 0; i < 2; ++i)
        if (ws.opened[i].erase(b) && ws.servers[i])
            ws.servers[i]->notify("textDocument/didClose", json::Value::object({
                {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})}}));
    b->workspace = nullptr;
    watch_configs_soon();
    b->lsp_changes.clear();
    b->lsp_reset = false;
    if (std::erase_if(b->diagnostics, from_server) && b->doc) draw_diagnostics(b);
    if (completion_buffer == b) completion_buffer = nullptr;
    schedule_python_status();
}

void Window::python_replaced(Buffer *b) {
    if (!b->workspace) return;
    b->lsp_changes.clear();
    b->lsp_reset = true;
    std::erase_if(b->diagnostics, from_server);
    schedule_lsp_flush();
}

void Window::open_in_server(PythonWorkspace &ws, int which, Buffer *b) {
    if (!b->doc || !ws.servers[which] || !ws.servers[which]->ready() || ws.opened[which].count(b)) return;
    lsp_flush(b);  // Servers that already have the document catch up first.
    std::string text;
    with_doc(b, [&](Editor &e) { text = e.text(); });
    if (!g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) {
        if (!b->utf8_warned) message(b->name() + " is not valid UTF-8, so language features are off for it.");
        b->utf8_warned = true;
        return;
    }
    ws.servers[which]->notify("textDocument/didOpen", json::Value::object({
        {"textDocument", json::Value::object({
            {"uri", file_uri(b->path.string())},
            {"languageId", ws.general.empty() ? "python" : ws.general[static_cast<size_t>(which)].language_id(b->path)},
            {"version", b->lsp_version},
            {"text", std::move(text)},
        })}}));
    ws.opened[which].insert(b);
    // It knows better than the text did which names are the same.
    if (ws.general.empty() && which == PythonWorkspace::types && word_marks.serial == b->serial && word_marks.indicator == name_indicator) mark_names();
}

void Window::lsp_record(Buffer *b, Editor &e, const SCNotification *n) {
    if (!b->workspace) return;
    last_edit_us = g_get_monotonic_time();
    const bool insert = n->modificationType & SC_MOD_INSERTTEXT;
    const sptr_t pos = n->position, length = n->length;
    shift_positions(b, n);  // Diagnostics follow the text.
    schedule_lsp_flush();
    if (b->lsp_reset) return;
    PythonWorkspace &ws = *b->workspace;
    bool need16 = false;
    for (int i = 0; i < 2; ++i) need16 |= ws.opened[i].count(b) && !ws.servers[i]->utf8();
    if (!ws.opened[0].count(b) && !ws.opened[1].count(b)) return;  // Opened later with the whole text.
    if (!n->text || b->lsp_changes.size() > 2000) {
        b->lsp_reset = true;
        b->lsp_changes.clear();
        return;
    }
    const std::string_view text(n->text, static_cast<size_t>(length));
    // A change next to a CR could split or join a CRLF pair; send the whole text.
    if (text.find('\r') != std::string_view::npos || (pos > 0 && e.send(SCI_GETCHARAT, pos - 1) == '\r') ||
        (insert && !g_utf8_validate(text.data(), length, nullptr))) {
        b->lsp_reset = true;
        b->lsp_changes.clear();
        return;
    }
    TextChange c;
    c.start.line = e.line_of(pos);
    const sptr_t line_start = e.send(SCI_POSITIONFROMLINE, c.start.line);
    c.start.col8 = pos - line_start;
    if (need16 && c.start.col8)
        c.start.col16 = utf16_units(reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, line_start, c.start.col8)),
                                    static_cast<size_t>(c.start.col8));
    if (insert) {
        c.end = c.start;
        c.text.assign(text);
    } else {
        const auto breaks = std::count(text.begin(), text.end(), '\n');
        if (!breaks) {
            c.end = {c.start.line, c.start.col8 + length, c.start.col16 + (need16 ? utf16_units(text.data(), text.size()) : 0)};
        } else {
            const auto tail = text.substr(text.rfind('\n') + 1);
            c.end = {c.start.line + breaks, static_cast<int64_t>(tail.size()),
                     need16 ? utf16_units(tail.data(), tail.size()) : 0};
        }
    }
    b->lsp_changes.push_back(std::move(c));
}

void Window::schedule_lsp_flush() {
    // Changes go out once typing pauses, and at least every kSyncMaxDelayMs while
    // it goes on, so the servers reanalyse less often during a burst. Requests
    // flush first, so their positions always match the server's text.
    const gint64 now = g_get_monotonic_time();
    if (lsp_flush_timer) {
        if (now - lsp_pending_since >= kSyncMaxDelayMs * 1000) return;
        g_source_remove(lsp_flush_timer);
    } else {
        lsp_pending_since = now;
    }
    lsp_flush_timer = g_timeout_add(kSyncDelayMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->lsp_flush_timer = 0;
        w->lsp_flush_all();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::lsp_flush_all() {
    for (auto &b : buffers) lsp_flush(b.get());
}

void Window::lsp_flush(Buffer *b) {
    if (!b->workspace || (b->lsp_changes.empty() && !b->lsp_reset)) return;
    PythonWorkspace &ws = *b->workspace;
    ++b->lsp_version;
    std::string full;
    bool have_full = false;
    const std::string uri = file_uri(b->path.string());
    for (int i = 0; i < 2; ++i) {
        LspClient *s = ws.servers[i].get();
        if (!s || !ws.opened[i].count(b) || s->sync_kind() == 0) continue;
        json::Value changes = json::Value::array();
        const bool whole = b->lsp_reset || s->sync_kind() == 1;
        if (whole) {
            if (!have_full) {
                with_doc(b, [&](Editor &e) { full = e.text(); });
                have_full = true;
                if (!g_utf8_validate(full.data(), static_cast<gssize>(full.size()), nullptr)) {
                    python_untrack(b);
                    if (!b->utf8_warned) message(b->name() + " is no longer valid UTF-8; language features are off for it.");
                    b->utf8_warned = true;
                    return;
                }
            }
            changes.push(json::Value::object({{"text", full}}));
        } else {
            const bool utf8 = s->utf8();
            for (const auto &c : b->lsp_changes) {
                auto pos = [&](const LspPos &p) {
                    return json::Value::object({{"line", p.line}, {"character", utf8 ? p.col8 : p.col16}});
                };
                changes.push(json::Value::object({
                    {"range", json::Value::object({{"start", pos(c.start)}, {"end", pos(c.end)}})},
                    {"text", c.text},
                }));
            }
        }
        s->notify("textDocument/didChange", json::Value::object({
            {"textDocument", json::Value::object({{"uri", uri}, {"version", b->lsp_version}})},
            {"contentChanges", std::move(changes)},
        }), whole ? uri : std::string());
    }
    b->lsp_changes.clear();
    b->lsp_reset = false;
}

json::Value Window::lsp_position(Editor &e, sptr_t pos, bool utf8) {
    const sptr_t line = e.line_of(pos);
    const sptr_t start = e.send(SCI_POSITIONFROMLINE, line);
    int64_t character = pos - start;
    if (!utf8 && character)
        character = utf16_units(reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, start, pos - start)),
                                static_cast<size_t>(pos - start));
    return json::Value::object({{"line", static_cast<int64_t>(line)}, {"character", character}});
}

sptr_t Window::lsp_offset(Editor &e, const json::Value &position, bool utf8) {
    const int64_t line = position["line"].integer();
    const int64_t character = std::max<int64_t>(0, position["character"].integer());
    if (line < 0) return 0;
    if (line >= e.send(SCI_GETLINECOUNT)) return e.send(SCI_GETLENGTH);
    const sptr_t start = e.send(SCI_POSITIONFROMLINE, line);
    const sptr_t end = e.send(SCI_GETLINEENDPOSITION, line);
    if (utf8) {
        sptr_t p = std::min<sptr_t>(start + character, end);
        // Never split a character.
        while (p > start && (e.send(SCI_GETCHARAT, p) & 0xc0) == 0x80) --p;
        return p;
    }
    const char *text = reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, start, end - start));
    int64_t units = 0;
    sptr_t i = 0;
    while (i < end - start && units < character) {
        const auto c = static_cast<unsigned char>(text[i]);
        const int width = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        units += c >= 0xf0 ? 2 : 1;
        i += width;
    }
    return start + std::min<sptr_t>(i, end - start);
}

// ── Diagnostics ─────────────────────────────────────────────────────────

void Window::publish_diagnostics(PythonWorkspace &ws, int which, const json::Value &params) {
    const std::string path = uri_path(params["uri"].str());
    Buffer *b = nullptr;
    for (Buffer *o : ws.opened[which])
        if (o->path == path) b = o;
    if (!b) return;
    // Positions refer to the version the server analysed. A newer one is on its way.
    if (params["version"].is_number() && params["version"].integer() != b->lsp_version) return;
    if (!b->lsp_changes.empty() || b->lsp_reset) return;
    const bool utf8 = ws.servers[which]->utf8();
    const bool lint_running = ws.general.empty() && ws.servers[PythonWorkspace::lint] != nullptr;
    std::vector<Diagnostic> next;
    for (const auto &d : b->diagnostics)
        if (d.server != which && (d.server <= PythonWorkspace::lint || (b->lang != Language::Json && b->lang != Language::Yaml))) next.push_back(d);
    with_doc(b, [&](Editor &e) {
        for (const auto &d : params["diagnostics"].a) {
            if (which == PythonWorkspace::types && lint_running) {
                // Unused names and imports belong to Ruff when it runs.
                bool unnecessary = false;
                for (const auto &tag : d["tags"].a) unnecessary |= tag.integer() == 1;
                if (unnecessary && d["severity"].integer(4) >= 3) continue;
            }
            Diagnostic x;
            x.start = lsp_offset(e, d["range"]["start"], utf8);
            x.end = std::max(x.start, lsp_offset(e, d["range"]["end"], utf8));
            x.severity = static_cast<int>(d["severity"].integer(1));
            x.message = d["message"].str();
            x.code = d["code"].is_number() ? std::to_string(d["code"].integer()) : d["code"].str();
            x.source = d["source"].str().empty() ? ws.servers[which]->name() : d["source"].str();
            x.server = which;
            x.raw = d;
            next.push_back(std::move(x));
        }
    });
    std::stable_sort(next.begin(), next.end(), [](const Diagnostic &a, const Diagnostic &b) {
        return a.start != b.start ? a.start < b.start : a.severity < b.severity;
    });
    const bool same = next == b->diagnostics;
    b->diagnostics = std::move(next);
    if (trace) {
        std::string at;
        for (const auto &d : b->diagnostics)
            if (d.server == which) at += " " + std::to_string(d.start) + "-" + std::to_string(d.end) + ":" + d.code;
        std::fprintf(stderr, "diagnostics %s server=%d count=%zu version=%d at=%s\n", b->name().c_str(), which,
                     b->diagnostics.size(), b->lsp_version, at.c_str());
    }
    if (same) return;
    defer_diagnostics(b);
}

void Window::defer_diagnostics(Buffer *b) {
    // New marks wait until typing pauses. Redrawing them, and the counts in the
    // status bar, between keystrokes would delay the next keystroke's frame.
    diagnostics_pending.insert(b->serial);
    if (diagnostics_timer) return;
    const gint64 quiet_ms = (g_get_monotonic_time() - last_edit_us) / 1000;
    if (quiet_ms >= kDiagnosticsQuietMs) return show_pending_diagnostics();
    diagnostics_timer = g_timeout_add(static_cast<guint>(kDiagnosticsQuietMs - quiet_ms), [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->diagnostics_timer = 0;
        if (g_get_monotonic_time() - w->last_edit_us < kDiagnosticsQuietMs * 1000) {
            // Typing went on: wait for the next pause.
            auto pending = std::exchange(w->diagnostics_pending, {});
            for (const auto &b : w->buffers)
                if (pending.count(b->serial)) w->defer_diagnostics(b.get());
        } else {
            w->show_pending_diagnostics();
        }
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::show_pending_diagnostics() {
    const auto pending = std::exchange(diagnostics_pending, {});
    for (const auto &b : buffers)
        if (pending.count(b->serial)) draw_diagnostics(b.get());
    schedule_python_status();
}

void Window::clear_diagnostics(PythonWorkspace &ws, int which) {
    for (auto &b : buffers) {
        if (b->workspace != &ws) continue;
        const size_t before = b->diagnostics.size();
        std::erase_if(b->diagnostics, [&](const Diagnostic &d) { return d.server == which; });
        if (b->diagnostics.size() != before) draw_diagnostics(b.get());
    }
    schedule_python_status();
}

// Room for the dots of the problems. Without it Scintilla paints the whole line.
void Window::symbol_room(View &v, const Buffer *b) {
    const int width = b && (has_servers(b) || !b->diagnostics.empty()) ? 12 : 0;
    if (v.edit.send(SCI_GETMARGINWIDTHN, symbol_margin) != width) v.edit.send(SCI_SETMARGINWIDTHN, symbol_margin, width);
}

void Window::draw_diagnostics(Buffer *b) {
    if (!b->doc) return;
    for (Group *g : every_group())
        for (auto &v : g->views)
            if (v->buf == b) symbol_room(*v, b);
    with_doc(b, [&](Editor &e) {
        const sptr_t length = e.send(SCI_GETLENGTH);
        for (int indicator : {info_indicator, warning_indicator, error_indicator}) {
            e.send(SCI_SETINDICATORCURRENT, indicator);
            e.send(SCI_INDICATORCLEARRANGE, 0, length);
        }
        for (int marker : {info_marker, warning_marker, error_marker}) e.send(SCI_MARKERDELETEALL, marker);
        for (const auto &d : b->diagnostics) {
            sptr_t start = std::clamp<sptr_t>(d.start, 0, length), end = std::clamp<sptr_t>(d.end, 0, length);
            if (end <= start) {
                // Mark one character for an empty range.
                end = e.send(SCI_POSITIONAFTER, start);
                if (end <= start || e.send(SCI_GETCHARAT, start) == '\n' || e.send(SCI_GETCHARAT, start) == '\r') {
                    end = start;
                    start = e.send(SCI_POSITIONBEFORE, start);
                }
            }
            if (end > start) {
                e.send(SCI_SETINDICATORCURRENT, indicator_for(d.severity));
                e.send(SCI_INDICATORFILLRANGE, start, end - start);
            }
            e.send(SCI_MARKERADD, e.line_of(start), marker_for(d.severity));
        }
    });
}

void Window::schedule_python_status() {
    if (status_idle || closed) return;
    status_idle = g_idle_add_full(G_PRIORITY_LOW, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->status_idle = 0;
        w->python_status();
        w->show_misspelled();  // Here, since a new width moves the whole bar and would hold up the tab's frame.
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::python_status() {
    latex_status();
    copilot_status();
    if (!python_label || closed) return;
    Buffer *b = current().shown;
    status_shown = b;
    int errors = 0, warnings = 0;
    if (b)
        for (const auto &d : b->diagnostics) {
            if (d.severity <= 1) ++errors;
            else if (d.severity == 2) ++warnings;
        }
    const std::string counts = errors || warnings ? "✕ " + std::to_string(errors) + "  ⚠ " + std::to_string(warnings) : "";
    if (!b || !b->workspace) {
        const bool own = !counts.empty() && lints(b);  // What STC itself finds.
        if (own) {
            set_shrinking(gtk_bin_get_child(GTK_BIN(python_label)), counts, 12);
            gtk_widget_set_tooltip_text(python_label, "Show the problems in this file");
            if (trace) std::fprintf(stderr, "problems at the bottom %s\n", counts.c_str());
        }
        gtk_widget_set_visible(python_label, own);
        return;
    }
    const PythonWorkspace &ws = *b->workspace;
    std::string text, tip;
    if (ws.general.empty()) {
        text = ws.env.python.empty() ? "No Python" : ws.env.label(ws.root);
        tip = (ws.env.python.empty() ? "No Python interpreter found on PATH."
                                     : "Interpreter: " + ws.env.python.string() + " (" + ws.env.origin + ")") + "\n";
    }
    tip += "Root: " + ws.root.string();
    if (!ws.untrusted.empty())
        tip += "\nNot run until you allow this project's tools: " + ws.untrusted;
    for (int i = 0; i < 2; ++i) {
        const LspClient *s = ws.servers[i].get();
        if (!s && ws.missing[i].empty()) continue;
        std::string name = s ? s->name() : !ws.general.empty() ? ws.general[static_cast<size_t>(i)].name : i == 0 ? (ws.checker == "pyright" ? "Pyright" : "ty") : "Ruff";
        std::string state;
        if (!s) state = ws.blocked[i] ? ": allow…" : " missing";
        else if (s->state() == LspClient::State::Starting) state = "…";
        else if (s->state() == LspClient::State::Failed) state = " failed";
        else if (s->state() == LspClient::State::Off) state = " off";
        text += (text.empty() ? "" : "  ") + name + state;
        if (!s) tip += "\n" + ws.missing[i];
        else if (!s->problem().empty()) tip += "\n" + s->problem();
        else tip += "\n" + name + ": " + ws.tool_path[i].string();
    }
    if (!counts.empty()) text += "   " + counts;
    GtkWidget *label = gtk_bin_get_child(GTK_BIN(python_label));
    set_shrinking(label, text, 12);
    tip += ws.general.empty() ? "\nClick to choose another interpreter." : "\nClick for the problems and the servers.";
    gtk_widget_set_tooltip_text(python_label, tip.c_str());
    gtk_widget_set_visible(python_label, true);
    if (trace) std::fprintf(stderr, "python status %s\n", text.c_str());
}

// The file shown, when its servers can be asked, and the one to ask: for Python
// the type checker or Ruff, for others the first that offers what is needed.
Buffer *Window::python_buffer(LspClient **server, bool want_types, const char *needs) {
    Buffer *b = current().shown;
    if (!b || (!b->workspace && !has_servers(b))) {
        message("No language server is set up for this kind of file: use “Set Up Language Servers”.");
        return nullptr;
    }
    if (!b->workspace) {
        message(b->preview ? "Read-only previews have no language features." : "Save the file to use language features.");
        return nullptr;
    }
    int which = want_types ? PythonWorkspace::types : PythonWorkspace::lint;
    if (general(b)) {
        which = 0;
        const auto &all = b->workspace->servers;
        for (int i = 1; i >= 0; --i)
            if (needs && all[i] && all[i]->ready() && all[i]->supports(needs)) which = i;
        if (LspClient *s = all[which].get(); needs && s && s->ready() && !s->supports(needs)) {
            message(s->name() + " does not offer this.");
            return nullptr;
        }
    }
    LspClient *s = b->workspace->servers[which].get();
    if (server) {
        if (!s) {
            const std::string &hint = b->workspace->missing[which];
            message(!hint.empty() ? hint : want_types ? "No type checker is selected." : "Ruff is turned off in settings.");
            return nullptr;
        }
        if (!s->ready()) {
            message(s->state() == LspClient::State::Starting ? s->name() + " is starting…"
                    : !s->problem().empty() ? s->problem() : s->name() + " is not running.");
            return nullptr;
        }
        *server = s;
    }
    lsp_flush(b);
    return b;
}

void Window::show_diagnostic_list() {
    Buffer *b = current().shown;
    if (!b || b->diagnostics.empty()) {
        message(b && b->workspace ? "No problems in " + b->name() + "." : "No diagnostics for this file.");
        return;
    }
    palette_items.clear();
    Editor &e = current().view->edit;
    for (const auto &d : b->diagnostics) {
        const sptr_t line = e.line_of(d.start);
        const sptr_t column = d.start - e.send(SCI_POSITIONFROMLINE, line);
        const sptr_t pos = d.start;
        std::string title = first_line(d.message);
        std::string hint = std::string(severity_name(d.severity)) + " · " + d.source +
                           (d.code.empty() ? "" : " " + d.code) + " · line " + std::to_string(line + 1) + ":" +
                           std::to_string(column + 1);
        PaletteItem item{title, hint, [this, pos] {
            Editor &ed = current().view->edit;
            ed.send(SCI_GOTOPOS, pos);
            ed.send(SCI_VERTICALCENTRECARET);
        }};
        item.at = pos;
        palette_items.push_back(std::move(item));
    }
    show_items("Problems in this file");
}

void Window::next_diagnostic(int direction) {
    Buffer *b = current().shown;
    if (!b || b->diagnostics.empty()) {
        message("No problems in this file.");
        return;
    }
    Editor &e = current().view->edit;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    const Diagnostic *target = nullptr;
    if (direction > 0) {
        for (const auto &d : b->diagnostics)
            if (d.start > caret) {
                target = &d;
                break;
            }
        if (!target) target = &b->diagnostics.front();
    } else {
        for (auto it = b->diagnostics.rbegin(); it != b->diagnostics.rend(); ++it)
            if (it->start < caret) {
                target = &*it;
                break;
            }
        if (!target) target = &b->diagnostics.back();
    }
    e.send(SCI_GOTOPOS, target->start);
    e.send(SCI_SCROLLCARET);
    diagnostic_at_caret();
}

void Window::diagnostic_at_caret() {
    Buffer *b = current().shown;
    if (!b || b->diagnostics.empty()) return;
    Editor &e = current().view->edit;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    const sptr_t line = e.line_of(caret);
    const Diagnostic *best = nullptr;
    for (const auto &d : b->diagnostics) {
        if (e.line_of(d.start) != line) continue;
        if (!best || (d.start <= caret && caret <= d.end) || d.severity < best->severity) best = &d;
    }
    if (best)
        message(std::string(severity_name(best->severity)) + ": " + first_line(best->message) + "  (" + best->source +
                (best->code.empty() ? "" : " " + best->code) + ")");
}

// ── Completion ──────────────────────────────────────────────────────────

// Whether a name or the dot after one ends here, and not a number.
static bool name_before(const Editor &e, sptr_t pos) {
    auto at = [&](sptr_t p) { return p > 0 ? static_cast<int>(static_cast<unsigned char>(e.send(SCI_GETCHARAT, p - 1))) : 0; };
    sptr_t start = pos;
    while (start > 0 && word_char(at(start))) --start;
    if (start == pos && at(pos) != '.') return false;
    if (start < pos) return !g_ascii_isdigit(at(start + 1));
    sptr_t before = --start;  // The dot: 1. is a number, a1. is not.
    while (start > 0 && word_char(at(start))) --start;
    return start == before || !g_ascii_isdigit(at(start + 1));
}

void Window::complete(bool asked) {
    Group &g = current();
    Editor &e = g.view->edit;
    if (!asked && !name_before(e, e.send(SCI_GETCURRENTPOS))) return;
    LspClient *s = nullptr;
    Buffer *b = g.shown;
    if (b && b->lang != Language::Python && has_servers(b)) return server_complete(asked);
    if (b && b->lang == Language::Python && !b->repl && !b->preview) {
        s = b->workspace ? b->workspace->servers[PythonWorkspace::types].get() : nullptr;
        if (!s || !s->ready() || !s->supports("completionProvider")) return complete_from_words(g, asked);
    }
    if (asked) {
        b = python_buffer(&s);
    } else {
        b = g.shown;
        if (b && b->workspace) s = b->workspace->servers[PythonWorkspace::types].get();
        if (!s || !s->ready()) return;
        lsp_flush(b);
    }
    if (!b || !s) return;
    if (!s->supports("completionProvider")) {
        if (asked) message(s->name() + " does not offer completions.");
        return;
    }
    if (e.send(SCI_GETSELECTIONS) > 1) return;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    sptr_t start = pos;
    while (start > 0 && word_char(static_cast<unsigned char>(e.send(SCI_GETCHARAT, start - 1)))) --start;
    const int before = start > 0 ? static_cast<int>(e.send(SCI_GETCHARAT, start - 1)) : 0;
    json::Value context = json::Value::object({{"triggerKind", 1}});
    if (!asked && before == '.' && start == pos) {
        context = json::Value::object({{"triggerKind", 2}, {"triggerCharacter", "."}});
    }
    request_completion(b, s, start, asked, std::move(context));
}

// Where a text edit begins, if the server gave one on the line of the caret.
static std::optional<sptr_t> edit_start(const json::Value &item, const std::function<sptr_t(const json::Value &)> &offset) {
    const json::Value &edit = item["textEdit"];
    const json::Value &range = edit.has("range") ? edit["range"] : edit["insert"];
    if (!range.is_object()) return {};
    return offset(range["start"]);
}

void Window::request_completion(Buffer *b, LspClient *s, sptr_t start, bool asked, json::Value context) {
    Editor &e = current().view->edit;
    if (completion_server && completion_id) completion_server->cancel(completion_id);
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    const json::Value params = json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, s->utf8())},
        {"context", context},
    });
    completion_buffer = b;
    completion_server = s;
    completion_native = false;
    completion_start = start;
    const gint64 asked_at = g_get_monotonic_time();
    auto id = std::make_shared<int64_t>(0);
    *id = s->request("textDocument/completion", params,
        [this, id, b, start, pos, asked, asked_at, s](const json::Value &result, const json::Value *error) {
            if (*id != completion_id || completion_buffer != b || completion_server != s) return;
            completion_id = 0;
            if (error) {
                if (asked && (*error)["code"].integer() != lsp_cancelled) message("Completion failed: " + (*error)["message"].str());
                return;
            }
            Group &g = current();
            if (g.shown != b) return;
            Editor &e = g.view->edit;
            const sptr_t caret = e.send(SCI_GETCURRENTPOS);
            if (caret < start || e.send(SCI_GETSELECTIONS) > 1) return;
            for (sptr_t p = general(b) ? pos : start; p < caret; ++p)
                if (!word_char(static_cast<unsigned char>(e.send(SCI_GETCHARAT, p)))) return;
            completion_items = result.is_array() ? result.a : result["items"].a;
            if (trace) std::fprintf(stderr, "completion items=%zu us=%ld\n", completion_items.size(),
                                    long(g_get_monotonic_time() - asked_at));
            completion_start = start;
            completion_incomplete = general(b) && result["isIncomplete"].truthy();
            if (general(b)) {
                // What is typed of a key such as fig:one is more than a word.
                for (const auto &item : completion_items)
                    if (const auto from = edit_start(item, [&](const json::Value &p) { return lsp_offset(e, p, s->utf8()); })) {
                        if (*from <= caret && e.line_of(*from) == e.line_of(caret)) completion_start = *from;
                        break;
                    }
            }
            completion_typed(g);
            if (asked && completion_shown.empty()) message("No completions.");
        }, kRequestTimeoutMs);
    completion_id = *id;
}

// Shows or refilters the list for the word typed since completion_start.
void Window::completion_typed(Group &g) {
    Buffer *b = g.shown;
    if (!b || b != completion_buffer || completion_items.empty()) return;
    Editor &e = g.view->edit;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    if (caret < completion_start) {
        e.send(SCI_AUTOCCANCEL);
        return;
    }
    const std::string typed = e.range(completion_start, caret);
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t i = 0; i < completion_items.size(); ++i) {
        const auto &item = completion_items[i];
        const std::string &filter = item["filterText"].str().empty() ? item["label"].str() : item["filterText"].str();
        if (int r = match_rank(filter, typed)) {
            // Private and special names last, unless asked for.
            if (filter[0] == '_' && (typed.empty() || typed[0] != '_')) r -= 3;
            ranked.emplace_back(-r, i);
        }
    }
    // Servers order items by sortText; prefix matches come first.
    std::stable_sort(ranked.begin(), ranked.end(), [&](const auto &x, const auto &y) {
        if (x.first != y.first) return x.first < y.first;
        const std::string &a = completion_items[x.second]["sortText"].str(), &c = completion_items[y.second]["sortText"].str();
        return a != c ? a < c : false;
    });
    completion_shown.clear();
    std::string list;
    for (const auto &[rank, i] : ranked) {
        if (completion_shown.size() >= kCompletionLimit) break;
        std::string label = completion_items[i]["label"].str();
        std::replace(label.begin(), label.end(), '\n', ' ');
        label.erase(0, std::min(label.find_first_not_of(' '), label.size()));
        if (label.empty()) continue;
        if (!list.empty()) list += '\n';
        list += label + '\x1f' + std::to_string(std::clamp<int64_t>(completion_items[i]["kind"].integer(), 0, 25));
        completion_shown.push_back(i);
    }
    if (completion_shown.empty() ||
        (completion_shown.size() == 1 && completion_items[completion_shown[0]]["label"].str() == typed)) {
        if (e.send(SCI_AUTOCACTIVE)) e.send(SCI_AUTOCCANCEL);
        return;
    }
    e.send(SCI_AUTOCSETSEPARATOR, '\n');
    e.send(SCI_AUTOCSETTYPESEPARATOR, '\x1f');
    e.send(SCI_AUTOCSETORDER, SC_ORDER_CUSTOM);
    e.send(SCI_AUTOCSETIGNORECASE, 1);
    e.send(SCI_AUTOCSETAUTOHIDE, 0);
    e.send(SCI_AUTOCSETCANCELATSTART, 1);
    e.send(SCI_AUTOCSETMAXHEIGHT, 10);
    e.send(SCI_AUTOCSETMAXWIDTH, 70);
    kind_letters(*g.view);
    e.send(SCI_AUTOCSHOW, caret - completion_start, reinterpret_cast<sptr_t>(list.c_str()));
    completion_list();  // Scintilla's GTK list ignores element colours; its name lets the CSS style it.
    detail_soon();
}

// $1 as ${1}, which is how insert_snippet reads it.
static std::string braced_fields(const std::string &snippet) {
    std::string out;
    for (size_t i = 0; i < snippet.size(); ++i) {
        if (snippet[i] == '\\' && i + 1 < snippet.size() && std::strchr("$}\\", snippet[i + 1])) {
            out += snippet[++i];
        } else if (snippet[i] == '$' && i + 1 < snippet.size() && g_ascii_isdigit(snippet[i + 1])) {
            out += "${";
            while (i + 1 < snippet.size() && g_ascii_isdigit(snippet[i + 1])) out += snippet[++i];
            out += '}';
        } else {
            out += snippet[i];
        }
    }
    return out;
}

void Window::completion_selected(Group &g) {
    if (completion_native) {
        latex_completion_selected(g);
        return;
    }
    Buffer *b = g.shown;
    hide_detail();
    if (!b || b != completion_buffer) return;
    Editor &e = g.view->edit;
    const sptr_t index = e.send(SCI_AUTOCGETCURRENT);
    if (index < 0 || static_cast<size_t>(index) >= completion_shown.size()) return;
    const json::Value item = completion_items[completion_shown[index]];
    e.send(SCI_AUTOCCANCEL);  // STC inserts the text itself.
    std::string insert = item["textEdit"]["newText"].str();
    if (insert.empty()) insert = item["insertText"].str();
    if (insert.empty()) insert = item["label"].str();
    const bool utf8 = completion_server && completion_server->utf8();
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    sptr_t end = caret;
    while (word_char(static_cast<unsigned char>(e.send(SCI_GETCHARAT, end))) && end < e.send(SCI_GETLENGTH) &&
           item["textEdit"].is_object())
        ++end;  // A text edit replaces the whole word.
    struct Edit {
        sptr_t start, end;
        std::string text;
    };
    if (general(b))
        if (const auto from = edit_start(item, [&](const json::Value &p) { return lsp_offset(e, p, utf8); }); from && *from <= caret && e.line_of(*from) == e.line_of(caret))
            completion_start = *from;
    // Nor do all of them heed that STC did not ask for snippets.
    const bool snippet = general(b) && item["insertTextFormat"].integer() == 2;
    if (snippet) insert = braced_fields(insert);
    std::vector<Edit> edits;
    if (!snippet) edits.push_back({completion_start, caret, insert});
    for (const auto &extra : item["additionalTextEdits"].a)
        edits.push_back({lsp_offset(e, extra["range"]["start"], utf8), lsp_offset(e, extra["range"]["end"], utf8),
                         extra["newText"].str()});
    std::sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) { return a.start > b.start; });
    e.send(SCI_BEGINUNDOACTION);
    sptr_t new_caret = completion_start + static_cast<sptr_t>(insert.size());
    for (const auto &edit : edits) {
        e.send(SCI_SETTARGETRANGE, edit.start, edit.end);
        e.send(SCI_REPLACETARGET, edit.text.size(), reinterpret_cast<sptr_t>(edit.text.data()));
        if (edit.start < completion_start) new_caret += static_cast<sptr_t>(edit.text.size()) - (edit.end - edit.start);
    }
    if (snippet) {
        const sptr_t from = new_caret - static_cast<sptr_t>(insert.size());
        insert_snippet(e, b, from, from + caret - completion_start, insert);
    }
    e.send(SCI_ENDUNDOACTION);
    if (!snippet) e.send(SCI_GOTOPOS, new_caret);
    completion_items.clear();
    completion_shown.clear();
}

// ── Hover and navigation ────────────────────────────────────────────────

void Window::show_hover(Group &g, sptr_t pos, bool from_mouse) {
    Buffer *b = g.shown;
    if (!b || (b->lang != Language::Python && !general(b))) return;
    if (from_mouse && hover_card && pointer_on_hover()) return;  // Its card is up.
    // A diagnostic under the pointer comes first.
    HoverProblems problems;
    for (const auto &d : b->diagnostics)
        if (d.start <= pos && pos <= std::max(d.end, d.start + 1))
            problems.text += (problems.text.empty() ? "" : "\n") + std::string(severity_name(d.severity)) + ": " +
                             first_line(d.message) + " (" + d.source + (d.code.empty() ? "" : " " + d.code) + ")";
    const int asked = ++hover_asked;
    if (problems.text.empty()) return show_hover_text(g, pos, problems, from_mouse);
    // Its corrections come with it, unless the server takes long to name them.
    find_fixes(b, pos, pos, true, kHoverFixesMs, [this, b, pos, from_mouse, asked, problems, serial = b->serial, revision = b->revision,
                                                  index = g.index](std::vector<Fix> fixes) mutable {
        if (asked != hover_asked || !group_at_index(index)) return;
        Group &g = *group_at_index(index);
        if (g.shown != b || b->serial != serial || b->revision != revision) return;
        for (auto &fix : fixes) {
            if (problems.fixes.size() == kMostHoverFixes) break;
            const std::string title = fix.title;
            problems.fixes.emplace_back(title, [this, fix = std::move(fix), serial, revision] { apply_fix(fix, serial, revision); });
        }
        show_hover_text(g, pos, problems, from_mouse);
    });
}

// For a file whose servers know nothing about the place.
void Window::hover_nothing(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse) {
    if (!problems.text.empty()) show_hover_card(g, pos, problem_card(problems), from_mouse);
    else if (!from_mouse) message("No information here.");
}

// The definition and documentation of the name at pos, under its problems.
void Window::show_hover_text(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse) {
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    // A function's own name is where the card would lead: there is nothing to
    // show there but problems. The command still answers.
    const bool python = b->lang == Language::Python;
    if (from_mouse && python && names_itself(e, pos)) {
        if (trace) std::fprintf(stderr, "hover on a definition\n");
        if (!problems.text.empty()) show_hover_card(g, pos, problem_card(problems), true);
        return;
    }
    LspClient *s = server_for(b, "hoverProvider");
    if (!s) return python ? hover_by_name(g, pos, problems, from_mouse) : hover_nothing(g, pos, problems, from_mouse);
    lsp_flush(b);
    if (hover_server && hover_id) hover_server->cancel(hover_id);
    hover_server = s;
    const size_t revision = b->revision;
    auto id = std::make_shared<int64_t>(0);
    *id = s->request("textDocument/hover", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, s->utf8())},
    }), [this, id, b, s, pos, revision, problems, from_mouse, python, index = g.index](const json::Value &result, const json::Value *error) {
        if (*id != hover_id) return;
        hover_id = 0;
        if (!group_at_index(index)) return;
        Group &g = *group_at_index(index);
        if (g.shown != b || b->revision != revision) return;
        HoverCard card;
        if (!error) {
            HoverText text = hover_text(result["contents"]);
            card.code = std::move(text.code);
            card.docs = std::move(text.docs);
        }
        if (trace) std::fprintf(stderr, "hover %s\n", first_line(card.code.empty() ? card.docs : card.code).c_str());
        if (card.code.empty() && card.docs.empty())
            return python ? hover_by_name(g, pos, problems, from_mouse) : hover_nothing(g, pos, problems, from_mouse);
        card.python = python;
        card.problems = problems;
        if (!name_at(g.view->edit, pos).empty()) {
            if (s->supports("definitionProvider")) card.definition = [this] { goto_definition(); };
            if (s->supports("referencesProvider")) card.references = [this] { find_references(); };
        }
        show_hover_card(g, pos, card, from_mouse);
    }, kRequestTimeoutMs);
    hover_id = *id;
}

void Window::goto_definition() {
    LspClient *s = nullptr;
    Editor &e = current().view->edit;
    const sptr_t pos = hover_target >= 0 ? hover_target : e.send(SCI_GETCURRENTPOS);
    if (Buffer *shown = current().shown; shown && shown->lang == Language::Python) {
        s = shown->workspace ? shown->workspace->servers[PythonWorkspace::types].get() : nullptr;
        if (!s || s->state() != LspClient::State::Ready) {
            // No type checker: by name, in the open files and the project.
            const std::string name = name_at(e, pos);
            if (name.empty()) return message("No name here.");
            const auto *ws = shown->workspace;
            const bool absent = ws && !ws->missing[PythonWorkspace::types].empty();
            const std::string more = !absent ? "" : ws->blocked[PythonWorkspace::types] ? " Allow ty to find more." : " Install ty to find more.";
            return find_by_name(name, shown, true, [this, name, more](std::vector<Found> found) {
                if (found.empty()) return message("No definition of " + name + " in the open files or the project." + more);
                if (found.size() == 1) return open_found(found[0]);
                palette_items.clear();
                for (const auto &f : found)
                    palette_items.push_back({f.at.signature.substr(0, f.at.signature.find('\n')),
                                             (f.path.empty() ? std::string("this file") : display_path(f.path)) + ":" +
                                                 std::to_string(f.at.line + 1),
                                             [this, f] { open_found(f); }});
                show_items("Definitions");
            });
        }
    }
    Buffer *b = python_buffer(&s, true, "definitionProvider");
    if (!b) return;
    const bool utf8 = s->utf8();
    s->request("textDocument/definition", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, utf8)},
    }), [this, utf8](const json::Value &result, const json::Value *error) {
        if (error) return message("Go to definition failed: " + (*error)["message"].str());
        std::vector<json::Value> targets = result.is_array() ? result.a : std::vector<json::Value>{};
        if (result.is_object()) targets.push_back(result);
        if (targets.empty()) return message("No definition found.");
        auto open = [this, utf8](const json::Value &t) {
            const std::string uri = t.has("targetUri") ? t["targetUri"].str() : t["uri"].str();
            const json::Value &range = t.has("targetSelectionRange") ? t["targetSelectionRange"] : t["range"];
            const fs::path path = uri_path(uri);
            if (path.empty()) return message("The definition is not in a local file: " + uri);
            const int64_t line = range["start"]["line"].integer();
            const json::Value start = range["start"];
            open_path(path, line + 1, 1);
            BufferPtr target = find_buffer(path);
            if (!target) return;
            auto place = [this, path, start, utf8] {
                BufferPtr t = find_buffer(path);
                if (!t) return;
                Group *g = group_showing(t.get());
                if (!g) return;
                Editor &ed = g->view->edit;
                const sptr_t p = lsp_offset(ed, start, utf8);
                ed.send(SCI_GOTOPOS, p);
                ed.send(SCI_VERTICALCENTRECARET);
            };
            if (target->ready) place();
            else target->when_ready.push_back(place);
        };
        if (targets.size() == 1) return open(targets[0]);
        palette_items.clear();
        for (const auto &t : targets) {
            const std::string uri = t.has("targetUri") ? t["targetUri"].str() : t["uri"].str();
            const json::Value &range = t.has("targetSelectionRange") ? t["targetSelectionRange"] : t["range"];
            const fs::path path = uri_path(uri);
            palette_items.push_back({path.filename().string(),
                                     display_path(path) + ":" + std::to_string(range["start"]["line"].integer() + 1),
                                     [open, t] { open(t); }});
        }
        show_items("Definitions");
    }, kRequestTimeoutMs);
}

void Window::find_references() {
    LspClient *s = nullptr;
    Buffer *b = python_buffer(&s, true, "referencesProvider");
    if (!b || !s->supports("referencesProvider")) {
        if (b) message(s->name() + " does not find references.");
        return;
    }
    Editor &e = current().view->edit;
    const sptr_t pos = hover_target >= 0 ? hover_target : e.send(SCI_GETCURRENTPOS);
    const bool utf8 = s->utf8();
    message("Finding references…");
    s->request("textDocument/references", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, utf8)},
        {"context", json::Value::object({{"includeDeclaration", true}})},
    }), [this, utf8](const json::Value &result, const json::Value *error) {
        if (error) return message("Find references failed: " + (*error)["message"].str());
        if (result.a.empty()) return message("No references found.");
        message(std::to_string(result.a.size()) + " references.");
        palette_items.clear();
        for (const auto &loc : result.a) {
            const fs::path path = uri_path(loc["uri"].str());
            const int64_t line = loc["range"]["start"]["line"].integer();
            const json::Value start = loc["range"]["start"];
            // Show the referencing line when the file is open.
            std::string text;
            if (BufferPtr open = find_buffer(path); open && open->ready && open->doc) {
                with_doc(open.get(), [&](Editor &ed) {
                    if (line < ed.send(SCI_GETLINECOUNT)) {
                        const sptr_t a = ed.send(SCI_POSITIONFROMLINE, line), z = ed.send(SCI_GETLINEENDPOSITION, line);
                        text = ed.range(a, std::min(z, a + 200));
                    }
                });
            }
            const auto first = text.find_first_not_of(" \t");
            text = first == std::string::npos ? path.filename().string() : text.substr(first);
            palette_items.push_back({text, display_path(path) + ":" + std::to_string(line + 1), [this, path, start, utf8] {
                open_path(path, start["line"].integer() + 1, 1);
                auto place = [this, path, start, utf8] {
                    BufferPtr t = find_buffer(path);
                    Group *g = t ? group_showing(t.get()) : nullptr;
                    if (!g) return;
                    g->view->edit.send(SCI_GOTOPOS, lsp_offset(g->view->edit, start, utf8));
                    g->view->edit.send(SCI_VERTICALCENTRECARET);
                };
                BufferPtr t = find_buffer(path);
                if (t && t->ready) place();
                else if (t) t->when_ready.push_back(place);
            }});
        }
        show_items("References");
    }, 30000);
}

// ── Edits from servers ──────────────────────────────────────────────────

bool Window::apply_text_edits(Buffer *b, const json::Value &edits, bool utf8) {
    if (!b->ready || !b->doc || b->preview) return false;
    struct Edit {
        sptr_t start, end;
        std::string text;
    };
    bool ok = true;
    with_doc(b, [&](Editor &e) {
        std::vector<Edit> list;
        for (const auto &edit : edits.a)
            list.push_back({lsp_offset(e, edit["range"]["start"], utf8), lsp_offset(e, edit["range"]["end"], utf8),
                            edit["newText"].str()});
        // Later edits first, so earlier positions stay valid. Equal starts keep their order.
        std::stable_sort(list.begin(), list.end(), [](const Edit &a, const Edit &c) { return a.start > c.start; });
        for (size_t i = 1; i < list.size(); ++i)
            if (list[i].end > list[i - 1].start) ok = false;  // Overlap.
        if (!ok) return;
        e.send(SCI_BEGINUNDOACTION);
        for (const auto &edit : list) {
            e.send(SCI_SETTARGETRANGE, edit.start, edit.end);
            e.send(SCI_REPLACETARGET, edit.text.size(), reinterpret_cast<sptr_t>(edit.text.data()));
        }
        e.send(SCI_ENDUNDOACTION);
    });
    return ok;
}

bool Window::apply_workspace_edit(const json::Value &edit, bool utf8, const Buffer *origin, size_t revision) {
    const char *changed = "The text changed since the server computed this; try again.";
    if (origin) {
        bool alive = false;
        for (const auto &b : buffers) alive |= b.get() == origin;
        if (!alive || origin->revision != revision) {
            message(changed);
            return false;
        }
    }
    std::vector<std::pair<fs::path, json::Value>> per_file;
    std::vector<int64_t> versions;  // -1 when the server gave none.
    for (const auto &[uri, edits] : edit["changes"].o) {
        per_file.emplace_back(uri_path(uri), edits);
        versions.push_back(-1);
    }
    for (const auto &change : edit["documentChanges"].a) {
        if (change.has("kind")) {
            message("A fix wanted to create, rename or delete files; STC does not do that yet.");
            return false;
        }
        per_file.emplace_back(uri_path(change["textDocument"]["uri"].str()), change["edits"]);
        versions.push_back(change["textDocument"]["version"].integer(-1));
    }
    for (size_t i = 0; i < per_file.size(); ++i) {
        BufferPtr b = find_buffer(per_file[i].first);
        if (!b || !b->ready) {
            message("Open " + per_file[i].first.filename().string() + " to apply this change.");
            return false;
        }
        // Positions refer to the text the server has. Unsent changes or another
        // version mean they no longer fit.
        if (!b->lsp_changes.empty() || b->lsp_reset || (versions[i] >= 0 && versions[i] != b->lsp_version)) {
            message(changed);
            return false;
        }
    }
    bool ok = true;
    for (const auto &[path, edits] : per_file) ok &= apply_text_edits(find_buffer(path).get(), edits, utf8);
    return ok;
}

void Window::format_python(const BufferPtr &b, std::function<void(bool formatted, bool late)> done) {
    LspClient *s = general(b.get()) ? server_for(b.get(), "documentFormattingProvider")
                   : b->workspace  ? b->workspace->servers[PythonWorkspace::lint].get() : nullptr;
    if (!s || !s->ready() || !s->supports("documentFormattingProvider")) {
        done(false, false);
        return;
    }
    lsp_flush(b.get());
    const size_t revision = b->revision;
    const bool utf8 = s->utf8();
    const Values &v = settings.get(b->lang);
    // Other servers go by this, so it is as the file is indented.
    const bool known = general(b.get()) && b->indent.tabs >= 0;
    const int width = known && b->indent.width ? b->indent.width : v.tab_size;
    const bool spaces = known ? !b->indent.tabs : v.spaces;
    std::weak_ptr<Buffer> weak = b;
    s->request("textDocument/formatting", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"options", json::Value::object({{"tabSize", width}, {"insertSpaces", spaces}})},
    }), [this, weak, revision, utf8, done, name = s->name()](const json::Value &result, const json::Value *error) {
        auto b = weak.lock();
        if (!b || closed) return;
        if (error) {
            const bool late = (*error)["code"].integer() == lsp_timed_out;
            if (!late) b->save_note = "not formatted: " + first_line((*error)["message"].str());
            done(false, late);
            return;
        }
        if (b->revision != revision) {
            b->save_note = "not formatted: you typed on";  // The edits are for another text.
            done(false, false);
            return;
        }
        const bool changed = result.is_array() && !result.a.empty();
        // Ruff gives no reason when it cannot read the file; its diagnostics do.
        if (!changed && b->lang == Language::Python && std::any_of(b->diagnostics.begin(), b->diagnostics.end(), [](const Diagnostic &d) {
                return d.server == PythonWorkspace::lint && (d.code == "invalid-syntax" || d.message.starts_with("SyntaxError"));
            }))
            b->save_note = "not formatted: it has a syntax error";
        if (changed && !apply_text_edits(b.get(), result, utf8)) {
            b->save_note = "not formatted: " + name + " returned overlapping edits";
            done(false, false);
            return;
        }
        done(changed, false);
    }, general(b.get()) ? kRequestTimeoutMs : settings.python.format_timeout_ms);
}

void Window::sort_imports(const BufferPtr &b, std::function<void(bool sorted, bool late)> done) {
    LspClient *s = b->workspace ? b->workspace->servers[PythonWorkspace::lint].get() : nullptr;
    if (!s || !s->ready() || !s->supports("codeActionProvider")) return done(false, false);
    lsp_flush(b.get());
    const bool utf8 = s->utf8();
    json::Value start, end, only = json::Value::array();
    with_doc(b.get(), [&](Editor &e) {
        start = lsp_position(e, 0, utf8);
        end = lsp_position(e, e.send(SCI_GETLENGTH), utf8);
    });
    only.push("source.organizeImports");
    const int limit = settings.python.format_timeout_ms;
    std::weak_ptr<Buffer> weak = b;
    s->request("textDocument/codeAction", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"range", json::Value::object({{"start", start}, {"end", end}})},
        {"context", json::Value::object({{"diagnostics", json::Value::array()}, {"only", only}})},
    }), [this, weak, s, utf8, limit, done, revision = b->revision](const json::Value &result, const json::Value *error) {
        const auto b = weak.lock();
        if (!b || closed) return;
        if (error) return done(false, (*error)["code"].integer() == lsp_timed_out);
        if (b->revision != revision) return done(false, false);
        const json::Value *found = nullptr;  // None when they are in order already.
        for (const auto &a : result.a)
            if (!found && a["kind"].str().rfind("source.organizeImports", 0) == 0) found = &a;
        if (!found) return done(false, false);
        auto apply = [this, weak, utf8, done, revision](const json::Value &action) {
            const auto b = weak.lock();
            if (!b || closed) return;
            if (b->revision != revision) return done(false, false);
            // Only this file's own edits.
            const std::string uri = file_uri(b->path.string());
            bool sorted = false;
            for (const auto &[file, edits] : action["edit"]["changes"].o)
                if (file == uri) sorted |= apply_text_edits(b.get(), edits, utf8);
            for (const auto &change : action["edit"]["documentChanges"].a)
                if (change["textDocument"]["uri"].str() == uri) sorted |= apply_text_edits(b.get(), change["edits"], utf8);
            done(sorted, false);
        };
        const json::Value action = *found;
        if (action.has("edit")) return apply(action);
        s->request("codeAction/resolve", action, [apply, done](const json::Value &r, const json::Value *err) {
            if (err) done(false, (*err)["code"].integer() == lsp_timed_out);
            else apply(r);
        }, limit);
    }, limit);
}

// Format on save: the save waits for Ruff up to format_timeout_ms. On a
// timeout the requested revision is saved unformatted and late edits are
// dropped. Text typed meanwhile is never marked saved.
void Window::save_with_format(const BufferPtr &b, fs::path target, bool overwrite) {
    const size_t revision = b->revision;
    auto snapshot = std::make_shared<Buffer::Saved>();
    auto take = [this, snapshot](const BufferPtr &b) {
        with_doc(b.get(), [&](Editor &e) {
            snapshot->text = e.text();
            mark_save(b.get(), e);
        });
        snapshot->revision = b->saving_revision = b->revision;
    };
    try {
        take(b);
    } catch (const std::bad_alloc &) {
        return start_save(b, target, overwrite);  // Which tells of it.
    }
    b->saving = b->formatting = true;  // Further saves queue behind this one.
    message("Formatting " + b->name() + "…");
    std::weak_ptr<Buffer> weak = b;
    auto expected = std::make_shared<size_t>(revision);  // Sorting imports moves it on.
    auto finish = [this, weak, target, overwrite, snapshot, expected](bool formatted, bool late) {
        auto b = weak.lock();
        if (!b || closed) return;
        b->saving = b->formatting = false;
        if (formatted || b->revision == *expected) {
            if (late) b->save_note = "not formatted: Ruff did not answer in time";
            start_save(b, target, overwrite);
            return;
        }
        // Typing continued: save the requested text, which leaves the newer text unsaved.
        if (late) b->save_note = "not formatted: Ruff did not answer in time";
        else if (b->save_note.empty()) b->save_note = "not formatted: you typed on";
        b->save_behind = true;
        snapshot->at = b->save_mark ? b->save_mark->at : -1;  // Gone if it was undone, and typed over.
        start_save(b, target, overwrite, snapshot.get());
    };
    when_ruff_ready(b, [this, weak, finish, expected, take] {
        auto b = weak.lock();
        if (!b || closed) return;
        b->save_note = unformatted_reason(b.get());
        if (const LspClient *s = b->workspace ? b->workspace->servers[PythonWorkspace::lint].get() : nullptr;
            !s || !s->ready())
            return finish(false, s && b->save_note.empty());
        // What you typed since Ctrl+S is not part of this save, even if Ruff only now begins.
        auto format = [this, weak, finish, expected] {
            const auto b = weak.lock();
            if (!b || closed) return;
            if (b->revision != *expected) return finish(false, false);
            format_python(b, finish);
        };
        if (b->revision != *expected) return finish(false, false);
        if (!settings.python.sort_imports_on_save) return format();
        sort_imports(b, [weak, finish, format, expected, take, this](bool sorted, bool late) {
            const auto b = weak.lock();
            if (!b || closed) return;
            if (late) return finish(false, true);
            if (sorted) {
                *expected = b->revision;
                try {
                    take(b);
                } catch (const std::bad_alloc &) {
                    return finish(true, false);  // Without a copy the text cannot wait for more.
                }
            }
            format();
        });
    });
}

bool Window::formats_on_save(const Buffer *b, const fs::path &target) const {
    return settings.python.format_on_save && b->lang == Language::Python && language_for(target) == Language::Python &&
           !b->reduced && !b->results;
}

std::string Window::unformatted_reason(const Buffer *b) const {
    if (!settings.python.ruff) return "not formatted: Ruff is turned off in the settings";
    const PythonWorkspace *ws = b->workspace;
    if (!ws) return "not formatted: Ruff has not started for this file";
    const LspClient *s = ws->servers[PythonWorkspace::lint].get();
    if (!s) return ws->blocked[PythonWorkspace::lint] ? "not formatted: click the Python status to allow this project's Ruff"
                                                      : "not formatted: no Ruff found for this project (Tools > Python > Install ty and Ruff)";
    if (s->state() == LspClient::State::Failed || s->state() == LspClient::State::Off)
        return "not formatted: Ruff is not running";
    return {};
}

// Runs then once Ruff is ready, has failed, or has had format_timeout_ms.
void Window::when_ruff_ready(const BufferPtr &b, std::function<void()> then) {
    auto starting = [](const Buffer *b) {
        const LspClient *s = b->workspace ? b->workspace->servers[PythonWorkspace::lint].get() : nullptr;
        return s && s->state() == LspClient::State::Starting;
    };
    if (!starting(b.get())) return then();
    if (trace) std::fprintf(stderr, "save waits for Ruff\n");
    ruff_waits.push_back({b, g_get_monotonic_time() + settings.python.format_timeout_ms * 1000, std::move(then)});
    if (ruff_timer) return;
    ruff_timer = g_timeout_add(10, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        std::vector<std::function<void()>> due;
        std::erase_if(w->ruff_waits, [&](RuffWait &wait) {
            const auto b = wait.buf.lock();
            const LspClient *s = b && b->workspace ? b->workspace->servers[PythonWorkspace::lint].get() : nullptr;
            if (s && s->state() == LspClient::State::Starting && g_get_monotonic_time() < wait.until) return false;
            due.push_back(std::move(wait.then));
            return true;
        });
        const bool more = !w->ruff_waits.empty();
        if (!more) w->ruff_timer = 0;
        for (auto &fn : due) fn();
        return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
    }, this);
}

// Installs what is missing for this user, in ~/.local/bin, after asking: it
// downloads programs.
void Window::install_python_tools() {
    if (tool_install && tool_install->running()) return message("ty and Ruff are being installed…");
    auto present = [](const char *name) {
        const fs::path home = g_get_home_dir();
        return !find_on_path(name).empty() || is_executable(home / ".local/bin" / name) || is_executable(home / ".cargo/bin" / name);
    };
    std::vector<std::string> wanted;
    if (!present("ruff")) wanted.push_back("ruff");
    if (settings.python.type_checker == "ty" && !present("ty")) wanted.push_back("ty");
    if (wanted.empty()) return message("Ruff and ty are installed already.");
    std::vector<std::string> base;
    for (const auto &[name, args] : std::vector<std::pair<std::string, std::vector<std::string>>>{
             {"uv", {"tool", "install"}}, {"pipx", {"install"}}}) {
        fs::path tool = find_on_path(name);
        if (const fs::path own = fs::path(g_get_home_dir()) / ".local/bin" / name; tool.empty() && is_executable(own)) tool = own;
        if (tool.empty()) continue;
        base = {tool.string()};
        base.insert(base.end(), args.begin(), args.end());
        break;
    }
    if (base.empty())
        return message("uv or pipx is needed to install Ruff and ty. See docs.astral.sh/uv, or set ruff_command in settings-user.ini.");
    std::string names, commands;
    std::vector<std::vector<std::string>> steps;
    for (const auto &w : wanted) {
        auto step = base;
        step.push_back(w);
        names += (names.empty() ? "" : " and ") + std::string(w == "ruff" ? "Ruff" : w);
        commands += "\n    " + fs::path(base[0]).filename().string();
        for (size_t i = 1; i < step.size(); ++i) commands += " " + step[i];
        steps.push_back(std::move(step));
    }
    if (ask("Install " + names + "?", "Ruff checks and formats Python files; ty checks types. STC will download them from "
                                      "PyPI for your user only, by running:\n" + commands,
            {{"_Cancel", 0}, {"_Install", 1}}, 0) != 1)
        return;
    run_tool_install(std::move(steps), 0, names);
}

void Window::run_tool_install(std::vector<std::vector<std::string>> steps, size_t step, std::string names) {
    if (step == steps.size()) {
        for (auto &w : workspaces)
            if (w->general.empty()) restart_python_servers(*w);
        message(names + " installed.");
        return;
    }
    message("Installing " + steps[step].back() + "…");
    SpawnOptions options;
    options.argv = steps[step];
    options.cwd = g_get_home_dir();
    tool_install_output.clear();
    tool_install = std::make_unique<Process>();
    tool_install->on_output = [this](const std::string &chunk) { tool_install_output += chunk; };
    tool_install->on_exit = [this, steps, step, names](int status) {
        if (closed) return;
        if (trace) std::fprintf(stderr, "installed %s status=%d\n", steps[step].back().c_str(), status);
        if (status != 0) {
            while (!tool_install_output.empty() && tool_install_output.back() == '\n') tool_install_output.pop_back();
            const std::string last = tool_install_output.substr(tool_install_output.rfind('\n') + 1);
            message(steps[step].back() + " could not be installed: " + (last.empty() ? "it gave no reason" : last));
            return;
        }
        // Not from within the callback of the process it replaces.
        on_main([this, steps, step, names] {
            if (!closed) run_tool_install(steps, step + 1, names);
        });
    };
    std::string error;
    if (!tool_install->start(options, error)) message("Could not run " + options.argv[0] + ": " + error);
}

// Asks the servers what they would do about the problems between two places.
// quick_only: corrections of these problems, not other changes to the code.
void Window::find_fixes(Buffer *b, sptr_t from, sptr_t to, bool quick_only, int timeout_ms, std::function<void(std::vector<Fix>)> done) {
    if (!b->workspace) return done({});
    struct Answers {
        std::vector<Fix> of[2];
        int pending = 1;  // This function itself, so that done runs once.
    };
    auto answers = std::make_shared<Answers>();
    auto finish = [answers, done = std::move(done)] {
        if (--answers->pending) return;
        std::vector<Fix> all = std::move(answers->of[PythonWorkspace::lint]);
        for (auto &fix : answers->of[PythonWorkspace::types]) all.push_back(std::move(fix));
        done(std::move(all));
    };
    lsp_flush(b);
    for (int which = 0; which < 2; ++which) {
        LspClient *s = b->workspace->servers[which].get();
        if (!s || !s->ready() || !s->supports("codeActionProvider")) continue;
        json::Value diags = json::Value::array(), range;
        with_doc(b, [&](Editor &e) {
            for (const auto &d : b->diagnostics)
                if (d.server == which && d.start <= to && from <= std::max(d.end, d.start + 1)) diags.push(d.raw);
            range = json::Value::object({{"start", lsp_position(e, from, s->utf8())}, {"end", lsp_position(e, to, s->utf8())}});
        });
        if (quick_only && diags.a.empty()) continue;
        json::Value context = json::Value::object({{"diagnostics", diags}});
        if (quick_only) {
            // The whole of each problem: a server may ignore what begins elsewhere.
            range = diags.a[0]["range"];
            json::Value only = json::Value::array();
            only.push("quickfix");
            context = json::Value::object({{"diagnostics", diags}, {"only", only}});
        }
        ++answers->pending;
        s->request("textDocument/codeAction", json::Value::object({
            {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
            {"range", range},
            {"context", context},
        }), [answers, finish, which, quick_only](const json::Value &result, const json::Value *error) {
            if (!error)
                for (const auto &a : result.a) {
                    const std::string kind = a["kind"].str();
                    if (a["disabled"].is_object() || (quick_only && !kind.empty() && !kind.starts_with("quickfix"))) continue;
                    answers->of[which].push_back({a["title"].str(), kind, a, which});
                }
            finish();
        }, timeout_ms);
    }
    finish();
}

// Makes the change, unless the text or the server is no longer what it was.
void Window::apply_fix(const Fix &fix, uint64_t serial, size_t revision) {
    auto server = [this, serial, which = fix.server](Buffer *&b) -> LspClient * {
        for (const auto &open : buffers)
            if (open->serial == serial) b = open.get();
        LspClient *s = b && b->workspace ? b->workspace->servers[which].get() : nullptr;
        return s && s->ready() ? s : nullptr;
    };
    auto run = [this, server, revision, title = fix.title](const json::Value &action) {
        Buffer *b = nullptr;
        LspClient *s = server(b);
        if (!s) return;
        if (action.has("edit")) {
            if (!apply_workspace_edit(action["edit"], s->utf8(), b, revision)) return;
            message("Done: " + title);
        }
        if (action["command"].is_object())
            s->request("workspace/executeCommand", json::Value::object({
                {"command", action["command"]["command"]},
                {"arguments", action["command"]["arguments"]},
            }), nullptr, kRequestTimeoutMs);
        else if (action["command"].is_string())
            s->request("workspace/executeCommand", json::Value::object({
                {"command", action["command"]}, {"arguments", action["arguments"]}}), nullptr, kRequestTimeoutMs);
    };
    Buffer *b = nullptr;
    LspClient *s = server(b);
    if (!s) return message("The server that proposed this is no longer running.");
    if (!fix.action.has("edit") && !fix.action.has("command") && s->capabilities()["codeActionProvider"]["resolveProvider"].truthy())
        s->request("codeAction/resolve", fix.action, [run](const json::Value &r, const json::Value *err) {
            if (!err) run(r);
        }, kRequestTimeoutMs);
    else
        run(fix.action);
}

void Window::quick_fix() {
    Buffer *b = python_buffer();
    if (!b) return;
    Editor &e = current().view->edit;
    const sptr_t line = e.line_of(e.send(SCI_GETCURRENTPOS));
    bool any = false;
    for (const auto &s : b->workspace->servers) any |= s && s->ready() && s->supports("codeActionProvider");
    if (!any) return message("No running server offers fixes.");
    find_fixes(b, e.send(SCI_POSITIONFROMLINE, line), e.send(SCI_GETLINEENDPOSITION, line), false, kRequestTimeoutMs,
               [this, b, serial = b->serial, revision = b->revision](std::vector<Fix> fixes) {
        if (current().shown != b || b->serial != serial || b->revision != revision) return;
        if (fixes.empty()) return message("No fixes here.");
        palette_items.clear();
        for (auto &fix : fixes) {
            LspClient *s = b->workspace ? b->workspace->servers[fix.server].get() : nullptr;
            const std::string title = fix.title, about = (s ? s->name() : "") + (fix.kind.empty() ? "" : " · " + fix.kind);
            palette_items.push_back({title, about, [this, fix = std::move(fix), serial, revision] { apply_fix(fix, serial, revision); }});
        }
        show_items("Fixes and actions");
    });
}

void Window::organize_imports() {
    LspClient *s = nullptr;
    Buffer *b = python_buffer(&s, false);
    if (!b) return;
    Editor &e = current().view->edit;
    const bool utf8 = s->utf8();
    // Ruff answers with an action whose edit is resolved on request.
    s->request("textDocument/codeAction", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"range", json::Value::object({{"start", lsp_position(e, 0, utf8)},
                                       {"end", lsp_position(e, e.send(SCI_GETLENGTH), utf8)}})},
        {"context", json::Value::object({{"diagnostics", json::Value::array()}, {"only", [] {
            json::Value only = json::Value::array();
            only.push("source.organizeImports");
            return only;
        }()}})},
    }), [this, s, utf8, b, revision = b->revision](const json::Value &result, const json::Value *error) {
        if (error || result.a.empty()) return message("Imports are already organized.");
        const json::Value action = result.a[0];
        auto apply = [this, utf8, b, revision](const json::Value &a) {
            if (!a.has("edit")) return message("Imports are already organized.");
            if (apply_workspace_edit(a["edit"], utf8, b, revision)) message("Organized imports.");
        };
        if (action.has("edit")) apply(action);
        else s->request("codeAction/resolve", action, [apply](const json::Value &r, const json::Value *err) {
            if (!err) apply(r);
        }, kRequestTimeoutMs);
    }, kRequestTimeoutMs);
}

// ── Choosing interpreters and tools ─────────────────────────────────────

void Window::choose_interpreter() {
    Buffer *b = current().shown;
    fs::path root;
    if (b && b->workspace && !general(b)) root = b->workspace->root;
    else if (b && !b->path.empty() && b->lang == Language::Python) root = python_root(b->path);
    else if (!project_root.empty()) root = project_root;
    else return message("Open a Python file or a folder first.");
    std::vector<std::pair<fs::path, std::string>> found;
    auto add = [&](const fs::path &p, const std::string &why) {
        if (!is_executable(p)) return;
        for (const auto &f : found)
            if (f.first == p) return;
        found.emplace_back(p, why);
    };
    add(root / ".venv/bin/python", "project .venv");
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (fs::exists(it->path() / "pyvenv.cfg", ec)) add(it->path() / "bin/python", "in the project");
    if (const char *active = g_getenv("VIRTUAL_ENV")) add(fs::path(active) / "bin/python", "active when STC started");
    const fs::path home = g_get_home_dir();
    for (const auto &base : {home / ".virtualenvs", home / ".venvs", home / "miniconda3/envs", home / "anaconda3/envs",
                             home / "micromamba/envs", home / ".local/share/uv/python"})
        for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
            add(it->path() / "bin/python", "in " + display_path(base));
            add(it->path() / "bin/python3", "in " + display_path(base));
        }
    for (const char *name : {"python3", "python3.14", "python3.13", "python3.12", "python3.11", "python3.10", "python3.9"})
        if (auto p = find_on_path(name); !p.empty()) add(p, "on PATH");
    PythonWorkspace *ws = b && !general(b) ? b->workspace : nullptr;
    palette_items.clear();
    if (ws && !ws->untrusted.empty())
        palette_items.push_back({"Use this project's own tools", "run " + ws->untrusted, [this, root] {
            save_python_choice(root, "trusted", "true");
            restart_python_servers(root);
            message("Using the tools in this project's environment.");
        }});
    palette_items.push_back({"Automatic", "python_venv_path, the nearest .venv or python3 on PATH", [this, root] {
        save_python_choice(root, "interpreter", "");
        save_python_choice(root, "trusted", "true");
        restart_python_servers(root);
        message("Using the automatic interpreter choice.");
    }});
    for (const auto &[path, why] : found) {
        const fs::path cfg = path.parent_path().parent_path() / "pyvenv.cfg";
        const std::string version = version_of(path, cfg);
        const bool current_choice = ws && ws->env.python == path;
        palette_items.push_back({display_path(path) + (current_choice ? "  ✓" : ""),
                                 "Python " + version + " · " + why, [this, root, path] {
            save_python_choice(root, "interpreter", path.string());
            save_python_choice(root, "trusted", "true");
            restart_python_servers(root);
            message("Python interpreter: " + path.string());
        }});
    }
    if (python_trusted(root)) {
        palette_items.push_back({"Stop using this project's own tools", "ty and Ruff from your system instead",
                                 [this, root] {
            save_python_choice(root, "interpreter", "");
            save_python_choice(root, "trusted", "");
            restart_python_servers(root);
            message("STC no longer runs the tools in this project's folder.");
        }});
    }
    show_items("Interpreter for " + display_path(root) + " · choosing one also allows the project's own tools");
}

void Window::choose_checker() {
    Buffer *b = current().shown;
    if (!b || !b->workspace || general(b)) return message("Open a saved Python file first.");
    const fs::path root = b->workspace->root;
    palette_items.clear();
    const std::string now = b->workspace->checker;
    for (const auto &[id, title, hint] : std::vector<std::tuple<std::string, std::string, std::string>>{
             {"", "Default from settings", "type_checker=" + settings.python.type_checker},
             {"ty", "ty", "fast; the default"},
             {"pyright", "Pyright", "to match CI or existing Pyright settings"},
             {"none", "None", "Ruff only"}}) {
        palette_items.push_back({title + (id == now ? "  ✓" : ""), hint, [this, root, id] {
            save_python_choice(root, "checker", id);
            restart_python_servers(root);
        }});
    }
    show_items("Type checker for " + display_path(root));
}

void Window::show_python_log() {
    Buffer *b = current().shown;
    PythonWorkspace *ws = b && b->workspace ? b->workspace : workspaces.empty() ? nullptr : workspaces.front().get();
    if (!ws) return message("No language servers have started.");
    std::string text = "Root: " + ws->root.string() + "\n";
    if (ws->general.empty())
        text += "Interpreter: " + ws->env.python.string() + " (" + ws->env.origin + ")\nType checker: " + ws->checker + "\n";
    if (!ws->untrusted.empty())
        text += "Not run until you allow this project's tools (Python: Select Interpreter): " + ws->untrusted + "\n";
    for (int i = 0; i < 2; ++i) {
        if (!ws->missing[i].empty()) text += "\n" + ws->missing[i] + "\n";
        if (ws->servers[i]) text += "\n" + ws->servers[i]->log() + "\n";
    }
    show_log(text, "Language server log");
}

void Window::show_log(const std::string &text, const std::string &name) {
    new_file();
    Group &g = current();
    g.view->edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(text.c_str()));
    g.view->edit.send(SCI_SETSAVEPOINT);
    g.view->edit.send(SCI_EMPTYUNDOBUFFER);
    if (Buffer *log = g.shown) {
        log->label = name;
        update_tabs(log);
    }
}

}  // namespace stc
