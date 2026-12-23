// Spelling: marks under misspelled words, how many there are at the bottom,
// suggestions, and the dictionaries. All of the text is checked at once, on a
// thread, from a copy; the main thread only moves the marks that differ.
#include "app/process.hpp"
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {
namespace {
constexpr int kSpellList = 7;             // Scintilla user list type for suggestions.
constexpr gint64 kPauseUs = 350000;       // Typing goes first.
constexpr gint64 kStartUs = 500000;       // And so does what a start still has to do.
constexpr sptr_t kLargeBytes = 1 << 20;
constexpr size_t kMostMarks = 20000;

using Ranges = std::vector<std::pair<sptr_t, sptr_t>>;

Ranges marked(const Editor &e) {
    Ranges out;
    const sptr_t length = e.send(SCI_GETLENGTH);
    for (sptr_t at = 0; at < length;) {
        const sptr_t end = e.send(SCI_INDICATOREND, spell_indicator, at);
        if (e.send(SCI_INDICATORVALUEAT, spell_indicator, at)) out.push_back({at, end});
        if (end <= at) break;
        at = end;
    }
    return out;
}

// Plain text that people write, and not the many other files without a syntax.
bool is_text(const fs::path &path) {
    if (path.empty()) return true;
    const std::string name = path.filename().string();
    std::string ext = path.extension().string();
    for (char &c : ext) c = g_ascii_tolower(c);
    if (ext == ".txt") return on_paper(path, Language::Plain);
    for (const char *e : {".text", ".rst", ".adoc", ".asciidoc", ".org", ".eml", ".srt", ".vtt", ".textile"})
        if (ext == e) return true;
    if (!ext.empty()) return false;
    for (const char *n : {"README", "CHANGELOG", "CHANGES", "NEWS", "TODO", "NOTES", "HISTORY", "CONTRIBUTING", "INSTALL",
                          "COMMIT_EDITMSG", "MERGE_MSG", "TAG_EDITMSG", "SQUASH_MSG"})
        if (name == n) return true;
    return false;
}
}  // namespace

std::optional<prose::Kind> Window::prose_kind(const Buffer *b) const {
    if (spelling_off || !b || !b->ready || !b->doc || b->reduced || b->results || b->repl || b->preview || force_plain ||
        !settings.get(b->lang).spell_check || spell_names(b).empty())
        return {};
    switch (b->lang) {
    case Language::LaTeX: return prose::Kind::LaTeX;
    case Language::Markdown: return prose::Kind::Markdown;
    case Language::Rst: return prose::Kind::Rst;
    case Language::Python: return prose::Kind::Python;
    case Language::Plain: return is_text(b->path) ? std::optional(prose::Kind::Plain) : std::nullopt;
    default: return {};
    }
}

std::vector<std::string> Window::spell_names(const Buffer *b) const {
    if (b->lang == Language::LaTeX && !b->spell_language.empty()) return {b->spell_language};
    return settings.get(b->lang).dictionaries;
}

void Window::schedule_spell(guint delay_ms) {
    if (closed || spell_timer) return;
    spell_timer = g_timeout_add_full(G_PRIORITY_LOW, delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->spell_timer = 0;
        const gint64 now = g_get_monotonic_time();
        const gint64 wait = std::max(w->first_paint ? w->first_paint_us + kStartUs - now : kStartUs, w->last_typed_us + kPauseUs - now);
        if (wait > 0) w->schedule_spell(static_cast<guint>(wait / 1000 + 1));
        else w->spell_shown();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::spell_shown() {
    for (Group *g : shown_groups(&current())) spell_check(g->shown);
    show_misspelled();
}

void Window::start_spelling() {
    if (spelling) return;
    // Your own dictionaries, those that come with STC and those of the system.
    spell_folders = {config_dir / "dictionaries", process::data_file("dictionaries"), fs::path(g_get_user_data_dir()) / "hunspell"};
    for (const char *folder : {"/usr/share/hunspell", "/usr/local/share/hunspell", "/usr/share/myspell/dicts", "/usr/share/myspell"})
        spell_folders.emplace_back(folder);
    spelling = std::make_shared<Spelling>(spell_folders);
    spelling->accept(accepted_words());
}

// The words of the settings, and those of dictionary.txt, one per line, where
// STC kept them up to 0.7.8.
std::vector<std::string> Window::accepted_words() const {
    std::vector<std::string> words = settings.added_words;
    words.insert(words.end(), settings.ignored_words.begin(), settings.ignored_words.end());
    std::ifstream in(config_dir / "dictionary.txt");
    for (std::string word; std::getline(in, word);) {
        if (!word.empty() && word.back() == '\r') word.pop_back();
        if (!word.empty() && word[0] != '#') words.push_back(word);
    }
    return words;
}

// Every window has the word at once, as with any other setting.
void Window::accept_word(const std::string &word, bool add) {
    std::vector<std::string> words = add ? settings.added_words : settings.ignored_words;
    if (std::find(words.begin(), words.end(), word) == words.end()) words.push_back(word);
    if (!change_setting("editor", add ? "added_words" : "ignored_words", Settings::list_value(words))) return;
    message((add ? "Added \"" : "Ignored \"") + word + "\": it is in " + (add ? "added_words" : "ignored_words") + " in settings-user.ini.");
}

void Window::spell_check(Buffer *b) {
    if (closed || !b || b->spell_busy) return;  // It looks again when it is done.
    const auto kind = prose_kind(b);
    if (!kind) {
        if (b->misspelled >= 0) mark_misspelled(b, {});
        b->misspelled = -1;
        b->spelled = SIZE_MAX;
        return;
    }
    if (b->spelled == b->revision && b->spell_generation == spell_generation && b->spelled_as == b->lang) return;
    start_spelling();
    auto text = std::make_shared<std::string>();
    with_doc(b, [&](Editor &e) {
        // Copying a large text would be felt between keys.
        if (e.send(SCI_GETLENGTH) < kLargeBytes || !typing_recently()) *text = e.text();
        else text.reset();
    });
    if (!text) return schedule_spell(300);
    struct Found {
        Spelling::Result result;
        std::string language;
        long words_us = 0;
    };
    auto found = std::make_shared<Found>();
    b->spell_busy = true;
    background([found, text, kind = *kind, latex = b->lang == Language::LaTeX, names = settings.get(b->lang).dictionaries, spelling = spelling] {
        const gint64 began = g_get_monotonic_time();
        const auto words = prose::words(*text, kind);
        found->words_us = long(g_get_monotonic_time() - began);
        if (latex) found->language = tex::spell_language(*text);
        found->result = spelling->check(*text, words, found->language.empty() ? names : std::vector{found->language});
    }, [this, found, serial = b->serial, revision = b->revision, generation = spell_generation, lang = b->lang, began = g_get_monotonic_time()] {
        if (closed) return;
        const auto it = std::find_if(buffers.begin(), buffers.end(), [&](const auto &p) { return p->serial == serial; });
        if (it == buffers.end()) return;
        Buffer *b = it->get();
        b->spell_busy = false;
        if (b->revision != revision || spell_generation != generation || b->lang != lang) return schedule_spell(100);
        b->spell_language = found->language;
        b->spelled = revision;
        b->spell_generation = generation;
        b->spelled_as = lang;
        const auto &result = found->result;
        const gint64 marking = g_get_monotonic_time();
        mark_misspelled(b, result.wrong);
        b->misspelled = static_cast<int>(result.wrong.size());
        if (trace)
            std::fprintf(stderr, "spell %s words=%zu misspelled=%zu us=%ld scan_us=%ld mark_us=%ld\n", b->name().c_str(), result.words,
                         result.wrong.size(), long(g_get_monotonic_time() - began), found->words_us, long(g_get_monotonic_time() - marking));
        // A missing library is not worth a message in every window; the commands say it.
        if (std::exchange(spell_problem, result.problem) != result.problem && !result.problem.empty()) {
            if (trace) std::fprintf(stderr, "spell problem %s\n", result.problem.c_str());
            if (result.problem.starts_with("There is no")) message(result.problem);
        }
        show_misspelled();
    });
}

// Touches only the marks that differ. Scintilla moves them along with the text.
void Window::mark_misspelled(Buffer *b, const std::vector<prose::Span> &words) {
    Ranges want;
    for (const auto &w : words) {
        if (want.size() == kMostMarks) break;
        want.push_back({static_cast<sptr_t>(w.start), static_cast<sptr_t>(w.start + w.length)});
    }
    with_doc(b, [&](Editor &e) {
        const Ranges have = marked(e);
        Ranges gone, fresh;
        std::set_difference(have.begin(), have.end(), want.begin(), want.end(), std::back_inserter(gone));
        std::set_difference(want.begin(), want.end(), have.begin(), have.end(), std::back_inserter(fresh));
        e.send(SCI_SETINDICATORCURRENT, spell_indicator);
        // The minimap listens to marks but does not show these, and each of thousands would be told.
        const sptr_t events = e.send(SCI_GETMODEVENTMASK);
        e.send(SCI_SETMODEVENTMASK, SC_MOD_NONE);
        for (const auto &[from, to] : gone) e.send(SCI_INDICATORCLEARRANGE, from, to - from);
        for (const auto &[from, to] : fresh) e.send(SCI_INDICATORFILLRANGE, from, to - from);
        e.send(SCI_SETMODEVENTMASK, events);
    });
}

void Window::show_misspelled() {
    const Buffer *b = current().shown;
    const int count = b ? b->misspelled : -1;
    const std::string text = count <= 0 ? "" : std::to_string(count) + (count == 1 ? " misspelled word" : " misspelled words");
    auto *label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(spell_label)));
    if (text == gtk_label_get_text(label)) return;
    gtk_label_set_text(label, text.c_str());
    gtk_widget_set_visible(spell_label, count > 0);
    if (trace) std::fprintf(stderr, "misspelled shown %s\n", count > 0 ? text.c_str() : "none");
}

void Window::next_misspelled(int direction) {
    Buffer *b = current().shown;
    if (!b) return;
    if (!prose_kind(b)) return message(spelling_off ? "Spell checking is off. Spelling: Toggle Spell Check turns it on." : "The spelling of this file is not checked.");
    if (b->misspelled < 0 && !spell_problem.empty()) return message(spell_problem);
    Editor &e = current().view->edit;
    const Ranges words = marked(e);
    if (words.empty()) return message(spell_problem.empty() ? "No misspelled words." : spell_problem);
    const sptr_t from = e.send(SCI_GETSELECTIONSTART), to = e.send(SCI_GETSELECTIONEND);
    auto chosen = words.end();
    if (direction > 0) {
        chosen = std::find_if(words.begin(), words.end(), [&](const auto &w) { return w.first >= to && w.second > from; });
        if (chosen != words.end() && chosen->first == from && chosen->second == to) ++chosen;
        if (chosen == words.end()) chosen = words.begin();
    } else {
        chosen = std::find_if(words.begin(), words.end(), [&](const auto &w) { return w.second > from || w.first >= from; });
        chosen = chosen == words.begin() ? words.end() - 1 : chosen - 1;
    }
    e.send(SCI_ENSUREVISIBLEENFORCEPOLICY, e.line_of(chosen->first));
    e.send(SCI_SETSEL, chosen->first, chosen->second);
    e.send(SCI_SCROLLCARET);
    gtk_widget_grab_focus(e.widget);
}

// The misspelled word at a place, or just before it.
std::optional<std::pair<sptr_t, sptr_t>> Window::misspelled_at(const Editor &e, sptr_t at) const {
    if (!e.send(SCI_INDICATORVALUEAT, spell_indicator, at) && (!at || !e.send(SCI_INDICATORVALUEAT, spell_indicator, --at))) return {};
    return std::pair{e.send(SCI_INDICATORSTART, spell_indicator, at), e.send(SCI_INDICATOREND, spell_indicator, at)};
}

// Finds what a misspelled word may have meant, on a thread, and remembers which it is.
void Window::find_suggestions(View &v, std::pair<sptr_t, sptr_t> at, std::function<void(const std::vector<std::string> &)> show) {
    Buffer *b = v.buf;
    Editor &e = v.edit;
    const auto [start, end] = at;
    const std::string word = e.range(start, end);
    const sptr_t from = e.send(SCI_POSITIONBEFORE, std::max<sptr_t>(0, start - 1500));
    const sptr_t to = e.send(SCI_POSITIONAFTER, std::min<sptr_t>(e.send(SCI_GETLENGTH), end + 1500));
    const std::string nearby = e.range(from, to);
    const sptr_t row = e.line_of(start);
    const std::string line = e.range(std::max(e.send(SCI_POSITIONFROMLINE, row), from), std::min(e.send(SCI_GETLINEENDPOSITION, row), to));
    spell_target = {b->serial, start, end, word};
    auto found = std::make_shared<std::vector<std::string>>();
    background([found, word, line, nearby, names = spell_names(b), spelling = spelling] { *found = spelling->suggest(word, line, nearby, names); },
               [this, found, word, show = std::move(show), began = g_get_monotonic_time()] {
        if (closed) return;
        if (trace) std::fprintf(stderr, "spell suggest word=%s count=%zu first=%s us=%ld\n", word.c_str(), found->size(),
                                found->empty() ? "" : found->front().c_str(), long(g_get_monotonic_time() - began));
        show(*found);
    });
}

void Window::spell_suggest() {
    View &v = *current().view;
    Buffer *b = current().shown;
    const auto word_at = b ? misspelled_at(v.edit, v.edit.send(SCI_GETCURRENTPOS)) : std::nullopt;
    if (!word_at || !spelling) return message(spell_problem.empty() ? "No misspelled word at the caret." : spell_problem);
    const sptr_t start = word_at->first;
    v.edit.send(SCI_GOTOPOS, start);
    find_suggestions(v, *word_at, [this, start, serial = b->serial, revision = b->revision](const std::vector<std::string> &found) {
        Buffer *b = current().shown;
        Editor &e = current().view->edit;
        if (!b || b->serial != serial || b->revision != revision || e.send(SCI_GETCURRENTPOS) != start) return;
        const std::string &word = spell_target.word;
        std::string list;
        for (const auto &s : found) list += s + "\n";
        list += "Add \"" + word + "\" to the dictionary\nIgnore \"" + word + "\"";
        e.send(SCI_AUTOCSETSEPARATOR, '\n');
        e.send(SCI_AUTOCSETORDER, SC_ORDER_CUSTOM);
        e.send(SCI_AUTOCSETMAXHEIGHT, 10);
        e.send(SCI_USERLISTSHOW, kSpellList, reinterpret_cast<sptr_t>(list.c_str()));
        completion_list();  // In STC's colours.
    });
}

void Window::spell_selected(Group &g, const SCNotification *n) {
    if (n->listType != kSpellList || !n->text) return;
    const std::string choice = n->text, word = spell_target.word;
    if (choice == "Add \"" + word + "\" to the dictionary") accept_word(word, true);
    else if (choice == "Ignore \"" + word + "\"") accept_word(word, false);
    else replace_misspelled(*g.view, choice);
}

// Puts a suggestion in the place of the word it is for, if that is still there.
void Window::replace_misspelled(View &v, const std::string &choice) {
    Editor &e = v.edit;
    if (!v.buf || v.buf->serial != spell_target.serial || spell_target.end > e.send(SCI_GETLENGTH) ||
        e.range(spell_target.start, spell_target.end) != spell_target.word)
        return;
    e.send(SCI_SETTARGETRANGE, spell_target.start, spell_target.end);
    e.send(SCI_REPLACETARGET, choice.size(), reinterpret_cast<sptr_t>(choice.data()));
    e.send(SCI_GOTOPOS, spell_target.start + static_cast<sptr_t>(choice.size()));
    schedule_spell(1);
}

void Window::toggle_spelling() {
    spelling_off = !spelling_off;
    ++spell_generation;
    for (auto &b : buffers)
        if (spelling_off && b->misspelled >= 0 && b->doc) spell_check(b.get());
    schedule_spell(1);
    message(spelling_off ? "Spell checking is off until STC restarts. To keep it off, set spell_check=false in settings-user.ini." : "Spell checking is on.");
}

// ── Dictionaries ────────────────────────────────────────────────────────

// Lists every dictionary there is. Choosing one turns it on or off.
void Window::choose_dictionaries() {
    start_spelling();
    const auto all = find_dictionaries(spell_folders);
    const std::vector<std::string> &names = settings.get(current().shown ? current().shown->lang : Language::Plain).dictionaries;
    std::vector<std::string> on;
    for (const auto &name : names)
        if (const auto *d = dictionary_named(all, name)) on.push_back(d->name);
    palette_items.clear();
    std::vector<PaletteItem> off;
    for (const auto &d : all) {
        const bool used = std::find(on.begin(), on.end(), d.name) != on.end();
        const std::string language = spoken_language(d.name);
        PaletteItem item{(used ? "✓ " : "") + (language.empty() ? d.name : language + " · " + d.name),
                         used ? "in use" : home_path(d.dic.parent_path()), [this, name = d.name, used, on] {
            std::vector<std::string> now = on;
            if (used) std::erase(now, name);
            else now.push_back(name);
            use_dictionaries(now);
        }};
        (used ? palette_items : off).push_back(std::move(item));
    }
    std::move(off.begin(), off.end(), std::back_inserter(palette_items));
    palette_items.push_back({"Add a dictionary file…", "NAME.dic with NAME.aff", [this] { add_dictionary(); }});
    if (trace) std::fprintf(stderr, "dictionaries %zu in use %zu\n", all.size(), on.size());
    show_items("Turn a spelling dictionary on or off");
}

void Window::use_dictionaries(const std::vector<std::string> &names) {
    // A language with dictionaries of its own keeps them apart.
    const Buffer *b = current().shown;
    const std::string own = b ? language_name(b->lang) : "";
    if (!change_setting(has_setting(own, "dictionaries") ? own : "editor", "dictionaries", Settings::list_value(names))) return;
    if (spelling) spelling->look_again();
    std::string said;
    for (const auto &name : names) said += (said.empty() ? "" : ", ") + name;
    message(names.empty() ? "No spelling dictionaries: words are not checked." : "Spelling dictionaries: " + said + ".");
}

// Copies NAME.dic and NAME.aff into the settings folder and turns them on.
void Window::add_dictionary() {
    if (trace) std::fprintf(stderr, "dialog dictionary\n");
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new("Add Dictionary", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_OPEN,
                                               "_Cancel", GTK_RESPONSE_CANCEL, "_Add", GTK_RESPONSE_ACCEPT, nullptr);
    auto *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Hunspell dictionaries (*.dic)");
    gtk_file_filter_add_pattern(filter, "*.dic");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(picker), filter);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(picker), g_get_home_dir());
    fs::path dic;
    if (gtk_dialog_run(GTK_DIALOG(picker)) == GTK_RESPONSE_ACCEPT)
        if (char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(picker))) {
            dic = path;
            g_free(path);
        }
    gtk_widget_destroy(picker);
    dialog_open = false;
    gtk_widget_grab_focus(current().view->edit.widget);
    if (dic.empty()) return;
    fs::path aff = dic;
    aff.replace_extension(".aff");
    std::error_code ec;
    if (!fs::exists(aff, ec)) return message(aff.filename().string() + " is missing. A dictionary is two files, and both must be in the same folder.");
    const fs::path folder = config_dir / "dictionaries";
    fs::create_directories(folder, ec);
    for (const fs::path &file : {aff, dic}) {
        if (fs::equivalent(file, folder / file.filename(), ec)) continue;
        fs::copy_file(file, folder / file.filename(), fs::copy_options::overwrite_existing, ec);
        if (ec) return message("Could not copy " + file.filename().string() + " to " + display_path(folder) + ": " + ec.message() + ".");
    }
    std::vector<std::string> names = settings.get(current().shown ? current().shown->lang : Language::Plain).dictionaries;
    const std::string name = dic.stem().string();
    if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    spelling.reset();  // One with this name may have been replaced.
    ++spell_generation;
    use_dictionaries(names);
}

}  // namespace stc
