// Add Citation: the entry of a paper from its DOI, arXiv number or ADS code goes
// into the document's bibliography, and \cite{key} into the text.
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "tools/cite.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {
namespace {
constexpr int kFetchMs = 45000;  // Two sites, at most.

std::string text_on_clipboard() {
    char *text = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    std::string out = text ? text : "";
    g_free(text);
    return out;
}

std::string trimmed(std::string s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), z = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, z - a + 1);
}
}  // namespace

void Window::add_citation() {
    Buffer *b = current().shown;
    if (!b || (b->lang != Language::LaTeX && b->lang != Language::BibTeX)) return message("Citations are added to LaTeX and BibTeX files.");
    if (citing) return message("Still looking up the last one.");
    if (b->lang == Language::BibTeX && b->path.empty()) return message("Save the file first.");
    const uint64_t serial = b->serial;
    if (b->lang == Language::BibTeX) return find_citation(serial, b->path);
    latex_with_root(b, true, [this, serial](LatexRoot &r) {
        const std::vector<fs::path> bibs = latex_index(r).bibliographies;
        if (bibs.empty()) return message(r.main.filename().string() + " names no .bib file. Add \\bibliography{refs} or \\addbibresource{refs.bib} to it first.");
        if (bibs.size() == 1) return find_citation(serial, bibs[0]);
        palette_items.clear();
        for (const auto &bib : bibs) palette_items.push_back({bib.filename().string(), display_path(bib.parent_path()), [this, serial, bib] { find_citation(serial, bib); }});
        show_items("The bibliography that gets the entry");
    });
}

void Window::find_citation(uint64_t serial, const fs::path &bib) {
    Editor &e = current().view->edit;
    std::string first = trimmed(e.range(e.send(SCI_GETSELECTIONSTART), std::min(e.send(SCI_GETSELECTIONEND), e.send(SCI_GETSELECTIONSTART) + 1000)));
    if (cite::identify(first).kind == cite::Source::None) first = trimmed(text_on_clipboard());
    if (cite::identify(first).kind == cite::Source::None) first.clear();
    const auto given = ask_text("Add Citation", "DOI, arXiv number, ADS code, or the address of one of them:", first);
    if (!given || trimmed(*given).empty()) return;
    const cite::Source source = cite::identify(*given);
    if (source.kind == cite::Source::None) return message("That is no DOI, arXiv number or ADS code.");
    // It may be there already.
    if (const auto text = latex_read(bib))
        if (const std::string key = cite::existing(*text, source); !key.empty()) {
            put_citation(serial, key);
            return message(key + " is in " + bib.filename().string() + " already.");
        }
    if (source.kind == cite::Source::Ads && settings.latex.ads_token.empty())
        return message("ADS asks for a token: make one at ui.adsabs.harvard.edu under Settings, API Token, and set it as ads_token under [LaTeX].");
    const fs::path python = find_on_path("python3");
    if (python.empty()) return message("Looking up a citation needs python3, which is not on PATH.");
    citing = true;
    const char *kind = source.kind == cite::Source::Doi ? "doi" : source.kind == cite::Source::Arxiv ? "arxiv" : "ads";
    message(std::string("Looking up ") + source.id + "…");
    struct Answer {
        std::string out, error;
    };
    auto answer = std::make_shared<Answer>();
    background([answer, python, kind, id = source.id, token = settings.latex.ads_token] {
        SpawnOptions o;
        o.argv = {python.string(), "-I", "-c", cite::kFetch, kind, id};
        o.env = {{"STC_ADS_TOKEN", token}};
        o.cwd = "/";
        answer->out = run_captured(o, kFetchMs, answer->error);
    }, [this, answer, source, serial, bib] {
        if (closed) return;
        citing = false;
        std::string text;
        if (answer->out.starts_with("ok\n")) text = cite::tidy(std::string_view(answer->out).substr(3));
        else if (answer->out.starts_with("error\n")) answer->error = trimmed(answer->out.substr(6));
        else if (answer->error.empty()) answer->error = "it gave no answer";
        if (text.empty()) {
            if (trace) std::fprintf(stderr, "citation failed\n");
            return message("Could not add " + source.id + ": " + (answer->error.empty() ? "the answer has no entry" : answer->error) + ".");
        }
        const std::string all = latex_read(bib).value_or("");
        // The journal's DOI may name a paper that is there by its arXiv number.
        std::string key = cite::existing(all, source, text);
        const bool known = !key.empty();
        if (!known) {
            key = cite::key_of(text);
            // A key goes between commas in braces.
            std::erase_if(key, [](char c) { return std::strchr(" ,{}()\\%#~\"'=", c) != nullptr; });
            key = cite::free_key(all, key.empty() ? "ref" : key);
            if (const std::string wrong = add_entry(bib, cite::with_key(text, key)); !wrong.empty())
                return message("Could not write " + bib.filename().string() + ": " + wrong + ".");
        }
        if (trace) std::fprintf(stderr, "citation %s %s\n", known ? "known" : "added", key.c_str());
        put_citation(serial, key);
        message(known ? key + " is in " + bib.filename().string() + " already." : "Added " + key + " to " + bib.filename().string() + ".");
    });
}

std::string Window::add_entry(const fs::path &bib, const std::string &entry) {
    if (const BufferPtr b = find_buffer(bib); b && b->ready && !b->preview) {
        const bool saved = !b->dirty;
        with_doc(b.get(), [&](Editor &e) {
            const std::string eol = b->eol == SC_EOL_CRLF ? "\r\n" : b->eol == SC_EOL_CR ? "\r" : "\n";
            std::string text;
            const sptr_t length = e.send(SCI_GETLENGTH);
            if (length) {
                const sptr_t last = e.send(SCI_GETCHARAT, length - 1);
                text = last == '\n' || last == '\r' ? eol : eol + eol;
                if (e.line_of(length) > 0 && e.send(SCI_LINELENGTH, e.line_of(length)) == 0 && e.send(SCI_LINELENGTH, e.line_of(length) - 1) <= static_cast<sptr_t>(eol.size()))
                    text.clear();  // A blank line ends it.
            }
            for (char c : entry) c == '\n' ? void(text += eol) : void(text += c);
            e.send(SCI_BEGINUNDOACTION);
            e.send(SCI_APPENDTEXT, text.size(), text);
            e.send(SCI_ENDUNDOACTION);
        });
        if (saved) save(b);
        return {};
    }
    std::string end;
    bool dos = false;
    std::error_code ec;
    if (const auto size = fs::file_size(bib, ec); !ec && size) {
        std::ifstream in(bib, std::ios::binary);
        in.seekg(static_cast<std::streamoff>(size > 4 ? size - 4 : 0));
        end.assign(std::istreambuf_iterator<char>(in), {});
        if (!in && end.empty()) return "it could not be read";
        dos = end.find("\r\n") != std::string::npos;
    }
    std::string text = end.empty() || end.ends_with("\n\n") || end.ends_with("\r\n\r\n") ? "" : end.back() == '\n' ? "\n" : "\n\n";
    text += entry;
    if (dos)
        for (size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 2)) text.replace(at, 1, "\r\n");
    errno = 0;
    std::ofstream out(bib, std::ios::binary | std::ios::app);
    out << text;
    out.close();
    if (!out) return errno ? std::strerror(errno) : "it cannot be written";
    note_saved(bib);
    schedule_branch(true);
    return {};
}

// At the caret of the text it was asked from, or in the citation it is in.
void Window::put_citation(uint64_t serial, const std::string &key) {
    const auto it = std::find_if(buffers.begin(), buffers.end(), [&](const auto &p) { return p->serial == serial; });
    if (it == buffers.end() || (*it)->lang != Language::LaTeX || !(*it)->ready) return;
    Group *g = current().shown == it->get() ? &current() : group_showing(it->get());
    if (!g) return;
    Editor &e = g->view->edit;
    const std::string chosen = trimmed(e.range(e.send(SCI_GETSELECTIONSTART), std::min(e.send(SCI_GETSELECTIONEND), e.send(SCI_GETSELECTIONSTART) + 1000)));
    const bool replace = cite::identify(chosen).kind != cite::Source::None;  // The DOI pasted in the text.
    const sptr_t at = replace ? e.send(SCI_GETSELECTIONSTART) : e.send(SCI_GETCURRENTPOS);
    const sptr_t to = replace ? e.send(SCI_GETSELECTIONEND) : at;
    sptr_t from = at, stop = to;
    std::string text;
    if (const auto inside = cite_argument(e, at)) {
        // Among the keys that are there, after the one with the caret.
        std::vector<std::string> keys;
        const std::string old = e.range(inside->first, inside->second);
        const size_t caret = static_cast<size_t>(at - inside->first);
        size_t place = 0;
        for (size_t from = 0; from <= old.size();) {
            const size_t end = std::min(old.find(',', from), old.size());
            const std::string one = trimmed(old.substr(from, end - from));
            if (!one.empty() && !(replace && cite::identify(one).kind != cite::Source::None)) keys.push_back(one);
            if (from <= caret) place = keys.size();
            from = end + 1;
        }
        if (std::find(keys.begin(), keys.end(), key) != keys.end()) return;
        keys.insert(keys.begin() + static_cast<std::ptrdiff_t>(place), key);
        const char *between = old.find(", ") != std::string::npos ? ", " : ",";
        for (const auto &k : keys) text += (text.empty() ? "" : between) + k;
        from = inside->first;
        stop = inside->second;
    } else {
        text = "\\" + cite::usual_command(e.text()) + "{" + key + "}";
    }
    e.send(SCI_BEGINUNDOACTION);
    e.send(SCI_SETTARGETRANGE, from, stop);
    e.send(SCI_REPLACETARGET, text.size(), text);
    e.send(SCI_ENDUNDOACTION);
    const size_t end = text.find(key) + key.size();
    e.send(SCI_GOTOPOS, from + static_cast<sptr_t>(text.back() == '}' ? text.size() : end));
    if (trace) std::fprintf(stderr, "cited %s\n", text.c_str());
}

}  // namespace stc
