#include <algorithm>
#include "tools/lsp.hpp"

#include <csignal>
#include <cstdio>
#include <unistd.h>
#include <sys/wait.h>

namespace stc {
namespace {

constexpr int kInitTimeoutMs = 30000;
const bool tracing = g_getenv("STC_TRACE") != nullptr;
constexpr size_t kEventLog = 32 * 1024;
constexpr size_t kMaxCrashes = 5;
constexpr gint64 kCrashWindowUs = 180 * G_USEC_PER_SEC;

// Destroying a pipe from inside one of its callbacks would free the running
// callback, so pipes are released from an idle callback.
void retire(std::unique_ptr<JsonPipe> pipe) {
    if (!pipe) return;
    pipe->on_message = nullptr;
    pipe->kill(SIGKILL);
    g_idle_add([](gpointer data) -> gboolean {
        delete static_cast<JsonPipe *>(data);
        return G_SOURCE_REMOVE;
    }, pipe.release());
}

// Servers asked to shut down, with the timer that kills them if they do not.
std::vector<std::pair<JsonPipe *, guint>> &stopping() {
    static std::vector<std::pair<JsonPipe *, guint>> pipes;
    return pipes;
}

// Asks a ready server to shut down, then kills its group after a grace period.
void retire_gently(std::unique_ptr<JsonPipe> pipe, int64_t id) {
    if (!pipe) return;
    pipe->on_message = nullptr;
    pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"id", id}, {"method", "shutdown"}}));
    pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"method", "exit"}}));
    JsonPipe *raw = pipe.release();
    const guint timer = g_timeout_add(1000, [](gpointer data) -> gboolean {
        auto *p = static_cast<JsonPipe *>(data);
        auto &list = stopping();
        list.erase(std::remove_if(list.begin(), list.end(), [p](const auto &e) { return e.first == p; }), list.end());
        delete p;  // Kills the group if it is still there.
        return G_SOURCE_REMOVE;
    }, raw);
    stopping().emplace_back(raw, timer);
}

std::string now_label() {
    GDateTime *t = g_date_time_new_now_local();
    char *s = g_date_time_format(t, "%H:%M:%S");
    std::string out = s;
    g_free(s);
    g_date_time_unref(t);
    return out;
}

json::Value client_capabilities(bool shows_documents) {
    using json::Value;
    Value kinds = Value::array();
    for (const char *k : {"", "quickfix", "refactor", "refactor.extract", "refactor.inline", "refactor.rewrite",
                          "source", "source.organizeImports", "source.fixAll"})
        kinds.push(k);
    Value symbol_kinds = Value::array();
    for (int i = 1; i <= 26; ++i) symbol_kinds.push(i);
    Value item_kinds = Value::array();  // Without them a server may call everything text.
    for (int i = 1; i <= 25; ++i) item_kinds.push(i);
    Value formats = Value::array();
    formats.push("plaintext");
    formats.push("markdown");
    Value rich = Value::array();  // Hover cards highlight the fenced code.
    rich.push("markdown");
    rich.push("plaintext");
    Value encodings = Value::array();
    encodings.push("utf-8");
    encodings.push("utf-16");
    Value resolve = Value::array();
    resolve.push("edit");
    return Value::object({
        {"general", Value::object({{"positionEncodings", encodings}})},
        {"workspace", Value::object({
            {"configuration", true},
            {"workspaceFolders", true},
            {"applyEdit", true},
            {"workspaceEdit", Value::object({{"documentChanges", true}})},
            {"didChangeConfiguration", Value::object({{"dynamicRegistration", false}})},
        })},
        {"textDocument", Value::object({
            {"synchronization", Value::object({{"didSave", true}, {"dynamicRegistration", false}})},
            {"completion", Value::object({
                {"completionItem", Value::object({
                    {"snippetSupport", false},
                    {"documentationFormat", formats},
                    {"labelDetailsSupport", true},
                })},
                {"completionItemKind", Value::object({{"valueSet", item_kinds}})},
                {"contextSupport", true},
            })},
            {"hover", Value::object({{"contentFormat", rich}})},
            {"signatureHelp", Value::object({
                {"signatureInformation", Value::object({{"documentationFormat", formats}})},
            })},
            {"definition", Value::object({{"linkSupport", true}})},
            {"references", Value::object()},
            {"documentSymbol", Value::object({
                {"hierarchicalDocumentSymbolSupport", true},
                {"symbolKind", Value::object({{"valueSet", symbol_kinds}})},
            })},
            {"formatting", Value::object()},
            {"codeAction", Value::object({
                {"codeActionLiteralSupport", Value::object({
                    {"codeActionKind", Value::object({{"valueSet", kinds}})},
                })},
                {"dataSupport", true},
                {"resolveSupport", Value::object({{"properties", resolve}})},
            })},
            {"publishDiagnostics", Value::object({{"versionSupport", true}})},
            {"inlineCompletion", Value::object({{"dynamicRegistration", false}})},
        })},
        {"window", Value::object({
            {"workDoneProgress", false},
            {"showDocument", Value::object({{"support", shows_documents}})},
        })},
    });
}

}  // namespace

std::string file_uri(const std::string &path) {
    char *uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    std::string out = uri ? uri : "";
    g_free(uri);
    return out;
}

int64_t utf16_units(const char *text, size_t bytes) {
    int64_t units = 0;
    for (size_t i = 0; i < bytes; ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if ((c & 0xc0) != 0x80) units += c >= 0xf0 ? 2 : 1;
    }
    return units;
}

std::string uri_path(const std::string &uri) {
    char *path = g_filename_from_uri(uri.c_str(), nullptr, nullptr);
    std::string out = path ? path : "";
    g_free(path);
    return out;
}

LspClient::LspClient(Spec s) : spec(std::move(s)) {
    if (!spec.root_uri.empty()) folders.emplace_back(spec.root_uri, spec.root_name);
}

json::Value LspClient::folder_list() const {
    json::Value all = json::Value::array();
    for (const auto &[uri, name] : folders) all.push(json::Value::object({{"uri", uri}, {"name", name}}));
    return all;
}

void LspClient::add_folder(const std::string &uri, const std::string &name) {
    if (std::any_of(folders.begin(), folders.end(), [&](const auto &f) { return f.first == uri; })) return;
    folders.emplace_back(uri, name);
    json::Value added = json::Value::array();
    added.push(json::Value::object({{"uri", uri}, {"name", name}}));
    notify("workspace/didChangeWorkspaceFolders", json::Value::object({
        {"event", json::Value::object({{"added", added}, {"removed", json::Value::array()}})}}));
}

LspClient::~LspClient() {
    on_state = nullptr;
    if (restart_timer) g_source_remove(restart_timer);
    for (auto &[id, p] : replies)
        if (p.timer) g_source_remove(p.timer);
    replies.clear();
    if (pipe) {
        pipe->on_exit = nullptr;
        if (state_ == State::Ready) retire_gently(std::move(pipe), next_id++);
        else retire(std::move(pipe));
    }
}

void LspClient::set_state(State s) {
    if (state_ == s) return;
    state_ = s;
    if (on_state) on_state();
}

void LspClient::note(const std::string &line) {
    events += "[" + now_label() + "] " + line + "\n";
    if (events.size() > 2 * kEventLog) events.erase(0, events.size() - kEventLog);
    if (on_note) on_note(line);
}

std::string LspClient::log() const {
    std::string out = spec.name + " — " + (spec.process.argv.empty() ? "" : spec.process.argv[0]) + "\n\n" + events;
    if (pipe) out += "\n── stderr (last 64 KiB) ──\n" + pipe->stderr_tail();
    return out;
}

void LspClient::start() {
    if (state_ == State::Starting || state_ == State::Ready) return;
    crashes.clear();
    launch();
}

void LspClient::restart() {
    stop();
    crashes.clear();
    problem_.clear();
    launch();
}

void LspClient::kill_stopping() {
    for (auto &[pipe, timer] : std::exchange(stopping(), {})) {
        g_source_remove(timer);
        delete pipe;
    }
}

void LspClient::stop() {
    if (restart_timer) {
        g_source_remove(restart_timer);
        restart_timer = 0;
    }
    if (pipe) {
        note("Stopped.");
        if (tracing) std::fprintf(stderr, "lsp %s stopped\n", spec.name.c_str());
        pipe->on_exit = nullptr;
        if (state_ == State::Ready) retire_gently(std::move(pipe), next_id++);
        else retire(std::move(pipe));
    }
    fail_pending(lsp_not_running, "The server was stopped.");
    set_state(State::Off);
}

void LspClient::launch() {
    pipe = std::make_unique<JsonPipe>();
    std::string error;
    if (!pipe->start(spec.process, error)) {
        pipe.reset();
        problem_ = "Could not start " + spec.name + ": " + error;
        note(problem_);
        set_state(State::Failed);
        return;
    }
    note("Started process " + std::to_string(pipe->pid()) + ".");
    if (tracing) std::fprintf(stderr, "lsp %s started pid=%d\n", spec.name.c_str(), pipe->pid());
    pipe->on_message = [this](json::Value m) { received(std::move(m)); };
    pipe->on_exit = [this](int status) { exited(status); };
    set_state(State::Starting);

    json::Value params = json::Value::object({
        {"processId", static_cast<int64_t>(getpid())},
        {"clientInfo", json::Value::object({{"name", "STC"}, {"version", STC_VERSION}})},
        {"rootUri", spec.root_uri.empty() ? json::Value{} : json::Value(spec.root_uri)},
        {"workspaceFolders", folder_list()},
        {"capabilities", client_capabilities(on_show_document != nullptr)},
    });
    if (!spec.init_options.is_null()) params.set("initializationOptions", spec.init_options);
    send_request("initialize", std::move(params), [this](const json::Value &result, const json::Value *error) {
        if (error) {
            problem_ = spec.name + " did not initialize: " + (*error)["message"].str();
            note(problem_);
            if (pipe) pipe->kill(SIGKILL);  // Counted as a crash and retried with backoff.
            return;
        }
        caps = result["capabilities"];
        utf8_ = caps["positionEncoding"].str() == "utf-8";
        const json::Value &sync = caps["textDocumentSync"];
        sync_kind_ = sync.is_number() ? static_cast<int>(sync.integer()) : static_cast<int>(sync["change"].integer());
        const std::string version = result["serverInfo"]["version"].str();
        note("Initialized" + (version.empty() ? std::string() : ", version " + version) + ", positions in " +
             (utf8_ ? "UTF-8" : "UTF-16") + ".");
        if (pipe) pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"method", "initialized"},
                                                  {"params", json::Value::object()}}));
        problem_.clear();
        if (tracing) std::fprintf(stderr, "lsp %s ready encoding=%s\n", spec.name.c_str(), utf8_ ? "utf-8" : "utf-16");
        set_state(State::Ready);
        if (on_ready) on_ready();
    }, kInitTimeoutMs);
}

int64_t LspClient::send_request(const std::string &method, json::Value params, Reply reply, int timeout_ms) {
    const int64_t id = next_id++;
    Pending p;
    p.reply = std::move(reply);
    p.method = method;
    if (timeout_ms > 0) {
        auto *data = new std::pair<LspClient *, int64_t>(this, id);
        p.timer = g_timeout_add_full(G_PRIORITY_DEFAULT, static_cast<guint>(timeout_ms), [](gpointer d) -> gboolean {
            auto [self, rid] = *static_cast<std::pair<LspClient *, int64_t> *>(d);
            auto it = self->replies.find(rid);
            if (it == self->replies.end()) return G_SOURCE_REMOVE;
            Reply r = std::move(it->second.reply);
            const std::string what = it->second.method;
            self->replies.erase(it);
            self->note("Request " + what + " timed out.");
            if (self->pipe) self->pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"method", "$/cancelRequest"},
                {"params", json::Value::object({{"id", rid}})}}));
            const json::Value error = json::Value::object({{"code", lsp_timed_out}, {"message", "timed out"}});
            if (r) r(json::Value{}, &error);
            return G_SOURCE_REMOVE;
        }, data, [](gpointer d) { delete static_cast<std::pair<LspClient *, int64_t> *>(d); });
    }
    replies.emplace(id, std::move(p));
    pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}}));
    return id;
}

int64_t LspClient::request(const std::string &method, json::Value params, Reply reply, int timeout_ms) {
    if (state_ != State::Ready || !pipe) {
        const json::Value error = json::Value::object({{"code", lsp_not_running},
            {"message", spec.name + (state_ == State::Starting ? " is starting." : " is not running.")}});
        if (reply) reply(json::Value{}, &error);
        return 0;
    }
    return send_request(method, std::move(params), std::move(reply), timeout_ms);
}

void LspClient::cancel(int64_t id) {
    auto it = replies.find(id);
    if (it == replies.end()) return;
    if (it->second.timer) g_source_remove(it->second.timer);
    replies.erase(it);
    if (pipe) pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"method", "$/cancelRequest"},
                                              {"params", json::Value::object({{"id", id}})}}));
}

void LspClient::notify(const std::string &method, json::Value params, std::string instead) {
    if (state_ != State::Ready || !pipe) return;
    pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"method", method}, {"params", std::move(params)}}), std::move(instead));
}

void LspClient::answer(const json::Value &id, json::Value result) {
    if (pipe) pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}));
}

void LspClient::answer_error(const json::Value &id, int64_t code, const std::string &message) {
    if (pipe) pipe->send(json::Value::object({{"jsonrpc", "2.0"}, {"id", id},
        {"error", json::Value::object({{"code", code}, {"message", message}})}}));
}

void LspClient::received(json::Value m) {
    const std::string &method = m["method"].str();
    if (method.empty()) {
        const int64_t id = m["id"].integer(-1);
        auto it = replies.find(id);
        if (it == replies.end()) return;  // Cancelled, timed out or unknown.
        Pending p = std::move(it->second);
        replies.erase(it);
        if (p.timer) g_source_remove(p.timer);
        if (m.has("error")) {
            const json::Value &error = m["error"];
            if (error["code"].integer() != lsp_cancelled && error["code"].integer() != lsp_timed_out)
                note("Request " + p.method + " failed: " + error["message"].str());
            if (p.reply) p.reply(json::Value{}, &error);
        } else if (p.reply) {
            p.reply(m["result"], nullptr);
        }
        return;
    }
    if (m.has("id")) {
        server_request(method, m["id"], m["params"]);
        return;
    }
    if (method == "window/logMessage") {
        note(m["params"]["message"].str());
        return;
    }
    if (method == "$/progress" || method == "telemetry/event") return;
    if (on_notification) on_notification(method, m["params"]);
}

void LspClient::server_request(const std::string &method, const json::Value &id, const json::Value &params) {
    if (method == "workspace/configuration") {
        json::Value result = json::Value::array();
        for (const auto &item : params["items"].a)
            result.push(spec.configuration ? spec.configuration(item["section"].str()) : json::Value{});
        answer(id, std::move(result));
    } else if (method == "workspace/workspaceFolders") {
        answer(id, folder_list());
    } else if (method == "workspace/applyEdit") {
        const bool applied = on_apply_edit && on_apply_edit(params["edit"]);
        answer(id, json::Value::object({{"applied", applied}}));
    } else if (method == "window/showDocument" && on_show_document) {
        const bool shown = on_show_document(params["uri"].str());
        answer(id, json::Value::object({{"success", shown}}));
    } else if (method == "window/workDoneProgress/create" || method == "client/registerCapability" ||
               method == "client/unregisterCapability" || method == "window/showMessageRequest" ||
               method == "workspace/diagnostic/refresh" || method == "workspace/semanticTokens/refresh" ||
               method == "workspace/inlayHint/refresh" || method == "workspace/codeLens/refresh") {
        answer(id, json::Value{});
        if (method == "window/showMessageRequest" && on_notification) on_notification(method, params);
    } else {
        answer_error(id, -32601, "Method not supported by STC: " + method);
    }
}

void LspClient::fail_pending(int64_t code, const char *message) {
    auto pending = std::move(replies);
    replies.clear();
    const json::Value error = json::Value::object({{"code", code}, {"message", message}});
    for (auto &[id, p] : pending) {
        if (p.timer) g_source_remove(p.timer);
        if (p.reply) p.reply(json::Value{}, &error);
    }
}

void LspClient::exited(int status) {
    std::string how;
    if (WIFEXITED(status)) how = "exited with status " + std::to_string(WEXITSTATUS(status));
    else if (WIFSIGNALED(status)) how = std::string("was killed by signal ") + std::to_string(WTERMSIG(status));
    else how = "stopped";
    if (pipe && pipe->stalled()) how = "read nothing of what STC sent and was ended";
    std::string tail = pipe ? pipe->stderr_tail() : "";
    note(spec.name + " " + how + ".");
    if (tracing) std::fprintf(stderr, "lsp %s exited %s\n", spec.name.c_str(), how.c_str());
    retire(std::move(pipe));
    fail_pending(lsp_not_running, "The server exited.");
    const gint64 now = g_get_monotonic_time();
    crashes.push_back(now);
    while (!crashes.empty() && now - crashes.front() > kCrashWindowUs) crashes.pop_front();
    // Last non-empty stderr line, as a hint.
    while (!tail.empty() && (tail.back() == '\n' || tail.back() == '\r')) tail.pop_back();
    const auto cut = tail.rfind('\n');
    const std::string last = cut == std::string::npos ? tail : tail.substr(cut + 1);
    if (crashes.size() >= kMaxCrashes) {
        problem_ = spec.name + " " + how + " " + std::to_string(kMaxCrashes) + " times in three minutes" +
                   (last.empty() ? "." : ": " + last.substr(0, 200));
        note("Not restarting.");
        set_state(State::Failed);
        return;
    }
    if (problem_.empty()) problem_ = spec.name + " " + how + (last.empty() ? "." : ": " + last.substr(0, 200));
    const guint delay = 500u << (crashes.size() - 1);  // 0.5, 1, 2, 4 s.
    note("Restarting in " + std::to_string(delay) + " ms.");
    set_state(State::Starting);
    restart_timer = g_timeout_add(delay, [](gpointer data) -> gboolean {
        auto *self = static_cast<LspClient *>(data);
        self->restart_timer = 0;
        self->launch();
        return G_SOURCE_REMOVE;
    }, this);
}

}  // namespace stc
