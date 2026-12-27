#pragma once

#include "app/window.hpp"
#include "tools/ghost.hpp"
#include "tools/spawn.hpp"

namespace stc {

// GitHub Copilot in one window: its server, the account and the suggestion that
// is shown. There is one while the settings have it on.
struct Window::Copilot {
    Window *win;
    fs::path program;  // Its server, or nothing while there is none.
    std::unique_ptr<LspClient> client;
    enum class Account { Unknown, In, Out, Refused } account = Account::Unknown;
    std::string user;
    std::string trouble;      // What the server last complained of, such as a limit that was reached.
    int64_t checking = 0;     // The question about the account that is open.
    gint64 checked_us = 0;
    bool cut_off = false;     // That question failed.
    bool setting_up = false;  // You are turning it on: say how it goes and sign in if need be.

    // The files the server has, by their number, as it last got them.
    struct Open {
        std::string uri;
        sptr_t doc = 0;
        size_t revision = 0;
        int version = 0;
    };
    std::map<uint64_t, Open> open;
    uint64_t looked_at = 0;

    // The question.
    guint timer = 0;
    int64_t asked = 0;
    enum class Wanted { No, Typing, Asked } wanted = Wanted::No;  // Once the server is ready.

    // The answers that fit the caret, and the one shown.
    struct Item {
        std::string text;
        sptr_t from = 0, to = 0;
        json::Value raw;
    };
    std::vector<Item> items;
    size_t at = 0;
    uint64_t serial = 0;    // Of the file it is shown in, or 0.
    View *view = nullptr;   // Only compared with the one in use.
    ghost::Shown shown;
    ghost::Laid laid;       // As it is drawn, in rows that fit.
    sptr_t caret = 0;
    size_t revision = 0;
    bool broken = false;    // The text around it changed.
    bool more = false;      // Lines below it have no room.
    sptr_t line = -1;       // The one that makes room for the lines below, or -1.
    bool list_used = false;  // The arrows chose in the list of names, so Tab is for that.

    std::unique_ptr<Process> download;
    std::string heard, progress;

    explicit Copilot(Window *w) : win(w) {}
    ~Copilot();
    bool shows() const { return serial != 0; }
    bool offered(const Buffer *b) const;  // Whether it is for this file.
    bool withheld(const Buffer *b) const;  // Whether the file is kept from it, for what it may hold.
    bool off_here(const Buffer *b) const;
    fs::path root(const Buffer *b) const;
    void find_program();
    void start();
    void stop();
    void check_account();
    void account_known(const json::Value &status);
    void sign_in();
    void finish_sign_in(const std::string &code, const json::Value &command);
    void get_server();
    void heard_line(const std::string &line);
    void status_changed(const json::Value &params);
    int tell_text(Buffer *b, Editor &e);  // The version the server has now, or -1.
    void close(uint64_t file);
    void soon();
    void drop_question();
    void set_asked(int64_t question);  // Or 0. The bar at the bottom shows when there is one.
    void ask(bool manual);
    void answered(uint64_t file, size_t revision, sptr_t pos, bool manual, const json::Value &result, const json::Value *error);
    static std::optional<ghost::Shown> fitted(const Item &item, const Editor &e, sptr_t pos);
    bool place(size_t index);  // Shows that answer if it fits.
    void draw_below(Buffer *b, Editor &e);
    void clear_below(Editor &e);
    void hide();
    void sync();
    void take(size_t bytes);
};

}  // namespace stc
