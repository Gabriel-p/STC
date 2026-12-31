// Random sequences of typing, saving, closing and quitting, checked against rules.
//
// This is linked with STC's own object files: the window, its event loop, the
// worker threads and the recovery log are the real ones. Only what is around them
// is replaced, by functions with the names of those that STC calls: dialogs are
// answered here, file dialogs give a name at once, and reading and writing in the
// folder of the test take a random time. Every file that STC replaces is noted.
//
// The rules, whatever the order and the timing:
//   1. A save writes the text of the moment it was asked for, to the file it was
//      asked for, and is not lost without a word.
//   2. Close, Quit, Revert and Save As wait for their turn. There is one dialog at
//      a time, Cancel cancels, and unsaved text does not go unless you said so.
//   3. F5 runs the document that was in front, and Ctrl+B builds it, as they were
//      then, and the tabs show what runs.
//   4. A tab without changes shows what is in its file.
//   5. The local history has every text that STC wrote or replaced.
//   6. Text that nobody saw, or that lacks its last edits after a start, does not
//      replace or get replaced without a question.
//
// tests/sequences.py runs it. A failure prints its kind and all that was done.
#undef _FORTIFY_SOURCE
#include "app/process.hpp"
#include "app/window.hpp"
#include "io/history.hpp"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <thread>

using namespace stc;
using std::string;

namespace {
// ── What is common ──────────────────────────────────────────────────────

bool active = false;
uint64_t seed = 1;
int round_no = 0;
fs::path work, model_file;
std::mt19937_64 dice;
std::atomic<gint64> beat{0};
std::atomic<uint64_t> ticket{0};
gint64 began = 0;
std::set<string> skipped;  // Kinds that are known, to find others.

gint64 now_us() { return g_get_monotonic_time(); }
int roll(int n) { return static_cast<int>(dice() % static_cast<uint64_t>(n)); }
bool chance(int percent) { return roll(100) < percent; }

// For the worker threads, which take no turns.
int any_roll(int n) {
    uint64_t z = seed * 1000003 + static_cast<uint64_t>(round_no) * 7919 + ++ticket * 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return static_cast<int>((z ^ (z >> 31)) % static_cast<uint64_t>(n));
}

std::mutex log_lock;
std::vector<string> log_lines;
void say(const string &text) {
    char at[32];
    std::snprintf(at, sizeof at, "%8.1f  ", static_cast<double>(now_us() - began) / 1000);
    const std::lock_guard lock(log_lock);
    log_lines.push_back(at + text);
}

string brief(string text) {
    for (size_t at = 0; (at = text.find('\n', at)) != text.npos; ++at) text.replace(at, 1, "|");
    if (text.size() > 200) text = text.substr(0, 90) + " … " + text.substr(text.size() - 100);
    return "[" + text + "]";
}

std::atomic<bool> failed{false};
void broken(const string &kind, const string &what) {
    if (skipped.contains(kind)) {
        std::printf("KNOWN %s\n", kind.c_str());
        std::fflush(stdout);
        return say("known, " + kind + ": " + what);
    }
    if (failed.exchange(true)) return;
    {
        const std::lock_guard lock(log_lock);
        std::printf("BROKEN %s: %s\nseed %llu, start %d\n", kind.c_str(), what.c_str(), static_cast<unsigned long long>(seed), round_no);
        for (const string &line : log_lines) std::printf("%s\n", line.c_str());
    }
    std::fflush(stdout);
    std::_Exit(3);
}

bool has(const string &text, std::string_view part) { return text.find(part) != text.npos; }

string slurp(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

string without_mark(string text) {
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    return text;
}

// A file by one name, also if it is a link.
fs::path plain(const fs::path &path) {
    if (path.empty()) return path;
    std::error_code ec;
    const fs::path real = fs::weakly_canonical(path, ec);
    return ec ? path : real;
}

// What the test's formatter makes of a Python file: no blanks at the end of a line.
string formatted(const string &text) {
    string out;
    for (const char c : text) {
        if (c == '\n')
            while (!out.empty() && out.back() == ' ') out.pop_back();
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// A text with and without what Replace in Files changes here, which is one word for another.
string neutral(string text) {
    for (size_t at = 0; (at = text.find("mine", at)) != text.npos; ++at) text[at] = 'l';
    return text;
}

bool replaced_text(const string &before, const string &after) { return neutral(before) == neutral(after) || neutral(formatted(before)) == neutral(after); }

// ── The disk ────────────────────────────────────────────────────────────

struct Write {
    fs::path path;
    string text;
    std::optional<string> before;
};
std::mutex disk_lock;
std::map<fs::path, string> hidden;              // The files that can only be written, with their text.
std::vector<Write> writes;                      // By STC, not looked at yet.
std::map<fs::path, std::vector<string>> known;  // Every text that a file ever had.
std::set<string> for_history;                   // What STC wrote or replaced.
std::set<string> last_looks;                    // Temporary files of saves that have looked at the file for the last time.
std::atomic<int> fail_saves{0};
int most_delay = 40;  // Milliseconds.
gint64 replaced_at = 0;

// With disk_lock.
string content(const fs::path &path) {
    const auto it = hidden.find(plain(path));
    return it == hidden.end() ? slurp(path) : it->second;
}
bool readable(const fs::path &path) {
    const std::lock_guard lock(disk_lock);
    return !hidden.contains(plain(path));
}

fs::path recovery_folder() { return fs::path(std::getenv("HOME")) / ".local/state/stc/recovery"; }
bool in_recovery(std::string_view path) {
    static const string folder = recovery_folder().string() + "/";
    return active && path.starts_with(folder);
}

bool ours(std::string_view path) { return active && !work.empty() && path.starts_with(work.string() + "/"); }
bool temporary(std::string_view path) { return ours(path) && path.find(".stc-") != path.npos; }
bool worker() {
    static const std::thread::id first = std::this_thread::get_id();
    return std::this_thread::get_id() != first;
}
void wait_ms(int most) {
    if (most > 0 && any_roll(100) < 70) g_usleep(static_cast<gulong>(any_roll(most * 1000)));
}

std::optional<string> on_disk(const fs::path &path) {
    const std::lock_guard lock(disk_lock);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::nullopt;
    return without_mark(content(path));
}

bool ever(const fs::path &path, const string &text) {
    const std::lock_guard lock(disk_lock);
    const auto it = known.find(path);
    return it != known.end() && std::find(it->second.begin(), it->second.end(), text) != it->second.end();
}

bool ever_anywhere(const string &text) {
    const std::lock_guard lock(disk_lock);
    return std::any_of(known.begin(), known.end(), [&](const auto &k) { return std::find(k.second.begin(), k.second.end(), text) != k.second.end(); });
}

// What another program does. Not in the moment between STC's last look at a file
// and its replacement, which no program can close.
template <typename F> void outside(F &&f) {
    for (;; g_usleep(200)) {
        const std::lock_guard lock(disk_lock);
        if (!last_looks.empty() || now_us() - replaced_at < 20000) continue;  // Nor just after it.
        f();
        return;
    }
}

template <typename F> F *next(const char *name) { return reinterpret_cast<F *>(::dlsym(RTLD_NEXT, name)); }

// STC replaces a file by giving the new one its name.
template <typename F> int replaced(const char *from, const char *to, F &&really) {
    if (!temporary(from) || temporary(to)) return really();
    const std::lock_guard lock(disk_lock);
    struct stat st {};
    const bool closed = ::access(from, R_OK) && !::stat(from, &st);  // It has the mode of a file that can only be written.
    if (closed) ::chmod(from, 0600);
    Write w{plain(to), slurp(from), std::nullopt};
    if (closed) ::chmod(from, st.st_mode & 07777);
    std::error_code ec;
    const bool blind = hidden.contains(w.path);
    if (fs::is_regular_file(to, ec)) w.before = content(to);
    const int result = really();
    const int reason = errno;
    last_looks.erase(from);
    replaced_at = now_us();
    if (!result) {
        known[w.path].push_back(without_mark(w.text));
        for_history.insert(without_mark(w.text));
        if (w.before && !blind) for_history.insert(without_mark(*w.before));
        if (::access(w.path.c_str(), R_OK)) hidden[w.path] = w.text;
        else hidden.erase(w.path);
        writes.push_back(std::move(w));
    }
    errno = reason;
    return result;
}
}  // namespace

extern "C" {
int rename(const char *from, const char *to) noexcept {
    static auto *const real = next<int(const char *, const char *)>("rename");
    return replaced(from, to, [&] { return real(from, to); });
}

int renameat2(int a, const char *from, int b, const char *to, unsigned flags) noexcept {
    static auto *const real = next<int(int, const char *, int, const char *, unsigned)>("renameat2");
    return replaced(from, to, [&] { return real(a, from, b, to, flags); });
}

int unlink(const char *path) noexcept {
    static auto *const real = next<int(const char *)>("unlink");
    if (temporary(path)) {
        const std::lock_guard lock(disk_lock);
        last_looks.erase(path);
    }
    return real(path);
}

// Nothing here has to survive a power cut, so that this only takes its time.
int fsync(int fd) {
    static auto *const real = next<int(int)>("fsync");
    if (!active) return real(fd);
    char link[64], name[4096];
    std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = ::readlink(link, name, sizeof name);
    if (n > 0 && temporary({name, static_cast<size_t>(n)})) {
        wait_ms(most_delay);
        const std::lock_guard lock(disk_lock);
        last_looks.insert(string(name, static_cast<size_t>(n)));
    }
    return 0;
}

int open(const char *path, int flags, ...) {
    static auto *const real = next<int(const char *, int, ...)>("open");
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list args;
        va_start(args, flags);
        mode = static_cast<mode_t>(va_arg(args, int));
        va_end(args);
    }
    if (!(flags & (O_WRONLY | O_RDWR)) && worker() && in_recovery(path)) wait_ms(most_delay * 2);
    if (ours(path) && worker()) {
        wait_ms(most_delay);
        if ((flags & O_CREAT) && temporary(path) && fail_saves > 0) {
            --fail_saves;
            say("the disk refuses " + fs::path(path).filename().string());
            errno = EACCES;
            return -1;
        }
    }
    return real(path, flags, mode);
}

// The bytes are there, and STC hears of it later.
ssize_t read(int fd, void *to, size_t most) {
    static auto *const real = next<ssize_t(int, void *, size_t)>("read");
    const ssize_t got = real(fd, to, most);
    if (!got && active && worker()) {
        const int reason = errno;
        char link[64], name[4096];
        std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        const ssize_t n = ::readlink(link, name, sizeof name);
        if (n > 0 && ours({name, static_cast<size_t>(n)})) wait_ms(most_delay / 2);
        errno = reason;
    }
    return got;
}
}

namespace {
// ── What was asked for ──────────────────────────────────────────────────

struct Ask {
    int id = 0;
    string text;
    fs::path to;
    string why;
    bool done = false;
    bool off = false;      // Cancelled before it began, so it must not be written.
    bool excused = false;  // STC said that it is not saved.
    bool agreed = false;   // You said that it may replace what is there.
    int run = 0;           // The F5 that it is for.
    bool unread = false;   // Asked for when it was not read yet since the last start.
    fs::path or_to = {};   // The file of a Save As under way, whose tab this is.
    bool for_file(const fs::path &path) const { return to == path || (!or_to.empty() && or_to == path); }
};

// What this test knows of a tab.
struct Shadow {
    std::weak_ptr<Buffer> of;
    string name, text;
    fs::path path, pending;  // pending: that of a Save As under way.
    int untitled = 0;
    size_t revision = SIZE_MAX;
    bool ready = false, dirty = false, aside = false;  // aside: not a file's tab.
    std::vector<Ask> asks;
    std::optional<string> discarded, dropped;  // The texts that may go.
    bool unmarked = false;  // Has a known fault, from which others follow.
    bool closing = false, reverting = false, reloads = false, choosing = false;
    string id;             // In the recovery log.
    bool harmed = false;   // That was damaged since the last start.
    bool partial = false;  // It came back without its last edits, and nobody said that it may be saved.
    std::optional<string> expected;  // From the last start, until it is loaded.
    std::vector<std::pair<int, string>> read;   // What came from the disk, and the last request then.
    std::vector<std::pair<int, string>> typed;  // What it had, and the last request then.
    std::set<string> texts_since(int id) const {
        std::set<string> out;
        for (const auto &[at, text] : typed)
            if (at >= id) out.insert(formatted(text));
        return out;
    }
};
std::map<uint64_t, Shadow> shadows;

struct Expected {
    fs::path path;
    int untitled = 0;
    string text, id;
    bool dirty = false, harmed = false, partial = false;
    bool saved = false;  // Its text may be that of its file.
};
std::vector<Expected> expected;  // At this start.

struct Run {
    int id;
    uint64_t serial;
    fs::path file, or_file;
    string text;  // At the moment of F5.
};
std::vector<Run> runs;
std::vector<Run> builds;
std::set<fs::path> seen_builds;
std::set<string> shown;  // By a tab without changes, so that you saw it.
std::set<string> known_since;    // What other programs wrote since the last rest.
gint64 replaced_until = 0;       // Replace in Files may still change tabs.
bool replaced_are_saved = false; // Save All came during that.
std::set<uint64_t> seen_runs;
std::set<string> by_save_as;  // What Save As replaced.
std::map<fs::path, int> last_written;  // The newest request that is on the disk.
std::vector<std::pair<fs::path, string>> of_closed;  // What was asked for in tabs that closed before it was seen.
std::vector<std::pair<int, string>> asked_since;  // The last rest, also for tabs that are closed.
int last_id = 0, tokens = 0;
bool heard = false;
enum class Quit { No, Wanted, Unsure } quit = Quit::No;
bool settled_once = false;  // After the start.
bool finishing = false, hot_exit = true;

Window *win = nullptr;
int dialogs = 0;

// The name that the file dialog gave, until it is seen which tab it was for.
struct Chosen {
    fs::path path;
    uint64_t front = 0;
    std::map<uint64_t, std::pair<string, fs::path>> then;  // The texts and names of that moment.
};
std::optional<Chosen> chosen;
std::vector<std::pair<fs::path, string>> strays;  // Save As of a tab that closed under its file dialog.

// Older versions, to see that this finds their faults, lack some of these.
template <typename B> fs::path target_of(const B &b) {
    if constexpr (requires { b.saving_to; }) return b.saving_to;
    return b.path;
}
template <typename R> std::optional<fs::path> file_of(const R &r) {
    if constexpr (requires { r.file; }) return r.file;
    return std::nullopt;
}
template <typename B> bool held(const B &b) {
    if constexpr (requires { b.held; }) return b.held;
    return false;
}
template <typename B> bool verifying(const B &b) {
    if constexpr (requires { b.verifying; }) return b.verifying;
    return false;
}
template <typename B> bool queued(const B &b) { return bool(b.queued); }
template <typename B> bool settling(const B &b) {
    if constexpr (requires { b.settling; }) return b.settling || b.save_loaded || b.asking;
    return false;
}
template <typename W> bool waiting(const W &w) {
    bool any = false;
    if constexpr (requires { w.wishes; }) any = any || !w.wishes.empty();
    if constexpr (requires { w.unsettled; }) any = any || !w.unsettled.empty();
    if constexpr (requires { w.after_reads; }) any = any || !w.after_reads.empty();
    if constexpr (requires { w.wish_timer; }) any = any || w.wish_timer;
    any = any || w.quit_requested || w.replacing || w.file_search || w.search_waiting || std::any_of(w.latex_roots.begin(), w.latex_roots.end(), [](const auto &r) {
        return r->saving || r->again || r->process;
    });
    return any;
}

string text_in(Buffer *b) {
    string text;
    win->with_doc(b, [&](Editor &e) { text = e.text(); });
    return text;
}

bool same_text(const string &asked, const string &written, const fs::path &path) {
    return asked == written || (path.extension() == ".py" && formatted(asked) == written);
}

bool was_written(const Shadow &s, const Ask &a) {
    // Also in the file that Save As gave the tab since.
    return ever(s.path, a.text) || ever(s.path, formatted(a.text)) || ever(a.to, a.text) || ever(a.to, formatted(a.text)) || ever(a.or_to, a.text) || ever(a.or_to, formatted(a.text));
}

void ask_save(Shadow &s, const string &why, int run = 0, bool now = false) {
    if (s.aside || (s.path.empty() && s.pending.empty()) || s.discarded == s.text || (!s.ready && !s.expected && !now)) return;
    s.asks.push_back({++last_id, s.text, s.path, why, false, false, run && s.path.empty(), false, run, !s.ready, s.pending});  // F5 may leave out a tab that has no file yet.
    asked_since.emplace_back(last_id, s.text);
    say("  request " + std::to_string(last_id) + ", " + why + ": " + s.name + " " + brief(s.text));
}

void excuse(Shadow &s) {
    for (Ask &a : s.asks) a.excused = a.excused || !a.done;
    s.reverting = s.closing = s.choosing = false;
}

void cancelled() {
    quit = Quit::No;
    for (auto &[serial, s] : shadows) {
        s.closing = s.choosing = false;
        const auto b = s.of.lock();
        for (Ask &a : s.asks) {
            if (a.done || a.why != "quit") continue;
            a.excused = true;
            if (b && !b->saving && !queued(*b) && !held(*b)) a.off = true;
        }
    }
}

// ── The rules ───────────────────────────────────────────────────────────

void hear() {
    static const char *const refusals[] = {"not saved", "Not saved", "cannot be saved", "is being read or saved", "Nothing was saved", "could not be recovered",
        "still being read", "Could not save", "Wait until", "not reverted", "edited while it reloaded", "not enough memory", "stays open", "to review",
        "Not run", "Run cancelled", "runs Python files", "before closing it", "could not be read", "File not found", "Try again",
        "Not building", "Permission denied", "cannot be read", "Cannot read"};
    // Why there is no build.
    static const char *const unbuilt[] = {"Not building", "Not a LaTeX file", "documentclass", "Save the file first", "main document", "Could not read "};
    heard = !win->notes.empty();
    for (const auto &n : win->notes) {
        const string text = n.text;
        say("  STC: " + text);
        for (auto &[serial, s] : shadows)
            if (const auto b = s.of.lock(); has(text, s.name) || (b && has(text, b->name()))) {
                if (has(text, "Reloaded")) s.reverting = false;
                if (has(text, "is new file")) s.reverting = false;
            }
        if (std::any_of(std::begin(unbuilt), std::end(unbuilt), [&](const char *r) { return has(text, r); })) {
            builds.clear();
            for (auto &[serial, s] : shadows)
                for (Ask &a : s.asks) a.excused = a.excused || (a.why == "build" && !a.done);
        }
        string about = text;  // That what was typed later is unsaved excuses nothing.
        if (const auto at = about.find(", and the newer text is not saved"); at != about.npos) about.erase(at);
        if (std::none_of(std::begin(refusals), std::end(refusals), [&](const char *r) { return has(about, r); })) continue;
        if (has(about, "Nothing was saved")) chosen.reset();  // For the name that was just chosen.
        bool named = false;
        for (auto &[serial, s] : shadows)
            if (!s.aside && has(about, s.name)) excuse(s), named = true;
        if (!named)
            for (auto &[serial, s] : shadows) excuse(s);
        if (quit == Quit::Wanted) quit = Quit::Unsure;
        if (has(about, "Not run") || has(about, "Run cancelled") || has(about, "runs Python files"))
            for (int i = 0; i < n.times && !runs.empty(); ++i) {
                auto run = std::find_if(runs.begin(), runs.end(), [&](const Run &r) { return has(about, "Not run: " + r.file.filename().string()); });
                if (run == runs.end() && has(about, "runs Python files"))
                    run = std::find_if(runs.begin(), runs.end(), [](const Run &r) { return (r.or_file.empty() ? r.file : r.or_file).extension() != ".py"; });
                if (run == runs.end()) run = runs.begin();
                for (auto &[serial, s] : shadows)  // The files that it would have saved stay as they are.
                    for (Ask &a : s.asks) a.excused = a.excused || (a.run == run->id && !a.done);
                runs.erase(run);
            }
    }
    win->notes.clear();
}

// Finds the tab that the name from the file dialog was for.
void resolve_chosen() {
    if (!chosen) return;
    uint64_t found = 0;
    const auto look = [&](auto &&test) {
        if (!found)
            for (const auto &b : win->buffers)
                if (const auto it = chosen->then.find(b->serial); !found && it != chosen->then.end() && test(*b, it->second.second)) found = b->serial;
    };
    if (chosen->front && chosen->then.contains(chosen->front) &&
        std::none_of(win->buffers.begin(), win->buffers.end(), [](const BufferPtr &b) { return b->serial == chosen->front; })) {
        strays.emplace_back(chosen->path, chosen->then[chosen->front].first);
        chosen.reset();
        return;
    }
    look([&](const Buffer &b, const fs::path &was) { return b.saving && plain(target_of(b)) == chosen->path && was != chosen->path; });
    look([&](const Buffer &b, const fs::path &was) { return !b.saving && plain(b.path) == chosen->path && was != chosen->path; });
    look([&](const Buffer &b, const fs::path &) { return b.saving && plain(target_of(b)) == chosen->path; });
    if (!found) {
        const std::lock_guard lock(disk_lock);
        for (const Write &w : writes)
            if (std::any_of(strays.begin(), strays.end(), [&](const auto &t) { return t.first == w.path && w.path == chosen->path && same_text(t.second, without_mark(w.text), w.path); }))
                return chosen.reset();
        if (std::any_of(writes.begin(), writes.end(), [](const Write &w) { return w.path == chosen->path; })) found = chosen->front;
    }
    if (!found) return;
    Shadow &s = shadows[found];
    for (Run &run : runs)
        if (run.serial == found && run.or_file.empty()) run.or_file = chosen->path;
    s.asks.push_back({++last_id, chosen->then[found].first, chosen->path, "save as", false, false, false, true, 0, false, {}});
    say("  request " + std::to_string(last_id) + ", save as: " + s.name + " to " + chosen->path.filename().string() + " " + brief(s.asks.back().text));
    chosen.reset();
}

void judge_writes() {
    std::vector<Write> now;
    {
        const std::lock_guard lock(disk_lock);
        now.swap(writes);
    }
    for (const Write &w : now) {
        const string text = without_mark(w.text), name = w.path.filename().string();
        say("  written: " + name + " " + brief(text));
        Shadow *by = nullptr;
        Ask *best = nullptr;
        bool agreed = false;
        const Ask *off = nullptr, *elsewhere = nullptr;
        for (auto &[serial, s] : shadows)
            for (Ask &a : s.asks) {
                if (!same_text(a.text, text, w.path)) continue;
                agreed = agreed || a.agreed;
                if (!a.for_file(w.path)) elsewhere = &a;
                else if (a.off) off = &a;
                // The first that waits, or else the last.
                else if (!best || (best->done ? !a.done || a.id > best->id : !a.done && a.id < best->id)) best = &a, by = &s;
            }
        if (!best && std::any_of(strays.begin(), strays.end(), [&](const auto &t) { return t.first == w.path && same_text(t.second, text, w.path); })) continue;
        if (!best && std::any_of(of_closed.begin(), of_closed.end(), [&](const auto &t) { return t.first == w.path && same_text(t.second, text, w.path); })) continue;
        if (!best) {
            if (off) broken("after-cancel", name + " was written by request " + std::to_string(off->id) + ", which was cancelled");
            bool after_run = false;
            for (auto &[serial, s] : shadows)
                for (const Run &run : runs)
                    if (s.path == w.path && s.texts_since(run.id).contains(formatted(text))) after_run = true;
            if (after_run) {
                broken("run-later-typing", name + " has text that was typed after F5: " + brief(text));
                for (auto &[serial, s] : shadows)
                    for (Ask &a : s.asks)
                        if (a.run && a.for_file(w.path)) a.done = true;
                continue;
            }
            for (const auto &[serial, s] : shadows)
                if (s.path == w.path && same_text(s.text, text, w.path)) {
                    const bool all = std::any_of(s.asks.begin(), s.asks.end(), [](const Ask &a) { return a.unread; });
                    broken(all ? "save-all-later-typing" : "later-typing", name + " has text that was typed after the last request: " + brief(text));
                }
            if (elsewhere) broken("wrong-file", name + " has the text of request " + std::to_string(elsewhere->id) + ", which was for " + elsewhere->to.filename().string());
            broken("nobody-asked", name + " was written, and nobody asked for that: " + brief(text));
            continue;
        }
        if (w.before && agreed) by_save_as.insert(without_mark(*w.before));
        int &last = last_written[w.path];
        // What you had not seen goes only if you say so.
        const string gone = without_mark(w.before.value_or(""));
        bool seen = gone.empty() || gone == text || agreed || shown.contains(gone);
        {
            const std::lock_guard lock(disk_lock);
            seen = seen || for_history.contains(gone);
        }
        if (!seen) broken("unseen-overwrite", name + " had " + brief(gone) + ", which no tab showed, and nobody was asked");
        if (by->partial && !agreed && by->path == w.path) broken("partial-overwrite", name + " was replaced by a text without its last edits, and nobody was asked");
        if (best->id < last) broken("older-text", name + " has the text of request " + std::to_string(best->id) + " after that of " + std::to_string(last));
        last = std::max(last, best->id);
        for (Ask &a : by->asks)
            if (a.for_file(w.path) && a.id <= best->id) a.done = true;
    }
}

// What changed in the tabs since the last look, other than by this test.
void judge_tabs(bool only_open = false) {
    std::set<uint64_t> open;
    for (const auto &b : win->buffers) {
        open.insert(b->serial);
        auto [it, fresh] = shadows.try_emplace(b->serial);
        Shadow &s = it->second;
        s.of = b;
        s.name = b->name();
        if (b->repl || b->results || b->preview || (b->path.empty() && !b->origin.empty())) {
            s.aside = true;
            continue;
        }
        s.aside = false;
        const fs::path path = plain(b->path);
        if (path != s.path)
            for (Run &run : runs)
                if (run.serial == b->serial) run.or_file = path;
        if (path != s.path && !fresh) s.partial = false;
        if (path != s.path && !fresh) say("  " + s.name + " is " + (path.empty() ? "a tab without a file" : path.filename().string()) + " now");
        s.path = path;
        s.untitled = b->untitled;
        s.id = b->id;
        s.pending = b->saving && plain(target_of(*b)) != path ? plain(target_of(*b)) : fs::path();
        if (!b->ready) {
            if (fresh && b->dirty)
                for (const Expected &e : expected)
                    if (e.dirty && e.path == path && e.untitled == b->untitled) s.expected = s.text = e.text, s.harmed = e.harmed, s.partial = e.partial;
            s.dirty = b->dirty;
            continue;
        }
        const bool first = !s.ready;
        if (b->revision != s.revision || b->reloading != s.reloads || first || heard || b->dirty != s.dirty) {
            const string text = text_in(b.get());
            if (first) {
                const bool replaced = s.expected && ((replaced_until && replaced_text(*s.expected, text)) || (b->saving && path.extension() == ".py" && formatted(*s.expected) == text));
                if (s.expected && *s.expected != text && b->dirty && s.harmed) {
                    say("  " + s.name + " came back in part, as " + brief(text));
                    s.partial = true;
                    for (Ask &a : s.asks)
                        if (a.unread && !a.done) a.text = text;
                } else if (replaced) {
                } else if (s.expected && *s.expected != text && b->dirty) broken("recovered-other", s.name + " came back as " + brief(text) + " and was " + brief(*s.expected));
                if (!s.expected && !b->dirty && !text.empty() && !ever(path, text)) broken("strange-text", s.name + " opened with " + brief(text));
            } else if (text != s.text) {
                const bool may = !s.dirty || (s.discarded && *s.discarded == s.text) || ever(path, s.text) || s.dropped == s.text;
                const bool format = (text == formatted(s.text) && path.extension() == ".py") ||
                                    (replaced_until && b->dirty && replaced_text(s.text, text));
                if (!format && !may) broken("text-gone", s.name + " had " + brief(s.text) + " and has " + brief(text));
                if (!format && !ever(path, text)) broken("strange-text", s.name + " has " + brief(text) + ", which nobody typed and its file never had");
                say("  " + s.name + " shows " + brief(text));
                if (!b->dirty) s.read.emplace_back(last_id, text);
            }
            if (first && !s.expected && replaced_until && replaced_are_saved && b->dirty) {  // Opened by the replacement.
                s.text = text;
                ask_save(s, "save all, once it is replaced", 0, true);
            }
            const bool by_replacing = replaced_until && b->dirty && replaced_text(s.text, text) && text != s.text;
            s.text = text;
            if (by_replacing) {
                s.typed.emplace_back(last_id, text);
                if (replaced_are_saved) ask_save(s, "save all, once it is replaced");
            }
            s.revision = b->revision;
            s.ready = true;
            s.expected.reset();
            if (!b->dirty && !path.empty() && !text.empty() && !ever(path, text))
{
                broken(b->saving ? "no-mark-while-saving" : "clean-lie", s.name + " has no mark, and its file never had " + brief(text));
                s.unmarked = true;
            }
        }
        s.dirty = b->dirty;
        if (!s.dirty) {
            shown.insert(s.text);
            s.partial = s.harmed = false;
        }
        s.reloads = b->reloading;
        if (!b->reloading) s.discarded.reset();
    }
    if (only_open) return;
    for (auto it = shadows.begin(); it != shadows.end();) {
        Shadow &s = it->second;
        if (open.contains(it->first)) {
            ++it;
            continue;
        }
        if (!s.aside) {
            say("  " + s.name + " is closed");
            if (s.dirty && !s.text.empty() && s.dropped != s.text && s.discarded != s.text && !ever_anywhere(s.text) && !ever_anywhere(formatted(s.text)))
                broken("text-gone", s.name + " was closed with unsaved text: " + brief(s.text));
            if (!s.asks.empty()) {
                const Ask &a = s.asks.back();
                if (!a.done && !a.excused && !a.off && !was_written(s, a))
                    broken(a.run && s.text != a.text ? "run-later-typing" : "save-lost", s.name + " was closed, and request " + std::to_string(a.id) + " was not written");
            }
        }
        for (const Ask &a : s.asks)
            if (!a.done && !a.off) of_closed.emplace_back(a.to, a.text);
        it = shadows.erase(it);
    }
}

bool before_save(const fs::path &file) {
    return std::any_of(win->buffers.begin(), win->buffers.end(), [&](const BufferPtr &b) { return b->saving && (plain(target_of(*b)) == file || plain(b->path) == file); });
}

// F5 opened a tab for Python, which has not started yet.
void judge_runs() {
    std::vector<BufferPtr> fresh;
    for (const auto &b : win->buffers)
        if (b->repl && seen_runs.insert(b->serial).second) fresh.push_back(b);
    for (const BufferPtr &r : fresh) {
        const auto runs_file = file_of(*r->repl);
        const fs::path file = plain(runs_file.value_or(""));
        if (!settled_once) {  // From the last start. Its text is there, and nothing runs.
            say("  the tab of " + r->name() + " came back");
            continue;
        }
        say("  Python runs " + (file.empty() ? "a prompt" : file.filename().string()));
        if (!runs_file) {
            if (!runs.empty()) runs.erase(runs.begin());
        } else if (runs.empty()) {
            broken("run-uninvited", "Python runs " + file.string() + ", and nobody asked for that");
        } else {
            const auto disk = on_disk(file);
            const auto of = [&](const Run &run) {
                return run.file == file || run.or_file == file;  // Save As may have given it another name.
            };
            auto run = std::find_if(runs.begin(), runs.end(), [&](const Run &r) { return of(r) && disk && same_text(r.text, *disk, file); });
            bool exact = run != runs.end();
            if (!exact) run = std::find_if(runs.begin(), runs.end(), of);
            // Or what was saved since then.
            if (run != runs.end() && !exact && disk)
                for (const auto &[serial, s] : shadows)
                    for (const Ask &a : s.asks) exact = exact || (a.id > run->id && a.for_file(file) && same_text(a.text, *disk, file));
            if (run == runs.end()) broken("run-other-file", runs.front().file.filename().string() + " was in front, and Python runs " + file.filename().string());
            // Another program may have changed it since, and then the tab shows that.
            const auto it = run == runs.end() ? shadows.end() : shadows.find(run->serial);
            exact = exact || (it != shadows.end() && it->second.unmarked);
            if (it != shadows.end() && disk)
                for (const auto &[at, text] : it->second.read) exact = exact || (at >= run->id && text == *disk);
            if (!exact && it != shadows.end() && disk && it->second.texts_since(run->id).contains(formatted(*disk))) {
                broken("run-later-typing", it->second.name + " had " + brief(run->text) + " at F5, and Python reads " + brief(*disk));
                exact = true;
            }
            if (!exact && it != shadows.end() && disk && readable(file) && !(!it->second.dirty && it->second.text == *disk))
                broken(before_save(file) ? "run-before-save" : "run-unseen", it->second.name + " had " + brief(run->text) + " at F5, and Python reads " + brief(*disk));
            for (const auto &[serial, s] : shadows) {
                if (s.aside || !s.ready || s.dirty || s.path.extension() != ".py") continue;
                if (s.path != file && before_save(s.path)) continue;
                if (const auto now = on_disk(s.path); now && *now != s.text && readable(s.path))
                    broken(before_save(s.path) ? "run-before-save" : "run-unseen", s.name + " shows " + brief(s.text) + ", and Python reads " + brief(*now));
                if (run == runs.end()) continue;
                for (const Ask &a : s.asks)
                    if (a.run == run->id && !a.done && !a.excused && !a.off && !was_written(s, a))
                        broken("run-unsaved", "Python runs without request " + std::to_string(a.id) + " for " + s.name);
            }
            if (run != runs.end()) runs.erase(run);
        }
        for (auto &g : win->groups)
            for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i)
                if (g->tabs[static_cast<size_t>(i)].buf == r) win->close_tab(*g, i);
    }
}

// The test's latexmk keeps a copy of what it was started for.
void judge_builds() {
    std::error_code ec;
    std::vector<fs::path> fresh;
    for (fs::directory_iterator it(fs::path(std::getenv("HOME")) / "builds", ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().string()[0] != '.' && !seen_builds.contains(it->path())) fresh.push_back(it->path());
    std::sort(fresh.begin(), fresh.end());
    for (const fs::path &copy : fresh) {
        seen_builds.insert(copy);
        if (copy.extension() == ".gone") {  // Another program took it away.
            for (Run &b : builds) b.serial = 0;
            continue;
        }
        const string text = without_mark(slurp(copy));
        say("  latexmk reads " + brief(text));
        // It may also have what was saved since that was asked for.
        const Run *of = nullptr;
        for (const Run &b : builds) {
            bool fine = b.text == text;
            for (const auto &[id, asked] : asked_since) fine = fine || (id > b.id && asked == text);
            if (fine) of = &b;
        }
        if (of) {
            const int last = of->id;
            for (Run &b : builds)
                if (b.id <= last) b.serial = 0;  // Built.
            continue;
        }
        if (builds.empty()) {
            broken("build-uninvited", "a build ran, and nobody asked for that");
            continue;
        }
        const bool fine = known_since.contains(text);
        bool later = false;
        const int first = builds.front().id;
        for (const auto &[serial, s] : shadows) later = later || s.texts_since(first).contains(formatted(text));
        if (!fine) broken(later ? "build-later-typing" : "build-unseen", "the text at Ctrl+B was " + brief(builds.back().text) + ", and latexmk reads " + brief(text));
        for (Run &b : builds) b.serial = 0;
    }
}

void observe() {
    if (!win || win->closed) return;
    hot_exit = win->settings.hot_exit;
    static int looks = 0;  // Since it ended.
    if (win->replacing) replaced_until = now_us() + 100000, looks = 0;
    else if (replaced_until && now_us() > replaced_until && ++looks > 2) replaced_until = 0, replaced_are_saved = false;
    hear();
    resolve_chosen();
    if (replaced_until) judge_tabs(true);  // What it saves at once is known then.
    judge_writes();
    judge_tabs();
    if (!dialogs) judge_runs();
    judge_builds();
}

bool idle() {
    if (dialogs || win->dialog_open || waiting(*win)) return false;
    return std::none_of(win->buffers.begin(), win->buffers.end(), [](const BufferPtr &b) {
        return b->loading || b->saving || held(*b) || queued(*b) || b->reloading || verifying(*b) || settling(*b);
    });
}

string busy() {
    string out = "dialogs=" + std::to_string(dialogs) + " waiting=" + std::to_string(waiting(*win));
    for (const auto &b : win->buffers)
        if (b->loading || b->saving || held(*b) || queued(*b) || b->reloading || verifying(*b) || settling(*b))
            out += " " + b->name() + (b->loading ? ":loading" : "") + (b->saving ? ":saving" : "") + (held(*b) ? ":held" : "") + (queued(*b) ? ":queued" : "") +
                   (b->reloading ? ":reloading" : "") + (verifying(*b) ? ":verifying" : "") + (settling(*b) ? ":settling" : "");
    return out;
}

// Nothing is under way, and STC has looked at the disk.
void judge_rest() {
    say("at rest");
    heard = true;
    judge_tabs();
    if (std::any_of(builds.begin(), builds.end(), [](const Run &b) { return b.serial; })) broken("build-lost", "Ctrl+B did nothing, and STC did not say why");
    builds.clear();
    known_since.clear();
    asked_since.clear();
    of_closed.clear();
    for (auto &[serial, s] : shadows) {
        if (s.aside || !s.ready) continue;
        const auto disk = on_disk(s.path);
        if (!s.dirty && !s.path.empty() && disk && *disk != s.text && readable(s.path))
            broken("shows-other-text", s.name + " has no mark and shows " + brief(s.text) + ", and its file has " + brief(*disk));
        if (!s.asks.empty()) {
            const Ask &a = s.asks.back();
            if (!a.done && !a.excused && !a.off && !was_written(s, a))
                broken(a.run && s.text != a.text ? "run-later-typing" : "save-lost", "request " + std::to_string(a.id) + " for " + s.name + " was not written, and STC did not say so");
        }
        s.asks.clear();
        s.typed.clear();
        s.read.clear();
        s.unmarked = false;
        if (s.closing) broken("close-lost", s.name + " should have closed");
        if (s.choosing) broken("save-as-lost", "no file dialog came for Save As of " + s.name);
        if (s.reverting && (s.dirty || (disk && *disk != s.text))) broken("revert-lost", s.name + " was not reverted, and STC did not say so");
    }
    if (!runs.empty()) broken("run-lost", "F5 did nothing, and STC did not say why");
    if (quit == Quit::Wanted) broken("quit-lost", "STC should have quit");
    quit = Quit::No;
    last_written.clear();
}

// After the last write of the history.
void judge_history() {
    std::set<string> have;
    std::error_code ec;
    const fs::path root = fs::path(process::info().state_dir) / "history";
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        for (const auto &v : history::list(root, slurp(it->path() / "path"))) {
            string text;
            if (history::read(v, text)) have.insert(without_mark(text));
        }
    std::erase_if(for_history, [&](const string &text) {
        if (text.empty() || have.contains(text)) return false;
        broken(by_save_as.contains(text) ? "history-overwrite" : "history-lost", "no copy has " + brief(text));
        return true;  // It is known.
    });
}

// ── From one start to the next ──────────────────────────────────────────

void put(std::ostream &out, const string &text) { out << text.size() << ' ' << text << '\n'; }
string get(std::istream &in) {
    size_t n = 0;
    in >> n;
    in.get();
    string text(n, '\0');
    in.read(text.data(), static_cast<std::streamsize>(n));
    return text;
}

void write_model(bool crash) {
    {
        std::ofstream log(model_file.string() + ".log", std::ios::app);
        log << "start " << round_no << (hot_exit ? "\n" : ", without hot_exit\n");
        for (const string &line : log_lines) log << line << '\n';
    }
    std::ofstream out(model_file, std::ios::binary);
    out << tokens << ' ' << known.size() << '\n';
    for (const auto &[path, texts] : known) {
        put(out, path.string());
        out << texts.size() << '\n';
        for (const string &t : texts) put(out, t);
    }
    for (const auto *texts : {&for_history, &shown}) {
        out << texts->size() << '\n';
        for (const string &t : *texts) put(out, t);
    }
    out << hidden.size() << '\n';
    for (const auto &[path, text] : hidden) put(out, path.string()), put(out, text);
    std::vector<const Shadow *> tabs;
    for (const auto &[serial, s] : shadows)
        if (!s.aside && (hot_exit || crash)) tabs.push_back(&s);
    out << tabs.size() << '\n';
    for (const Shadow *s : tabs) {
        // Save As may have ended after the last look.
        const bool moved = !s->pending.empty() && std::any_of(s->asks.begin(), s->asks.end(), [&](const Ask &a) { return a.done && a.to == s->pending; });
        const fs::path &path = moved ? s->pending : s->path;
        const auto last = std::find_if(s->asks.rbegin(), s->asks.rend(), [](const Ask &a) { return a.done; });
        const bool saved = on_disk(path) == s->text || (last != s->asks.rend() && last->text == s->text);
        put(out, path.string());
        put(out, s->text);
        put(out, s->id);
        const bool waits = s->expected && !s->ready;  // Its text is in the recovery log only.
        out << s->harmed << ' ' << s->partial << ' ' << (moved ? 0 : s->untitled) << ' ' << ((s->dirty || waits) && s->dropped != s->text && s->discarded != s->text) << ' ' << saved << '\n';
    }
}

void read_model() {
    std::ifstream in(model_file, std::ios::binary);
    if (!in) return;
    size_t n = 0, m = 0;
    in >> tokens >> n;
    while (n--) {
        auto &texts = known[get(in)];
        in >> m;
        while (m--) texts.push_back(get(in));
    }
    in >> n;
    while (n--) for_history.insert(get(in));
    in >> n;
    while (n--) shown.insert(get(in));
    in >> n;
    while (n--) {
        const fs::path path = get(in);
        hidden[path] = get(in);
    }
    in >> n;
    while (n--) {
        Expected e;
        e.path = get(in);
        e.text = get(in);
        e.id = get(in);
        in >> e.harmed >> e.partial >> e.untitled >> e.dirty >> e.saved;
        expected.push_back(std::move(e));
    }
}

void judge_start() {
    for (const Expected &e : expected) {
        if (!e.dirty || e.saved || e.text.empty()) continue;
        const bool there = std::any_of(shadows.begin(), shadows.end(), [&](const auto &p) {
            const Shadow &s = p.second;
            return (s.text == e.text || (e.harmed && s.partial)) && (s.path == e.path || e.path.empty());
        });
        const auto disk = on_disk(e.path);
        if (!there && !(disk && same_text(e.text, *disk, e.path))) broken("recovered-missing", (e.path.empty() ? "untitled " + std::to_string(e.untitled) : e.path.filename().string()) + " did not come back with " + brief(e.text));
    }
    expected.clear();
}

void at_exit() {
    if (!active) return;
    active = false;
    if (!win) return;
    say("STC has ended");
    // The window is gone. Its saves are done, and nothing changed since the last look.
    judge_writes();
    if (quit == Quit::No) broken("quit-uninvited", "STC quit, though nobody asked for that or it was cancelled");
    for (const auto &[serial, s] : shadows) {
        if (s.aside) continue;
        if (!s.asks.empty()) {
            const Ask &a = s.asks.back();
            if (!a.done && !a.excused && !a.off && !was_written(s, a))
                broken(a.run && s.text != a.text ? "run-later-typing" : "save-lost", "STC quit without request " + std::to_string(a.id) + " for " + s.name);
        }
    }
    judge_history();
    write_model(false);
}

// ── What is done ────────────────────────────────────────────────────────

string token() { return "t" + std::to_string(++tokens) + "_"; }

Buffer *front() {
    if (win->groups.empty()) return nullptr;
    Buffer *b = win->current().shown;
    return b && b == win->active_buffer() ? b : nullptr;
}

// A tab whose text can be changed.
Buffer *front_text() {
    Buffer *b = front();
    return b && b->ready && !b->preview && !b->repl && !b->results && shadows.contains(b->serial) && !shadows[b->serial].aside ? b : nullptr;
}

void typed(Buffer *b) {
    Shadow &s = shadows[b->serial];
    s.text = text_in(b);
    s.revision = b->revision;
    s.dirty = b->dirty;
    s.typed.emplace_back(last_id, s.text);
}

std::vector<fs::path> files() {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(work, ec), end; !ec && it != end; it.increment(ec))
        if (!has(it->path().filename().string(), ".stc-")) out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}

fs::path some_file() {
    const auto all = files();
    return all.empty() ? work / "a.py" : all[static_cast<size_t>(roll(static_cast<int>(all.size())))];
}

void overwrite(const fs::path &path, const string &text, bool rename_over) {
    if (rename_over) {
        const fs::path other = work / "other-program.tmp";
        std::ofstream(other, std::ios::binary) << text;
        fs::rename(other, plain(path));
    } else {
        std::ofstream(path, std::ios::binary) << text;
    }
    known[plain(path)].push_back(without_mark(text));
    known_since.insert(without_mark(text));
    if (rename_over) hidden.erase(plain(path));
    else if (const auto it = hidden.find(plain(path)); it != hidden.end()) it->second = text;
}

// A log of unsaved text that a disk or a program damaged, or that cannot be read.
void harm_a_log() {
    std::vector<fs::path> logs;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(recovery_folder(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".log" && it->file_size(ec) > 40) logs.push_back(it->path());
    std::sort(logs.begin(), logs.end());
    if (logs.empty()) return;
    const fs::path log = logs[static_cast<size_t>(roll(static_cast<int>(logs.size())))];
    const string id = log.filename().string().substr(0, log.filename().string().find('.'));
    int how = roll(3);
    if (how == 1 && slurp(log).size() <= 40) how = 0;  // It cannot be read since an earlier start.
    if (how == 0) {
        fs::remove(log);
    } else if (how == 1) {
        std::fstream file(log, std::ios::in | std::ios::out | std::ios::binary);
        const string all = slurp(log);
        const int at = 8 + roll(static_cast<int>(all.size()) - 8 - 30);
        file.seekp(at);
        file.put(static_cast<char>(all[static_cast<size_t>(at)] ^ 1));
    } else {
        ::chmod(log.c_str(), 0);
    }
    if (how < 2)
        for (Expected &e : expected) e.harmed = e.harmed || e.id == id;
    say("the recovery log " + id + (how == 0 ? " is gone" : how == 1 ? " is damaged" : " cannot be read"));
}

void mend_logs() {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(recovery_folder(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".log" && ::access(it->path().c_str(), R_OK)) {
            say("the recovery log " + it->path().stem().stem().string() + " can be read again");
            ::chmod(it->path().c_str(), 0600);
        }
}

void other_program() {
    const fs::path path = some_file();
    const string name = path.filename().string();
    switch (roll(12)) {
    case 10:
    case 11:
        outside([&] {
            const fs::path at = plain(path);
            if (hidden.contains(at)) {
                say(name + " can be read again");
                ::chmod(at.c_str(), 0644);
                hidden.erase(at);
                return;
            }
            string text = slurp(at);
            struct stat st {};
            if (::stat(at.c_str(), &st)) return;
            const size_t digit = text.find_last_of("0123456789");
            if (chance(70) && digit != text.npos) {
                text[digit] = text[digit] == '9' ? '0' : static_cast<char>(text[digit] + 1);
                overwrite(at, text, false);
                const timespec times[2] = {st.st_atim, st.st_mtim};
                ::utimensat(AT_FDCWD, at.c_str(), times, 0);
            }
            ::chmod(at.c_str(), 0200);
            hidden[at] = text;
            say(name + " cannot be read any more, and has " + brief(text));
        });
        break;
    case 0:
        outside([&] {  // The same size and time, as some tools leave them.
            string text = without_mark(content(path));
            const size_t at = text.find_last_of("0123456789");
            if (at == text.npos) return;
            text[at] = text[at] == '9' ? '0' : static_cast<char>(text[at] + 1);
            text = "=" + (text.empty() ? "" : text.substr(1));
            struct stat st {};
            ::stat(path.c_str(), &st);
            if (static_cast<size_t>(st.st_size) != text.size()) return;
            overwrite(path, text, false);
            const timespec times[2] = {st.st_atim, st.st_mtim};
            ::utimensat(AT_FDCWD, path.c_str(), times, 0);
            say("another program changes " + name + " and puts its time back: " + brief(text));
        });
        break;
    case 1:
        if (name == "c.txt" || name == "alias.txt") break;
        outside([&] {
            say("another program deletes " + name);
            hidden.erase(plain(path));
            fs::remove(path);
        });
        break;
    case 2:
        if (name == "c.txt" || name == "alias.txt") break;
        outside([&] {
            const fs::path to = work / ("m" + std::to_string(++tokens) + path.extension().string());
            say("another program moves " + name + " to " + to.filename().string());
            known[to] = known[plain(path)];
            if (auto it = hidden.extract(plain(path))) hidden[to] = it.mapped();
            fs::rename(path, to);
        });
        break;
    default:
        outside([&] {
            const string text = "other " + token() + "\nline\n";
            const bool over = chance(50);
            say("another program writes " + name + " " + brief(text));
            overwrite(path, text, over);
        });
    }
}

void save_changed(const string &why, int run = 0) {
    for (auto &[serial, s] : shadows)
        if (s.dirty || (s.expected && !s.ready)) ask_save(s, why, run);
}

void act() {
    Buffer *b = front_text();
    Shadow *s = b ? &shadows[b->serial] : nullptr;
    const int what = roll(122);
    const auto command = [&](const char *id) {
        say(string("> ") + id + (s ? " in " + s->name : ""));
        win->run_command(id);
    };
    if (what < 30) {
        if (!b) return;
        const string text = token() + (chance(25) ? "\n" : chance(20) ? " " : "");
        const int where = roll(3);
        Editor &e = win->current().view->edit;
        if (where < 2) e.send(where ? SCI_DOCUMENTSTART : SCI_DOCUMENTEND);
        for (const char c : text) e.send(SCI_ADDTEXT, 1, string(1, c));
        typed(b);
        say("type " + brief(text) + " in " + s->name);
    } else if (what < 38) {
        if (!b) return;
        command(what < 35 ? "undo" : "redo");
        typed(b);
        say("  it is " + brief(s->text));
    } else if (what < 50) {
        Group &g = win->current();
        if (g.tabs.empty()) return;
        const int to = roll(static_cast<int>(g.tabs.size()));
        say("go to " + g.tabs[static_cast<size_t>(to)].buf->name());
        win->select(g, to);
    } else if (what < 63) {
        if (!b) return;
        if (b->path.empty() && !b->saving) s->choosing = true;
        say("> save " + s->name);
        ask_save(*s, "save");
        win->run_command("save");
    } else if (what < 66) {
        say("> save all");
        save_changed("save all");
        replaced_are_saved = win->replacing;
        win->run_command("save_all");
    } else if (what < 71) {
        if (!b) return;
        s->choosing = true;
        command("save_as");
    } else if (what < 73) {
        if (!b || b->path.empty()) return;
        const char *id = chance(50) ? "encoding_utf_8_bom" : "encoding_utf_8";
        say(string("> ") + id + " " + s->name);
        ask_save(*s, "encoding");
        win->run_command(id);
    } else if (what < 78) {
        if (!b || b->path.empty()) return;
        s->reverting = true;
        command("revert");
    } else if (what < 83) {
        if (!front()) return;
        if (s) s->closing = true;
        command("close_tab");
    } else if (what < 89) {
        const fs::path path = some_file();
        say("open " + path.filename().string());
        win->open_path(path);
    } else if (what < 91) {
        const fs::path path = some_file();
        say("preview " + path.filename().string());
        win->preview_file(path);
    } else if (what < 98) {
        if (!b || b->path.extension() != ".py") return;
        runs.push_back({last_id + 1, b->serial, s->path, s->pending, s->discarded == s->text ? on_disk(s->path).value_or("") : s->text});
        say("> F5 in " + s->name);
        const int id = ++last_id;
        save_changed("run", id);
        win->run_command("python_run");
    } else if (what < 99) {
        quit = Quit::Wanted;
        command("quit");
    } else if (what < 101) {
        command("new_file");
    } else if (what < 105) {
        say("the window gets the focus");
        win->check_disk();
    } else if (what < 106) {
        ++fail_saves;
    } else if (what < 107) {
        mend_logs();
    } else if (what < 110) {
        if (win->replacing || win->file_search || win->search_waiting) return;
        if (!win->search_bar) win->build_search_bar();
        const bool there = chance(50), all = chance(60);
        gtk_entry_set_text(GTK_ENTRY(win->search_entry), there ? "line" : "mine");
        gtk_entry_set_text(GTK_ENTRY(win->search_replace), there ? "mine" : "line");
        gtk_entry_set_text(GTK_ENTRY(win->where_entry), all ? work.c_str() : "");
        say(string("> replace in ") + (all ? "the folder" : "the open files") + (there ? ", line to mine" : ", mine to line"));
        win->replace_in_files();
    } else if (what < 116) {
        if (!b || (b->path.extension() != ".tex" && !chance(5))) return;
        const int id = ++last_id;
        builds.push_back({id, b->serial, s->path, s->pending, s->discarded == s->text ? on_disk(s->path).value_or("") : s->text});
        say("> Ctrl+B in " + s->name);
        if (s->dirty) ask_save(*s, "build");
        win->run_command("build");
    } else {
        other_program();
    }
}

enum class Phase { Start, Act, Rest, Look, Rested, Last } phase = Phase::Start;
int acts_left = 0, stretches = 0;
gint64 next_at = 0, rest_since = 0, idle_since = 0;

gboolean tick(gpointer) {
    beat = now_us();
    auto *app = g_application_get_default();
    if (!app) return G_SOURCE_CONTINUE;
    win = static_cast<Window *>(g_object_get_data(G_OBJECT(app), "editor"));
    if (!win || win->closed || win->quitting) return G_SOURCE_CONTINUE;
    observe();
    if (win->closed || win->quitting || now_us() < next_at) return G_SOURCE_CONTINUE;
    if (dialogs) {
        if (chance(3)) other_program();
        return G_SOURCE_CONTINUE;
    }
    const bool quiet = idle();
    if (!quiet) idle_since = 0;
    else if (!idle_since) idle_since = now_us();
    const bool rested = idle_since && now_us() - idle_since > 25000;
    if (phase != Phase::Act && phase != Phase::Last && !rested && rest_since && now_us() - rest_since > 8000000)
        broken("stuck", "STC does not come to rest: " + busy());
    switch (phase) {
    case Phase::Start:
        if (!rest_since) rest_since = now_us();
        if (!rested) break;
        judge_start();
        settled_once = true;
        phase = Phase::Act;
        acts_left = 10 + roll(15);
        stretches = 1 + roll(3);
        break;
    case Phase::Act:
        if (acts_left-- <= 0) {
            fail_saves = 0;
            phase = Phase::Rest;
            rest_since = now_us();
            idle_since = 0;
            break;
        }
        act();
        if (!win->closed) observe();
        if (const int gap = roll(10); gap >= 4) next_at = now_us() + roll(gap < 7 ? 8000 : most_delay * 2500);
        break;
    case Phase::Rest:
        if (!rested) break;
        win->check_disk();
        phase = Phase::Look;
        idle_since = 0;
        break;
    case Phase::Look:
        if (!rested) break;
        judge_rest();
        if (--stretches > 0) {
            acts_left = 8 + roll(15);
            phase = Phase::Act;
        } else if (chance(30)) {
            say("STC crashes");
            win->flush_journal();
            win->journal->drain();
            if (win->keeper) win->keeper->drain();
            judge_history();
            write_model(true);
            std::fflush(stdout);
            std::_Exit(7);
        } else {
            finishing = true;
            phase = Phase::Last;
            rest_since = now_us();
            quit = Quit::Wanted;
            say("> quit, the last time");
            win->run_command("quit");
        }
        break;
    case Phase::Last:
        if (now_us() - rest_since > 10000000) broken("stuck", "STC does not quit: " + busy());
        if (rested && quit != Quit::Wanted) {  // Something was in the way, and it was said.
            quit = Quit::Wanted;
            idle_since = 0;
            say("> quit, again");
            win->run_command("quit");
        } else if (rested && now_us() - idle_since > 2000000) {
            broken("quit-lost", "STC should have quit");
        }
        break;
    default:
        break;
    }
    return G_SOURCE_CONTINUE;
}

// ── Dialogs ─────────────────────────────────────────────────────────────

fs::path chosen_path;

struct Answer {
    GtkDialog *dialog;
    int with;
};

int pick(std::initializer_list<int> all) { return all.begin()[roll(static_cast<int>(all.size()))]; }

int file_dialog() {
    Buffer *b = front();
    Chosen c;
    c.front = b ? b->serial : 0;
    // STC asks once for a tab, even if you pressed it twice. Which one it is for is not known.
    std::vector<Shadow *> choosing;
    for (auto &[serial, s] : shadows)
        if (s.choosing) choosing.push_back(&s);
    if (b && shadows[b->serial].choosing) shadows[b->serial].choosing = false;
    else if (!choosing.empty()) choosing.front()->choosing = false;
    const int kind = finishing ? 0 : roll(10);
    if (kind >= 8) {
        say("  Save As: Cancel");
        for (auto &[serial, s] : shadows) excuse(s);
        cancelled();
        return GTK_RESPONSE_CANCEL;
    }
    if (kind < 3 || !b || b->path.empty()) chosen_path = work / ("n" + std::to_string(++tokens) + (chance(50) ? ".py" : ".txt"));
    else chosen_path = kind < 4 ? b->path : some_file();
    c.path = plain(chosen_path);
    for (const auto &[serial, s] : shadows) c.then[serial] = {s.text, s.path};
    say("  Save As: " + chosen_path.filename().string());
    chosen = std::move(c);
    return GTK_RESPONSE_ACCEPT;
}

// The tabs that a dialog names.
std::vector<uint64_t> named_in(const string &heading) {
    const auto open = heading.find("“"), close = heading.find("”");
    const string name = open != heading.npos && close != heading.npos ? heading.substr(open + 3, close - open - 3) : "";
    std::vector<uint64_t> out;
    for (auto &[serial, s] : shadows)
        if (!s.aside && s.name == name) out.push_back(serial);
    return out;
}

int answer_to(const string &heading, const std::vector<uint64_t> &named, const std::vector<uint64_t> &unsaved) {
    std::vector<Shadow *> about;
    for (const uint64_t serial : named)
        if (shadows.contains(serial)) about.push_back(&shadows[serial]);
    int with = 0;
    if (has(heading, "before closing?")) {
        with = finishing ? pick({1, 2}) : pick({0, 1, 2, 2});
        const bool all = has(heading, " file");
        if (all) {
            about.clear();
            for (const uint64_t serial : unsaved) about.push_back(&shadows[serial]);
        }
        say("  answer: " + string(with == 0 ? "Cancel" : with == 1 ? "Don't Save" : "Save"));
        for (Shadow *s : about) {
            if (with == 1) {
                s->dropped = s->text;
                for (Ask &a : s->asks) a.excused = a.excused || !a.done;
            }
            if (with == 2) ask_save(*s, all ? "quit" : "close");
            if (with == 2 && !all) s->closing = true;
        }
        if (with == 0) cancelled();
    } else if (has(heading, "Discard unsaved changes")) {
        with = finishing ? 1 : pick({0, 1, 1});
        say("  answer: " + string(with ? "Discard" : "Cancel"));
        for (Shadow *s : about) {
            s->reverting = false;
            if (!with) continue;
            s->discarded = s->text;
            for (Ask &a : s->asks) a.off = a.off || !a.done;
        }
        if (!with) cancelled();
    } else if (has(heading, "changed on disk") || has(heading, "already exists") || has(heading, "hard links")) {
        with = finishing ? 2 : pick({0, 2, 2});
        say("  answer: " + string(with ? "Overwrite" : "Cancel"));
        for (Shadow *s : about)
            for (Ask &a : s->asks) a.agreed = a.agreed || with;
        if (!with) {
            for (Shadow *s : about) excuse(*s);
            if (about.empty())
                for (auto &[serial, s] : shadows) excuse(s);
            cancelled();
        }
    } else if (has(heading, "cannot be read any more") || has(heading, "could not be recovered")) {
        const bool partial = has(heading, "recovered");
        with = finishing ? 2 : pick({0, 1, 2, 2});
        const bool yes = with == 2, again = with == 1 && !partial;
        say("  answer: " + string(!with ? "Cancel" : yes ? partial ? "Save This Text" : "Overwrite" : partial ? "Compare" : "Try Again"));
        for (Shadow *s : about)
            for (Ask &a : s->asks) a.agreed = a.agreed || yes;
        for (Shadow *s : about) s->partial = s->partial && !(yes && partial), s->harmed = s->harmed && !(yes && partial);
        if (!yes && !again) {
            for (Shadow *s : about) excuse(*s);
            cancelled();
        }
    } else if (heading == "Replace in Files") {
        with = pick({0, 1, 1});
        say("  answer: " + string(with ? "Replace" : "Cancel"));
        if (with) replaced_until = now_us() + 100000;
    } else if (has(heading, "moved to")) {
        with = pick({0, 1});
        say("  answer: " + string(with ? "Move Changes" : "Open on Its Own"));
    } else {
        with = has(heading, "cannot be kept") && finishing;
        say("  answer: OK");
        chosen.reset();
        for (Shadow *s : about) excuse(*s);
        if (about.empty() || has(heading, "in another tab"))
            for (auto &[serial, s] : shadows) excuse(s);
        cancelled();
    }
    return with;
}
}  // namespace

// What a dialog asks. The preview of Replace in Files has only a title.
static string heading_of(GtkDialog *dialog) {
    if (GTK_IS_FILE_CHOOSER(dialog)) return "the file dialog";
    char *text = nullptr;
    if (GTK_IS_MESSAGE_DIALOG(dialog)) g_object_get(dialog, "text", &text, nullptr);
    else text = g_strdup(gtk_window_get_title(GTK_WINDOW(dialog)));
    const string heading = text ? text : "";
    g_free(text);
    return heading;
}

extern "C" gint gtk_dialog_run(GtkDialog *dialog) {
    static auto *const real = next<gint(GtkDialog *)>("gtk_dialog_run");
    if (!active || !win) return real(dialog);
    observe();
    if (dialogs) broken("two-dialogs", "another one was open when this came: " + heading_of(dialog));
    if (GTK_IS_FILE_CHOOSER(dialog)) {
        say("  file dialog");
        std::map<uint64_t, string> open_for;
        for (const auto &[serial, s] : shadows)
            if (s.choosing || (front() && front()->serial == serial)) open_for[serial] = s.text;
        ++dialogs;
        GMainLoop *loop = g_main_loop_new(nullptr, false);
        g_timeout_add(static_cast<guint>(roll(most_delay)), [](gpointer l) -> gboolean {
            g_main_loop_quit(static_cast<GMainLoop *>(l));
            return G_SOURCE_REMOVE;
        }, loop);
        g_main_loop_run(loop);
        g_main_loop_unref(loop);
        observe();
        --dialogs;
        const int answer = file_dialog();
        if (answer == GTK_RESPONSE_ACCEPT)
            for (const auto &[serial, text] : open_for)
                if (!shadows.contains(serial)) strays.emplace_back(plain(chosen_path), text);
        return answer;
    }
    const string heading = heading_of(dialog);
    say("  dialog: " + heading);
    std::vector<uint64_t> unsaved;
    for (const auto &b : win->buffers)
        if (b->unsaved() && shadows.contains(b->serial)) unsaved.push_back(b->serial);
    const auto named = named_in(heading);
    ++dialogs;
    g_timeout_add(static_cast<guint>(5 + roll(most_delay)), [](gpointer d) -> gboolean {
        gtk_dialog_response(static_cast<GtkDialog *>(d), GTK_RESPONSE_OK);
        return G_SOURCE_REMOVE;
    }, dialog);
    real(dialog);
    observe();
    --dialogs;
    std::erase_if(unsaved, [](uint64_t serial) { return !shadows.contains(serial); });
    return answer_to(heading, named, unsaved);
}

extern "C" gchar *gtk_file_chooser_get_filename(GtkFileChooser *chooser) {
    static auto *const real = next<gchar *(GtkFileChooser *)>("gtk_file_chooser_get_filename");
    return active ? g_strdup(chosen_path.c_str()) : real(chooser);
}

static void prepare() {
    const char *folder = std::getenv("STC_SEQUENCE_WORK");
    if (!folder) return;
    began = now_us();
    work = fs::canonical(folder);
    model_file = std::getenv("STC_SEQUENCE_MODEL");
    seed = std::strtoull(std::getenv("STC_SEQUENCE_SEED"), nullptr, 10);
    round_no = std::atoi(std::getenv("STC_SEQUENCE_START"));
    if (const char *known_kinds = std::getenv("STC_SEQUENCE_KNOWN")) {
        std::string_view rest = known_kinds;
        while (!rest.empty()) {
            const auto comma = rest.find(',');
            skipped.insert(string(rest.substr(0, comma)));
            rest = comma == rest.npos ? std::string_view() : rest.substr(comma + 1);
        }
    }
    dice.seed(seed * 1000 + static_cast<uint64_t>(round_no));
    static const int delays[] = {4, 15, 40, 40, 90};
    most_delay = delays[roll(5)];
    worker();  // The first thread is this one.
    read_model();
    active = true;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(std::getenv("HOME")) / "builds", ec), end; !ec && it != end; it.increment(ec)) seen_builds.insert(it->path());
    if (known.empty())
        for (const auto &path : files()) known[plain(path)].push_back(slurp(path));
    else
        while (chance(35)) other_program();
    if (!expected.empty() && chance(70)) harm_a_log();
    std::atexit(at_exit);
    static const pthread_t first = pthread_self();
    std::thread([] {
        for (;;) {
            g_usleep(200000);
            if (!active || !beat || now_us() - beat < 5000000) continue;
            say("STC does not answer");
            pthread_kill(first, SIGABRT);  // Its crash report tells where.
            g_usleep(1000000);
            broken("frozen", "nothing for 5 s");
        }
    }).detach();
    g_timeout_add(2, tick, nullptr);
}

// Before main(), which is STC's, and after the values above have been made.
static const bool prepared = (prepare(), true);
