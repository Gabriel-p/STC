// Suggestions of GitHub Copilot, in grey at the caret. GitHub's
// own language server asks for them, keeps the account and signs in; STC tells
// it the text, shows what it answers and says what was taken.
//
// Nothing here runs, and nothing leaves the computer, until it is turned on.
// The server starts with the first letter typed in a file, and gets only
// the files that a suggestion was asked for.
#include "app/copilot.hpp"
#include "io/worker.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace stc {
namespace {
constexpr guint kPauseMs = 150;          // Typing stops this long before STC asks.
constexpr int kAnswerMs = 15000;
constexpr gint64 kTryAgainUs = 20 * G_USEC_PER_SEC;  // After GitHub could not be reached.
constexpr sptr_t kMostBytes = 1 << 20;   // Of a file.
constexpr sptr_t kMostTyped = 200;       // More at once was pasted or put there by a command.
constexpr size_t kMostBelow = 60;        // Lines shown under the caret's.
const char *const kProgram = "copilot-language-server";

fs::path server_folder() { return fs::path(g_get_user_data_dir()) / "stc/copilot"; }

// The numbers of a version, for comparing. Nothing for other names.
std::vector<int> version_of(const std::string &name) {
    std::vector<int> out;
    for (size_t from = 0; from <= name.size();) {
        const size_t end = std::min(name.find('.', from), name.size());
        const std::string part = name.substr(from, end - from);
        if (part.empty() || part.size() > 8 || part.find_first_not_of("0123456789") != std::string::npos) return {};
        out.push_back(std::atoi(part.c_str()));
        from = end + 1;
    }
    return out;
}

// The newest one that STC downloaded.
fs::path own_server() {
    std::vector<int> best;
    fs::path found;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(server_folder(), ec)) {
        const auto version = version_of(entry.path().filename().string());
        if (version > best && is_executable(entry.path() / kProgram)) best = version, found = entry.path() / kProgram;
    }
    return found;
}

std::string with_plain_ends(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out += '\n';
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string spaced(std::string_view row, int tab) {
    std::string out;
    int column = 0;
    for (char c : row) {
        if (c == '\t') {
            const int n = tab - column % tab;
            out.append(static_cast<size_t>(n), ' ');
            column += n;
        } else {
            out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
            column += (c & 0xc0) != 0x80;
        }
    }
    return out;
}

// A complaint ends with a full stop.
std::string sentence(std::string s) {
    s = first_line(s);
    if (!s.empty() && !std::strchr(".!?", s.back())) s += '.';
    return s;
}
}  // namespace

void Window::CopilotDelete::operator()(Copilot *c) const { delete c; }

Window::Copilot::~Copilot() {
    drop_question();
    download.reset();
    client.reset();
}

// ── Where it is for ─────────────────────────────────────────────────────

bool Window::Copilot::offered(const Buffer *b) const {
    return b && b->ready && b->doc && !b->path.empty() && !b->repl && !b->reduced && !b->results && !b->preview && !withheld(b);
}

// The settings may have a token too.
bool Window::Copilot::withheld(const Buffer *b) const {
    return ghost::secret(b->path) || b->path.parent_path() == win->settings_path().parent_path();
}

fs::path Window::Copilot::root(const Buffer *b) const {
    return b->lang == Language::Python && b->workspace ? b->workspace->root : win->python_root(b->path);
}

bool Window::Copilot::off_here(const Buffer *b) const { return win->python_choice(root(b), "copilot") == "off"; }

// ── The server and the account ──────────────────────────────────────────

void Window::Copilot::find_program() {
    program.clear();
    if (const std::string &named = win->settings.copilot.command; !named.empty()) {
        const fs::path p = named.starts_with("~/") ? fs::path(g_get_home_dir()) / named.substr(2) : fs::path(named);
        program = p.is_absolute() ? (is_executable(p) ? p : fs::path()) : find_on_path(named);
        return;
    }
    program = own_server();
    if (program.empty()) program = find_on_path(kProgram);
}

void Window::Copilot::start() {
    if (client) {
        if (client->state() == LspClient::State::Off) client->start();
        return;
    }
    if (download && download->running()) return;
    find_program();
    if (program.empty()) return win->copilot_status();
    LspClient::Spec spec;
    spec.name = "Copilot";
    spec.process.argv = {program.string(), "--stdio"};
    spec.process.cwd = "/";
    const json::Value self = json::Value::object({{"name", "STC"}, {"version", STC_VERSION}});
    spec.init_options = json::Value::object({{"editorInfo", self}, {"editorPluginInfo", self}});
    // Anything but "all" is off: GitHub gets no statistics about how it is used.
    const json::Value quiet = json::Value::object({{"telemetryLevel", "off"}});
    spec.configuration = [quiet](const std::string &section) { return section == "telemetry" ? quiet : json::Value{}; };
    client = std::make_unique<LspClient>(std::move(spec));
    client->on_ready = [this, quiet] {
        client->notify("workspace/didChangeConfiguration", json::Value::object({{"settings", json::Value::object({{"telemetry", quiet}})}}));
        check_account();
    };
    client->on_state = [this] {
        if (!client->ready()) {
            open.clear();
            looked_at = 0;
            asked = checking = 0;  // The bar is told below.
            account = Account::Unknown;
            cut_off = false;
        }
        if (client->state() == LspClient::State::Failed) {
            wanted = Wanted::No;
            setting_up = false;
            win->message(client->problem());
        }
        win->copilot_status();
    };
    client->on_notification = [this](const std::string &method, const json::Value &params) {
        if (method == "didChangeStatus") status_changed(params);
        else if (method == "window/showMessage" || method == "window/showMessageRequest") win->message("Copilot: " + sentence(params["message"].str()));
    };
    client->on_show_document = [this](const std::string &uri) {
        if (!uri.starts_with("https://")) return false;
        win->open_address(uri);
        return true;
    };
    client->start();
}

void Window::Copilot::stop() {
    hide();
    drop_question();
    wanted = Wanted::No;
    open.clear();
    looked_at = 0;
    account = Account::Unknown;
    trouble.clear();
    if (client) client->stop();
    client.reset();
    win->copilot_status();
}

void Window::Copilot::check_account() {
    checking = client->request("checkStatus", json::Value::object(), [this](const json::Value &result, const json::Value *error) {
        checking = 0;
        checked_us = g_get_monotonic_time();
        cut_off = error != nullptr;
        if (!error) return account_known(result);
        // Without a network, or while GitHub is down. The next letters typed try again.
        account = Account::Unknown;
        const bool tell = std::exchange(setting_up, false) | (std::exchange(wanted, Wanted::No) == Wanted::Asked);
        if ((*error)["code"].integer() != lsp_not_running) {
            trouble = "GitHub could not be asked about your account: " + sentence((*error)["message"].str());
            if (tell) win->message(trouble);
            else win->note("Copilot", trouble, true);
        }
        win->copilot_status();
    }, 2 * kAnswerMs);
}

void Window::Copilot::account_known(const json::Value &status) {
    const std::string &said = status["status"].str();
    user = status["user"].str();
    account = said == "OK" || said == "MaybeOK" || said == "AlreadySignedIn" ? Account::In : said == "NotAuthorized" ? Account::Refused : Account::Out;
    if (win->trace) std::fprintf(stderr, "copilot account %s\n", said.c_str());
    const bool mine = std::exchange(setting_up, false);
    if (account == Account::In) {
        trouble.clear();
        if (mine) win->message("Copilot is on" + (user.empty() ? "" : ", signed in as " + user) + ". It suggests as you type.");
        if (const Wanted w = std::exchange(wanted, Wanted::No); w != Wanted::No) ask(w == Wanted::Asked);
    } else {
        const bool by_hand = std::exchange(wanted, Wanted::No) == Wanted::Asked;
        if (account == Account::Refused) {
            trouble = "GitHub says that this account has no Copilot. It has a free plan: see github.com/settings/copilot.";
            if (mine || by_hand) win->message(trouble);
        } else if (mine) {
            sign_in();
        } else if (by_hand) {
            win->message("Copilot needs you to sign in: click it at the bottom.");
        }
    }
    win->copilot_status();
}

void Window::Copilot::status_changed(const json::Value &params) {
    const std::string &kind = params["kind"].str();
    const std::string said = sentence(params["message"].str());
    if (win->trace) std::fprintf(stderr, "copilot says %s %s\n", kind.c_str(), said.c_str());
    if (kind == "Normal" || kind == "Inactive") {
        trouble = kind == "Inactive" ? (said.empty() ? "It is not for this file." : said) : "";
        if (kind == "Normal" && (account == Account::Out || cut_off) && !checking) check_account();  // Signed in from another editor.
    } else if (!said.empty() && said != trouble) {
        trouble = said;
        if (account == Account::In) {
            win->note("Copilot", said, true);
            if (kind == "Error" && !checking) check_account();
        }
    }
    win->copilot_status();
}

void Window::Copilot::sign_in() {
    if (!client || !client->ready()) {
        setting_up = true;
        return start();
    }
    client->request("signIn", json::Value::object(), [this](const json::Value &result, const json::Value *error) {
        if (error) return win->message("Could not sign in: " + sentence((*error)["message"].str()));
        if (result["userCode"].str().empty()) {
            setting_up = true;
            return check_account();
        }
        // A window that waits for an answer, so not from within the server's.
        on_main([w = win, code = result["userCode"].str(), command = result["command"]] {
            if (!w->closed && w->copilot) w->copilot->finish_sign_in(code, command);
        });
    }, 2 * kAnswerMs);
}

void Window::Copilot::finish_sign_in(const std::string &code, const json::Value &command) {
    Window *w = win;
    if (w->ask("Sign in to GitHub Copilot", "GitHub's page opens in your browser and asks for this code:\n\n    " + code +
                   "\n\n“Open GitHub” copies it, so just paste it there. You sign in on that page: STC does not see your password.",
               {{"_Cancel", 0}, {"_Open GitHub", 1}}, 1, 0) != 1)
        return w->copilot_status();
    if (!w->copilot || !w->copilot->client) return;  // Turned off meanwhile.
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), code.c_str(), -1);
    w->message("Waiting for you to sign in to GitHub…");
    json::Value arguments = command["arguments"].is_array() ? command["arguments"] : json::Value::array();
    client->request("workspace/executeCommand", json::Value::object({{"command", command["command"].str()}, {"arguments", std::move(arguments)}}),
                    [this](const json::Value &, const json::Value *error) {
        if (error) return win->message("Could not sign in: " + sentence((*error)["message"].str()));
        setting_up = true;
        check_account();
    });
}

// ── Getting the server ──────────────────────────────────────────────────

void Window::Copilot::get_server() {
    if (download && download->running()) return win->message("Copilot's server is being downloaded…");
    const fs::path python = find_on_path("python3");
    if (python.empty()) {
        setting_up = false;
        return win->message("Downloading Copilot's server needs python3, which is not on PATH.");
    }
    win->message("Downloading Copilot's server…");
    heard.clear();
    progress = "…";
    SpawnOptions options;
    options.argv = {python.string(), "-I", "-c", ghost::kFetch, server_folder().string()};
    options.cwd = "/";
    download = std::make_unique<Process>();
    download->on_output = [this](const std::string &chunk) {
        heard += chunk;
        for (size_t end; (end = heard.find('\n')) != std::string::npos; heard.erase(0, end + 1)) heard_line(heard.substr(0, end));
    };
    download->on_exit = [this](int) {
        const std::string left = std::exchange(progress, "");
        if (left != "done") {
            setting_up = false;
            if (left != "failed") win->message("Copilot's server could not be downloaded.");
        }
        win->copilot_status();
    };
    std::string error;
    if (!download->start(options, error)) {
        download.reset();
        progress.clear();
        setting_up = false;
        win->message("Could not run python3: " + error);
    }
    win->copilot_status();
}

void Window::Copilot::heard_line(const std::string &line) {
    if (win->trace) std::fprintf(stderr, "copilot download %s\n", line.c_str());
    const size_t gap = line.find(' ');
    const std::string what = line.substr(0, gap), rest = gap == std::string::npos ? "" : line.substr(gap + 1);
    if (what == "size") {
        progress = " 0 of " + rest + " MB";
    } else if (what == "got") {
        if (const size_t of = progress.find(" of "); of != std::string::npos) progress = " " + rest + progress.substr(of);
    } else if (what == "same" || what == "ok") {
        progress = "done";
        const bool newer = what == "ok" && client;
        find_program();
        win->message(what == "same" ? "Copilot's server is the newest one, " + rest + "." : "Copilot's server " + rest + " is installed.");
        // Not from within the callback of the process.
        on_main([w = win, newer] {
            if (w->closed || !w->copilot) return;
            if (newer) w->copilot->stop();
            w->copilot->download.reset();
            if (newer || w->copilot->setting_up) w->copilot->start();
        });
    } else if (what == "error") {
        progress = "failed";
        win->message("Copilot's server could not be downloaded: " + sentence(rest));
    }
    win->copilot_status();
}

// ── Asking ──────────────────────────────────────────────────────────────

// Of a tab without an ending that would tell.
static const char *id_of(Language lang) {
    switch (lang) {
    case Language::Json: return "json";
    case Language::Yaml: return "yaml";
    case Language::JavaScript: return "javascript";
    case Language::TypeScript: return "typescript";
    case Language::Html: return "html";
    case Language::Css: return "css";
    default: return "plaintext";
    }
}

// What the protocol calls the kind of file it is shown as, or else as its name says.
static std::string language_of(const Buffer *b) {
    switch (b->lang) {
    case Language::Python: return "python";
    case Language::LaTeX: return "latex";
    case Language::BibTeX: return "bibtex";
    case Language::Markdown: return "markdown";
    case Language::Rst: return "restructuredtext";
    case Language::Ini: return b->path.extension() == ".toml" ? "toml" : "ini";
    case Language::Csv: return "csv";
    default: break;
    }
    const std::string ending = b->path.extension().string(), name = b->path.filename().string();
    if (name == "Makefile" || name == "makefile" || name == "GNUmakefile") return "makefile";
    if (name == "Dockerfile") return "dockerfile";
    if (name == "CMakeLists.txt") return "cmake";
    return ending.empty() || ending == ".txt" || ending == ".log" ? id_of(b->lang) : ServerPrefs{}.language_id(b->path);
}

int Window::Copilot::tell_text(Buffer *b, Editor &e) {
    const std::string uri = file_uri(b->path.string());
    if (const auto it = open.find(b->serial); it != open.end() && it->second.uri != uri) close(b->serial);  // Saved as another file.
    Open &o = open[b->serial];
    if (o.version == 0 || o.doc != b->doc || o.revision != b->revision) {
        std::string text = e.text();
        if (!g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) {
            if (o.version == 0) open.erase(b->serial);
            return -1;
        }
        if (o.version == 0) {
            // What it may look at: a project, but not the folder that a loose file happens to be in.
            std::error_code ec;
            if (const fs::path folder = root(b); folder != g_get_home_dir() && folder.has_relative_path() &&
                (!win->project_folder(folder).empty() || b->lang == Language::Python || folder != b->path.parent_path() || fs::exists(folder / ".git", ec)))
                client->add_folder(file_uri(folder.string()), folder.filename().string());
            client->notify("textDocument/didOpen", json::Value::object({{"textDocument", json::Value::object({
                {"uri", uri}, {"languageId", language_of(b)}, {"version", 1}, {"text", std::move(text)}})}}));
            o = {uri, b->doc, b->revision, 1};
        } else {
            json::Value changes = json::Value::array();
            changes.push(json::Value::object({{"text", std::move(text)}}));
            o.doc = b->doc;
            o.revision = b->revision;
            client->notify("textDocument/didChange", json::Value::object({
                {"textDocument", json::Value::object({{"uri", uri}, {"version", ++o.version}})}, {"contentChanges", std::move(changes)}}), uri);
        }
    }
    if (looked_at != b->serial) {
        looked_at = b->serial;
        client->notify("textDocument/didFocus", json::Value::object({{"textDocument", json::Value::object({{"uri", uri}})}}));
    }
    return o.version;
}

void Window::Copilot::close(uint64_t file) {
    const auto it = open.find(file);
    if (it == open.end()) return;
    if (client) client->notify("textDocument/didClose", json::Value::object({{"textDocument", json::Value::object({{"uri", it->second.uri}})}}));
    open.erase(it);
    if (looked_at == file) looked_at = 0;
}

void Window::Copilot::drop_question() {
    if (timer) g_source_remove(std::exchange(timer, 0));
    if (asked && client) client->cancel(asked);
    set_asked(0);
}

void Window::Copilot::set_asked(int64_t question) {
    if (std::exchange(asked, question) != question) win->copilot_status();
}

void Window::Copilot::soon() {
    if (timer) g_source_remove(timer);
    timer = g_timeout_add(kPauseMs, [](gpointer data) -> gboolean {
        auto *c = static_cast<Copilot *>(data);
        c->timer = 0;
        c->ask(false);
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::Copilot::ask(bool manual) {
    const auto no = [&](const std::string &why) {
        if (manual) win->message(why);
    };
    View &v = *win->current().view;
    Buffer *b = win->current().shown;
    Editor &e = v.edit;
    if (!offered(b))
        return no(!b || b->results || b->repl ? "Copilot suggests in files only."
                  : b->path.empty()           ? "Save the file first: Copilot is for files that have a name."
                  : withheld(b)               ? "Copilot is not given " + b->name() + ", because such files may hold passwords or keys."
                                              : "This file is too large for Copilot.");
    if (off_here(b)) return no("Copilot is off in this project. Click it at the bottom to change that.");
    if (!manual && gtk_window_get_focus(GTK_WINDOW(win->window)) != e.widget) return;
    if (e.send(SCI_GETSELECTIONS) > 1 || !e.send(SCI_GETSELECTIONEMPTY)) return no("Copilot suggests at one caret, without a selection.");
    if (e.send(SCI_GETLENGTH) > kMostBytes) return no("This file is too large for Copilot.");
    const sptr_t pos = e.send(SCI_GETCURRENTPOS), end = e.send(SCI_GETLINEENDPOSITION, e.line_of(pos));
    if (!manual && (end - pos > 1000 || !ghost::open_end(e.range(pos, end)))) return;
    if (!client || !client->ready() || account != Account::In) {
        if (client && client->ready() && !checking) {
            // It may have changed, and else it says what to do.
            if (manual || (cut_off && g_get_monotonic_time() - checked_us > kTryAgainUs)) {
                wanted = manual ? Wanted::Asked : Wanted::Typing;
                check_account();
            }
            return;
        }
        wanted = manual ? Wanted::Asked : Wanted::Typing;
        start();
        if (program.empty()) {
            wanted = Wanted::No;
            return no("Copilot's server is not installed. Click Copilot at the bottom to get it.");
        }
        return no(client && client->state() == LspClient::State::Failed ? client->problem() : "Copilot is starting…");
    }
    drop_question();
    const int version = tell_text(b, e);
    if (version < 0) return no(b->name() + " is not valid UTF-8, so Copilot cannot read it.");
    if (win->trace) std::fprintf(stderr, "copilot asks at %ld version=%d%s\n", long(pos), version, manual ? " by hand" : "");
    if (manual) win->message("Asking Copilot…");
    set_asked(client->request("textDocument/inlineCompletion", json::Value::object({
        {"textDocument", json::Value::object({{"uri", open[b->serial].uri}, {"version", version}})},
        {"position", win->lsp_position(e, pos, client->utf8())},
        {"context", json::Value::object({{"triggerKind", manual ? 1 : 2}})},
        {"formattingOptions", json::Value::object({{"tabSize", static_cast<int64_t>(e.send(SCI_GETTABWIDTH))}, {"insertSpaces", e.send(SCI_GETUSETABS) == 0}})},
    }), [this, file = b->serial, revision = b->revision, pos, manual](const json::Value &result, const json::Value *error) {
        set_asked(0);
        answered(file, revision, pos, manual, result, error);
    }, kAnswerMs));
}

void Window::Copilot::answered(uint64_t file, size_t rev, sptr_t pos, bool manual, const json::Value &result, const json::Value *error) {
    Buffer *b = win->current().shown;
    Editor &e = win->current().view->edit;
    if (error) {
        const int64_t code = (*error)["code"].integer();
        if (win->trace) std::fprintf(stderr, "copilot error %ld\n", long(code));
        if (manual) win->message(code == lsp_timed_out ? "Copilot did not answer in time." : "Copilot: " + sentence((*error)["message"].str()));
        return;
    }
    if (!b || b->serial != file || b->revision != rev || e.send(SCI_GETCURRENTPOS) != pos || !e.send(SCI_GETSELECTIONEMPTY)) return;
    hide();
    items.clear();
    const bool utf8 = client->utf8();
    for (const json::Value &raw : (result.is_array() ? result : result["items"]).a) {
        Item item;
        item.text = with_plain_ends(raw["insertText"].is_string() ? raw["insertText"].str() : raw["insertText"]["value"].str());
        item.from = item.to = pos;
        if (raw["range"].is_object()) {
            item.from = win->lsp_offset(e, raw["range"]["start"], utf8);
            item.to = win->lsp_offset(e, raw["range"]["end"], utf8);
        }
        item.raw = raw;
        if (item.from <= pos && pos <= item.to && fitted(item, e, pos)) items.push_back(std::move(item));
    }
    if (!items.empty() && place(0)) {
        if (manual && items.size() == 1) win->clear_message();
        else if (manual) win->message("Suggestion 1 of " + std::to_string(items.size()) + ": " + win->way_to("copilot_suggest") + " shows the next one.");
        return;
    }
    if (win->trace) std::fprintf(stderr, "copilot has nothing\n");
    if (manual) win->message("Copilot has no suggestion here.");
}

// ── Showing ─────────────────────────────────────────────────────────────

std::optional<ghost::Shown> Window::Copilot::fitted(const Item &item, const Editor &e, sptr_t pos) {
    const sptr_t end = e.send(SCI_GETLINEENDPOSITION, e.line_of(item.to));
    return ghost::fit(item.text, with_plain_ends(e.range(item.from, pos)), with_plain_ends(e.range(pos, item.to)), e.range(item.to, end));
}

bool Window::Copilot::place(size_t index) {
    Buffer *b = win->current().shown;
    View &v = *win->current().view;
    Editor &e = v.edit;
    const Item &item = items[index];
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    auto fits = fitted(item, e, pos);
    if (!fits) return false;
    const bool fresh = !shows() || index != at;
    if (shows() && serial != b->serial) hide();
    shown = std::move(*fits);
    at = index;
    serial = b->serial;
    view = &v;
    caret = pos;
    revision = b->revision;
    broken = false;
    laid = {shown.line, shown.below};
    // In rows that can be read whole, whether or not the text itself wraps.
    const double here = double(e.send(SCI_POINTXFROMPOSITION, 0, pos));
    const double room = gtk_widget_get_allocated_width(e.widget) - double(e.send(SCI_GETMARGINRIGHT)) - 4;
    double edge = double(e.send(SCI_GETMARGINLEFT));
    for (uptr_t m = 0; m < static_cast<uptr_t>(e.send(SCI_GETMARGINS)); ++m) edge += double(e.send(SCI_GETMARGINWIDTHN, m));
    const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
    if (room - edge > 60)
        laid = ghost::lay(shown, room - here, room - edge, [&](const std::string &row) { return double(e.send(SCI_TEXTWIDTH, ghost_style, spaced(row, tab))); });
    draw_below(b, e);
    gtk_widget_queue_draw(e.widget);
    if (win->trace) {
        std::string first;
        for (const auto &p : laid.line) first += p.here ? "[" + p.text + "]" : p.text;
        std::fprintf(stderr, "copilot shows «%s» +%zu\n", first.c_str(), laid.below.size());
    }
    if (fresh && client) client->notify("textDocument/didShowCompletion", json::Value::object({{"item", item.raw}}));
    return true;
}

// The lines below the caret's take the room that Scintilla has for notes.
void Window::Copilot::draw_below(Buffer *b, Editor &e) {
    const sptr_t here = e.line_of(caret);
    if (line >= 0 && (line != here || laid.below.empty())) clear_below(e);
    // The old text of a change may be there already (hunks.cpp).
    more = !laid.below.empty() && e.send(SCI_ANNOTATIONGETLINES, here) > 0 && e.send(SCI_ANNOTATIONGETSTYLE, here) != ghost_style;
    if (!laid.below.empty() && !more) {
        const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
        std::string text;
        for (size_t i = 0; i < std::min(laid.below.size(), kMostBelow); ++i) text += (i ? "\n" : "") + spaced(laid.below[i], tab);
        if (laid.below.size() > kMostBelow) text += "\n…";
        std::string now(static_cast<size_t>(e.send(SCI_ANNOTATIONGETTEXT, here)), '\0');
        e.send(SCI_ANNOTATIONGETTEXT, here, reinterpret_cast<sptr_t>(now.data()));
        if (line != here || now != text) {
            e.send(SCI_ANNOTATIONSETTEXT, here, text);
            e.send(SCI_ANNOTATIONSETSTYLE, here, ghost_style);
        }
        line = here;
        if (e.send(SCI_ANNOTATIONGETVISIBLE) != ANNOTATION_STANDARD) e.send(SCI_ANNOTATIONSETVISIBLE, ANNOTATION_STANDARD);
    } else if (b->open_hunks.empty()) {
        win->room_for_old(b);
    }
    win->sync_vbar(win->current());
}

void Window::Copilot::clear_below(Editor &e) {
    if (line < 0) return;
    const sptr_t lines = e.send(SCI_GETLINECOUNT);
    const auto mine = [&](sptr_t l) { return l >= 0 && l < lines && e.send(SCI_ANNOTATIONGETLINES, l) > 0 && e.send(SCI_ANNOTATIONGETSTYLE, l) == ghost_style; };
    // It moves with the text.
    if (!mine(line)) {
        for (line = 0; line < lines && !mine(line);) ++line;
    }
    if (line < lines) e.send(SCI_ANNOTATIONSETTEXT, line, 0);
    line = -1;
}

void Window::Copilot::hide() {
    if (!shows()) return;
    const uint64_t file = std::exchange(serial, 0);
    view = nullptr;
    if (win->trace) std::fprintf(stderr, "copilot hides\n");
    for (auto &b : win->buffers) {
        if (b->serial != file || !b->doc) continue;
        if (line >= 0) {
            win->with_doc(b.get(), [&](Editor &e) { clear_below(e); });
            win->room_for_old(b.get());
        }
        for (Group *g : win->every_group())
            if (g->shown == b.get()) {
                gtk_widget_queue_draw(g->view->edit.widget);
                win->sync_vbar(*g);
            }
    }
    line = -1;
}

// After the caret moved or the text changed.
void Window::Copilot::sync() {
    if (!shows()) return;
    Group &g = win->current();
    if (g.view != view || !g.shown || g.shown->serial != serial || broken) return hide();
    const Editor &e = view->edit;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    const bool same = revision == g.shown->revision;
    if (e.send(SCI_GETSELECTIONS) > 1 || !e.send(SCI_GETSELECTIONEMPTY)) return hide();
    if (same && pos == caret) return;
    if ((same && pos < caret) || pos < items[at].from || pos > items[at].to || !place(at)) return hide();
    drop_question();  // What was typed is what it suggested: there is no need for another.
}

void Window::Copilot::take(size_t bytes) {
    Group &g = win->current();
    Buffer *b = g.shown;
    Editor &e = view->edit;
    const Item item = items[at];
    const bool whole = bytes >= shown.rest.size();
    const sptr_t gone = whole ? item.to - caret : static_cast<sptr_t>(ghost::replaced(shown, bytes)), pos = caret;
    std::string text = shown.rest.substr(0, bytes);
    const size_t taken = item.text.size() - shown.rest.size() + text.size();
    if (b->eol != SC_EOL_LF) {
        std::string ends;
        for (char c : text) ends += c == '\n' ? (b->eol == SC_EOL_CRLF ? "\r\n" : "\r") : std::string(1, c);
        text = std::move(ends);
    }
    if (whole) hide();
    if (e.send(SCI_AUTOCACTIVE)) e.send(SCI_AUTOCCANCEL);
    e.send(SCI_BEGINUNDOACTION);
    e.send(SCI_SETTARGETRANGE, static_cast<uptr_t>(pos), pos + gone);
    e.send(SCI_REPLACETARGET, text.size(), text);
    e.send(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(pos + static_cast<sptr_t>(text.size())));
    if (whole && b->hard_wrap) {
        b->pasted = {{pos, static_cast<sptr_t>(text.size())}};
        win->hard_wrap_pasted(b, e);
    }
    e.send(SCI_ENDUNDOACTION);
    e.send(SCI_CHOOSECARETX);
    e.send(SCI_SCROLLCARET);
    if (win->trace) std::fprintf(stderr, "copilot took %s\n", whole ? "all" : "a word");
    if (!client || !client->ready()) return;
    if (!whole) {
        client->notify("textDocument/didPartiallyAcceptCompletion", json::Value::object({
            {"item", item.raw}, {"acceptedLength", utf16_units(item.text.data(), taken)}}));
        return sync();
    }
    if (const json::Value &command = item.raw["command"]; command.is_object())
        client->request("workspace/executeCommand", json::Value::object({{"command", command["command"]}, {"arguments", command["arguments"]}}), nullptr, kAnswerMs);
    if (win->settings.copilot.automatic) soon();
}

// The caret's line, over what Scintilla drew of it.
void Window::copilot_draw(const View &v, cairo_t *cr) {
    if (!copilot || !copilot->shows() || copilot->view != &v || !v.buf || v.buf->serial != copilot->serial || v.buf->revision != copilot->revision) return;
    const Editor &e = v.edit;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    if (pos != copilot->caret) return;
    const auto &pieces = copilot->laid.line;
    const theme::Page &page = page_for(v.paper);
    const auto colour = [cr](unsigned c) { cairo_set_source_rgb(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0); };
    const auto from_scintilla = [](sptr_t c) { return static_cast<unsigned>((c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff)); };
    const double top = double(e.send(SCI_POINTYFROMPOSITION, 0, pos)), high = double(e.send(SCI_TEXTHEIGHT, e.line_of(pos)));
    double x = double(e.send(SCI_POINTXFROMPOSITION, 0, pos));
    const int width = gtk_widget_get_allocated_width(e.widget);
    // Not over the margins, when the text is scrolled to the side.
    double edge = 0;
    for (uptr_t m = 0; m < static_cast<uptr_t>(e.send(SCI_GETMARGINS)); ++m) edge += double(e.send(SCI_GETMARGINWIDTHN, m));
    cairo_save(cr);
    cairo_rectangle(cr, edge, top, width - edge, high);
    cairo_clip(cr);
    const bool covers = e.send(SCI_GETLINEENDPOSITION, e.line_of(pos)) > pos;
    if (covers) {
        colour(e.send(SCI_GETCARETLINEVISIBLE) ? page.caret_line : page.back);
        const double caret_wide = double(e.send(SCI_GETCARETWIDTH));
        cairo_rectangle(cr, x + caret_wide, top, width, high);
        cairo_fill(cr);
    }
    char font[256] = {};
    e.send(SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(font));
    PangoFontDescription *fd = pango_font_description_new();
    pango_font_description_set_family(fd, font[0] == '!' ? font + 1 : font);
    pango_font_description_set_size(fd, static_cast<int>((double(e.send(SCI_STYLEGETSIZEFRACTIONAL, STYLE_DEFAULT)) / SC_FONT_SIZE_MULTIPLIER + double(e.send(SCI_GETZOOM))) * PANGO_SCALE));
    PangoLayout *layout = gtk_widget_create_pango_layout(e.widget, nullptr);
    pango_layout_set_font_description(layout, fd);
    PangoFontMetrics *metrics = pango_context_get_metrics(pango_layout_get_context(layout), fd, nullptr);
    const double base = top + std::ceil(pango_units_to_double(pango_font_metrics_get_ascent(metrics))) + double(e.send(SCI_GETEXTRAASCENT));
    pango_font_metrics_unref(metrics);
    const auto put = [&](const std::string &text, int style, unsigned ink) {
        colour(ink);
        pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
        cairo_move_to(cr, x, base);
        pango_cairo_show_layout_line(cr, pango_layout_get_line_readonly(layout, 0));
        x += double(e.send(SCI_TEXTWIDTH, static_cast<uptr_t>(style), text));
    };
    const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
    const unsigned grey = from_scintilla(e.send(SCI_STYLEGETFORE, ghost_style));
    sptr_t next = pos;
    for (const auto &p : pieces) {
        if (!p.here) {
            put(spaced(p.text, tab), STYLE_DEFAULT, grey);
            continue;
        }
        // In the colours that it has.
        for (size_t i = 0; i < p.text.size();) {
            const int style = static_cast<int>(e.send(SCI_GETSTYLEAT, static_cast<uptr_t>(next + static_cast<sptr_t>(i))) & 0xff);
            size_t n = i + 1;
            while (n < p.text.size() && ((p.text[n] & 0xc0) == 0x80 || (e.send(SCI_GETSTYLEAT, static_cast<uptr_t>(next + static_cast<sptr_t>(n))) & 0xff) == style)) ++n;
            put(spaced(p.text.substr(i, n - i), tab), style, from_scintilla(e.send(SCI_STYLEGETFORE, static_cast<uptr_t>(style))));
            i = n;
        }
        next += static_cast<sptr_t>(p.text.size());
    }
    if (copilot->more) put(" … +" + std::to_string(copilot->laid.below.size()) + " lines", STYLE_DEFAULT, grey);
    g_object_unref(layout);
    pango_font_description_free(fd);
    cairo_restore(cr);
}

// ── What the window tells it ────────────────────────────────────────────

void Window::copilot_edited(const Buffer *b, const SCNotification *n) {
    Copilot &c = *copilot;
    const bool insert = n->modificationType & SC_MOD_INSERTTEXT;
    if (c.shows() && c.serial == b->serial) {
        for (auto &item : c.items) {
            const bool inside = n->position >= item.from && n->position <= item.to && (insert || n->position + n->length <= item.to);
            if (inside) item.to += insert ? n->length : -n->length;
            else if (&item == &c.items[c.at]) c.broken = true;
            else item.from = -1, item.to = -1;
        }
    }
    if (b != current().shown || !c.offered(b)) return;
    c.drop_question();
    c.wanted = Copilot::Wanted::No;
    // Typing, and a new line with its indentation, but not Undo.
    if (settings.copilot.automatic && insert && (n->modificationType & SC_PERFORMED_USER) && n->length <= kMostTyped) c.soon();
}

void Window::copilot_sync() { copilot->sync(); }

void Window::copilot_hide() {
    if (copilot) copilot->hide();
}

void Window::copilot_forget(const Buffer *b) {
    if (!copilot) return;
    if (copilot->serial == b->serial) copilot->hide();
    copilot->close(b->serial);
}

bool Window::copilot_key(guint key, unsigned mods) {
    Copilot &c = *copilot;
    if (!c.shows() || c.view != current().view || keymap.waiting()) return false;
    c.sync();
    if (!c.shows()) return false;
    const Editor &e = c.view->edit;
    const bool list = e.send(SCI_AUTOCACTIVE);
    if (!list) c.list_used = false;
    if (key == GDK_KEY_Tab && !mods) {
        if (list && c.list_used) return false;
        // At the start of a line Tab indents while the suggestion is further in.
        const sptr_t start = e.send(SCI_POSITIONFROMLINE, e.line_of(c.caret)), tab = e.send(SCI_GETTABWIDTH);
        const std::string before = e.range(start, c.caret), &rest = c.shown.rest;
        const bool leading = before.find_first_not_of(" \t") == std::string::npos;
        if (leading && (rest[0] == '\t' || static_cast<sptr_t>(std::min(rest.find_first_not_of(' '), rest.size())) >= tab)) return false;
        c.take(rest.size());
        return true;
    }
    if (key == GDK_KEY_Escape && !mods && !list) {
        c.drop_question();
        c.hide();
        return true;
    }
    if ((key == GDK_KEY_Right || key == GDK_KEY_KP_Right) && mods == GDK_CONTROL_MASK) {
        c.take(ghost::next_word(c.shown.rest));
        return true;
    }
    if (list && !mods && (key == GDK_KEY_Up || key == GDK_KEY_Down || key == GDK_KEY_Page_Up || key == GDK_KEY_Page_Down)) c.list_used = true;
    return false;
}

void Window::copilot_suggest() {
    if (!copilot) return message("Copilot is off. “Copilot…” in the Tools menu turns it on.");
    Copilot &c = *copilot;
    c.sync();
    // Again: the next answer, if there were several.
    if (c.shows() && c.items.size() > 1) {
        for (size_t step = 1; step < c.items.size(); ++step) {
            const size_t i = (c.at + step) % c.items.size();
            const sptr_t pos = c.view->edit.send(SCI_GETCURRENTPOS);
            if (c.items[i].from < 0 || pos < c.items[i].from || pos > c.items[i].to || !c.place(i)) continue;
            return message("Suggestion " + std::to_string(i + 1) + " of " + std::to_string(c.items.size()) + ".");
        }
    }
    c.ask(true);
}

// ── Turning it on and off ───────────────────────────────────────────────

void Window::copilot_settings() {
    if (!settings.copilot.enabled) {
        if (copilot) copilot->stop();
        copilot.reset();
    } else if (!copilot) {
        load_python_state();  // The projects it is off in.
        copilot.reset(new Copilot(this));
        copilot->find_program();
    } else {
        const fs::path before = copilot->program;
        copilot->find_program();
        if (copilot->client && copilot->program != before) copilot->stop();
        if (!settings.copilot.automatic) copilot->drop_question();
    }
    copilot_status();
}

void Window::copilot_status() {
    if (!copilot_label || closed || groups.empty()) return;
    const Buffer *b = current().shown;
    if (!copilot || !copilot->offered(b)) return gtk_widget_set_visible(copilot_label, false);
    const Copilot &c = *copilot;
    const LspClient::State state = c.client ? c.client->state() : LspClient::State::Off;
    std::string text = "Copilot", tip;
    bool thinking = false;
    if (!c.progress.empty() && c.progress != "done" && c.progress != "failed") {
        text += c.progress;
        tip = "GitHub's server for it is being downloaded.";
    } else if (c.off_here(b)) {
        text += " off here";
        tip = "It is off in this project.";
    } else if (!c.client && c.program.empty()) {
        text += " missing";
        tip = settings.copilot.command.empty() ? "Its server is not installed. Click to get it." : "There is no program " + settings.copilot.command + ".";
    } else if (state == LspClient::State::Failed) {
        text += " failed";
        tip = c.client->problem();
    } else if (state == LspClient::State::Starting) {
        text += "…";
        tip = "Its server is starting.";
    } else if (state == LspClient::State::Off) {
        tip = "Its server starts when you type.";
    } else if (c.account == Copilot::Account::Out) {
        text += ": sign in";
        tip = "Click to sign in to GitHub.";
    } else if (!c.trouble.empty() && (c.cut_off || c.account != Copilot::Account::Unknown)) {
        text += " !";
        tip = c.trouble;
    } else {
        thinking = c.asked;
        tip = thinking ? "It is thinking." : c.user.empty() ? "Ready." : "Signed in as " + c.user + ".";
    }
    if (thinking) text += "…";
    if (tip.find("Click") == std::string::npos) tip += "\nClick for its options.";
    if (text != copilot_said) {
        // The room for the dots is always there, so that nothing beside it moves.
        const bool idle = text == "Copilot";
        GtkWidget *label = gtk_bin_get_child(GTK_BIN(copilot_label));
        set_shrinking(label, idle ? text + "…" : text, 7);
        PangoAttrList *looks = pango_attr_list_new();
        if (idle) {
            PangoAttribute *clear = pango_attr_foreground_alpha_new(1);
            clear->start_index = static_cast<guint>(text.size());
            pango_attr_list_insert(looks, clear);
        }
        gtk_label_set_attributes(GTK_LABEL(label), looks);
        pango_attr_list_unref(looks);
    }
    gtk_widget_set_tooltip_text(copilot_label, ("GitHub Copilot. " + tip).c_str());
    gtk_widget_set_visible(copilot_label, true);
    if (trace && text != copilot_said) std::fprintf(stderr, "copilot status %s\n", text.c_str());
    copilot_said = text;
}

void Window::copilot_turn_on() {
    Copilot probe(this);
    probe.find_program();
    const bool missing = probe.program.empty();
    if (missing && !settings.copilot.command.empty())
        return message("There is no program " + settings.copilot.command + ": correct or remove command under [Copilot].");
    if (ask("Turn on GitHub Copilot?",
            "Copilot suggests in grey how to go on while you type, in every kind of file.\n\n"
            "To do so, it sends GitHub the code around the caret, and maybe parts of related files, each time you pause. "
            "You can turn it off for a project, and files that usually hold passwords or keys, such as .env, are kept from it.\n\nIt needs a GitHub account with Copilot, which has a free plan with a monthly limit." +
                std::string(missing ? " STC will download GitHub's own server for it from npmjs.org, about 150 MB, which takes about 200 MB on the disk." : ""),
            {{"_Cancel", 0}, {missing ? "_Download and Turn On" : "_Turn On", 1}}, 0) != 1)
        return;
    if (!change_settings({{"Copilot", "enabled", "true"}}) || !copilot) return;
    copilot->setting_up = true;
    copilot->find_program();
    if (copilot->program.empty()) copilot->get_server();
    else copilot->start();
}

void Window::copilot_menu() {
    if (!copilot) return copilot_turn_on();
    Copilot &c = *copilot;
    Buffer *b = current().shown;
    const bool ready = c.client && c.client->ready();
    palette_items.clear();
    // The list may outlive what it was made for.
    const auto item = [this](const std::string &title, const std::string &hint, std::function<void(Copilot &)> run) {
        palette_items.push_back({title, hint, [this, run = std::move(run)] {
            if (copilot) run(*copilot);
        }});
    };
    const bool downloading = c.download && c.download->running();
    if (c.program.empty() && !c.client) c.find_program();
    if (c.program.empty() && !downloading && settings.copilot.command.empty())
        item("Download its server", "about 150 MB", [](Copilot &c) {
            c.setting_up = true;
            c.get_server();
        });
    else if (!ready || c.account != Copilot::Account::In)
        item(c.client && c.client->state() == LspClient::State::Failed ? "Start its server again" : "Sign in to GitHub", c.trouble, [](Copilot &c) {
            if (c.client && c.client->state() == LspClient::State::Failed) c.stop();
            c.sign_in();
        });
    if (c.offered(b)) {
        const fs::path root = c.root(b);
        const bool off = c.off_here(b);
        if (!off) item("Suggest now", keymap.label("copilot_suggest"), [this](Copilot &) { copilot_suggest(); });
        item(off ? "Turn on in this project" : "Turn off in this project", display_path(root), [this, root, off](Copilot &c) {
            save_python_choice(root, "copilot", off ? "" : "off");
            // A server that starts anew knows nothing of the project.
            if (!off) c.stop();
            copilot_status();
            message(off ? "Copilot is on in " + display_path(root) + "." : "Copilot is off in " + display_path(root) + ".");
        });
    }
    item(settings.copilot.automatic ? "Suggest only when asked" : "Suggest while typing",
         settings.copilot.automatic ? "with " + way_to("copilot_suggest") : "when typing pauses", [this](Copilot &) {
        const bool now = !settings.copilot.automatic;
        if (change_setting("Copilot", "automatic", now ? "true" : "false")) message(now ? "Copilot suggests while you type." : "Copilot suggests only when " + way_to("copilot_suggest") + " asks.");
    });
    if (ready && c.account == Copilot::Account::In)
        item("Sign out", c.user, [this](Copilot &) {
            if (ask("Sign out of GitHub Copilot?", "Other editors on this computer that use GitHub's server, such as Sublime Text with LSP-copilot, "
                                                   "may share this sign-in and be signed out too.", {{"_Cancel", 0}, {"_Sign Out", 1}}, 0) != 1) return;
            if (!copilot || !copilot->client) return;
            copilot->hide();
            copilot->client->request("signOut", json::Value::object(), [this](const json::Value &, const json::Value *error) {
                if (!copilot) return;
                message(error ? "Could not sign out: " + sentence((*error)["message"].str()) : "Signed out of GitHub Copilot.");
                if (!error) copilot->check_account();
            }, kAnswerMs);
        });
    if (!own_server().empty() && !downloading && settings.copilot.command.empty())
        item("Update its server", "now " + own_server().parent_path().filename().string(), [](Copilot &c) { c.get_server(); });
    if (c.client) item("Show its log", "for when it fails", [this](Copilot &c) {
        if (c.client) show_log(c.client->log(), "Copilot log");
    });
    item("Turn off Copilot", "in every project", [this](Copilot &) {
        if (!change_setting("Copilot", "enabled", "false")) return;
        message("Copilot is off.");
        if (own_server().empty()) return;
        if (ask("Remove Copilot's server too?", "It takes about 200 MB in " + home_path(server_folder()) + ". Turning Copilot on again downloads it.",
                {{"_Keep It", 0}, {"_Remove", 1}}, 0) != 1) return;
        std::error_code ec;
        fs::remove_all(server_folder(), ec);
        message(ec ? "Could not remove it: " + ec.message() + "." : "Copilot is off and its server is removed.");
    });
    show_items("GitHub Copilot");
}

}  // namespace stc
