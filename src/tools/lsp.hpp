#pragma once

#include "tools/json.hpp"
#include "tools/pipe.hpp"

#include <glib.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace stc {

// Error codes STC reports for requests that never got a server answer.
constexpr int64_t lsp_timed_out = -32803;   // Also sent by servers for stale requests.
constexpr int64_t lsp_cancelled = -32800;
constexpr int64_t lsp_not_running = -32099;

// One language server over stdio: initialization, request matching, timeouts,
// cancellation and restart with backoff. Main thread only. Document state is
// kept by the caller, which reopens documents from on_ready after a restart.
class LspClient {
public:
    enum class State { Off, Starting, Ready, Failed };

    struct Spec {
        std::string name;  // Shown to the user: "ty", "Ruff", "Pyright".
        JsonPipe::Options process;
        std::string root_uri, root_name;  // Without one it learns of folders from add_folder.
        json::Value init_options;
        // workspace/configuration: the value of one requested section.
        std::function<json::Value(const std::string &section)> configuration;
    };
    using Reply = std::function<void(const json::Value &result, const json::Value *error)>;

    explicit LspClient(Spec spec);
    ~LspClient();

    void start();
    // Kills servers still shutting down; for when the main loop is about to end.
    static void kill_stopping();
    void stop();  // Shuts the server down without restarting it.
    void restart();  // Immediately, resetting the crash count.
    State state() const { return state_; }
    bool ready() const { return state_ == State::Ready; }
    const std::string &name() const { return spec.name; }
    bool utf8() const { return utf8_; }  // Negotiated position encoding; UTF-16 otherwise.
    const json::Value &capabilities() const { return caps; }
    bool supports(const char *provider) const { return caps[provider].truthy(); }
    int sync_kind() const { return sync_kind_; }  // 0 none, 1 full, 2 incremental.
    const std::string &problem() const { return problem_; }
    std::string log() const;
    size_t pending() const { return replies.size(); }

    // Returns the request id, or 0 when the server is not ready (reply then
    // runs at once with lsp_not_running). A timeout of 0 waits indefinitely.
    int64_t request(const std::string &method, json::Value params, Reply reply, int timeout_ms = 0);
    void cancel(int64_t id);  // The reply never runs.
    void notify(const std::string &method, json::Value params, std::string instead = {});  // As in JsonPipe::send.
    // One more folder that the server works on, now and after a restart.
    void add_folder(const std::string &uri, const std::string &name);

    std::function<void(const std::string &method, const json::Value &params)> on_notification;
    std::function<void()> on_ready;  // Initialized; open documents now.
    std::function<void(const std::string &line)> on_note;  // What the log says next.
    std::function<void()> on_state;  // Any state change, for the status bar.
    std::function<bool(const json::Value &edit)> on_apply_edit;  // workspace/applyEdit.
    // window/showDocument. Without it a server is told that STC opens nothing.
    std::function<bool(const std::string &uri)> on_show_document;

private:
    struct Pending {
        Reply reply;
        guint timer = 0;
        std::string method;
    };

    Spec spec;
    std::unique_ptr<JsonPipe> pipe;
    State state_ = State::Off;
    json::Value caps;
    bool utf8_ = false;
    int sync_kind_ = 0;
    std::string problem_;
    int64_t next_id = 1;
    std::map<int64_t, Pending> replies;
    std::deque<gint64> crashes;  // Recent unexpected exits.
    guint restart_timer = 0;
    std::vector<std::pair<std::string, std::string>> folders;  // Address and name.
    json::Value folder_list() const;
    std::string events;  // Client-side log lines.

    void set_state(State s);
    void note(const std::string &line);
    void launch();
    void received(json::Value message);
    void answer(const json::Value &id, json::Value result);
    void answer_error(const json::Value &id, int64_t code, const std::string &message);
    void server_request(const std::string &method, const json::Value &id, const json::Value &params);
    void exited(int status);
    void fail_pending(int64_t code, const char *message);
    int64_t send_request(const std::string &method, json::Value params, Reply reply, int timeout_ms);
};

// file:// URIs.
std::string file_uri(const std::string &path);
std::string uri_path(const std::string &uri);  // Empty unless a local file URI.
// UTF-16 code units in valid UTF-8 text: four-byte sequences count two.
int64_t utf16_units(const char *text, size_t bytes);

}  // namespace stc
