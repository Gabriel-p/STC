// What is wrong in JSON and YAML files, found by STC itself: underlined once
// typing pauses, as the problems of language servers are. A server for these
// files takes over, since it knows more.
#include "app/window.hpp"
#include "tools/lint.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>

namespace stc {
namespace {
constexpr int kLint = 3;  // As Diagnostic::server. Those of the servers are 0 and 1.
}

bool Window::lints(const Buffer *b) const {
    if (!b || !b->ready || !b->doc || b->reduced || b->results || b->repl || b->preview || force_plain) return false;
    if (b->lang == Language::Json ? !settings.check_json || !g_ascii_strcasecmp(b->path.extension().c_str(), ".json5") : b->lang != Language::Yaml || !settings.check_yaml) return false;
    if (b->workspace)
        for (const auto &s : b->workspace->servers)
            if (s && s->ready()) return false;
    return true;
}

void Window::lint_soon(const Buffer *b, guint delay_ms) {
    if (closed || !b || (b->lang != Language::Json && b->lang != Language::Yaml)) return;
    if (std::find(lint_queue.begin(), lint_queue.end(), b->serial) == lint_queue.end()) lint_queue.push_back(b->serial);
    if (lint_timer) g_source_remove(lint_timer);
    lint_timer = g_timeout_add_full(G_PRIORITY_LOW, delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->lint_timer = 0;
        for (const uint64_t serial : std::exchange(w->lint_queue, {}))
            for (auto &b : w->buffers)
                if (b->serial == serial) w->lint_now(b.get());
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::lint_now(Buffer *b) {
    if (!lints(b)) return lint_mark(b, {});
    struct Work {
        std::string text;
        std::vector<lint::Problem> found;
    };
    auto work = std::make_shared<Work>();
    with_doc(b, [&](Editor &e) { work->text = e.text(); });
    background([work, yaml = b->lang == Language::Yaml, kind = lint::json_kind(b->path.string())] {
        const bool empty = work->text.find_first_not_of(" \t\r\n") == std::string::npos;
        if (!empty) work->found = yaml ? lint::yaml(work->text) : lint::json(work->text, kind);
    }, [this, work, serial = b->serial, revision = b->revision, lang = b->lang] {
        if (closed) return;
        for (auto &b : buffers)  // After more typing it is checked again anyway.
            if (b->serial == serial && b->revision == revision && b->lang == lang) lint_mark(b.get(), lints(b.get()) ? work->found : std::vector<lint::Problem>());
    });
}

void Window::lint_mark(Buffer *b, const std::vector<lint::Problem> &problems) {
    std::vector<Diagnostic> all;
    for (const Diagnostic &d : b->diagnostics)
        if (d.server != kLint) all.push_back(d);
    for (const lint::Problem &p : problems) {
        Diagnostic d;
        d.start = static_cast<sptr_t>(p.from);
        d.end = static_cast<sptr_t>(p.to);
        d.severity = p.warning ? 2 : 1;
        d.message = p.text;
        d.source = language_name(b->lang);
        d.server = kLint;
        all.push_back(std::move(d));
    }
    if (trace) {
        std::string at;
        for (const auto &p : problems) at += " " + std::to_string(p.from) + "-" + std::to_string(p.to);
        std::fprintf(stderr, "lint %s count=%zu at=%s\n", b->name().c_str(), problems.size(), at.c_str());
    }
    if (all == b->diagnostics) return;
    b->diagnostics = std::move(all);
    defer_diagnostics(b);
}

}  // namespace stc
