// Unit checks for the recovery journal, indentation detection, atomic saves,
// ignore rules, fuzzy ranking, the project index and text search.
// Build with ./build.sh and run build/stc-unit. Uses a private temporary folder.

#include "app/keymap.hpp"
#include "app/settings.hpp"
#include "editor/highlight.hpp"
#include "editor/count.hpp"
#include "theme.hpp"
#include "io/disk.hpp"
#include "io/encoding.hpp"
#include "io/journal.hpp"
#include "io/packed.hpp"
#include "project/fuzzy.hpp"
#include "project/git.hpp"
#include "project/ignore.hpp"
#include "project/icons.hpp"
#include "project/index.hpp"
#include "project/linediff.hpp"
#include "project/projectfile.hpp"
#include "project/scan.hpp"
#include "project/pattern.hpp"
#include "project/search.hpp"
#include "io/history.hpp"
#include "project/hunks.hpp"
#include "tools/blocks.hpp"
#include "tools/cite.hpp"
#include "tools/ghost.hpp"
#include "tools/csv.hpp"
#include "tools/lint.hpp"
#include "tools/json.hpp"
#include "tools/lsp.hpp"
#include "tools/pydef.hpp"
#include "tools/hardwrap.hpp"
#include "tools/prose.hpp"
#include "tools/pycell.hpp"
#include "tools/remember.hpp"
#include "tools/repl_text.hpp"
#include "tools/spawn.hpp"
#include "tools/spell.hpp"
#include "tools/symbols.hpp"
#include "tools/tex.hpp"
#include "tools/texpreview.hpp"

#include <ILexer.h>
#include <ILoader.h>
#include <LexerModule.h>
#include <Scintilla.h>
#include <SciLexer.h>
#include <glib.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <map>
#include <new>
#include <random>
#include <fstream>
#include <sstream>
#include <thread>

extern const Lexilla::LexerModule lmPython, lmLatex, lmProps, lmJSON, lmCss, lmCPP, lmHTML;

// For the tests without memory: how many more allocations succeed, or -1 for all.
static std::atomic<long> allocations_left{-1};
static thread_local bool may_fail = true;  // In this thread.

#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
void *operator new(size_t size) {
    if (may_fail && allocations_left >= 0 && allocations_left.fetch_sub(1) <= 0) {
        allocations_left = 0;
        throw std::bad_alloc();
    }
    if (void *p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void *operator new(size_t size, const std::nothrow_t &) noexcept { return std::malloc(size ? size : 1); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }

using namespace stc;

namespace {
int failures = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                               \
        }                                                                             \
    } while (0)

std::string read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void write(const fs::path &p, const std::string &data) {
    std::ofstream(p, std::ios::binary) << data;
}

const std::string header = "STCLOG1\n";

void test_replay() {
    std::string log = header, text;
    record_insert(log, 5, " world", 6);
    const size_t first = log.size();
    record_delete(log, 0, 1);
    size_t valid = 0;
    replay("hello", log, text, valid);
    CHECK(text == "ello world");
    CHECK(valid == log.size());

    // A record cut short by a crash is dropped with everything after it.
    replay("hello", std::string_view(log).substr(0, log.size() - 3), text, valid);
    CHECK(text == "hello world");
    CHECK(valid == first);

    // A damaged record fails its checksum.
    std::string damaged = log;
    damaged[first + 5] ^= 1;
    replay("hello", damaged, text, valid);
    CHECK(text == "hello world");
    CHECK(valid == first);

    // Records that point outside the text stop the replay.
    std::string outside = header;
    record_delete(outside, 3, 10);
    replay("hello", outside, text, valid);
    CHECK(text == "hello");
    CHECK(valid == header.size());

    // A missing header ignores the log entirely.
    replay("hello", log.substr(header.size()), text, valid);
    CHECK(text == "hello" && valid == 0);

    // Many edits at scattered positions, as the gap buffer moves around.
    std::string expected = "0123456789", edits = header;
    for (int i = 0; i < 2000; ++i) {
        const size_t pos = (i * 7919) % (expected.size() + 1);
        if (i % 3 == 2 && pos < expected.size()) {
            const size_t n = std::min<size_t>(3, expected.size() - pos);
            expected.erase(pos, n);
            record_delete(edits, pos, n);
        } else {
            const std::string piece = "é" + std::to_string(i);
            expected.insert(pos, piece);
            record_insert(edits, pos, piece.data(), piece.size());
        }
    }
    replay("0123456789", edits, text, valid);
    CHECK(text == expected);
    CHECK(valid == edits.size());
}

void test_indentation() {
    auto spaces = detect_indentation("def f():\n    if x:\n        return 1\n    return 2\n");
    CHECK(spaces.tabs == 0 && spaces.width == 4);
    auto two = detect_indentation("a:\n  b:\n    c\n  d\n");
    CHECK(two.tabs == 0 && two.width == 2);
    auto tabs = detect_indentation("a\n\tb\n\t\tc\n\td\n");
    CHECK(tabs.tabs == 1);
    auto none = detect_indentation("x = 1\ny = 2\n");
    CHECK(none.tabs == -1);
}

void test_stamp(const fs::path &dir) {
    const fs::path file = dir / "stamp.txt";
    write(file, "abc");
    const Stamp s = Stamp::of(file);
    CHECK(s.exists && s.size == 3);
    CHECK(Stamp::decode(s.encode()).same(s));
    // A version is known by its bytes too, also after a restart, but not one whose bytes were not read.
    Stamp read = s;
    read.content = content_hash("abc");
    CHECK(!holds(file, s) && holds(file, read) && holds(file, Stamp::decode(read.encode())));
    CHECK(Stamp::decode("1:2:3:-4").exists && Stamp::decode("1:2:3:-4").mtime_ns == -4 && !Stamp::decode("1:2:3:-4").content);
    read.content = content_hash("abd");
    CHECK(!holds(file, read) && !holds(dir / "missing", read));
    const std::string words(40, 'w');
    for (size_t i = 0; i < words.size(); ++i) {
        std::string other = words;
        other[i] = 'v';
        CHECK(content_hash(other) != content_hash(words) && content_hash(std::string_view(words).substr(0, i)) != content_hash(words));
    }
    CHECK(!Stamp::of(dir / "missing").exists);
    // Another text of the same size with the time put back is another version, and another mode is not.
    Stamp was = Stamp::of(file);
    was.content = content_hash("abc");
    CHECK(Stamp::decode(was.encode()).exactly(was) && unchanged(file, Stamp::of(file), was));
    struct stat st{};
    CHECK(!::stat(file.c_str(), &st));
    const struct timespec times[2] = {st.st_atim, st.st_mtim};
    g_usleep(20000);
    ::chmod(file.c_str(), 0600);
    CHECK(Stamp::of(file).same(was) && !Stamp::of(file).exactly(was) && unchanged(file, Stamp::of(file), was));
    std::ofstream(file, std::ios::in | std::ios::out) << "abd";
    CHECK(!::utimensat(AT_FDCWD, file.c_str(), times, 0));
    CHECK(Stamp::of(file).same(was) && !unchanged(file, Stamp::of(file), was));
    ::chmod(file.c_str(), 0200);  // Not to be read any more, so nobody can tell.
    if (::access(file.c_str(), R_OK)) CHECK(!unchanged(file, Stamp::of(file), was) && unverified(file, Stamp::of(file), was) && !holds(file, was));
    ::chmod(file.c_str(), 0600);
    was.content = 0;  // From an STC that did not read the bytes.
    CHECK(unchanged(file, Stamp::of(file), was));
}

SaveJob save(const fs::path &target, const std::string &bytes, Stamp expected, bool overwrite = false,
             bool links = false) {
    SaveJob job;
    job.target = target;
    job.bytes = bytes;
    job.expected = expected;
    job.overwrite = overwrite;
    job.break_links = links;
    job.run();
    return job;
}

int temporaries(const fs::path &dir) {
    int n = 0;
    for (auto &e : fs::directory_iterator(dir))
        if (e.path().filename().string().find(".stc-") != std::string::npos) ++n;
    return n;
}

// A file system's longest names leave no room for a temporary one after them.
void test_long_names(const fs::path &dir) {
    const fs::path folder = dir / "long-names";
    fs::create_directory(folder);
    std::vector<std::string> names;
    for (size_t size : {200, 236, 237, 238, 239, 255}) names.push_back(std::string(size, 'n'));
    for (size_t odd : {0, 1}) {  // Cut between letters, not in one.
        names.push_back(std::string(odd, 'x'));
        while (names.back().size() + 2 <= 255) names.back() += "\xc3\xb1";
    }
    names.push_back("n" + std::string(254, 'm'));  // Starts as another.
    for (const std::string &name : names) {
        CHECK(save(folder / name, "one", {}).status == SaveJob::Ok);
        CHECK(save(folder / name, "two", Stamp::of(folder / name)).status == SaveJob::Ok);
        CHECK(read(folder / name) == "two");
    }
    CHECK(temporaries(folder) == 0);
    CHECK(memory_for(1 << 20) && !memory_for(uint64_t(1) << 50));
}

void test_save(const fs::path &dir) {
    init_umask();
    const fs::path file = dir / "a.py";

    // A new file follows the umask.
    CHECK(save(file, "one\n", {}).status == SaveJob::Ok);
    CHECK(read(file) == "one\n");

    // An unchanged file keeps its mode.
    ::chmod(file.c_str(), 0751);
    Stamp stamp = Stamp::of(file);
    auto ok = save(file, "two\n", stamp);
    CHECK(ok.status == SaveJob::Ok);
    CHECK(read(file) == "two\n");
    struct stat st;
    CHECK(::stat(file.c_str(), &st) == 0 && (st.st_mode & 07777) == 0751);
    CHECK(Stamp::of(file).same(ok.result));

    // Another program changed the file: nothing is written.
    write(file, "elsewhere\n");
    CHECK(save(file, "three\n", ok.result).status == SaveJob::Conflict);
    CHECK(read(file) == "elsewhere\n");
    CHECK(save(file, "three\n", ok.result, true).status == SaveJob::Ok);
    CHECK(read(file) == "three\n");

    // Also with the same size and time.
    stamp = Stamp::of(file);
    stamp.content = content_hash("three\n");
    CHECK(::stat(file.c_str(), &st) == 0);
    const struct timespec times[2] = {st.st_atim, st.st_mtim};
    g_usleep(20000);
    std::ofstream(file, std::ios::in | std::ios::out) << "THREE\n";
    CHECK(!::utimensat(AT_FDCWD, file.c_str(), times, 0) && Stamp::of(file).same(stamp));
    CHECK(save(file, "four\n", stamp).status == SaveJob::Conflict && read(file) == "THREE\n");
    CHECK(save(file, "three\n", stamp, true).status == SaveJob::Ok);
    // A new mode is no other text.
    stamp = Stamp::of(file);
    stamp.content = content_hash("three\n");
    g_usleep(20000);
    ::chmod(file.c_str(), 0750);
    CHECK(!Stamp::of(file).exactly(stamp) && save(file, "three\n", stamp).status == SaveJob::Ok);
    ::chmod(file.c_str(), 0751);

    // A file that another program makes while a new one is saved stays.
    int first = 0;
    for (int round = 0; round < 40 && first < 3; ++round) {
        const fs::path place = dir / ("race" + std::to_string(round) + ".py");
        bool theirs = false;
        std::atomic<bool> done{false};
        std::thread other([&] {
            const std::string prefix = "." + place.filename().string() + ".stc-";
            auto seen = [&] {
                std::error_code ec;
                for (const auto &e : fs::directory_iterator(dir, ec))
                    if (e.path().filename().string().starts_with(prefix)) return true;
                return false;
            };
            while (!done && !seen()) g_usleep(100);
            const int fd = ::open(place.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
            theirs = fd >= 0 && ::write(fd, "theirs", 6) == 6;
            if (fd >= 0) ::close(fd);
        });
        const auto job = save(place, std::string(8 << 20, 'x'), {});
        done = true;
        other.join();
        CHECK(job.status == (theirs ? SaveJob::Exists : SaveJob::Ok));
        CHECK(read(place).size() == (theirs ? 6u : 8u << 20));
        first += theirs;
        fs::remove(place);
    }
    CHECK(first > 0);
    for (const auto &e : fs::directory_iterator(dir)) CHECK(e.path().filename().string().find(".stc-") == std::string::npos);

    // Save As over an existing name asks first.
    const fs::path other = dir / "b.py";
    write(other, "keep\n");
    CHECK(save(other, "new\n", {}).status == SaveJob::Exists);
    CHECK(read(other) == "keep\n");

    // Hard links: ask, then replace only this name.
    const fs::path link = dir / "b-link.py";
    fs::create_hard_link(other, link);
    stamp = Stamp::of(other);
    CHECK(save(other, "new\n", stamp).status == SaveJob::HardLinked);
    CHECK(save(other, "new\n", stamp, false, true).status == SaveJob::Ok);
    CHECK(read(other) == "new\n" && read(link) == "keep\n");

    // Symbolic links are kept and their target is replaced.
    const fs::path sym = dir / "sym.py";
    fs::create_symlink("a.py", sym);
    stamp = Stamp::of(sym);
    CHECK(save(sym, "via link\n", stamp).status == SaveJob::Ok);
    CHECK(fs::is_symlink(sym) && read(file) == "via link\n");

    // A temporary file left by a killed save is removed by the next save,
    // unless it is recent or a live save still holds its lock.
    // Files that only look similar are somebody else's.
    const fs::path dead = dir / ".a.py.stc-0123456789ab", fresh = dir / ".a.py.stc-fe5400000000",
                   busy = dir / ".a.py.stc-b05100000000";
    const fs::path others[] = {dir / ".a.py.stc-backup", dir / ".a.py.stc-0123456789a", dir / ".a.py.stc-0123456789abc", dir / ".a.py.stc-0123456789AB"};
    for (auto &p : {dead, fresh, busy}) write(p, "partial");
    struct timespec old[2] = {{1, 0}, {1, 0}};
    ::utimensat(AT_FDCWD, dead.c_str(), old, 0);
    ::utimensat(AT_FDCWD, busy.c_str(), old, 0);
    for (auto &p : others) {
        write(p, "mine");
        ::utimensat(AT_FDCWD, p.c_str(), old, 0);
    }
    const int held = ::open(busy.c_str(), O_RDONLY);
    CHECK(::flock(held, LOCK_EX) == 0);
    stamp = Stamp::of(file);
    CHECK(save(file, "clean\n", stamp).status == SaveJob::Ok);
    CHECK(!fs::exists(dead) && fs::exists(fresh) && fs::exists(busy));
    for (auto &p : others) CHECK(read(p) == "mine" && fs::remove(p));
    ::close(held);
    fs::remove(fresh);
    fs::remove(busy);
    CHECK(temporaries(dir) == 0);

    // A read-only folder fails before touching the original.
    if (::geteuid() != 0) {
        const fs::path locked = dir / "locked";
        fs::create_directory(locked);
        write(locked / "c.py", "original\n");
        stamp = Stamp::of(locked / "c.py");
        ::chmod(locked.c_str(), 0555);
        auto failed = save(locked / "c.py", "changed\n", stamp);
        CHECK(failed.status == SaveJob::Failed && !failed.error.empty());
        CHECK(read(locked / "c.py") == "original\n");
        ::chmod(locked.c_str(), 0755);
    }
}

struct FakeLoader : Scintilla::ILoader {
    std::string text;
    int SCI_METHOD Release() override { return 0; }
    int SCI_METHOD AddData(const char *data, Sci_Position length) override {
        text.append(data, length);
        return SC_STATUS_OK;
    }
    void *SCI_METHOD ConvertToDocument() override { return nullptr; }
};

void wait_main(bool &flag) {
    for (int i = 0; i < 2000 && !flag; ++i) {
        g_main_context_iteration(nullptr, false);
        g_usleep(1000);
    }
}

void test_journal(const fs::path &dir) {
    const fs::path root = dir / "recovery";
    JournalMeta meta;
    meta.id = Journal::new_id();
    meta.path = dir / "notes.tex";
    meta.gen = 1;
    meta.partial = "the file with them is damaged and kept as /a b/ü.log";
    {
        Journal crashed(root);
        CHECK(crashed.ok());
        crashed.checkpoint(meta, "base text");
        std::string records;
        record_insert(records, 9, " plus edits", 11);
        crashed.append(meta.id, 1, records);
        std::string torn;
        record_insert(torn, 0, "lost", 4);
        torn.resize(torn.size() - 2);
        crashed.append(meta.id, 1, torn);
        crashed.drain();
        // Destroyed without mark_closed(), as after a crash.
    }
    Journal next(root);
    auto orphans = next.adopt();
    CHECK(orphans.size() == 1);
    if (orphans.size() != 1) return;
    CHECK(orphans[0].crashed && orphans[0].meta.path == meta.path && orphans[0].meta.partial == meta.partial);
    FakeLoader loader;
    bool done = false;
    std::string error = "pending";
    std::string lost = "pending";
    next.recover(orphans[0].meta, &loader, [&](const Journal::Recovery &r) {
        error = r.error;
        lost = r.lost;
        done = true;
    });
    wait_main(done);
    CHECK(done && error.empty() && lost.empty());  // A write cut short is nothing to tell.
    CHECK(loader.text == "base text plus edits");

    // A cleanly closed instance leaves nothing behind for the next one.
    next.remove(meta.id);
    next.mark_closed();
    next.drain();
    Journal last(root);
    CHECK(last.adopt().empty());
}

// A rollback to an older STC must not delete or damage a newer journal.
// What cannot be written is reported, and what cannot be moved stays.
void test_journal_failures(const fs::path &dir) {
    const fs::path root = dir / "recovery-failures";
    JournalMeta meta;
    meta.id = "abc";
    meta.path = dir / "notes.tex";
    meta.gen = 1;
    std::string records;
    record_insert(records, 0, "new ", 4);
    auto leave = [&] {
        Journal crashed(root);
        crashed.checkpoint(meta, "text");
        crashed.append(meta.id, 1, records);
        crashed.drain();
        CHECK(crashed.take_failures().empty());
        return crashed.dir();
    };
    for (const char *part : {".1.base", ".1.log", ".meta"}) {
        const fs::path folder = leave();
        {
            Journal next(root);
            CHECK(next.ok() && next.problem().empty());
            const fs::path wall = next.dir() / (meta.id + part);  // A folder there refuses the file.
            fs::create_directories(wall / "x");
            CHECK(next.adopt().empty());
            CHECK(next.stuck_buffers == 1 && next.kept_buffers == 0 && next.stuck_folder == folder && !next.stuck_reason.empty());
            for (const char *each : {".1.base", ".1.log", ".meta"}) CHECK(fs::is_regular_file(folder / (meta.id + each)));
            fs::remove_all(wall);
        }
        // It is offered whole as soon as it can be moved.
        Journal later(root);
        const auto found = later.adopt();
        CHECK(found.size() == 1 && later.stuck_buffers == 0 && !fs::exists(folder));
        if (found.empty()) return;
        FakeLoader loader;
        std::string error = "-";
        bool follows = false, done = false;
        later.recover(found[0].meta, &loader, [&](const Journal::Recovery &r) { error = r.error, follows = r.follows, done = true; });
        wait_main(done);
        CHECK(error.empty() && follows && loader.text == "new text");
        // Edits without a log are lost, which has to be said, until all is written again.
        later.append(meta.id, 7, records);
        later.append("nobody", 1, records);
        later.drain();
        CHECK(later.take_failures().size() == 2);
        later.append(meta.id, 7, records);
        meta.gen = 8;
        later.checkpoint(meta, "whole");
        later.append(meta.id, 8, records);
        later.drain();
        CHECK(later.take_failures().empty());
        later.remove(meta.id);
        later.mark_closed();
        later.drain();
        meta.gen = 1;
    }
    struct Full : FakeLoader {
        int SCI_METHOD AddData(const char *, Sci_Position) override { throw std::bad_alloc(); }
    } full;
    leave();
    Journal last(root);
    const auto found = last.adopt();
    CHECK(found.size() == 1);
    if (found.empty()) return;
    if (::geteuid() != 0) {
        const fs::path log = last.dir() / (meta.id + ".1.log");
        ::chmod(log.c_str(), 0400);
        FakeLoader loader;
        std::string error = "-";
        bool follows = true, done = false;
        last.recover(found[0].meta, &loader, [&](const Journal::Recovery &r) { error = r.error, follows = r.follows, done = true; });
        wait_main(done);
        CHECK(error.empty() && !follows && loader.text == "new text");
        ::chmod(log.c_str(), 0600);
    }
    std::string error;
    bool done = false;
    last.recover(found[0].meta, &full, [&](const Journal::Recovery &r) { error = r.error, done = true; });
    wait_main(done);
    CHECK(error.find("not enough memory") != std::string::npos && fs::exists(last.dir() / (meta.id + ".1.base")));
    const fs::path file = dir / "memory.txt";
    write(file, "text\n");
    LoadJob job;
    job.file = file;
    job.loader = &full;
    job.run();
    CHECK(job.error.find("not enough memory") != std::string::npos);

    if (::geteuid() != 0) {
        const fs::path locked = dir / "recovery-locked";
        fs::create_directory(locked);
        ::chmod(locked.c_str(), 0500);
        Journal none(locked);
        CHECK(!none.ok() && !none.problem().empty());
        ::chmod(locked.c_str(), 0700);
    }
}

// Unsaved text is whole for the next start wherever a takeover was stopped,
// and a log that cannot be read, or not to its end, is not taken for a short one.
void test_journal_takeover(const fs::path &dir) {
    const fs::path root = dir / "recovery-takeover";
    JournalMeta meta;
    meta.id = "abc";
    meta.path = dir / "notes.tex";
    meta.gen = 1;
    auto record = [](const char *text) {
        std::string out;
        record_insert(out, 0, text, std::strlen(text));
        return out;
    };
    auto leave = [&](const char *text) {
        Journal crashed(root);
        crashed.checkpoint(meta, text);
        crashed.append(meta.id, meta.gen, record("one "));
        crashed.append(meta.id, meta.gen, record("two "));
        crashed.drain();
        return crashed.dir();
    };
    struct Got {
        size_t offered = 0;
        std::string text, error, lost;
        bool follows = false;
    };
    auto take = [&](Journal &j) {
        Got got;
        const auto found = j.adopt();
        got.offered = found.size();
        if (found.empty()) return got;
        FakeLoader loader;
        bool done = false;
        j.recover(found[0].meta, &loader, [&](const Journal::Recovery &r) {
            got.error = r.error, got.lost = r.lost, got.follows = r.follows, done = true;
        });
        wait_main(done);
        got.text = loader.text;
        return got;
    };
    auto clear = [&] { fs::remove_all(root); };
    const std::vector<std::string> parts{"abc.1.base", "abc.1.log", "abc.meta"};
    // Stopped after each file got its second name, in a folder read before and after the old one.
    for (const char *other : {"0-stopped", "zzz-stopped"})
        for (size_t made = 0; made <= parts.size(); ++made) {
            const fs::path from = leave("text"), to = root / other;
            fs::create_directory(to);
            for (size_t i = 0; i < made; ++i) fs::create_hard_link(from / parts[i], to / parts[i]);
            {
                Journal next(root);
                const Got got = take(next);
                CHECK(got.offered == 1 && got.text == "two one text" && got.error.empty() && got.lost.empty() && got.follows);
                CHECK(!fs::exists(from) && !fs::exists(to) && !next.stuck_buffers);
            }
            clear();
        }
    // The old names that were left do not come back in place of newer text.
    const fs::path older = leave("old");
    meta.gen = 2;
    const fs::path newer = leave("new");
    meta.gen = 1;
    CHECK(older != newer);
    {
        Journal next(root);
        const Got got = take(next);
        CHECK(got.offered == 1 && got.text == "two one new");
    }
    clear();

    if (::geteuid() != 0) {
        // The old description cannot be removed: all stays, and nothing is offered twice.
        const fs::path fixed = leave("text");
        ::chmod(fixed.c_str(), 0500);
        {
            Journal next(root);
            CHECK(next.adopt().empty() && next.stuck_buffers == 1);
            for (const auto &part : parts) CHECK(fs::exists(fixed / part) && !fs::exists(next.dir() / part));
        }
        // It cannot be listed, which does not mean that it is empty.
        ::chmod(fixed.c_str(), 0300);
        {
            Journal next(root);
            CHECK(next.adopt().empty() && next.stuck_buffers == 1 && next.stuck_folder == fixed);
        }
        ::chmod(fixed.c_str(), 0700);

        // The lock of a running STC cannot be opened for writing, or not at all.
        {
            Journal live(root);
            CHECK(take(live).text == "two one text");
            for (const mode_t mode : {0400, 0000}) {
                ::chmod((live.dir() / "lock").c_str(), mode);
                Journal second(root);
                CHECK(second.adopt().empty() && fs::exists(live.dir() / "abc.meta"));
                CHECK(second.stuck_buffers == (mode ? 0u : 1u));
            }
            ::chmod((live.dir() / "lock").c_str(), 0600);
        }
        // The log can be written but not read.
        std::string whole;
        {
            Journal next(root);
            CHECK(next.adopt().size() == 1);
            const fs::path log = next.dir() / "abc.1.log";
            whole = read(log);
            ::chmod(log.c_str(), 0200);
        }
        {
            Journal next(root);
            const Got got = take(next);
            CHECK(got.offered == 1 && got.text.empty() && got.error.find("last edits cannot be read") != std::string::npos);
            ::chmod((next.dir() / "abc.1.log").c_str(), 0600);
            CHECK(read(next.dir() / "abc.1.log") == whole);
        }
        Journal next(root);
        CHECK(take(next).text == "two one text");
    }
    clear();

    // One wrong letter in the first of two edits.
    {
        const fs::path log = leave("text") / "abc.1.log";
        std::string data = read(log);
        data[header.size() + 18] ^= 1;
        write(log, data);
        Journal next(root);
        const Got got = take(next);
        CHECK(got.text == "text" && got.error.empty() && got.follows && got.lost.find("damaged and kept as") != std::string::npos);
        CHECK(read(dir / "damaged/abc.1.log") == data);
    }
    clear();
    {
        fs::remove(leave("text") / "abc.1.log");
        Journal next(root);
        const Got got = take(next);
        CHECK(got.text == "text" && got.error.empty() && got.lost.find("gone") != std::string::npos);
    }
    clear();

    const std::string sound = header + record("one ") + record("two ");
    std::string text;
    size_t valid = 0;
    auto damaged = [&](const std::string &log) {
        replay("", log, text, valid);
        return log_damaged(log, valid);
    };
    CHECK(!damaged(sound) && valid == sound.size() && !damaged(header) && !damaged(""));
    for (size_t cut = header.size(); cut < sound.size(); ++cut) CHECK(!damaged(sound.substr(0, cut)));  // Cut short anywhere.
    CHECK(!damaged(sound + std::string(500, '\0')));  // Room that was never written.
    for (size_t at = header.size(); at < header.size() + record("one ").size(); ++at) {
        std::string wrong = sound;
        wrong[at] ^= 0x40;
        CHECK(damaged(wrong) && text.empty());
    }
}

void test_journal_versions(const fs::path &dir) {
    const fs::path root = dir / "recovery-versions";
    JournalMeta readable, newer;
    readable.id = Journal::new_id();
    readable.path = dir / "a.py";
    readable.gen = 1;
    newer.id = Journal::new_id();
    newer.path = dir / "b.py";
    newer.gen = 1;
    fs::path folder;
    {
        Journal crashed(root);
        crashed.checkpoint(readable, "kept text");
        crashed.checkpoint(newer, "future text");
        crashed.drain();
        folder = crashed.dir();
    }
    // Mark one buffer as written by a future format.
    const fs::path future_meta = folder / (newer.id + ".meta");
    std::string text = read(future_meta);
    const auto at = text.find("format=1");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    text.replace(at, 8, "format=2");
    write(future_meta, text);
    const fs::path future_base = folder / (newer.id + ".1.base");
    const std::string future_bytes = read(future_base);
    {
        Journal next(root);
        auto orphans = next.adopt();
        CHECK(orphans.size() == 1 && orphans[0].meta.id == readable.id);
        CHECK(next.kept_buffers == 1 && next.kept_folders.size() == 1);
        CHECK(fs::exists(future_meta) && read(future_base) == future_bytes);
        CHECK(!fs::exists(folder / (readable.id + ".meta")));

        // A log with another header is reported, not truncated.
        const fs::path log = next.dir() / (readable.id + ".1.log");
        write(log, "STCLOG9\nnew records");
        FakeLoader loader;
        bool done = false;
        std::string error;
        next.recover(orphans[0].meta, &loader, [&](const Journal::Recovery &r) {
            error = r.error;
            done = true;
        });
        wait_main(done);
        CHECK(error.find("different STC version") != std::string::npos);
        CHECK(read(log) == "STCLOG9\nnew records");
        next.mark_closed();
        next.drain();
    }
    // The newer buffer is still there for the newer STC to adopt.
    Journal again(root);
    again.adopt();
    CHECK(again.kept_buffers == 1 && fs::exists(future_meta));
}


void test_glob() {
    CHECK(glob_match("*.py", "a.py"));
    CHECK(!glob_match("*.py", "d/a.py"));
    CHECK(glob_match("**/a.py", "x/y/a.py"));
    CHECK(glob_match("**/a.py", "a.py"));
    CHECK(glob_match("a/**", "a/b/c"));
    CHECK(!glob_match("a/**", "a"));
    CHECK(glob_match("a/**/b", "a/b"));
    CHECK(glob_match("a/**/b", "a/x/y/b"));
    CHECK(!glob_match("?.py", "ab.py"));
    CHECK(glob_match("[a-c]x", "bx"));
    CHECK(!glob_match("[!a-c]x", "bx"));
    CHECK(glob_match("\\*", "*"));
    CHECK(glob_match(".Trash-*", ".Trash-1000"));
}

void test_ignore() {
    auto root = std::make_shared<IgnoreLevel>();
    root->rules = parse_ignore(".venv/\nbuild/\n# comment\n*.log\n!keep.log\n/root.txt\ndoc/*.md\n\\#hash\n");
    CHECK(root->rules.size() == 7);
    IgnoreChain chain = root;
    CHECK(ignored(chain, ".venv", true));
    CHECK(!ignored(chain, ".venv", false));  // Directory-only rule.
    CHECK(ignored(chain, "a/build", true));
    CHECK(ignored(chain, "x/run.log", false));
    CHECK(!ignored(chain, "keep.log", false));  // The later negation wins.
    CHECK(ignored(chain, "root.txt", false));
    CHECK(!ignored(chain, "a/root.txt", false));  // Anchored to the root.
    CHECK(ignored(chain, "doc/a.md", false));
    CHECK(!ignored(chain, "x/doc/a.md", false));
    CHECK(!ignored(chain, "doc/x/a.md", false));
    CHECK(ignored(chain, "#hash", false));
    // A deeper .gitignore overrides the root for its folder only.
    auto sub = std::make_shared<IgnoreLevel>();
    sub->parent = root;
    sub->dir = "sub/";
    sub->rules = parse_ignore("!b.log\nlocal.txt\n");
    IgnoreChain deeper = sub;
    CHECK(!ignored(deeper, "sub/b.log", false));
    CHECK(ignored(deeper, "sub/c.log", false));
    CHECK(ignored(deeper, "sub/x/local.txt", false));
    CHECK(!ignored(chain, "local.txt", false));

    const auto filter = ProjectFilter::defaults({"data/", "!*.log"}, {"*.dat"});
    CHECK(filter.excluded(".git", true));
    CHECK(filter.excluded("a/__pycache__", true));
    CHECK(filter.excluded("paper.aux", false));
    CHECK(filter.excluded("tex/paper.synctex.gz", false));
    CHECK(filter.excluded("data", true));
    CHECK(!filter.excluded("build.log", false));  // Re-included by the settings.
    CHECK(!filter.excluded("main.py", false));
    CHECK(filter.is_binary("figures/fit.pdf"));
    CHECK(filter.is_binary("x.dat"));
    CHECK(!filter.is_binary("paper.tex"));
}

std::shared_ptr<Snapshot> snapshot_of(std::vector<std::string> paths) {
    auto chunk = std::make_shared<FileChunk>();
    for (auto &p : paths) chunk->add(p);
    auto snap = std::make_shared<Snapshot>();
    snap->chunks = {chunk};
    snap->files = paths.size();
    snap->complete = true;
    return snap;
}

void test_added_folder_paths() {
    // Two folders of a project may hold the same names.
    auto main = std::make_shared<FileChunk>(), added = std::make_shared<FileChunk>();
    main->add("lib/a.py");
    main->add("two/b.py");
    added->base = "/other";
    added->add("two/b.py");
    Snapshot snap;
    snap.chunks = {main, added};
    snap.files = 3;
    CHECK(chunk_file("/proj", *main, main->path(1)) == "/proj/two/b.py");
    CHECK(chunk_file("/proj", *added, added->path(0)) == "/other/two/b.py");
    auto both = rank_files(FuzzyQuery("two"), &snap, {}, 10);
    CHECK(both.top.size() == 2 && both.top[0].base != both.top[1].base);
    // The open one of the two replaces its own entry only.
    FileExtra open;
    open.display = "two/b.py";
    open.name = 4;
    open.in_project = true;
    open.base = "/other";
    both = rank_files(FuzzyQuery("two"), &snap, {open}, 10);
    CHECK(both.top.size() == 2);
    for (const auto &r : both.top) CHECK(r.extra == 0 || r.base.empty());
}

void test_icons() {
    CHECK(icon_for("a.py") == "python" && icon_for("B.TEX") == "tex" && icon_for("refs.bib") == "tex");
    CHECK(icon_for("Makefile") == "settings" && icon_for(".gitignore") == "git" && icon_for("CMakeLists.txt") == "cmake");
    CHECK(icon_for("x.tar.gz") == "archive" && icon_for("strange.zzz") == "default" && icon_for("") == "default" && icon_for("py") == "default");
    // Every name has its picture, at both scales.
    std::ifstream in(fs::path(STC_SOURCE_DIR) / "src/project/icons.cpp");
    size_t found = 0;
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with("    {\"")) continue;
        const std::string icon = line.substr(6, line.find('"', 6) - 6);
        ++found;
        for (const char *end : {".png", "@2x.png"}) CHECK(fs::exists(fs::path(STC_SOURCE_DIR) / "data/icons" / (icon + end)));
    }
    CHECK(found > 50);
}

std::vector<Hunk> diff_text(const std::string &a, const std::string &b) { return diff_lines(line_hashes(a), line_hashes(b)); }

// Expand Selection from the place of | on. Each step is shown with \n as /.
std::vector<std::string> grown(std::string text, blocks::Kind kind, size_t most = 20) {
    const size_t at = text.find('|');
    text.erase(at, 1);
    std::vector<std::string> out;
    blocks::Range now{at, at};
    while (out.size() < most) {
        const blocks::Range next = blocks::expand(text, now, kind);
        if (next == now) break;
        now = next;
        std::string s = text.substr(now.from, now.to - now.from);
        std::replace(s.begin(), s.end(), '\n', '/');
        out.push_back(s);
    }
    return out;
}

void test_blocks() {
    using blocks::Kind;
    using List = std::vector<std::string>;
    CHECK((grown("def f(a):\n    x = g(a, 'on|e two')\n    return x\n", Kind::Python) ==
           List{"one", "one two", "'one two'", "a, 'one two'", "(a, 'one two')", "x = g(a, 'one two')", "    x = g(a, 'one two')/",
                "    x = g(a, 'one two')/    return x/", "def f(a):/    x = g(a, 'one two')/    return x/"}));
    CHECK((grown("self.mo|del.fit(x)", Kind::Python, 2) == List{"model", "self.model.fit"}));
    // A block, its statement with the decorators, and the class around it.
    const auto deep = grown("import a\n\nclass C:\n    n = 1\n\n    @prop\n    def f(self):\n        # why\n        if a|:\n            b()\n        return 1\n\nz = 2\n", Kind::Python);
    CHECK(std::find(deep.begin(), deep.end(), "        if a:/            b()/") != deep.end());
    CHECK(std::find(deep.begin(), deep.end(), "        # why/        if a:/            b()/        return 1/") != deep.end());
    CHECK(std::find(deep.begin(), deep.end(), "    @prop/    def f(self):/        # why/        if a:/            b()/        return 1/") != deep.end());
    CHECK(deep.size() > 2 && deep[deep.size() - 2].starts_with("class C:/") && deep[deep.size() - 2].ends_with("return 1/"));
    // Signs within strings and comments are no brackets.
    CHECK((grown("f(')', x|)  # (", Kind::Python, 3) == List{"x", "')', x", "(')', x)"}));
    CHECK((grown("a = \"\"\"one\n(tw|o\n\"\"\"\n", Kind::Python, 5) == List{"two", "(two", "(two/", "one/(two/", "\"\"\"one/(two/\"\"\""}));
    CHECK((grown("\\section{A}\nx\n\\begin{equation}\na + \\fr|ac{b}{c}\n\\end{equation}\n\n\\section{B}\n", Kind::LaTeX) ==
           List{"frac", "\\frac", "a + \\frac{b}{c}", "a + \\frac{b}{c}/", "\\begin{equation}/a + \\frac{b}{c}/\\end{equation}",
                "\\begin{equation}/a + \\frac{b}{c}/\\end{equation}/", "x/\\begin{equation}/a + \\frac{b}{c}/\\end{equation}//", "\\section{A}/x/\\begin{equation}/a + \\frac{b}{c}/\\end{equation}//",
                "\\section{A}/x/\\begin{equation}/a + \\frac{b}{c}/\\end{equation}//\\section{B}/"}));
    CHECK((grown("so $x_{i|}+1$ is", Kind::LaTeX, 4) == List{"x_", "x_{i}+1", "$x_{i}+1$", "so $x_{i}+1$ is"}) ||
          grown("so $x_{i|}+1$ is", Kind::LaTeX, 1) == List{"i"});
    CHECK((grown("# A\n\none t|wo\n\n## B\n\nx\n\n# C\n", Kind::Markdown) == List{"two", "one two", "one two/", "# A//one two//## B//x//", "# A//one two//## B//x//# C/"}));
    // Many places of one text, looked through once, give what each gives alone.
    const std::string whole = "@d\ndef f(a, b):\n    # c\n    return [g(a), 'x (y)', {\n        1: \"\"\"z\n(\"\"\",\n    }]\n\n\\begin{a}\n$x_{1}$ \\frac{a}{b}\n\\section{B}\n"
                              "\\end{a}\n# H\n\none (two) `three`\nfour\n\n## I\n```\n# no\n```\n";
    for (const Kind kind : {Kind::Python, Kind::LaTeX, Kind::Markdown, Kind::Other}) {
        blocks::Expander all(whole, kind);
        for (size_t a = 0; a <= whole.size(); ++a)
            for (const size_t b : {a, std::min(a + 3, whole.size()), std::min(a + 40, whole.size())}) {
                const blocks::Range next = all.expand({a, b});
                CHECK(next == blocks::expand(whole, {a, b}, kind));
                CHECK(next.from <= a && next.to >= b && (next.to - next.from > b - a || next == (blocks::Range{0, whole.size()})));
            }
    }
    CHECK(blocks::expand("", {0, 0}, Kind::Python) == (blocks::Range{0, 0}));
    CHECK(blocks::expand("ab", {5, 9}, Kind::Other) == (blocks::Range{0, 2}));

    const std::string cells = "import a\n# %% one\nx = 1\n\n#%%\ny\n";
    CHECK((blocks::cell_at(cells, 0) == blocks::Lines{0, 0}) && (blocks::cell_at(cells, 2) == blocks::Lines{1, 3}) && (blocks::cell_at(cells, 4) == blocks::Lines{4, 6}));
    CHECK(!blocks::cell_at("a\n# note %%\n", 0));
    CHECK(blocks::lines_of(cells, {2, 3}) == "x = 1\n" && blocks::lines_of(cells, {5, 9}) == "y\n");
    const std::string code = "x = (1,\n2)\n\n@d(1)\ndef f():\n    a\n\n    b\n# end\nif x:\n    1\nelse:\n    2\ntry:\n    3\nexcept E:\n    4\ny\n\n";
    CHECK((blocks::statement_at(code, 0) == blocks::Lines{0, 1}) && (blocks::statement_at(code, 1) == blocks::Lines{0, 1}));
    CHECK((blocks::statement_at(code, 2) == blocks::Lines{3, 7}) && (blocks::statement_at(code, 6) == blocks::Lines{3, 7}));
    CHECK((blocks::statement_at(code, 8) == blocks::Lines{9, 12}) && (blocks::statement_at(code, 12) == blocks::Lines{9, 12}));
    CHECK((blocks::statement_at(code, 15) == blocks::Lines{13, 16}) && (blocks::statement_at(code, 17) == blocks::Lines{17, 17}));
    CHECK(!blocks::statement_at(code, 18) && !blocks::statement_at("", 0));

    // Lines keep their places relative to each other, also when the first one
    // was copied without its indentation.
    CHECK(blocks::reindent("    a:\n        b\n\n    c\n", {8}) == "a:\n            b\n\n        c\n");
    CHECK(blocks::reindent("if a:\n            b\n", {4}) == "if a:\n        b\n");
    CHECK(blocks::reindent("a = 1\n        b = 2", {4}) == "a = 1\n    b = 2");
    CHECK(blocks::reindent("\ta:\r\n\t\tb", {4, 4, 4, true}) == "a:\r\n\t\tb");
    CHECK(blocks::reindent("x", {4}) == "x" && blocks::reindent("", {4}).empty());
}

void test_symbols() {
    using symbols::Kind;
    const auto py = symbols::find("class A(B):\n    async def go(self):\n        def inner(): pass\n    def x(self): pass\ndefine = 1\ndef f(a):\n", Kind::Python);
    CHECK(py.size() == 5 && py[1].name == "go" && py[1].within == "A" && py[2].within == "A.go" && py[3].within == "A" && py[4].name == "f" && py[4].within.empty());
    CHECK(py.size() == 5 && py[1].line == 1 && py[1].column == 14 && py[4].line == 5);
    const auto tex = symbols::find("\\section[s]{A $\\frac{a}{b}$ b}\\label{s:a} % \\label{no}\n\\subsection*{B}\n\\sectionmark{x}\n", Kind::LaTeX);
    CHECK(tex.size() == 3 && tex[0].name == "A $\\frac{a}{b}$ b" && tex[1].name == "s:a" && tex[1].what == "label" && tex[2].line == 1);
    const auto bib = symbols::find("@article{key1,\n}\n@string{a=b}\n@Book {k2,\n", Kind::BibTeX);
    CHECK(bib.size() == 2 && bib[0].name == "key1" && bib[1].what == "book");
    CHECK(symbols::kind_of("a/b.py") == Kind::Python && symbols::kind_of("a.txt") == Kind::None);
}

void test_pycell() {
    CHECK(pycell::literal("a\"\\\n\té\xff") == "\"a\\\"\\\\\\n\\x09\\u00e9\\ufffd\"");
    CHECK(pycell::run("x\r\ny", "/a b.py", 3) == "__stc_cell__(\"x\\ny\", \"/a b.py\", 3)");
    CHECK(pycell::shown("a\nb") == "a\n... b\n");
    CHECK(pycell::shown(std::string(29, '\n')).ends_with("... (18 more lines)\n"));
    CHECK(pycell::helper().find('\n') == std::string::npos);
}

// Undoing every change, from the last one on, gives the first text back.
void test_undo_hunk() {
    const auto undone = [](const std::string &before, std::string after, const char *eol = "\n") {
        const auto hunks = diff_lines(line_hashes(before), line_hashes(after));
        for (size_t i = hunks.size(); i-- > 0;) {
            const Splice s = undo_hunk(before, after, hunks[i], eol);
            after.replace(s.from, s.length, s.text);
        }
        return after;
    };
    const std::vector<std::string> texts = {"", "a", "a\n", "a\nb\nc\n", "a\nc\n", "X\nb\nc", "b\n", "c\nd\ne", "\n\n", "a\nb\nc\nd\ne\nf\n", "a\nB\nc\ne\nf"};
    for (const auto &before : texts)
        for (const auto &after : texts) CHECK(undone(before, after) == before);
    CHECK(undone("a\r\nb\r\nc", "a\r\nc", "\r\n") == "a\r\nb\r\nc");
}

void test_history(const fs::path &dir) {
    const fs::path root = dir / "file-history", file = "/somewhere/a.py";
    constexpr int64_t day = 24ll * 3600 * 1000, now = 1800000000000;
    history::Limits limits;
    limits.versions = 3;
    CHECK(!history::any(root, file) && history::list(root, file).empty());
    CHECK(history::add(root, file, "one", now - 10 * day, limits) && history::add(root, file, "one", now - 9 * day, limits));
    CHECK(history::list(root, file).size() == 1);  // The same text once.
    const std::string big(300000, 'x');
    CHECK(history::add(root, file, big, now - 2, limits) && history::add(root, file, "", now, limits) && history::add(root, file, "four", now, limits));
    auto have = history::list(root, file);
    std::string text;
    CHECK(have.size() == 3 && have[0].size == 4 && have[0].when_ms == now + 1 && history::read(have[0], text) && text == "four");
    CHECK(have.size() == 3 && history::read(have[1], text) && text.empty() && history::read(have[2], text) && text == big);
    limits.file_bytes = 10;
    CHECK(!history::add(root, "/b", big, now, limits));
    struct stat st{};
    CHECK(have.size() == 3 && !::stat(have[0].file.c_str(), &st) && (st.st_mode & 0777) == 0600);
    // The history goes along with a renamed folder.
    history::moved(root, "/somewhere", "/else/where");
    CHECK(!history::any(root, file) && history::list(root, "/else/where/a.py").size() == 3);
    // Damage is no text.
    if (!have.empty()) {
        have = history::list(root, "/else/where/a.py");
        std::ofstream(have[0].file) << "junk";
        CHECK(!history::read(have[0], text));
    }
    // The age counts from when the copy was made, not from the date of the text.
    const auto made = [](const fs::path &copy, int64_t ms) {
        const struct timespec times[2] = {{ms / 1000, 0}, {ms / 1000, 0}};
        CHECK(!::utimensat(AT_FDCWD, copy.c_str(), times, 0));
    };
    history::add(root, "/old", "x", now - 40 * day);
    made(history::list(root, "/old").at(0).file, now - 29 * day);
    history::prune(root, now);
    CHECK(history::any(root, "/old"));
    // The text that a save replaces stays, however old it is.
    made(history::list(root, "/old").at(0).file, now - 31 * day);
    history::add(root, "/old", "y", now);
    CHECK(history::list(root, "/old").size() == 2);
    for (const auto &v : history::list(root, "/old")) made(v.file, now - 31 * day);
    history::prune(root, now);
    CHECK(!history::any(root, "/old") && history::list(root, "/else/where/a.py").size() == 3);
    limits.total_bytes = 1;
    history::prune(root, now, limits);
    CHECK(!history::any(root, "/else/where/a.py"));
    // What is there before a save makes nothing go: only the version saved does.
    const fs::path there = dir / "there.txt";
    history::add(root, there, "first", now - 60 * day);
    history::add(root, there, "second", now - 50 * day);
    for (const auto &v : history::list(root, there)) made(v.file, g_get_real_time() / 1000 - 60 * day);
    write(there, "third");
    CHECK(history::keep_present(root, there) && history::list(root, there).size() == 3);
    limits = {};
    limits.days = 365;
    CHECK(history::add(root, there, "fourth", g_get_real_time() / 1000, limits) && history::list(root, there).size() == 4);
    CHECK(history::add(root, there, "fifth", g_get_real_time() / 1000) && history::list(root, there).size() == 4);
    history::add(root, file, "x", now);
    history::forget(root, file);
    CHECK(!history::any(root, file));
    // What cannot be kept says why.
    const fs::path closed = dir / "closed-history", saved = dir / "kept.txt";
    fs::create_directory(closed);
    std::ofstream(saved) << "text";
    ::chmod(closed.c_str(), 0500);
    if (::access(closed.c_str(), W_OK)) {
        CHECK(!history::add(closed, saved, "text", now) && errno == EACCES);
        CHECK(!history::keep_present(closed, saved) && errno == EACCES);
    }
    ::chmod(closed.c_str(), 0700);
    CHECK(history::keep_present(closed, saved) && history::keep_present(closed, saved) && history::keep_present(closed, dir / "none.txt"));
    CHECK(history::list(closed, saved).size() == 1);
    // What another program wrote since the last version is one of its own.
    std::ofstream(saved) << "more";
    CHECK(history::keep_present(closed, saved) && history::keep_present(closed, saved));
    CHECK(history::list(closed, saved).size() == 2 && history::read(history::list(closed, saved)[0], text) && text == "more");
    // Nor is one that is there and cannot be read taken for a new one.
    const fs::path unread = dir / "unread.txt";
    std::ofstream(unread) << "text";
    ::chmod(unread.c_str(), 0200);
    if (::access(unread.c_str(), R_OK)) CHECK(!history::keep_present(closed, unread) && errno == EACCES);
    ::chmod(unread.c_str(), 0600);
}

void test_ghost() {
    const auto line = [](const std::optional<ghost::Shown> &s) {
        std::string out;
        if (!s) return std::string("none");
        for (const auto &p : s->line) out += p.here ? "[" + p.text + "]" : p.text;
        for (const auto &b : s->below) out += "|" + b;
        return out;
    };
    CHECK(line(ghost::fit("x = sum(a)", "x = s", "", "")) == "um(a)");
    CHECK(line(ghost::fit("x = sum(a)", "x = t", "", "")) == "none");
    CHECK(line(ghost::fit("x = sum(a)", "x = sum(a)", "", "")) == "none");
    CHECK(line(ghost::fit("print(\"a\")", "print(", ")", "")) == "\"a\"[)]");
    CHECK(line(ghost::fit("print(a, b)", "print(", ")", "  # why")) == "a, b[)  # why]");
    CHECK(line(ghost::fit("f(a[0], b)", "f(", "])", "")) == "a[0[]], b[)]");
    CHECK(line(ghost::fit("print(a)", "print(", "]", "")) == "none");
    CHECK(line(ghost::fit("print(a)", "print(a", ")", "")) == "none");  // It is all there.
    CHECK(line(ghost::fit("    a = 1\n\n    return a", "    ", "", "  ")) == "a = 1||    return a");
    CHECK(line(ghost::fit("a = 1\nb = 2", "a", "", " + c")) == "none");  // Would push code down.
    CHECK(line(ghost::fit("f(\n    a,\n)", "f(", ")", "")) == "|    a,|)");
    CHECK(line(ghost::fit("f(\n    a", "f(", ")", "")) == "none");
    CHECK(line(ghost::fit("a\n", "", "", "")) == "a|");
    CHECK(line(ghost::fit("abc", "", "b\nc", "")) == "none");
    CHECK(ghost::next_word("um(values)") == 2 && ghost::next_word("(values)") == 1 && ghost::next_word("  a b") == 3);
    CHECK(ghost::next_word("\n    return x") == 11 && ghost::next_word(" \n") == 2 && ghost::next_word("") == 0 && ghost::next_word("ñu = 1") == 3);
    const auto call = ghost::fit("print(a, b) + 1", "print(", ")", "");
    CHECK(line(call) == "a, b[)] + 1" && ghost::replaced(*call, 4) == 0 && ghost::replaced(*call, 5) == 1 && ghost::replaced(*call, 99) == 1);
    const auto down = ghost::fit("f(\n    a,\n)", "f(", ")", "");
    CHECK(ghost::replaced(*down, 6) == 0);
    // Rows for a narrow page, with letters one wide.
    {
        const auto wide = [](const std::string &t) { return double(g_utf8_strlen(t.c_str(), -1)); };
        ghost::Shown s;
        s.line = {{"the stars of the cluster", false}};
        s.below = {"", "  and ñandú"};
        auto laid = ghost::lay(s, 10, 12, wide);
        CHECK(laid.line == std::vector<ghost::Piece>({{"the stars", false}}));
        CHECK(laid.below == std::vector<std::string>({"of the", "cluster", "", "  and ñandú"}));
        laid = ghost::lay(s, 2, 24, wide);  // No room for a word at the caret.
        CHECK(laid.line.empty() && laid.below[0] == "the stars of the cluster");
        laid = ghost::lay(s, 100, 100, wide);
        CHECK(laid.line == s.line && laid.below == s.below);
        s.line = {{"ñññññññ", false}};
        s.below.clear();
        laid = ghost::lay(s, 3, 4, wide);  // Nor for one in a row, which is cut between letters.
        CHECK(laid.line.empty() && laid.below == std::vector<std::string>({"ññññ", "ñññ"}));
        s.line = {{"long enough", false}, {"}", true}};
        CHECK(ghost::lay(s, 3, 4, wide).line == s.line);
    }
    for (const char *file : {"/a/.env", "/a/.env.local", "/a/prod.env", "/home/x/.ssh/config", "/a/server.PEM", "/a/id_ed25519", "/a/.netrc", "/a/credentials.json"}) CHECK(ghost::secret(file));
    for (const char *file : {"/a/environment.yml", "/a/key.py", "/a/paper.tex", "/a/keys.md", "/a/envelope.txt"}) CHECK(!ghost::secret(file));
    CHECK(ghost::open_end("}$") && ghost::open_end("$.") == false);
    CHECK(ghost::open_end("") && ghost::open_end(")") && ghost::open_end("\"]):  ") && ghost::open_end(" ,") && !ghost::open_end(" + b") && !ghost::open_end("name"));
}

void test_cite() {
    using cite::Source;
    const auto is = [](const char *text, Source::Kind kind, const char *id) {
        const Source s = cite::identify(text);
        return s.kind == kind && s.id == id;
    };
    CHECK(is("10.1051/0004-6361/201424946", Source::Doi, "10.1051/0004-6361/201424946"));
    CHECK(is("https://doi.org/10.1093/mnras%2Fstx123.", Source::Doi, "10.1093/mnras/stx123"));
    CHECK(is("see (doi:10.1000/a(b)c), page 3", Source::Doi, "10.1000/a(b)c)") || is("see (doi:10.1000/abc), page 3", Source::Doi, "10.1000/abc"));
    CHECK(is("1412.2366", Source::Arxiv, "1412.2366") && is("arXiv:1412.2366v2", Source::Arxiv, "1412.2366"));
    CHECK(is("https://arxiv.org/pdf/1412.2366v2.pdf", Source::Arxiv, "1412.2366") && is("astro-ph/0601001", Source::Arxiv, "astro-ph/0601001"));
    CHECK(is("https://doi.org/10.48550/arXiv.1412.2366", Source::Arxiv, "1412.2366"));
    CHECK(is("2015A&A...576A...6P", Source::Ads, "2015A&A...576A...6P"));
    CHECK(is("https://ui.adsabs.harvard.edu/abs/2015A%26A...576A...6P/abstract", Source::Ads, "2015A&A...576A...6P"));
    CHECK(is("hello", Source::None, "") && is("", Source::None, "") && is("3.14", Source::None, "") && is("1998 was a year long", Source::None, ""));

    const std::string answer = " @article{Perren_2015, title={ASteCA: Automated &amp; more}, volume={576}, url={http://x/?a=1&amp;b=2}, DOI={10.1051/0004-6361/201424946}, author={Perren, G. I. and Vázquez, R. A.}, year={2015}, month=apr }\n";
    const std::string entry = cite::tidy(answer);
    CHECK(entry.starts_with("@article{Perren_2015,\n  title ") && entry.find("  title  = {ASteCA: Automated \\& more},\n") != std::string::npos);
    CHECK(entry.find("a=1&b=2") != std::string::npos && entry.ends_with("  month  = apr\n}\n") && cite::key_of(entry) == "Perren_2015");
    CHECK(cite::tidy("<html>a@b.c {x}</html>").empty() && cite::tidy("").empty() && cite::tidy("@article{x, a={b").empty());
    const std::string bib = "% a\n@Article{old, doi = \"10.1051/0004-6361/201424946\"}\n@misc{px, eprint={1412.2366}, archivePrefix={arXiv}}\n@book{Perren_2015,title={{A, b}}}\n";
    CHECK(cite::existing(bib, cite::identify("10.1051/0004-6361/201424946")) == "old" && cite::existing(bib, cite::identify("arXiv:1412.2366")) == "px");
    CHECK(cite::existing(bib, cite::identify("2015A&A...576A...6P"), entry) == "old" && cite::existing(bib, cite::identify("10.1/other000")).empty());
    CHECK(cite::free_key(bib, "Perren_2015") == "Perren_2015a" && cite::free_key(bib, "new") == "new");
    CHECK(cite::key_of(cite::with_key(entry, "k")) == "k" && cite::with_key(entry, "k").ends_with("apr\n}\n"));
    CHECK(cite::usual_command("\\citep{a} \\citet{b} \\citep{c}") == "citep" && cite::usual_command("") == "cite");
}

void test_texpreview() {
    using namespace texpreview;
    const std::string t = "a $x^2$ b \\$5 $$y$$ % $no$\n\\begin{align}\n a &= b \\label{eq:1} \\\\\n\n c &= d % why\n\\end{align}\n\\(z\\) \\begin{verbatim}$v$\\end{verbatim}\n\\begin{figure}\n\\includegraphics[width={3cm}]{{fig.a}.pdf}\n%\\includegraphics{no}\n\\end{figure}\n";
    const auto at = [&](const char *part, size_t more = 0) { return formula_at(t, t.find(part) + more); };
    CHECK(at("x^2") && at("x^2")->code == "$\\displaystyle x^2$" && t.substr(at("x^2")->from, at("x^2")->to - at("x^2")->from) == "$x^2$");
    CHECK(at("y$$") && at("y$$")->code == "$\\displaystyle y$" && at("z\\)") && at("z\\)")->code == "$\\displaystyle z$");
    CHECK(!at("a $") && !at(" b \\$") && !at("no$") && !at("v$") && !at("5 "));
    CHECK(at("&= d") && at("&= d")->code == "\\begin{align*} a &= b  \\\\\n c &= d \\end{align*}");
    const auto image = [&](const char *part) { return image_at(t, t.find(part), Markup::LaTeX); };
    CHECK(image("fig.a") && image("fig.a")->file == "fig.a.pdf" && image("width") && !image("{no}") && !image("a $x"));
    CHECK(image_at("see ![a b](x/y.png \"t\") end", 8, Markup::Markdown)->file == "x/y.png" && !image_at("see ![a](x.png) end", 18, Markup::Markdown));
    CHECK(image_at("<p><img src=\"d/a.png\" width=3></p>", 6, Markup::Markdown)->file == "d/a.png");
    CHECK(image_at(".. figure:: a b.png\n", 5, Markup::Rst)->file == "a b.png" && !image_at("a.. b", 2, Markup::Rst));
    CHECK((graphics_folders("%\\graphicspath{{no}}\n\\graphicspath{{./figs/}{../b/}}") == std::vector<std::string>{"./figs/", "../b/"}));
    const std::string head = "\\documentclass{aa}\n\\usepackage{txfonts}\n\\usepackage[a]{bm, natbib}\n% \\newcommand{\\no}{1}\n\\newcommand{\\msun}[1][x]{{\\rm M}_{\\odot}}\n\\def\\kms#1{km #1}\n\\DeclareMathOperator*{\\argmin}{arg\\,min}\n\\title{x}\n";
    CHECK(preamble_of(head + "%\\begin{document}\n\\begin{document}\nx") == head + "%\\begin{document}\n");
    const std::string light = document(*at("x^2"), head, true), full = document(*at("x^2"), head, false);
    CHECK(light.find("{aa}") == std::string::npos && light.find("natbib") == std::string::npos && light.find("\\usepackage[a]{bm}") != std::string::npos);
    CHECK(light.find("\\newcommand{\\msun}[1][x]{{\\rm M}_{\\odot}}\n") != std::string::npos && light.find("\\def\\kms#1{km #1}\n") != std::string::npos);
    CHECK(light.find("\\DeclareMathOperator*{\\argmin}{arg\\,min}\n") != std::string::npos && light.find("{\\no}") == std::string::npos && light.find("title") == std::string::npos);
    CHECK(full.starts_with(head) && full.find("x^2$") != std::string::npos);
    CHECK(first_error("a\n! Undefined control sequence.\n<recently read> \\foo\nl.12 $ a \\foo\n") == "Undefined command \\foo");
    CHECK(first_error("! LaTeX Error: File `x.sty' not found.\n") == "File `x.sty' not found" && first_error("fine").empty());
}

void test_line_diff() {
    CHECK(line_hashes("").size() == 1 && line_hashes("a\n").size() == 2 && line_hashes("a\r\nb\rc").size() == 3);
    CHECK(line_hashes("a\r\nb\n") == line_hashes("a\nb\n"));
    CHECK(diff_text("a\nb\n", "a\r\nb\r\n").empty());
    CHECK((diff_text("a\nb\nc\n", "a\nX\nc\n") == std::vector<Hunk>{{1, 1, 1, 1}}));
    CHECK((diff_text("a\nb\nc\n", "a\nc\n") == std::vector<Hunk>{{1, 1, 1, 0}}));
    CHECK((diff_text("a\nc\n", "a\nb\nc\n") == std::vector<Hunk>{{1, 0, 1, 1}}));
    CHECK((diff_text("a\nb\nc\nd\ne\n", "a\nB\nc\nd\n") == std::vector<Hunk>{{1, 1, 1, 1}, {4, 1, 4, 0}}));
    // A copied function shows as the second one, with its own first line.
    CHECK((diff_text("f\n r\n\ng\n r\n", "f\n r\n\nh\n r\n\ng\n r\n") == std::vector<Hunk>{{3, 0, 3, 3}}));
    // As git does it: blank lines alone do not hold rewritten text together, and
    // blocks removed and added at one place are one change.
    const auto lines = [](const char *letters) {
        std::string out;
        for (; *letters; ++letters) out += *letters == '.' ? "\n" : std::string(1, *letters) + "\n";
        return out;
    };
    CHECK((diff_text(lines("a.bc.defghi.jk.lmno..pqr.st.uvw.xy.zABCD.EF.GHIJKLMNO.PQRSTUVWXY..Z012"),
                     lines("a.bc.3456.jk.l.789.!#$%.jk.mn.&.jk.o.*+-....02")) ==
           std::vector<Hunk>{{5, 6, 5, 4}, {16, 0, 14, 13}, {18, 0, 29, 6}, {20, 0, 37, 6}, {21, 46, 44, 0}, {68, 1, 45, 0}}));
    CHECK((diff_text("x\n\nold one\nold two\n\ny\n", "x\n\ny\n") == std::vector<Hunk>{{2, 3, 2, 0}}));
    // Whatever the edits, replacing the old parts by the new ones gives the new text.
    unsigned seed = 7;
    auto next = [&](unsigned n) { return (seed = seed * 1103515245 + 12345) / 65536 % n; };
    for (int round = 0; round < 400; ++round) {
        std::vector<uint64_t> a, b;
        const unsigned size = round % 20 == 0 ? 3000 : next(60), kinds = round % 3 ? 5000 : 4;
        for (unsigned i = 0; i < size; ++i) a.push_back(next(kinds));
        const unsigned often = round % 20 == 0 && round % 40 ? 2 : 4 + next(30);  // Some past the edit limit.
        for (uint64_t line : a) {
            const unsigned what = next(often);
            if (what == 0) continue;
            if (what == 1) b.push_back(next(kinds));
            b.push_back(line);
        }
        std::vector<uint64_t> made;
        size_t at = 0;
        bool ordered = true;
        for (const Hunk &h : diff_lines(a, b)) {
            ordered &= h.old_at >= at && h.old_at <= a.size() && (h.old_count || h.new_count);
            if (!ordered) break;
            made.insert(made.end(), a.begin() + at, a.begin() + h.old_at);
            ordered &= made.size() == h.new_at && h.new_at + h.new_count <= b.size();
            if (!ordered) break;
            made.insert(made.end(), b.begin() + h.new_at, b.begin() + h.new_at + h.new_count);
            at = h.old_at + h.old_count;
        }
        if (ordered) made.insert(made.end(), a.begin() + at, a.end());
        CHECK(ordered && made == b);
    }
    // A large file with changes everywhere stays quick.
    std::vector<uint64_t> a, b;
    for (uint64_t i = 0; i < 200000; ++i) {
        a.push_back(i);
        b.push_back(i % 2 ? i : i + 1000000);
    }
    const gint64 began = g_get_monotonic_time();
    CHECK(diff_lines(a, b).size() == 100000);
    const double ms = double(g_get_monotonic_time() - began) / 1000;
    CHECK(ms < 5000);  // Slow builds take seconds.
    std::printf("diff of 200,000 lines with 100,000 changes: %.0f ms\n", ms);
}

void test_fuzzy() {
    const FuzzyQuery probeq("probeq");
    CHECK(fuzzy_score(probeq, "unit000/probeq_000_00.py", 8) > 0);
    CHECK(fuzzy_score(probeq, "unit000/probez_000_20.py", 8) < 0);
    const FuzzyQuery main_q("main");
    CHECK(fuzzy_score(main_q, "src/main.py", 4) > fuzzy_score(main_q, "main/src.py", 5));
    CHECK(fuzzy_score(main_q, "src/main.py", 4) > fuzzy_score(main_q, "src/my_animal.py", 4));
    const auto pos = fuzzy_positions(FuzzyQuery("probe"), "unit000/probeq_000_00.py", 8);
    CHECK((pos == std::vector<uint16_t>{8, 9, 10, 11, 12}));
    const auto spread = fuzzy_positions(FuzzyQuery("ump"), "unit000/module_000_01.py", 8);
    CHECK(spread.size() == 3 && spread[0] < spread[1] && spread[1] < spread[2]);
    CHECK(FuzzyQuery("Pro Be").text == "probe");
    CHECK(refines("probe", "probeq"));
    CHECK(refines("pbq", "probeq"));
    CHECK(!refines("probq", "probe"));

    // The fixture's shape: many modules and a few probe files, in any order.
    std::vector<std::string> paths;
    for (int d = 0; d < 30; ++d)
        for (int f = 0; f < 40; ++f) {
            char name[64];
            if (d == 0 && f < 10) std::snprintf(name, sizeof name, "unit%03d/probeq_%03d_%02d.py", d, d, f);
            else if (d == 0 && f < 20) std::snprintf(name, sizeof name, "unit%03d/probez_%03d_%02d.py", d, d, f);
            else std::snprintf(name, sizeof name, "unit%03d/module_%03d_%02d.py", d, d, f);
            paths.push_back(name);
        }
    std::reverse(paths.begin(), paths.end());
    paths.push_back("notes/a/notes.tex");
    const auto snap = snapshot_of(paths);
    auto top = [&](const char *q, const std::vector<FileExtra> &extras = {}) {
        return rank_files(FuzzyQuery(q), snap.get(), extras, 10);
    };
    auto probe = top("probe");
    CHECK(!probe.top.empty() && probe.top[0].path == "unit000/probeq_000_00.py");
    CHECK(probe.matched.size() == 20);
    CHECK(top("probeq").top[0].path == "unit000/probeq_000_00.py");
    CHECK(top("probez").top[0].path == "unit000/probez_000_10.py");
    CHECK(top("probeq").top.size() == 10);
    // Refining the previous matches gives the same answer.
    auto refined = rank_files(FuzzyQuery("probez"), snap.get(), {}, 10, &probe.matched);
    CHECK(refined.top.size() == 10 && refined.top[0].path == "unit000/probez_000_10.py");
    CHECK(refined.matched.size() == 10);
    // A consecutive run after a boundary beats scattered boundary matches.
    CHECK(top("m029").top[0].path.starts_with("unit029/module_029_"));
    CHECK(top("u29m").top[0].path.starts_with("unit029/module_029_"));
    // Threads split the list without changing the result.
    auto split = rank_files(FuzzyQuery("m29"), snap.get(), {}, 5, nullptr, nullptr, 0, 4);
    auto single = rank_files(FuzzyQuery("m29"), snap.get(), {}, 5);
    CHECK(split.top.size() == 5 && single.top.size() == 5);
    for (size_t i = 0; i < split.top.size() && i < single.top.size(); ++i)
        CHECK(split.top[i].path == single.top[i].path);
    // An open file ranks first and is listed once.
    FileExtra open;
    open.display = "notes/a/notes.tex";
    open.name = 8;
    open.bonus = 30;
    open.in_project = true;
    auto with_open = top("note", {open});
    CHECK(!with_open.top.empty() && with_open.top[0].extra == 0);
    int copies = 0;
    for (auto &r : with_open.top) copies += r.path == open.display;
    CHECK(copies == 1);
    // Empty queries keep the extras' order first.
    FileExtra other = open;
    other.display = "~/elsewhere/z.py";
    other.name = 12;
    other.in_project = false;
    auto empty = top("", {other, open});
    CHECK(empty.top.size() == 10 && empty.top[0].extra == 0 && empty.top[1].extra == 1);
    // A cancelled ranking stops.
    std::atomic<uint64_t> generation{2};
    CHECK(rank_files(FuzzyQuery("m"), snap.get(), {}, 10, nullptr, &generation, 1).cancelled);
}

void touch(const fs::path &p, const std::string &data = "x\n") {
    fs::create_directories(p.parent_path());
    write(p, data);
}

void test_index(const fs::path &dir) {
    const fs::path proj = dir / "proj";
    touch(proj / "a.py");
    touch(proj / ".gitignore", "build/\n*.tmp\n");
    touch(proj / "build/x.py");
    touch(proj / "sub/b.py");
    touch(proj / "sub/c.tmp");
    touch(proj / "sub/d.tmp");
    touch(proj / "sub/.gitignore", "!c.tmp\n");
    touch(proj / ".git/HEAD");
    touch(proj / "paper.aux");
    touch(proj / "paper.tex");
    touch(proj / "fig.png");
    touch(proj / ".git/info/exclude", "secret.txt\n");
    touch(proj / "secret.txt");
    fs::create_directory_symlink(".", proj / "loop");
    fs::create_directory_symlink("sub", proj / "again");
    fs::create_symlink("missing", proj / "broken.py");
    SnapshotPtr last;
    int updates = 0;
    bool complete = false;
    ProjectIndex index(proj, ProjectFilter::defaults(), [&](const SnapshotPtr &s) {
        last = s;
        ++updates;
        complete = s->complete;
    });
    wait_main(complete);
    CHECK(complete && last && last->chunks.size() == 1);
    if (!last || last->chunks.empty()) return;
    std::vector<std::string> files;
    for (size_t i = 0; i < last->chunks[0]->size(); ++i) files.emplace_back(last->chunks[0]->path(i));
    // sub is reached once, by its real path rather than the "again" link.
    const std::vector<std::string> expected{".gitignore", "a.py", "paper.tex", "sub/.gitignore", "sub/b.py", "sub/c.tmp"};
    CHECK(files == expected);
    if (files != expected)
        for (auto &f : files) std::fprintf(stderr, "  indexed %s\n", f.c_str());
    CHECK(last->files == files.size());

    // A rescan sees new files; the old snapshot stays until it completes.
    touch(proj / "new.py");
    complete = false;
    index.rescan();
    wait_main(complete);
    CHECK(complete && last->files == files.size() + 1);
}

std::vector<SearchFile> run_search(const fs::path &root, std::vector<TextSearch::Source> sources, SearchOptions o,
                                   std::string *error = nullptr) {
    TextSearch search(root, std::move(sources), std::move(o));
    std::vector<SearchFile> out;
    for (int i = 0; i < 5000 && !search.take(out); ++i) g_usleep(1000);
    if (error) *error = search.error();
    return out;
}

// Every match and what it becomes, as "from-to:text" joined by blanks.
std::string all_matches(const std::string &pattern, const std::string &text, const std::string &with = "\\0", bool case_sensitive = true, bool word = false) {
    const Pattern p(pattern, true, case_sensitive, word);
    if (!p.error().empty()) return "pattern";
    const Replacement r(with, p);
    if (!r.error().empty()) return "replacement";
    Finder f(p);
    std::string out;
    auto empty = Finder::Empty::Allowed;
    for (size_t pos = 0;;) {
        const auto result = f.first(text, pos, {}, empty);
        if (result == Finder::Result::TooHard) return out + "hard";
        if (result == Finder::Result::None) return out;
        out += std::to_string(f.from()) + "-" + std::to_string(f.to()) + ":" + f.expand(text, r) + " ";
        empty = f.from() == f.to() ? Finder::Empty::NotAtStart : Finder::Empty::Allowed;
        pos = f.to();
    }
}

void test_pattern() {
    CHECK(all_matches("^  ", "    a\n  b\n", "") == "0-2: 6-8: ");
    CHECK(all_matches("foo(?=bar)", "foobar foo", "X") == "0-3:X ");
    CHECK(all_matches("a\\nb", "a\nb a\r\nb") == "0-3:a\nb ");
    CHECK(all_matches("$", "a\r\nb\n", ";") == "1-1:; 4-4:; 5-5:; ");  // Before the \r of Windows.
    // A line does not start between the two, or removing empty lines would take half of an end.
    CHECK(all_matches("^\\n", "a\r\nb\r\n\n") == "6-7:\n " && all_matches("^\\r?\\n", "a\r\n\r\nb", "") == "3-5: ");
    CHECK(all_matches("\\n", "a\r\n", "") == "2-3: " && all_matches("\\n|^b", "a\r\nb", "") == "2-3: 3-4: ");
    CHECK(all_matches(".+", "a\r\nb") == "0-1:a 3-4:b ");
    CHECK(all_matches("x*", "axb", "-") == "0-0:- 1-2:- 2-2:- 3-3:- ");
    CHECK(all_matches("\\w+", "\xc3\xb1" "and\xc3\xba \xff\xc3\xa9") == "0-7:\xc3\xb1" "and\xc3\xba 9-11:\xc3\xa9 ");
    CHECK(all_matches("\xc3\x89", "\xc3\xa9", "e", false) == "0-2:e " && all_matches("\xc3\x89", "\xc3\xa9").empty());
    CHECK(all_matches("a|\xc3\xb1", "la a \xc3\xb1" "a \xc3\xb1", "\\0", true, true) == "3-4:a 9-11:\xc3\xb1 ");
    // Replacements.
    CHECK(all_matches("(\\w+)=(?<right>\\w+)", "ab=cd", "\\g<right>=\\1\\\\x\\t\\x41\\x{e9}\\0") == "0-5:cd=ab\\x\tA\xc3\xa9" "ab=cd ");
    CHECK(all_matches("(\\w+) (\\w+)", "one \xc3\xb1two", "\\u\\1 \\U\\2\\E \\u\\L\\1x\\E") == "0-9:One \xc3\x91TWO Onex ");
    CHECK(all_matches("(a)|(b)", "ab", "<\\2>") == "0-1:<> 1-2:<b> ");
    for (const char *wrong : {"\\section", "tail\\", "\\2", "\\12", "\\g<none>", "\\g<1", "\\x", "\\x{zz}", "\\x{110000}", "\\x00", "a\\x{0}", "\\000", "\\x{0000}b"})
        CHECK(all_matches("(a)", "a", wrong) == "replacement");
    CHECK(Pattern("ab(c", true, true, false).error() == "missing closing parenthesis, after character 4");
    CHECK(Pattern("a(b", false, true, true).error().empty());
    CHECK(Pattern("^|foo", true, true, false).may_be_empty() && !Pattern("fo+", true, true, false).may_be_empty() && !Pattern("^", false, true, false).may_be_empty());
    // Long lines ended the program with std::regex, from some 10,000 letters.
    const std::string line(1000000, 'a');
    CHECK(all_matches(".+", line, "") == "0-1000000: ");
    CHECK(all_matches("(?:a|b)+", line.substr(0, 100000), "") == "0-100000: ");
    // And others would take hours.
    std::string code;
    while (code.size() < 1000000) code += "for (int i = 0; i < n; ++i) call(x);\n";
    // The last two are slow in one place, and only in the second half of the text.
    for (const char *slow : {"(a|b)*[0-9#]", "(\\w)\\1*[0-9#]", "(\\w*)*[0-9#]", "a+a++[#~]", "(?<=a)a+[#~]"})
        for (const bool watched : {true, false}) {
            const Pattern p(slow, true, true, false);
            Finder f(p, watched);
            for (const std::string &text : {line, code + line}) {
                f.rest();
                const gint64 began = g_get_monotonic_time();
                Finder::Result result = Finder::Result::Found;
                for (size_t pos = 0; result == Finder::Result::Found; pos = f.to()) result = f.first(text, pos, {200000}, Finder::Empty::Never);
                CHECK(result == Finder::Result::TooHard);
                CHECK(g_get_monotonic_time() - began < 6000000);
            }
            const std::atomic<bool> stop{true};
            CHECK(f.first(line, 0, {1000000000, &stop}) == Finder::Result::TooHard);
        }
    // The last match before a place is the last of those from a line's start.
    auto last = [](const char *pattern, std::string text, size_t to) {
        const Pattern p(pattern, true, true, false);
        Finder f(p);
        return f.last(text, to, {}) == Finder::Result::Found ? std::to_string(f.from()) + "-" + std::to_string(f.to()) : "none";
    };
    CHECK(last("\\w+", "one two\nthree\n\n\n", 17) == "8-13" && last("\\w+", "one two\nthree", 8) == "4-7");
    CHECK(last("\\w+", "one two", 6) == "0-3" && last("\\w+", "one two", 2) == "none" && last("^", "a\nb", 2) == "2-2");
    CHECK(last("a\\nb", "a\nb\na\nb\nc", 8) == "4-7" && last("a\\nb", "a\nb\na\nb\nc", 6) == "0-3" && last("x", "", 0) == "none");
    CHECK(last("foo\\Kbar", "foobar bar", 10) == "3-6");
    // GLib's expressions, which are of the same family, find the same.
    std::mt19937 random(7);
    const std::vector<std::string> pieces{"a", "b", "\xc3\xb1", ".", "\\w", "\\s", "\\n", "[ab]", "[^a]", "^", "$", "\\b", "(a|b)", "(b\\n?)", "(?:ab)", "(?=a)", "(?<=b)", "|"};
    const std::vector<std::string> times{"", "", "", "*", "+", "?", "{2}", "*?"};
    const std::vector<std::string> letters{"a", "a", "b", "b", "\xc3\xb1", " ", "\n", "\r\n", "1"};
    int compared = 0;
    for (int round = 0; round < 6000; ++round) {
        std::string pattern, text;
        for (int i = 1 + random() % 4; i > 0; --i) {
            const auto &piece = pieces[random() % pieces.size()];
            pattern += piece + (piece == "|" || piece == "^" || piece == "$" || piece == "\\b" || piece.starts_with("(?=") || piece.starts_with("(?<") ? "" : times[random() % times.size()]);
        }
        for (int i = random() % 30; i > 0; --i) text += letters[random() % letters.size()];
        if (pattern.find('^') != pattern.npos && text.find('\r') != text.npos) continue;  // Checked above.
        GRegex *re = g_regex_new(pattern.c_str(), GRegexCompileFlags(G_REGEX_MULTILINE | G_REGEX_NEWLINE_ANYCRLF), G_REGEX_MATCH_NOTEMPTY, nullptr);
        if (!re) continue;
        std::string theirs, ours;
        GMatchInfo *info = nullptr;
        for (g_regex_match(re, text.c_str(), GRegexMatchFlags(0), &info); g_match_info_matches(info); g_match_info_next(info, nullptr)) {
            int a = 0, z = 0;
            g_match_info_fetch_pos(info, 0, &a, &z);
            theirs += std::to_string(a) + "-" + std::to_string(z) + " ";
        }
        g_match_info_free(info);
        g_regex_unref(re);
        const Pattern p(pattern, true, true, false);
        Finder f(p, round % 2);
        for (size_t pos = 0; f.first(text, pos, {}, Finder::Empty::Never) == Finder::Result::Found; pos = f.to())
            ours += std::to_string(f.from()) + "-" + std::to_string(f.to()) + " ";
        if (ours != theirs) std::fprintf(stderr, "pattern %s in %s: %s, not %s\n", pattern.c_str(), text.c_str(), ours.c_str(), theirs.c_str());
        CHECK(ours == theirs);
        ++compared;
    }
    CHECK(compared > 3000);
}

// Whatever allocation fails, the scan ends, says so and can go on later.
void test_index_memory(const fs::path &dir) {
    const fs::path proj = dir / "starved";
    for (int d = 0; d < 6; ++d) {
        for (int f = 0; f < 20; ++f) touch(proj / ("folder with a long name " + std::to_string(d)) / ("file with a long name " + std::to_string(f) + ".py"));
        touch(proj / ("folder with a long name " + std::to_string(d)) / ".gitignore", "*.tmp\n");
    }
    may_fail = false;
    int part = 0, whole = 0;
    for (long left = 0; left < 20000 && whole < 3; left += left < 300 ? 1 : left / 20) {
        ProjectIndex index(proj, ProjectFilter::defaults(), [](const SnapshotPtr &) {});
        while (index.scanning()) g_usleep(20);
        const auto before = index.snapshot();
        CHECK(before && before->complete && before->files == 126);
        allocations_left = left;
        index.rescan();
        const gint64 until = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
        while (index.scanning() && g_get_monotonic_time() < until) g_usleep(20);
        const bool failed = allocations_left <= 0;
        allocations_left = -1;
        CHECK(!index.scanning());
        const auto after = index.snapshot();
        // What was listed before stays whole.
        CHECK(after && after->complete && after->files == 126 && (failed || !after->starved));
        failed ? ++part : ++whole;
        index.rescan();
        while (index.scanning()) g_usleep(20);
        CHECK(index.snapshot()->files == 126 && !index.snapshot()->starved);
    }
    CHECK(part > 100 && whole == 3);
    // The first list of a folder may be a part of it.
    allocations_left = 200;
    ProjectIndex index(proj, ProjectFilter::defaults(), [](const SnapshotPtr &) {});
    while (index.scanning()) g_usleep(20);
    allocations_left = -1;
    CHECK(!index.snapshot() || !index.snapshot()->complete || index.snapshot()->starved || index.snapshot()->files == 126);
    may_fail = true;
}

void test_search(const fs::path &dir) {
    const fs::path root = dir / "search";
    touch(root / "a.py", "def foo():\n    return foo_bar\n");
    touch(root / "b.txt", "nothing\r\nFOO\r\n");
    touch(root / "c.bin", std::string("foo\0bar", 7));
    touch(root / "d.txt", "\xef\xbb\xbf" "foo first\n");
    std::vector<TextSearch::Source> sources{{"a.py", nullptr}, {"b.txt", nullptr}, {"c.bin", nullptr}, {"d.txt", nullptr}};
    SearchOptions o;
    o.pattern = "foo";
    auto found = run_search(root, sources, o);
    CHECK(found.size() == 3);
    if (found.size() == 3) {
        CHECK(found[0].path == "a.py" && found[0].matches == 2 && found[0].lines.size() == 2);
        CHECK(found[0].lines[1].line == 1 && found[0].lines[1].matches[0].column == 11);
        CHECK(found[0].lines[1].text == "    return foo_bar");
        CHECK(found[1].path == "b.txt" && found[1].lines[0].line == 1 && found[1].lines[0].text == "FOO");
        CHECK(found[2].path == "d.txt" && found[2].lines[0].matches[0].column == 0);  // After the BOM.
        CHECK(found[0].stamp.exists && found[0].stamp.size == 30);
    }
    o.case_sensitive = true;
    found = run_search(root, sources, o);
    CHECK(found.size() == 2 && found[0].matches == 2);
    o.case_sensitive = false;
    o.whole_word = true;
    found = run_search(root, sources, o);
    CHECK(found.size() == 3 && found[0].matches == 1 && found[1].matches == 1);
    // Many matches in one line, which may be the whole file.
    {
        std::string line = "\n\xc3\xa9";
        for (int i = 0; i < 400000; ++i) line += "foo, ";
        touch(root / "long.txt", line + "end\r\nfoo\n");
        SearchOptions many;
        many.pattern = "foo";
        many.max_matches = 1000000;
        for (const bool regex : {false, true}) {
            many.regex = regex;
            const gint64 began = g_get_monotonic_time();
            const auto all = run_search(root, {{"long.txt", nullptr}}, many);
            const gint64 took = g_get_monotonic_time() - began;
            CHECK(all.size() == 1 && all[0].matches == 400001 && all[0].lines.size() == 2);
            if (all.size() == 1 && all[0].lines.size() == 2) {
                CHECK(all[0].lines[0].line == 1 && all[0].lines[0].start == 1 && all[0].lines[0].matches[399999].column == 2 + 399999 * 5);
                CHECK(all[0].lines[1].line == 2 && all[0].lines[1].text == "foo" && all[0].lines[1].matches[0].column == 0);
            }
            CHECK(took < 3 * G_USEC_PER_SEC);
        }
    }
    // Regex replacements are expanded per match.
    SearchOptions r;
    r.pattern = "f(o+)_?(\\w*)";
    r.regex = true;
    r.replace = true;
    r.replacement = "g\\1<\\2>";
    found = run_search(root, {{"a.py", nullptr}}, r);
    CHECK(found.size() == 1 && found[0].matches == 2);
    if (found.size() == 1 && found[0].lines.size() == 2) {
        CHECK(found[0].lines[0].matches[0].replacement == "goo<>");
        CHECK(found[0].lines[1].matches[0].text == "foo_bar");
        CHECK(found[0].lines[1].matches[0].replacement == "goo<bar>");
    }
    // Lines that a replacement joins are told as one, up to where the last of them ends.
    touch(root / "join.txt", "read the\r\nmanual, the\r\nmanual now.\r\nthe end\n");
    r.pattern = "the\\r?\\nmanual";
    r.replacement = "the guide";
    r.context = 1;
    found = run_search(root, {{"join.txt", nullptr}}, r);
    CHECK(found.size() == 1 && found[0].matches == 2 && found[0].lines.size() == 4);
    if (found.size() == 1 && found[0].lines.size() == 4) {
        const auto &lines = found[0].lines;
        CHECK(lines[0].last == 2 && !lines[0].joined && lines[0].matches[0].after == ", ");
        CHECK(lines[1].line == 1 && lines[1].joined && lines[1].matches[0].after == " now.");
        CHECK(lines[2].line == 2 && lines[2].matches.empty() && lines[3].line == 3 && lines[3].text == "the end");
    }
    // A line end that stays one leaves the next line out.
    r.pattern = "now\\.\\r?\\n";
    r.replacement = "then\\n";
    found = run_search(root, {{"join.txt", nullptr}}, r);
    CHECK(found.size() == 1 && found[0].lines[1].line == 2 && found[0].lines[1].last == 0 && found[0].lines[1].matches[0].after.empty());
    r.context = 0;
    // What is typed is what is written, unless regular expressions are on.
    for (const char *typed : {"\\section", "\\textbf", "\\usepackage", "\\label", "\\1", "\\\\", "C:\\new", "tail\\", ""})
        for (int toggles = 0; toggles < 4; ++toggles) {
            SearchOptions plain;
            plain.pattern = "foo";
            plain.case_sensitive = toggles & 1;
            plain.whole_word = toggles & 2;
            plain.replace = true;
            plain.replacement = typed;
            found = run_search(root, {{"a.py", nullptr}}, plain);
            CHECK(found.size() == 1 && found[0].lines[0].matches[0].replacement == typed);
        }
    std::string error;
    r.pattern = "(f)(?<rest>o+)";
    for (const char *right : {"\\1", "\\2\\1", "\\0", "\\g<rest>", "\\g<2>", "\\\\section", "\\n", ""}) {
        r.replacement = right;
        CHECK(run_search(root, {{"a.py", nullptr}}, r, &error).size() == 1 && error.empty());
    }
    for (const char *wrong : {"\\section", "\\cite{\\1}", "tail\\", "\\3", "\\12", "\\g<none>", "\\g<3>"}) {
        r.replacement = wrong;
        r.find_only = false;
        CHECK(run_search(root, {{"a.py", nullptr}}, r, &error).empty() && error.starts_with("Replacement: "));
        r.find_only = true;  // Only looking, with that still in the field.
        CHECK(run_search(root, {{"a.py", nullptr}}, r, &error).size() == 1 && error.empty());
    }
    r.replacement = "x";
    // The engine gives up in one file, and another cannot be read.
    touch(root / "hard.txt", "ab=1\n" + std::string(40, 'a') + "\ncd=2\n");
    touch(root / "locked.txt", "ab=1\n");
    ::chmod((root / "locked.txt").c_str(), 0000);
    {
        SearchOptions hard;
        hard.pattern = "(\\w+)+=";
        hard.regex = true;
        TextSearch search(root, {{"locked.txt", nullptr}, {"hard.txt", nullptr}, {"gone.txt", nullptr}, {"c.bin", nullptr}}, hard);
        std::vector<SearchFile> out;
        for (int i = 0; i < 10000 && !search.take(out); ++i) g_usleep(1000);
        const auto trouble = search.trouble();
        CHECK(out.size() == (::geteuid() ? 1u : 2u) && trouble.partial == 1 && trouble.example == "hard.txt" && !trouble.reason.empty());
        CHECK(trouble.unread == (::geteuid() ? 1u : 0u) && search.skipped() == 1);
    }
    r.pattern = "(unclosed";
    run_search(root, {{"a.py", nullptr}}, r, &error);
    CHECK(!error.empty());
    // Unsaved text replaces the disk version.
    auto text = std::make_shared<const std::string>("foo foo\nfoo\n");
    o.whole_word = false;
    found = run_search(root, {{"a.py", text}}, o);
    CHECK(found.size() == 1 && found[0].buffer && found[0].matches == 3 && found[0].lines.size() == 2);
    // Long lines are cut around the match.
    touch(root / "long.txt", std::string(1000, 'x') + "foo" + std::string(1000, 'y') + "\n");
    found = run_search(root, {{"long.txt", nullptr}}, o);
    CHECK(found.size() == 1 && found[0].lines[0].text.size() <= 300 && found[0].lines[0].shown_from == 920);
    // The match limit stops the search.
    o.max_matches = 2;
    TextSearch limited(root, {{"a.py", nullptr}, {"b.txt", nullptr}, {"d.txt", nullptr}}, o);
    std::vector<SearchFile> some;
    for (int i = 0; i < 5000 && !limited.take(some); ++i) g_usleep(1000);
    CHECK(limited.limited());
    // Cancelling a large search finishes promptly.
    std::vector<TextSearch::Source> many;
    for (int i = 0; i < 20000; ++i) many.push_back({i % 2 ? "a.py" : "b.txt", nullptr});
    o.max_matches = 1000000;
    TextSearch big(root, many, o);
    big.cancel();
    std::vector<SearchFile> partial;
    const gint64 began = g_get_monotonic_time();
    while (!big.take(partial)) g_usleep(500);
    CHECK(big.cancelled() && g_get_monotonic_time() - began < 2000000);

    WhereFilter where("*.py, -build/, -*_test.py");
    CHECK(where.accepts("a.py") && where.accepts("src/x/a.py"));
    CHECK(!where.accepts("build/a.py") && !where.accepts("src/build/a.py"));
    CHECK(!where.accepts("b.txt") && !where.accepts("src/a_test.py"));
    WhereFilter folder("src, -src/vendor/");
    CHECK(folder.accepts("src/a.txt") && !folder.accepts("lib/a.txt") && !folder.accepts("src/vendor/a.txt"));
    CHECK(WhereFilter("<open files>").open_files);
    // Folders and globs together: in one of the folders and matching a glob.
    WhereFilter both("src/, *.py, -old/");
    CHECK(both.accepts("src/a.py") && !both.accepts("src/a.txt") && !both.accepts("lib/a.py") && !both.accepts("src/old/a.py"));
    // Absolute folders: inside the project, outside it, and not there.
    const fs::path project = root / "where";
    fs::create_directories(project / "src");
    fs::create_directories(project / "data [1]");
    touch(project / "README.md", "x\n");
    touch(root / "elsewhere/one.py", "x\n");
    const fs::path out = (root / "elsewhere").lexically_normal();
    WhereFilter places((project / "src").string() + "/, " + out.string() + ", /src, /nowhere, *.py", project);
    CHECK(places.folders.empty() && places.inside == std::vector<std::string>(2, (project / "src").string()));
    // Named by its place a folder is that one alone, and by its name any of that name.
    const std::string top = project.string(), added = (root / "added").string();
    for (const std::string &one : {top + "/src", top + "/src/", std::string("./src/"), std::string("/src")}) {
        const WhereFilter exact(one, project), but("-" + one, project);
        CHECK(exact.whole_project() && exact.accepts("src/a.py", top) && exact.accepts("src/x/a.py", top));
        CHECK(!exact.accepts("examples/src/a.py", top) && !exact.accepts("src2/a.py", top) && !exact.accepts("src/a.py", added));
        CHECK(!but.accepts("src/a.py", top) && but.accepts("examples/src/a.py", top) && but.accepts("src/a.py", added));
    }
    CHECK(WhereFilter("src/", project).accepts("examples/src/a.py", top) && WhereFilter("src/", project).accepts("src/a.py", added));
    CHECK(WhereFilter("./data [1]/", project).accepts("data [1]/a", top) && !WhereFilter("./data [1]/", project).accepts("data 1/a", top));
    CHECK(WhereFilter("./src/, *.py", project).accepts("src/a.py", top) && !WhereFilter("./src/, *.py", project).accepts("src/a.txt", top));
    // Also the first folder of several, and what is not there is said and not looked for elsewhere.
    for (const std::string &one : {top, top + "/", std::string("./")}) {
        const WhereFilter exact(one, project);
        CHECK(exact.whole_project() && !exact.project && exact.accepts("src/a.py", top) && !exact.accepts("src/a.py", added) && !exact.accepts(added + "/a.py"));
    }
    for (const std::string gone : {"./gone/", "./gone.md", "./src/gone.py"}) {
        const WhereFilter none(gone, project), but("-" + gone, project), homeless(gone);
        CHECK(none.missing == std::vector<std::string>{gone} && none.include.empty() && none.folders.empty());
        CHECK(homeless.missing == std::vector<std::string>{gone});
        CHECK(but.missing.empty() && but.exclude.empty() && but.accepts("a/gone/x", top) && but.accepts("a/gone.md", top));
    }
    CHECK(WhereFilter("./*.py", project).accepts("a.py", top) && !WhereFilter("./*.py", project).accepts("src/a.py", top));
    CHECK(WhereFilter("./s*/", project).accepts("src/a.py", top) && !WhereFilter("./s*/", project).accepts("x/src/a.py", top));
    CHECK(WhereFilter("*.py", project).accepts("src/a.py", top) && !WhereFilter("-./*.py", project).accepts("a.py", top));
    const WhereFilter readme(top + "/README.md", project);
    CHECK(!readme.whole_project() && readme.places == std::vector<fs::path>{project / "README.md"});
    CHECK(!WhereFilter("~/x, -" + out.string() + "/one.py", project).matches("one.py", out.string()));
    CHECK(places.places == std::vector<fs::path>{out} && places.missing == std::vector<std::string>{"/nowhere"});
    CHECK(places.whole_project() && places.matches("one.py") && !places.matches("one.txt"));
    WhereFilter outside(out.string());
    CHECK(!outside.whole_project() && WhereFilter(out.string() + ", <open folders>").whole_project());
    CHECK(WhereFilter("~/").places == std::vector<fs::path>{fs::path(g_get_home_dir()).lexically_normal()});
    // Lines around the matches, each once, with the matches marked.
    SearchOptions near;
    near.pattern = "hit";
    near.context = 2;
    found = run_search(root, {{"x", std::make_shared<const std::string>("a\nb\nc\nhit 1\nd\nhit 2\ne\nf\ng\nh\ni\nhit 3")}}, near);
    std::string shown;
    if (found.size() == 1)
        for (const auto &l : found[0].lines) shown += std::to_string(l.line) + (l.matches.empty() ? " " : ":") + l.text + ";";
    CHECK(shown == "1 b;2 c;3:hit 1;4 d;5:hit 2;6 e;7 f;9 h;10 i;11:hit 3;");
}
}  // namespace

void test_json() {
    using json::Value;
    Value v;
    std::string error;
    CHECK(json::parse(R"({"a": [1, 2.5, -3e2, true, false, null], "s": "x\"\\\n\u00e9\ud83d\ude00", "o": {}})", v,
                      &error));
    CHECK(v.is_object() && v["a"].size() == 6);
    CHECK(v["a"][0].integer() == 1 && v["a"][1].number() == 2.5 && v["a"][2].integer() == -300);
    CHECK(v["a"][3].boolean() && !v["a"][4].boolean(true) && v["a"][5].is_null());
    CHECK(v["s"].str() == "x\"\\\n\xc3\xa9\xf0\x9f\x98\x80");
    CHECK(v["o"].is_object() && v["o"].size() == 0);
    // Missing keys and wrong types give a shared null and fallbacks.
    CHECK(v["missing"]["deeper"][3].is_null() && v["s"].integer(7) == 7 && v["a"].str().empty());
    // Writing escapes control characters and round-trips.
    Value out = Value::object({{"id", 3}, {"text", "tab\there\x01"}, {"big", int64_t(1) << 40}});
    out.set("id", 4);
    Value &list = out.set("list", Value::array());
    list.push("x").s += "y";
    const std::string text = json::write(out);
    CHECK(text == R"({"id":4,"text":"tab\there\u0001","big":1099511627776,"list":["xy"]})");
    Value back;
    CHECK(json::parse(text, back) && json::write(back) == text);
    // Malformed input and deep nesting are rejected.
    for (const char *bad : {"", "{", "[1,]", "{\"a\" 1}", "tru", "1 2", "\"\x01\""})
        CHECK(!json::parse(bad, back));
    // An unpaired surrogate becomes U+FFFD rather than failing the whole message.
    CHECK(json::parse("\"a\\ud800b\"", back) && back.str() == "a\xef\xbf\xbd" "b");
    CHECK(!json::parse(std::string(600, '[') + std::string(600, ']'), back));
    CHECK(json::parse(std::string(100, '[') + std::string(100, ']'), back));
}

void test_utf16() {
    const std::string text = "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80z";  // a é € 😀 z
    CHECK(utf16_units(text.data(), text.size()) == 6);
    CHECK(utf16_units(text.data(), 3) == 2);
    CHECK(utf16_units(text.data(), 10) == 5);
    CHECK(utf16_units(text.data(), 0) == 0);
    CHECK(uri_path(file_uri("/tmp/a b/é.py")) == "/tmp/a b/é.py");
    CHECK(file_uri("/tmp/a b/x.py") == "file:///tmp/a%20b/x.py");
    CHECK(uri_path("untitled:1").empty());
}

std::string fixture(const char *name) {
    return read(fs::path(STC_SOURCE_DIR) / "tests/fixtures/tex" / name);
}

void test_tex_scan() {
    using namespace tex;
    const auto f = scan("% !TEX root = ../main.tex\n"
                        "%  !tex TS-program = LuaLaTeX\n"
                        "\\documentclass[a4paper]{article} % \\input{commented}\n"
                        "\\usepackage[style=numeric, backend = bibtex]{biblatex}\n"
                        "100\\% done \\input{source files/ch 1} \\include{ch2}\n"
                        "\\input plain\n"
                        "\\subfile{parts/a.tex}\\import{dir}{b}\\subimport*{sub/}{c.tex}\n"
                        "\\section{A}\\label{ sec:a }\n"
                        "\\bibliography{refs, more}\\addbibresource{\"x y.bib\"}\n"
                        "\\newtheorem{lemma}{Lemma}\\newenvironment{proofsketch}{}{}\n"
                        "\\\\input{not} \\inputx{no}\n");
    CHECK(f.document && f.magic_root == "../main.tex" && f.magic_program == "lualatex");
    CHECK(f.biblatex && f.bib_backend == "bibtex");
    CHECK(f.includes.size() == 6);
    if (f.includes.size() == 6) {
        CHECK(f.includes[0].name == "source files/ch 1" && f.includes[0].kind == IncludeKind::Input &&
              f.includes[0].line == 4);
        CHECK(f.includes[1].name == "ch2" && f.includes[1].kind == IncludeKind::Include);
        CHECK(f.includes[2].name == "plain" && f.includes[2].line == 5);
        CHECK(f.includes[3].name == "parts/a.tex" && f.includes[3].kind == IncludeKind::Subfile);
        CHECK(f.includes[4].name == "dir/b" && f.includes[4].kind == IncludeKind::Import);
        CHECK(f.includes[5].name == "sub/c.tex");
    }
    CHECK(f.labels.size() == 1 && f.labels[0].key == "sec:a" && f.labels[0].line == 7);
    CHECK((f.bibliographies == std::vector<std::string>{"refs", "more", "x y.bib"}));
    CHECK((f.environments == std::vector<std::string>{"lemma", "proofsketch"}));
    CHECK(!scan("% \\documentclass{article}\n").document);
    CHECK(scan("\\usepackage{biblatex}").bib_backend == "biber");
    const std::vector<std::string> loaded{"mine.cls", "a.sty", "styles/b.sty", "c.sty"};
    CHECK(loaded_packages("\\documentclass[\n  12pt, % \\usepackage{no}\n]{mine}\n% \\usepackage{old}\n\\usepackage {a,\n styles/b}\\\\usepackage{x\n\\RequirePackage{c}[2020/01/01]\\usepackage") == loaded);
    CHECK(strip_comment("a\\%b%c") == "a\\%b" && strip_comment("a\\\\%c") == "a\\\\");

    const auto entries = scan_bib("@Comment{ignored, author = {X}}\n"
                                  "@string{acm = \"ACM\"}\n"
                                  "@Book{knuth84,\n  author = {Donald E. {Knuth}},\n  title = \"The {\\TeX}book\",\n"
                                  "  year = 1984,\n}\n"
                                  "@article( broken ,\n  author = {A. Author}\n  title = {Missing comma},\n"
                                  "  date = {2020-01-02})\n"
                                  "email@example.org\n");
    CHECK(entries.size() == 2);
    if (entries.size() == 2) {
        CHECK(entries[0].key == "knuth84" && entries[0].type == "book" && entries[0].line == 2);
        CHECK(entries[0].author == "Donald E. Knuth" && entries[0].title == "The \\TeXbook" && entries[0].year == "1984");
        CHECK(entries[1].key == "broken" && entries[1].line == 7 && entries[1].year == "2020");
    }
}

void test_tex_graph() {
    using namespace tex;
    const std::map<fs::path, std::string> files = {
        {"/p/main.tex", "\\documentclass{book}\\input{source files/ch0}\\include{ch1}\\input{missing}\n"},
        {"/p/source files/ch0.tex", "\\input{source files/ch0}\\subfile{../sub/s}\n"},  // A cycle to itself.
        {"/p/ch1.tex", "\\import{deep/}{d}\n"},
        {"/p/deep/d.tex", "\\input{source files/ch0.tex}\n"},  // Already seen: not a cycle.
        {"/p/sub/s.tex", "x"},
    };
    auto reader = [&](const fs::path &p) -> std::optional<std::string> {
        auto it = files.find(p);
        if (it == files.end()) return std::nullopt;
        return it->second;
    };
    const Graph g = include_graph("/p/main.tex", reader);
    CHECK((g.files == std::vector<fs::path>{"/p/main.tex", "/p/source files/ch0.tex", "/p/sub/s.tex", "/p/ch1.tex",
                                            "/p/deep/d.tex"}));
    CHECK(g.cycle && g.missing == std::vector<std::string>{"missing"});
    // \input resolves against the root folder before the including file's.
    const auto c = include_candidates({IncludeKind::Input, "x", 0}, "/p/a", "/p");
    CHECK((c == std::vector<fs::path>{"/p/x.tex", "/p/a/x.tex", "/p/x", "/p/a/x"}));
    const auto s = include_candidates({IncludeKind::Subfile, "x.tex", 0}, "/p/a", "/p");
    CHECK((s == std::vector<fs::path>{"/p/a/x.tex"}));
}

const tex::Problem *find_problem(const std::vector<tex::Problem> &problems, std::string_view text) {
    for (const auto &p : problems)
        if (p.message.find(text) != std::string::npos) return &p;
    return nullptr;
}

void test_tex_log() {
    using namespace tex;
    // A runaway \textbf in an \input chapter: TeX reports it where the file ended.
    auto problems = parse_log(fixture("runaway.log"));
    auto p = find_problem(problems, "File ended while scanning use of \\textbf");
    CHECK(p && p->file == "main.tex" && p->line == 5 && p->severity == 1);
    CHECK(p && p->context.find("l.5 \\input{source files/chapter00.tex}") != std::string::npos);
    p = find_problem(problems, "Overfull \\hbox (117.25098pt too wide)");
    CHECK(p && p->file == "source files/chapter01.tex" && p->line == 3 && p->severity == 3);
    p = find_problem(problems, "Reference `sec:missing' on page 3 undefined");
    CHECK(p && p->file == "main.tex" && p->line == 7 && p->severity == 2 && p->message.back() != '.');
    p = find_problem(problems, "Citation `nokey'");
    CHECK(p && p->file == "main.tex" && p->line == 7);
    p = find_problem(problems, "Label(s) may have changed. Rerun");
    CHECK(p && p->line == 0 && p->severity == 2);
    // Only real problems: the box contents and error help are not reported.
    CHECK(!find_problem(problems, "AVeryLongWord") && !find_problem(problems, "forgotten"));
    int errors = 0;
    for (const auto &q : problems) errors += q.severity == 1;
    CHECK(errors == 1);

    // A number too large for a line is none.
    problems = parse_log("./a.tex:99999999999999999999: Odd.\n\n! Odd too.\nl.99999999999999999999 x\n");
    CHECK(problems.size() == 2 && problems[0].line == 0 && problems[1].line == 0);

    problems = parse_log(fixture("undefined.log"));
    p = find_problem(problems, "Undefined control sequence");
    CHECK(p && p->file == "source files/chapter00.tex" && p->line == 4 && p->context.find("l.4 Now \\undefinedmacro") == 0);

    // Without -file-line-error: "! " errors take the open file and the l. line.
    problems = parse_log("(./main.tex (/usr/share/a.sty) (\"./my dir/c h.tex\"\n"
                         "! Missing $ inserted.\n<inserted text>\n$\nl.12 a_\n             b\n\n"
                         "Package hyperref Warning: Token not allowed in a PDF string (Unicode):\n"
                         "(hyperref)                removing `math shift' on input line 3.\n\n"
                         ") [1] (./x.aux))\n"
                         "LaTeX Font Warning: Font shape `OT1/cmr/m/sl' undefined\n"
                         "(Font)              using `OT1/cmr/m/n' instead on input line 9.\n");
    p = find_problem(problems, "Missing $ inserted");
    CHECK(p && p->file == "my dir/c h.tex" && p->line == 12);
    p = find_problem(problems, "Token not allowed");
    CHECK(p && p->file == "my dir/c h.tex" && p->line == 3 && p->message.find("removing `math shift'") != std::string::npos);
    p = find_problem(problems, "Font shape");
    CHECK(p && p->severity == 3 && p->file.empty() && p->line == 9);

    problems = parse_blg(fixture("broken.blg"));
    p = find_problem(problems, "White space in argument");
    CHECK(p && p->file == "main.aux" && p->line == 4 && p->severity == 1);
    p = find_problem(problems, "I was expecting a `,' or a `}'");
    CHECK(p && p->file == "refs.bib" && p->line == 8 && p->severity == 1);
    p = find_problem(problems, "I didn't find a database entry for \"nokey\"");
    CHECK(p && p->severity == 2);
    CHECK(problems.size() == 4);
    problems = parse_blg("[52] Utils.pm:418> WARN - Duplicate entry key 'a' in file 'refs.bib', skipping ...\n"
                         "[60] Biber.pm:140> ERROR - Cannot find 'refs.bib'!\n");
    CHECK(problems.size() == 2 && problems[0].severity == 2 && problems[1].message == "Cannot find 'refs.bib'!");
}

std::vector<std::string> words_of(std::string_view line, const std::vector<bool> &skip = {}) {
    std::vector<std::string> out;
    for (const auto &w : tex::prose_words(line, skip)) out.emplace_back(line.substr(w.start, w.length));
    return out;
}

void test_prose() {
    using V = std::vector<std::string>;
    CHECK((words_of("Teh \\textbf{quick} fox, see \\cite[p.~3]{knuth84,lamport} and \\ref{sec:intro}.") ==
           V{"Teh", "quick", "fox", "see", "and"}));
    CHECK((words_of("\\begin{figure}[htbp] Caption text % a comment wrod") == V{"Caption", "text"}));
    CHECK((words_of("Math $x_i + \\alpha$ here, 10pt and \\\\[2pt] then") == V{"Math", "here", "and", "then"}));
    CHECK((words_of("NASA uses LaTeX and don't l’homme café naïve") == V{"uses", "and", "don't", "l’homme", "café", "naïve"}));
    CHECK((words_of("caf\\'e and \\verb|xyzzy| or \\url{http://ex.org} end") == V{"and", "or", "end"}));
    CHECK((words_of("\\newcommand{\\foo}{bar baz}") == V{}));
    CHECK((words_of("A \\href{http://x.org}{linked text} a_b x@y") == V{"linked", "text"}));
    CHECK((words_of("50\\% done") == V{"done"}));
    // Bytes the lexer marked are skipped, and $ is then left to it.
    std::vector<bool> skip(20, false);
    for (size_t i = 6; i < 11; ++i) skip[i] = true;
    CHECK((words_of("alpha bravo charlie", skip) == V{"alpha", "charlie"}));
}

std::string prose_of(std::string_view text, prose::Kind kind) {
    std::string out;
    for (const auto &w : prose::words(text, kind)) out += (out.empty() ? "" : " ") + std::string(text.substr(w.start, w.length));
    return out;
}

void test_prose_kinds() {
    using prose::Kind;
    auto check = [](std::string_view text, Kind kind, const std::string &want) {
        const std::string got = prose_of(text, kind);
        if (got == want) return;
        std::fprintf(stderr, "prose of:\n%s\ngave: %s\nnot:  %s\n", std::string(text).c_str(), got.c_str(), want.c_str());
        ++failures;
    };
    check("Teh ñandú, and/or don't see http://x.org/abc, me@x.org, src/a/b.py or main.cpp.\nRun `teh code` with --verbose -v KEY=val end", Kind::Plain,
          "Teh ñandú and or don't see or Run with end");
    // LaTeX across lines.
    check("\\documentclass[a4paper,\n  twoside]{artcl}\n% !TEX spellcheck = es_ES\nSee $a +\n b$ and \\$5 costs % commnt\n"
          "\\begin{align*}\n x &= yy \\text{wrod}\n\\end{align*}\nAfter \\[ zz \\] it \\cite{one,\n two} ends.\n"
          "\\newcommand{\\foo}[2]{%\n  bodyy text}\nMore \\verb|co$de| done.\n\\begin{verbatim}\n$ hidden\n\\end{verbatim}\nLast $stray\n\nnext",
          Kind::LaTeX, "See and costs After it ends More done Last stray next");
    CHECK(tex::spell_language("\\x\n% !TeX spellcheck = de-DE \n") == "de-DE" && tex::spell_language("spellcheck = x").empty());
    check("---\ntitle: xx\n---\n# Headng one\n\nSome `code` and [link txt](http://a.b/cc \"titel here\") <b class=\"zz\">bold</b> &nbsp; $x_1 yy$.\n\n"
          "```python\nimprt os\n```\n\n    indented code\n\n- item one\n\n    more of itt\n\n[ref]: http://zz.yy\n$$\nmath aa\n$$\nend\n",
          Kind::Markdown, "Headng one Some and link txt titel here bold item one more of itt end");
    check(".. _some_target:\n\nTitel here\n==========\n\nUse :ref:`other txt <there>` or ``litral`` and `a linkk <http://x.org/ab>`_, see name_ and *emphasised* txt.\n\n"
          ".. note:: Read thiss.\n\n.. image:: pic.png\n   :alt: some valu\n\n.. a commnt\n\n.. code-block:: python\n\n   imprt os\n\nLast oen::\n\n   raww\n",
          Kind::Rst, "Titel here Use or and linkk see and emphasised txt Read thiss Last oen");
    check("#!/usr/bin/env python\n\"\"\"Modul docstring with `code`.\n\n>>> doctest here\n:param widht: the widthh\n\"\"\"\nimport os  # noqa: F401\n"
          "def area(widht, h):\n    '''Retuns the area of widht.'''\n    s = \"not checkd\"\n    # A coment about area and foo.bar(x)\n"
          "    # s = widht * h\n    # print(widht)\n    return widht * h  # teh result  # type: ignore\nx = \"\"\"sql txt\"\"\"\ncall(\n    \"argment\",\n)\n",
          Kind::Python, "Modul with the widthh Retuns the of coment about and teh result");
}

void test_spelling(const fs::path &dir) {
    const fs::path bundled = fs::path(STC_SOURCE_DIR) / "data/dictionaries", mine = dir / "dictionaries";
    fs::create_directories(mine / "Klingon");
    // Latin-1, as many older dictionaries are, and one folder down as in a Sublime package.
    write(mine / "Klingon/Klingon (Qo'noS).aff", "SET ISO8859-1\nSFX S Y 1\nSFX S 0 s .\n");
    write(mine / "Klingon/Klingon (Qo'noS).dic", "2\nzz\xf1or/S\nqapla\n");
    write(mine / "hyph_en.dic", "UTF-8\n");
    write(mine / "alone.dic", "1\nword\n");
    const std::vector<fs::path> folders{mine, bundled, dir / "none"};
    const auto all = find_dictionaries(folders);
    CHECK(all.size() == 3 && all[0].name == "Klingon (Qo'noS)" && all[1].name == "en_US" && all[2].name == "es_ES");
    CHECK(dictionary_named(all, "es-AR") == &all[2] && dictionary_named(all, "en") == &all[1] && dictionary_named(all, "EN-us") == &all[1]);
    CHECK(!dictionary_named(all, "xx_NOPE") && !dictionary_named(all, ""));
    CHECK(spoken_language("es_AR") == "Spanish" && spoken_language("Klingon").empty());

    Spelling spelling(folders);
    std::string text = "The quikc brown fox salta sobre la habitacion y zzñors";
    const std::vector<std::string> both{"en_US", "es_ES"};
    auto wrong = [&](const std::vector<std::string> &names) {
        std::string out;
        const auto result = spelling.check(text, prose::words(text, prose::Kind::Plain), names);
        if (!result.problem.empty()) out = "! ";
        for (const auto &w : result.wrong) out += text.substr(w.start, w.length) + " ";
        return out;
    };
    if (spelling.check(text, prose::words(text, prose::Kind::Plain), both).problem.starts_with("Spelling needs")) {
        std::fprintf(stderr, "note: spelling checks skipped: there is no Hunspell library\n");
        return;
    }
    CHECK(wrong(both) == "quikc habitacion zzñors ");
    CHECK(wrong({"en_US"}).starts_with("quikc salta sobre "));
    CHECK(wrong({"en_US", "es_ES", "Klingon (Qo'noS)"}) == "quikc habitacion ");
    CHECK(wrong({"en_US", "es_ES", "xx_NOPE"}) == "! quikc habitacion zzñors ");
    CHECK(wrong({}).empty());
    // The language around the word decides which suggestions come first.
    auto first = spelling.suggest("habitacion", "", "sobre la mesa hay una habitacion grande", both);
    CHECK(!first.empty() && first[0] == "habitación");
    first = spelling.suggest("teh", "", "this is teh end of the story", both);
    CHECK(!first.empty() && first[0] == "the" && first.size() <= 12);
    first = spelling.suggest("zznor", "", "", {"Klingon (Qo'noS)"});
    CHECK(!first.empty() && first[0] == "zzñor");
    spelling.accept({"quikc", "habitacion"});
    CHECK(wrong(both) == "zzñors ");
    spelling.accept({"zzñors"});  // In place of those before.
    CHECK(wrong(both) != "" && wrong(both).find("quikc") != std::string::npos && wrong(both).find("zzñors") == std::string::npos);
    spelling.accept({"quikc", "habitacion"});
    // One that comes later is found after look_again.
    write(mine / "xx_NOPE.aff", "SET UTF-8\n");
    write(mine / "xx_NOPE.dic", "1\nzzñors\n");
    CHECK(wrong({"en_US", "es_ES", "xx_NOPE"}) == "! zzñors ");
    spelling.look_again();
    CHECK(wrong({"en_US", "es_ES", "xx_NOPE"}).empty());
}

void test_git(const fs::path &dir) {
    using namespace std::literals;
    const git::Status two = git::parse_status(("# branch.oid 1234567890abcdef\0# branch.head develop\0# branch.upstream origin/develop\0# branch.ab +0 -0\0"
                                              "1 .M N... 100644 100644 100644 aa bb sub/a b.py\0002 R. N... 100644 100644 100644 aa bb R100 new\0001 old\0? c/\0! ignored\0"
                                              "1 A. N... 000000 100644 100644 00 bb added\0u UU N... 100644 100644 100644 100644 aa bb cc both\0"sv));
    CHECK(two.branch == "develop" && two.changes == 5 && two.counted && !two.detached);
    const decltype(two.files) want{{"added", 'N'}, {"both", '!'}, {"c/", 'N'}, {"new", 'M'}, {"sub/a b.py", 'M'}};
    CHECK(two.files == want);
    const git::Status loose = git::parse_status(("# branch.oid 1234567890abcdef\0# branch.head (detached)\0"sv));
    CHECK(loose.branch == "1234567" && loose.detached && !loose.changes);
    CHECK(git::top_of(dir).empty() && git::status(dir).top.empty());
    if (find_on_path("git").empty()) return;
    const fs::path repo = dir / "repo with space";
    fs::create_directories(repo / "sub");
    const std::string in = "cd '" + repo.string() + "' && export HOME='" + dir.string() + "' && ";
    auto sh = [&](const std::string &line) { return std::system((in + line).c_str()) == 0; };
    CHECK(sh("git init -q -b first . && git config user.name n && git config user.email e@x"));
    git::Status now = git::status(repo / "sub");
    CHECK(now.branch == "first" && now.changes == 0 && now.top == fs::canonical(repo));
    write(repo / "a.txt", "one\n");
    write(repo / "sub/b.txt", "two\n");
    CHECK(git::status(repo).changes == 2);
    CHECK((git::status(repo / "sub").files == decltype(now.files){{"a.txt", 'N'}, {"sub/", 'N'}}));
    CHECK(sh("git add . && git commit -qm x && git checkout -qb feature/long-name"));
    write(repo / "a.txt", "other\n");
    now = git::status(repo / "sub");
    CHECK(now.branch == "feature/long-name" && now.changes == 1);
    // A repository can name programs to run on its files. Looking at it must not run them.
    CHECK(sh("echo '*.txt filter=evil' > .gitattributes && git config filter.evil.clean 'touch ../ran; cat' && "
             "git config filter.evil.required true && git config core.fsmonitor 'touch ../ran'"));
    write(repo / "sub/b.txt", "tw0\n");
    now = git::status(repo);
    CHECK(now.changes == 3 && !fs::exists(dir / "ran"));
}

void test_process() {
    // Merged output in order, then the exit status; the group dies with the object.
    Process process;
    std::string output;
    int status = -1;
    process.on_output = [&](const std::string &chunk) { output += chunk; };
    process.on_exit = [&](int s) { status = s; };
    std::string error;
    CHECK(process.start({{"/bin/sh", "-c", "echo out; echo err >&2; printf %s \"$STC_X\"; exit 3"},
                         {{"STC_X", "set"}}, {}, "/"},
                        error));
    const gint64 deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (status < 0 && g_get_monotonic_time() < deadline) g_main_context_iteration(nullptr, TRUE);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 3);
    CHECK(output == "out\nerr\nset");
    // Killing reaches the grandchild too: its output pipe closes and exit arrives.
    Process sleeper;
    status = -1;
    sleeper.on_exit = [&](int s) { status = s; };
    CHECK(sleeper.start({{"/bin/sh", "-c", "sleep 30 & wait"}, {}, {}, ""}, error));
    sleeper.kill(SIGTERM);
    const gint64 deadline2 = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (status < 0 && g_get_monotonic_time() < deadline2) g_main_context_iteration(nullptr, TRUE);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    Process missing;
    CHECK(!missing.start({{"/nonexistent/tool"}, {}, {}, ""}, error) && !error.empty());
}

// A child that reads nothing is ended before what waits for it takes the memory.
void test_stalled_pipe() {
    const auto usual = JsonPipe::limits;
    JsonPipe::limits = {1 << 20, 200000, 64 << 20};
    auto text = [](size_t size) { return json::Value::object({{"text", std::string(size, 'x')}}); };
    auto until = [](auto done) {
        const gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (!done() && g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, FALSE);
            g_usleep(500);
        }
    };
    std::string error;
    {
        JsonPipe pipe;
        int status = -1;
        pipe.on_exit = [&](int s) { status = s; };
        CHECK(pipe.start({{"/bin/sh", "-c", "sleep 60"}, {}, {}, "/"}, error));
        for (int i = 0; i < 3; ++i) pipe.send(text(3 << 20));  // Many times the limit, but just now.
        CHECK(!pipe.stalled());
        g_usleep(300000);
        CHECK(!pipe.stalled() && pipe.running());
        pipe.send(text(1));
        CHECK(pipe.stalled());
        pipe.send(text(1));
        until([&] { return status != -1; });
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    }
    {
        // Also when nothing more is sent.
        JsonPipe pipe;
        int status = -1;
        pipe.on_exit = [&](int s) { status = s; };
        CHECK(pipe.start({{"/bin/sh", "-c", "sleep 60"}, {}, {}, "/"}, error));
        for (int i = 0; i < 3; ++i) pipe.send(text(3 << 20));
        const gint64 begin = g_get_monotonic_time();
        until([&] { return status != -1; });
        CHECK(pipe.stalled() && pipe.queued() == 0 && g_get_monotonic_time() - begin < 2 * G_USEC_PER_SEC);
    }
    {
        // A file's newer text takes the place of the one that still waits right before it.
        JsonPipe pipe;
        CHECK(pipe.start({{"/bin/sh", "-c", "sleep 60"}, {}, {}, "/"}, error));
        pipe.send(text(1 << 20));
        until([&] { return pipe.queued() == 0; });  // Being written, to a child that does not read.
        for (int i = 0; i < 20; ++i) pipe.send(text(600 << 10), "a");
        CHECK(pipe.queued() == 1);
        pipe.send(text(10), "b");
        pipe.send(text(10));
        pipe.send(text(10));
        pipe.send(text(10), "a");
        pipe.send(text(10), "a");
        CHECK(pipe.queued() == 5);
        g_usleep(300000);
        g_main_context_iteration(nullptr, FALSE);
        CHECK(!pipe.stalled());  // Under the limit.
    }
    {
        // One that is slow to begin and then reads all is left alone.
        JsonPipe pipe;
        int status = -1;
        pipe.on_exit = [&](int s) { status = s; };
        CHECK(pipe.start({{"/bin/sh", "-c", "sleep 0.1; test $(head -c 37748736 | wc -c) = 37748736"}, {}, {}, "/"}, error));
        for (int i = 0; i < 12; ++i) {
            pipe.send(text(3 << 20));
            g_usleep(20000);
        }
        pipe.send(text(100));
        CHECK(!pipe.stalled());
        until([&] { return status != -1; });
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    {
        // And a server starts again, with its reason in the log.
        const char *hello = "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"capabilities\":{}}}";
        LspClient::Spec spec;
        spec.name = "deaf";
        spec.process = {{"/bin/sh", "-c", "printf 'Content-Length: %d\\r\\n\\r\\n%s' " + std::to_string(std::strlen(hello)) + " '" + hello + "'; sleep 60"}, {}, {}, "/"};
        LspClient client(std::move(spec));
        int ready = 0;
        client.on_ready = [&] { ++ready; };
        client.start();
        until([&] { return ready == 1; });
        CHECK(ready == 1);
        for (int i = 0; i < 3; ++i) client.notify("text", text(3 << 20));
        g_usleep(300000);
        client.notify("text", text(1));
        until([&] { return client.state() != LspClient::State::Ready; });
        CHECK(client.log().find("deaf read nothing of what STC sent and was ended.") != std::string::npos);
        client.stop();
    }
    JsonPipe::limits = usual;
}

void test_interactive_process() {
    std::string error, output;
    int status = -1;
    auto run = [&](Process &p, auto &&until) {
        p.on_output = [&](const std::string &chunk) { output += chunk; };
        p.on_exit = [&](int s) { status = s; };
        const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (!until() && g_get_monotonic_time() < deadline) g_main_context_iteration(nullptr, TRUE);
        CHECK(until());
    };
    {
        // Lines go in and out; base replaces the environment.
        Process p;
        SpawnOptions o{{"/bin/sh", "-c", "read a; echo \"$a $ONLY $HOME\"; read b; echo \"$b\""}, {}, {}, "", {"ONLY=1"}};
        CHECK(p.start(o, error, true));
        p.write("one\n");
        run(p, [&] { return output == "one 1 \n"; });
        p.write("two\n");
        run(p, [&] { return status >= 0; });
        CHECK(output == "one 1 \ntwo\n");
    }
    {
        // More output than is held at once arrives whole, and so does much input.
        Process p;
        output.clear();
        status = -1;
        CHECK(p.start({{"/bin/sh", "-c", "head -c 3000000 /dev/zero | tr '\\0' x; sleep 0.2; wc -c"}, {}, {}, ""}, error, true));
        p.write(std::string(1 << 20, 'y'));
        CHECK(p.running());
        run(p, [&] { return output.size() == 3000000; });
        p.kill(SIGKILL);
        run(p, [&] { return status >= 0; });
    }
    {
        // A program left running does not keep the child from being reported.
        Process p;
        output.clear();
        status = -1;
        const gint64 before = g_get_monotonic_time();
        CHECK(p.start({{"/bin/sh", "-c", "sleep 4 & echo done"}, {}, {}, ""}, error, true));
        run(p, [&] { return status >= 0; });
        CHECK(output == "done\n" && g_get_monotonic_time() - before < 3 * G_USEC_PER_SEC);
    }
    error.clear();
    CHECK(run_captured({{"/bin/sh", "-c", "echo out; echo err >&2"}, {}, {}, ""}, 5000, error) == "out\n" && error.empty());
    CHECK(run_captured({{"/bin/sh", "-c", "exit 1"}, {}, {}, ""}, 5000, error).empty() && !error.empty());
    error.clear();
    const gint64 before = g_get_monotonic_time();
    run_captured({{"/bin/sh", "-c", "exec >&-; sleep 30"}, {}, {}, ""}, 200, error);
    CHECK(!error.empty() && g_get_monotonic_time() - before < 2 * G_USEC_PER_SEC);
}

void test_repl_text() {
    auto feed = [](std::vector<std::string> chunks) {
        // Applies the edits as a tab would.
        ReplText t;
        std::string doc;
        for (size_t i = 0; i <= chunks.size(); ++i) {
            const auto e = i < chunks.size() ? t.feed(chunks[i]) : t.feed("", true);
            if (e.restart_line) doc.resize(doc.rfind('\n') == doc.npos ? 0 : doc.rfind('\n') + 1);
            else doc.resize(doc.size() - std::min(doc.size(), e.back));
            doc += e.text;
        }
        return doc;
    };
    CHECK(feed({"a\x1b[1;31mb\x1b[0mc"}) == "abc");
    CHECK(feed({"a\x1b[1;", "31mb\x1b", "[0mc"}) == "abc");
    CHECK(feed({"\x1b]0;title\x07x\x1b]8;;http://a\x1b\\y"}) == "xy");
    CHECK(feed({"line\r\nnext\r", "\nlast\r\r\n"}) == "line\nnext\nlast\n");
    CHECK(feed({"head\n 10%\r 50%", "\r100%\n"}) == "head\n100%\n");
    CHECK(feed({"|\b/", "\b-"}) == "-");
    CHECK(feed({"\xc3", "\xa9 \xf0\x9f", "\x98\x80"}) == "\u00e9 \U0001F600");
    CHECK(feed({"\xff!"}) == "\ufffd!");
    CHECK(feed({std::string("a\0b\x07", 4)}) == "ab");
    CHECK(feed({"end\x1b"}) == "end");

    ReplHistory h;
    CHECK(h.step("x", -1) == "x");
    for (const char *c : {"x = 1", "print(x)", "print(x)\n", "  ", "y = 2"}) h.push(c);
    CHECK(h.step("", -1) == "y = 2");
    CHECK(h.step("y = 2", -1) == "print(x)");
    CHECK(h.step("print(x)", -1) == "x = 1");
    CHECK(h.step("x = 1", -1) == "x = 1");
    CHECK(h.step("x = 1", 1) == "print(x)");
    CHECK(h.step("pr", -1) == "print(x)");  // Typed something else: a new search.
    CHECK(h.step("print(x)", 1) == "pr");

    CHECK(parse_environment(std::string("Welcome\nA=1\0B=two\nlines\0junk\0C=\0", 32)) ==
          (std::vector<std::string>{"A=1", "B=two\nlines", "C="}));
}

// A document for the highlighters: text, styles and lines.
class Page final : public Scintilla::IDocument {
public:
    std::string text, style;
    int writes = 0;
    explicit Page(std::string t) : text(std::move(t)), style(text.size(), '\0') {}
    int SCI_METHOD Version() const override { return Scintilla::dvRelease4; }
    void SCI_METHOD SetErrorStatus(int) override {}
    Sci_Position SCI_METHOD Length() const override { return static_cast<Sci_Position>(text.size()); }
    void SCI_METHOD GetCharRange(char *b, Sci_Position p, Sci_Position n) const override { text.copy(b, static_cast<size_t>(n), static_cast<size_t>(p)); }
    char SCI_METHOD StyleAt(Sci_Position p) const override { return p >= 0 && p < Length() ? style[static_cast<size_t>(p)] : '\0'; }
    Sci_Position SCI_METHOD LineFromPosition(Sci_Position p) const override { return std::count(text.begin(), text.begin() + std::min(p, Length()), '\n'); }
    Sci_Position SCI_METHOD LineStart(Sci_Position l) const override {
        size_t p = 0;
        for (; l > 0; --l) {
            p = text.find('\n', p);
            if (p == std::string::npos) return Length();
            ++p;
        }
        return static_cast<Sci_Position>(p);
    }
    int SCI_METHOD GetLevel(Sci_Position) const override { return 0; }
    int SCI_METHOD SetLevel(Sci_Position, int) override { return 0; }
    int SCI_METHOD GetLineState(Sci_Position l) const override { return l >= 0 && static_cast<size_t>(l) < states.size() ? states[static_cast<size_t>(l)] : 0; }
    int SCI_METHOD SetLineState(Sci_Position l, int s) override {
        if (static_cast<size_t>(l) >= states.size()) states.resize(static_cast<size_t>(l) + 1);
        return std::exchange(states[static_cast<size_t>(l)], s);
    }
    void SCI_METHOD StartStyling(Sci_Position p) override { at = static_cast<size_t>(p); }
    bool SCI_METHOD SetStyleFor(Sci_Position n, char s) override { return SetStyles(n, std::string(static_cast<size_t>(n), s).data()); }
    bool SCI_METHOD SetStyles(Sci_Position n, const char *s) override {
        style.replace(at, static_cast<size_t>(n), s, static_cast<size_t>(n));
        at += static_cast<size_t>(n);
        ++writes;
        return true;
    }
    void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
    void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
    void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}
    int SCI_METHOD CodePage() const override { return SC_CP_UTF8; }
    bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }
    const char *SCI_METHOD BufferPointer() override { return text.data(); }
    int SCI_METHOD GetLineIndentation(Sci_Position l) override {
        const auto p = static_cast<size_t>(LineStart(l));
        return static_cast<int>(std::min(text.find_first_not_of(' ', p), text.size()) - p);
    }
    Sci_Position SCI_METHOD LineEnd(Sci_Position l) const override { return static_cast<Sci_Position>(std::min(text.find('\n', static_cast<size_t>(LineStart(l))), text.size())); }
    Sci_Position SCI_METHOD GetRelativePosition(Sci_Position p, Sci_Position n) const override { return p + n; }
    int SCI_METHOD GetCharacterAndWidth(Sci_Position p, Sci_Position *w) const override {
        if (w) *w = 1;
        // As in Scintilla, what lies outside the text reads as 0.
        return p < 0 || p >= Length() ? 0 : static_cast<unsigned char>(text[static_cast<size_t>(p)]);
    }
    // The style of the nth appearance of `what`, or -1 when it has several.
    int of(const std::string &what, int nth = 1) const {
        size_t p = text.find(what);
        while (--nth && p != std::string::npos) p = text.find(what, p + 1);
        if (p == std::string::npos) return -2;
        for (size_t i = p; i < p + what.size(); ++i)
            if (style[i] != style[p]) return -1;
        return static_cast<unsigned char>(style[p]);
    }

private:
    size_t at = 0;
    std::vector<int> states;
};

const char *const python_page = R"PY(r"""Raw doc \alpha
second line."""
import numpy as np
from os import path


@app.route("/x", methods=["GET"])
async def fetch(
    url: str,
    *args,
    timeout=3.0,  # seconds
    **kwargs,
) -> dict[str, int]:
    """Doc
    more"""
    x = f"a {url!r:>10} {{b}} {kwargs['k']} \x41 {1 + 2}" rb'raw\n' "b"
    y = f"""multi {url}
    line \t {x + 1:.2f} end"""
    long = "one \
two" + r"""raw \d
\e"""
    key = lambda a, b=2: (a, b)
    s = sorted(args, key=key, reverse=not True)
    if url not in s and len(s) > 3:
        await session.get(url, timeout=timeout)
    for item in [int(v) for v in s]:
        raise ValueError(item)
    return {k: v for k, v in kwargs.items()}


class A(nn.Module, metaclass=Meta):
    @property
    def __len__(self) -> int:
        return self._size[0:2]


broken = (1,
def after(unclosed):
    """Doc again."""
unterminated = "abc
z = 1 if a else b
)PY";

const char *const latex_page = R"TEX(\documentclass[12pt,a4paper]{article}
\usepackage{amsmath}  % note
\begin{document}
\section{Intro}\label{sec:intro}
Text $x^2 + \alpha$ and \emph{emph text}, see \ref{sec:one}. 5\% done
\begin{equation}
  E = mc^2
\end{equation}
\begin{verbatim}
raw \x
\end{verbatim}
\end{document}
)TEX";

void test_highlight() {
    auto lex = [](Page &p, const Lexilla::LexerModule &module, Language language) {
        auto *lexer = highlighter(module.Create(), language);
        if (language == Language::Python)
            lexer->WordListSet(0, "False None True and as async await class def else for from if import in is lambda not or raise return");
        lexer->Lex(0, p.Length(), 0, &p);
        return lexer;
    };
    Page py(python_page);
    auto *lexer = lex(py, lmPython, Language::Python);
    CHECK(py.writes == 1);  // One change to the document, whatever the lexer wrote on the way.
    CHECK(py.of("r\"\"\"Raw doc \\alpha\nsecond line.\"\"\"") == ink_docstring);
    CHECK(py.of("@") == ink_mark && py.of("app") == ink_call && py.of("route") == ink_call);
    CHECK(py.of("methods") == ink_parameter && py.of("async") == ink_storage && py.of("def") == ink_storage);
    CHECK(py.of("fetch") == SCE_P_DEFNAME && py.of("url") == ink_parameter && py.of("str") == ink_builtin);
    CHECK(py.of("args") == ink_parameter && py.of("timeout") == ink_parameter && py.of("kwargs") == ink_parameter);
    CHECK(py.of("dict") == ink_builtin && py.of("->") == ink_bracket && py.of("# seconds") == SCE_P_COMMENTLINE);
    CHECK(py.of("\"\"\"Doc\n    more\"\"\"") == ink_docstring);
    CHECK(py.of("{{") == ink_escape && py.of("\\x41") == ink_escape && py.of("!r:>10") == ink_operator);
    CHECK(py.of("raw\\n") == SCE_P_CHARACTER && py.of("\\t") == ink_escape && py.of(" end") == SCE_P_FTRIPLEDOUBLE);
    CHECK(py.of("two") == SCE_P_STRING && py.of("\\d\n\\e") == SCE_P_TRIPLEDOUBLE);
    CHECK(py.of("lambda") == ink_storage);
    CHECK(py.of("reverse") == ink_parameter && py.of("sorted") == ink_builtin && py.of("True") == ink_constant);
    CHECK(py.of("not", 1) == ink_word_operator);
    // What a name is: not a keyword, a constant, a number, or text in quotes or a comment.
    CHECK(names_something("fetch", SCE_P_DEFNAME) && names_something("get", ink_call) && names_something("url", ink_parameter));
    CHECK(names_something("self", ink_constant) && !names_something("True", ink_constant));
    CHECK(!names_something("def", ink_storage) && !names_something("if", SCE_P_WORD) && !names_something("not", ink_word_operator));
    CHECK(!names_something("raw", SCE_P_STRING) && !names_something("Doc", ink_docstring) && !names_something("n", SCE_P_COMMENTLINE));
    CHECK(py.of("get") == ink_call && py.of("ValueError") == ink_builtin && py.of("Meta") == ink_base);
    CHECK(py.of("Module") == ink_base && py.of("__len__") == ink_builtin && py.of("self") == ink_constant);
    CHECK(py.of("after") == SCE_P_DEFNAME && py.of("unclosed") == ink_parameter);
    CHECK(py.of("\"\"\"Doc again.\"\"\"") == ink_docstring && py.of("if", 2) == SCE_P_WORD);
    // Styling again from any line, as after an edit there, gives the same.
    const std::string whole = py.style;
    for (Sci_Position line = 0; line < std::count(py.text.begin(), py.text.end(), '\n'); ++line) {
        const Sci_Position from = py.LineStart(line);
        py.style.replace(static_cast<size_t>(from), std::string::npos, py.text.size() - static_cast<size_t>(from), '\0');
        // In pieces, as the view asks for them.
        for (Sci_Position at = line; py.LineStart(at) < py.Length(); at += 3) {
            const Sci_Position a = py.LineStart(at), z = py.LineStart(at + 3);
            lexer->Lex(static_cast<Sci_PositionU>(a), z - a, a ? static_cast<unsigned char>(py.StyleAt(a - 1)) : 0, &py);
        }
        if (py.style != whole) {
            size_t bad = 0;
            while (py.style[bad] == whole[bad]) ++bad;
            std::fprintf(stderr, "restyled from line %ld: byte %zu is %d, not %d\n", long(line), bad, py.style[bad], whole[bad]);
            CHECK(false);
            break;
        }
    }
    lexer->Release();

    Page tex(latex_page);
    lexer = lex(tex, lmLatex, Language::LaTeX);
    CHECK(tex.of("documentclass") == ink_control && tex.of("article") == ink_package && tex.of("12") == ink_number);
    CHECK(tex.of("begin") == ink_storage && tex.of("document}") == -1 && tex.of("equation") == ink_name);
    CHECK(tex.of("section") == ink_command && tex.of("Intro") == SCE_L_DEFAULT && tex.of("alpha") == ink_control);
    CHECK(tex.of("emph text") == ink_emphasis && tex.of("sec:one") == ink_reference && tex.of("\\%") == ink_escape);
    CHECK(tex.of("% note") == SCE_L_COMMENT && tex.of("raw \\x") == SCE_L_VERBATIM && tex.of("$") == ink_mark);
    const std::string whole_tex = tex.style;
    for (Sci_Position line = 1; line < 13; ++line) {
        const Sci_Position from = tex.LineStart(line);
        lexer->Lex(static_cast<Sci_PositionU>(from), tex.Length() - from, static_cast<unsigned char>(tex.StyleAt(from - 1)), &tex);
        CHECK(tex.style == whole_tex);
    }
    lexer->Release();

    Page ini("# note\n[tool.ruff]\nline-length = 100  # wide\nname=JetBrains Mono\non = true\nkeys = f4, ctrl+f4\nq = \"a # b\"\n; end\n");
    lexer = lex(ini, lmProps, Language::Ini);
    CHECK(ini.of("# note") == ink_comment && ini.of("tool.ruff") == ink_name && ini.of("line-length ") == ink_key);
    CHECK(ini.of("100") == ink_number && ini.of("# wide") == ink_comment && ini.of("JetBrains") == ink_string);
    CHECK(ini.of("true") == ink_constant && ini.of("ctrl+f4") == ink_string && ini.of("\"a # b\"") == ink_string);
    CHECK(ini.of("; end") == ink_comment);
    lexer->Release();

    Page md("---\ntitle: Notes\n---\n\n# Top *it*\n\nSome **bold** and *slanted* words, `co*de`, snake_case_name.\n"
            "A [link](https://a.org/x \"Tip\") and \\* sign.\n\nSetext\n======\n\n> quoted **strong**\n\n- item\n\n"
            "```python\ndef f(x):  # why\n    \"\"\"Doc\n    # not a heading\n    \"\"\"\n    return 1\n```\n\n"
            "    indented\n\n~~~\n```\n# inside\n~~~\n<!-- gone\nstill --> back\n\nplain end\n");
    lexer = lex(md, lmProps, Language::Markdown);
    CHECK(md.of("title") == md_key && md.of("#") == md_heading_mark && md.of("Top ") == md_heading);
    CHECK(md.of("Some ") == md_text && md.of("bold") == md_strong && md.of("slanted") == md_emphasis);
    CHECK(md.of("co*de") == md_code && md.of("snake_case_name") == md_text && md.of("link") == md_link);
    CHECK(md.of("https://a.org/x") == md_url && md.of("\\*") == md_escape && md.of("Setext") == md_heading);
    CHECK(md.of("quoted ") == md_quote && md.of("strong") == md_quote_strong && md.of("- ") != md_text);
    CHECK(md.of("python") == md_language && md.of("def") == md_code_word && md.of("# why") == md_code_comment);
    CHECK(md.of("# not a heading") == md_code_string && md.of("return") == md_code_word && md.of("indented") == md_block);
    CHECK(md.of("# inside") == md_block && md.of("gone") == md_comment && md.of("plain end") == md_text);
    // Styled anew from any line, a few at a time, it stays the same.
    auto restyled = [&](Page &page) {
        const std::string whole_page = page.style;
        const Sci_Position rows = std::count(page.text.begin(), page.text.end(), '\n');
        for (Sci_Position line = 0; line < rows; ++line) {
            const Sci_Position from = page.LineStart(line);
            page.style.replace(static_cast<size_t>(from), std::string::npos, page.text.size() - static_cast<size_t>(from), '\0');
            for (Sci_Position at = line; page.LineStart(at) < page.Length(); at += 3) {
                const Sci_Position a = page.LineStart(at), z = page.LineStart(at + 3);
                lexer->Lex(static_cast<Sci_PositionU>(a), z - a, a ? static_cast<unsigned char>(page.StyleAt(a - 1)) : 0, &page);
            }
            CHECK(page.style == whole_page);
        }
    };
    restyled(md);
    lexer->Release();

    Page rst(".. _target:\n\n=====\nOver\n=====\n\nUnder **t\n---------\n\nSome *slanted* and **bold** words, ``li*teral`` and 2 * 3 * 4, snake_case_name.\n"
             "See :py:class:`~a.Klass`, `a link\n<https://a.org/x>`_, named_ and [1]_ or |subst| \\*sign.\n\n----\n\n"
             "* - item one\n  #. second\n\n.. note:: Mind *this*\n   and that\n\n.. image:: pic.png\n   :width: 50%\n\n"
             ".. code-block:: python\n   :linenos:\n\n   def f(x):  # why\n       \"\"\"Doc\n\n       *not slanted*\"\"\"\n\nBlock::\n\n   raw *text*\n\nback `role`:sub:\n\n"
             ".. gone\n   still gone\n\n:field: value\n\n===== =====\none   two\n===== =====\n\n>>> print(1)\n1\n\n.. [1] A foot\n.. |subst| replace:: other\n\nplain end\n");
    lexer = lex(rst, lmProps, Language::Rst);
    CHECK(rst.of("target") == md_link && rst.of("Over") == md_heading && rst.of("Under **t") == md_heading && rst.of("---------") == md_heading_mark);
    CHECK(rst.of("Some ") == md_text && rst.of("slanted") == md_emphasis && rst.of("bold") == md_strong && rst.of("li*teral") == md_code);
    CHECK(rst.of("2 * 3 * 4") == md_text && rst.of("snake_case_name") == md_text && rst.of(":py:class:") == md_entity && rst.of("~a.Klass") == md_code);
    CHECK(rst.of("a link") == md_link && rst.of("https://a.org/x") == md_url && rst.of("named") == md_link && rst.of("|subst|") == md_break);
    CHECK(rst.of("\\*") == md_escape && rst.style[rst.text.find("\n----\n") + 1] == char(md_rule) && rst.of("* - item") != md_text && rst.of("item one") == md_text && rst.of("#.") == md_bullet);
    CHECK(rst.of("note") == md_tag && rst.of("this") == md_emphasis && rst.of("and that") == md_text && rst.of("pic.png") == md_language);
    CHECK(rst.of("width") == md_key && rst.of("linenos") == md_key && rst.of("def") == md_code_word && rst.of("# why") == md_code_comment);
    CHECK(rst.of("*not slanted*") == md_code_string && rst.of("raw *text*") == md_code && rst.of("back ") == md_text && rst.of(":sub:") == md_entity);
    CHECK(rst.of("still gone") == md_comment && rst.of("field") == md_key && rst.of("value") == md_text && rst.of("===== =====") == md_rule);
    CHECK(rst.of("print") == md_code_call && rst.of("A foot") == md_text && rst.of("replace") == md_tag && rst.of("plain end") == md_text);
    restyled(rst);
    lexer->Release();
}

void test_find_ascii() {
    constexpr auto none = std::string_view::npos;
    CHECK(find_ascii("", "a", true, false) == none);
    CHECK(find_ascii("abc", "abcd", true, false) == none);
    CHECK(find_ascii("xAbC", "aBc", true, false) == 1);
    CHECK(find_ascii("xAbC", "aBc", false, false) == none);
    CHECK(find_ascii("[{", "{[", true, false) == none);
    CHECK(find_ascii("a{b", "[", true, false) == none);  // One bit apart, as letters of another case are.
    // Against the plain way, at every length, place and alignment around a block.
    uint32_t seed = 1;
    auto next = [&] { return (seed = seed * 1103515245 + 12345) >> 16; };
    size_t wrong = 0;
    for (int round = 0; round < 20000; ++round) {
        std::string text(next() % 260, ' ');
        for (char &c : text) c = "abAB\xc3@"[next() % 6];
        std::string needle(1 + next() % 5, ' ');
        for (char &c : needle) c = "abAB@"[next() % 5];
        const bool fold = next() % 2;
        std::string a = text, b = needle;
        if (fold) {
            for (char &c : a) c = static_cast<char>(g_ascii_tolower(c));
            for (char &c : b) c = static_cast<char>(g_ascii_tolower(c));
        }
        wrong += find_ascii(text, needle, fold, false) != a.find(b);
        wrong += find_ascii(text, needle, fold, true) != a.rfind(b);
    }
    CHECK(wrong == 0);
    std::string large(256 << 20, 'e');
    const gint64 began = g_get_monotonic_time();
    CHECK(find_ascii(large, "zed", true, false) == none);
    std::printf("search of 256 MiB: %ld ms\n", long(g_get_monotonic_time() - began) / 1000);
}

void test_encodings() {
    auto tidied = [](std::string text, bool trim, const char *last) {
        const std::string before = text;
        const bool changed = tidy(text, trim, last);
        CHECK(changed == (text != before));
        return text;
    };
    CHECK(tidied("a \t\n  b\r\n \t\r\n\t\rc  ", true, "\n") == "a\n  b\r\n\r\n\rc\n");
    CHECK(tidied("a \nb ", false, "\r\n") == "a \nb \r\n" && tidied("a \nb ", true, "") == "a\nb");
    CHECK(tidied("", true, "\n").empty() && tidied("  ", true, "\n").empty() && tidied("a\n", true, "\n") == "a\n" && tidied("a\r", true, "\n") == "a\r");
    auto decode = [](std::string data) {
        const auto charset = to_utf8(data);
        return std::pair{charset ? *charset : "binary", data};
    };
    using Result = std::pair<std::string, std::string>;
    CHECK(decode("plain") == Result("", "plain"));
    CHECK(decode("h\xc3\xa9llo") == Result("", "h\xc3\xa9llo"));
    CHECK(decode("caf\xe9 \x93x\x94") == Result("Windows-1252", "caf\xc3\xa9 \xe2\x80\x9cx\xe2\x80\x9d"));
    CHECK(decode(std::string("\xff\xfe" "a\0\xe9\0", 6)) == Result("UTF-16LE", "\xef\xbb\xbf" "a\xc3\xa9"));
    CHECK(decode(std::string("\xfe\xff\0a\0\xe9", 6)) == Result("UTF-16BE", "\xef\xbb\xbf" "a\xc3\xa9"));
    const std::string binary("\x89PNG\0\x01", 6), odd("\xff\xfe" "a\0b", 5);
    CHECK(decode(binary) == Result("binary", binary));
    CHECK(decode(odd) == Result("binary", odd));
    CHECK(decode("") == Result("", ""));
    // Every byte survives being read and written, whatever the fallback.
    std::string all;
    for (int c = 1; c < 256; ++c) all += static_cast<char>(c);
    for (const char *fallback : {"Windows-1252", "ISO-8859-2", "windows-1251", "ISO-8859-15", "Shift_JIS", "UTF-7"}) {
        CHECK(charset_known(fallback));
        set_fallback_charset(fallback);
        std::string text = all;
        const auto charset = to_utf8(text);
        CHECK(charset && !charset->empty() && g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr));
        CHECK(from_utf8(text, *charset) && text == all);
    }
    set_fallback_charset("ISO-8859-2");
    CHECK(decode("\xb3\xf3") == Result("ISO-8859-2", "\xc5\x82\xc3\xb3"));
    CHECK(!charset_known("no-such-thing"));
    set_fallback_charset("no-such-thing");
    CHECK(charset_known(""));
    set_fallback_charset("");
    CHECK(decode("\xb3") == Result("Windows-1252", "\xc2\xb3"));
    // A character the charset lacks leaves the text alone.
    for (const char *charset : {"Windows-1252", "ISO-8859-1", "ISO-8859-15"}) {
        std::string text = "a \xce\xbb";
        CHECK(!from_utf8(text, charset) && text == "a \xce\xbb");
    }
    std::string wide = "\xef\xbb\xbf\xf0\x9f\x98\x80";
    CHECK(from_utf8(wide, "UTF-16LE") && wide == std::string("\xff\xfe\x3d\xd8\x00\xde", 6));
    for (size_t n : {0, 1, 63, 64, 65, 200}) {
        std::string text(n, 'x');
        CHECK(is_ascii(text));
        for (size_t i = 0; i < n; ++i) {
            text[i] = '\x80';
            CHECK(!is_ascii(text));
            text[i] = 'x';
        }
    }
}

void test_pydef() {
    const std::string text =
        "import os\nLIMIT = 10\n\n\nclass Star(Base):  # a star\n    \"\"\"One star.\"\"\"\n\n    size = 1\n\n"
        "    def __init__(self, mass: float,\n                 name=\"a:b\"):\n        self.mass = mass\n\n"
        "    async def area(self, r=(1, 2), *,\n                   k={'a': 1}) -> dict[str, int]:\n"
        "        r'''Area.\n\n        Uses r.\n          Indented.\n        '''\n\n\ndef area(r): return r\n\n\nareas = area(2)\n";
    auto found = pydef::find(text, "area");
    CHECK(found.size() == 2);
    if (found.size() == 2) {
        CHECK(found[0].line == 13 && found[0].column == 14);
        CHECK(found[0].signature == "async def area(self, r=(1, 2), *,\n               k={'a': 1}) -> dict[str, int]");
        CHECK(found[0].doc == "Area.\n\nUses r.\n  Indented.");
        CHECK(found[1].line == 22 && found[1].signature == "def area(r)" && found[1].doc.empty());
    }
    found = pydef::find(text, "Star");
    CHECK(found.size() == 1 && found[0].doc == "One star.");
    CHECK(found.size() == 1 && found[0].signature == "class Star(Base)\n    def __init__(self, mass: float,\n             name=\"a:b\")");
    found = pydef::find(text, "LIMIT");
    CHECK(found.size() == 1 && found[0].line == 1 && found[0].signature == "LIMIT = 10");
    CHECK(pydef::find(text, "r").empty() && pydef::find(text, "size").empty() && pydef::find(text, "").empty());
    CHECK(pydef::find("def broken(a", "broken").size() == 1 && pydef::find("class", "class").empty());
}

void test_csv() {
    using namespace stc::csv;
    auto fields = [](std::string_view line, const Dialect &d, bool sound = true) {
        State s;
        std::vector<Field> f;
        CHECK(split(line, d, s, f) == sound);
        std::string out;
        for (const auto &x : f) out += "[" + std::string(line.substr(x.begin, x.end - x.begin)) + "]";
        return out;
    };
    const Dialect comma = dialect_for(","), tab = dialect_for("\t"), spaces = dialect_for(" ");
    CHECK(comma.quoted && !tab.quoted && !dialect_for("|").quoted);
    CHECK(fields("a,\"b, c\",d", comma) == "[a][\"b, c\"][d]");
    CHECK(fields("a, \"b \"\"x\"\", c\" ,d,", comma) == "[a][ \"b \"\"x\"\", c\" ][d][]");
    CHECK(fields("a,\"b,c", comma, false) == "[a][\"b][c]" && fields("5\" pipe,x", comma, false) == "[5\" pipe][x]");
    CHECK(fields("a\t\"b\t", tab) == "[a][\"b][]" && fields("  1.5   2\t3 ", spaces) == "[1.5][2][3]");
    CHECK(fields("a~#~b~#~", dialect_for("~#~")) == "[a][b][]" && fields("", comma) == "[]");

    auto found = [](std::string_view text, Kind kind = Kind::other) {
        const auto d = detect(text, false, kind);
        return d ? d->separator : std::string("none");
    };
    CHECK(found("a,b\n1,2\n3,4\n5,6\n7,8\n") == "," && found("a,b\n1,2\n") == "none" && found("a,b\n1,2\n", Kind::csv) == ",");
    CHECK(found("# x, y, z\na;b,c\n1;2\n3;4\n5;6\n7;8\n") == ";" && found("a|b\nc|d\ne|f\ng|h\ni|j\n") == "|");
    CHECK(found("Dear all,\nthis is text, with commas,\nand more.\nBye,\nme\nPS\n") == "none");
    CHECK(found("a;b;c\n1;2\n3;4;5;6\n", Kind::csv) == ";" && found("", Kind::csv) == "," && found("a,b\n", Kind::tsv) == "\t");
    CHECK(detect("a,b\n1,2\n3,4\n5,6\n7,8\n9", true, Kind::other).has_value());

    size_t bad = 99;
    const std::string table = "# note\nid, name ,x\r\n1,\"a, b\",10.5\n\n22,\xc3\xb1o\xc3\xb1o\xc3\xb1o\xc3\xb1o,3";
    Dialect noted = comma;
    noted.comment = "#";
    const auto lined = aligned(table, noted, bad);
    CHECK(lined && *lined == "# note\nid,name    ,x\r\n1 ,\"a, b\"  ,10.5\n\n22,\xc3\xb1o\xc3\xb1o\xc3\xb1o\xc3\xb1o,3");
    CHECK(aligned(*lined, noted, bad) == lined);
    CHECK(shrunk(*lined, noted, bad) == "# note\nid,name,x\r\n1,\"a, b\",10.5\n\n22,\xc3\xb1o\xc3\xb1o\xc3\xb1o\xc3\xb1o,3");
    CHECK(!aligned("a,b\n1,\"2\n", comma, bad) && bad == 1);
    CHECK(aligned("a  b\n 100 2\n", spaces, bad) == "a   b\n100 2\n" && shrunk("a\t b \n", tab, bad) == "a\tb\n");
    CHECK(shrunk("", comma, bad) == "" && shrunk("\n\na\n", comma, bad) == "\n\na\n");

    const Report r = check("a,b,c\n1,2,3\n1,2\n\n1,\"2,3\n1,2,3\n", comma);
    CHECK(r.rows == 5 && r.columns == 3 && r.problems.size() == 2 && r.problems[0].line == 2 && r.problems[1].line == 4);
    Dialect lines = comma;
    lines.multiline = true;
    const auto all = records("a,\"one\ntwo, \"\"three\"\"\",z\nb,c,d\n", lines);
    CHECK(all.size() == 2 && all[0].fields.size() == 3 && unquoted(all[0].fields[1], lines) == "one\ntwo, \"three\"" && all[1].line == 2);
    CHECK(quoted("a,b", comma) == "\"a,b\"" && quoted("a\"b", comma) == "\"a\"\"b\"" && quoted("ab", comma) == "ab" && quoted("a\"", tab) == "a\"");
    CHECK(column_names("id,name\n1,2\n", comma) == (std::vector<std::string>{"id", "name"}) && column_names("1,2\n", comma).empty());
    CHECK(column_names("# id, name\n1,2\n", noted) == (std::vector<std::string>{"id", "name"}) && column_names("# made by hand\n1,2\n", noted).empty());

    // Any text: lining up changes only spaces, twice is the same as once, and no field is lost.
    unsigned seed = 7;
    for (int round = 0; round < 6000; ++round) {
        std::string text;
        for (int n = 0; n < 40; ++n) text += "ab,\t\" \n\r;#"[((seed = seed * 1103515245 + 12345) >> 16 & 0x7fff) % 10];
        for (Dialect d : {comma, noted, lines, tab, spaces}) {
            const auto a = aligned(text, d, bad), s = shrunk(text, d, bad);
            CHECK(a.has_value() == s.has_value());
            if (!a) continue;
            CHECK(aligned(*a, d, bad) == a && shrunk(*a, d, bad) == s);
            const auto x = records(text, d), y = records(*a, d);
            bool same = x.size() == y.size();
            for (size_t i = 0; same && i < x.size(); ++i) same = x[i].fields.size() == y[i].fields.size() && x[i].line == y[i].line;
            CHECK(same);
        }
    }

    // Styles, from any line and with a quote open across lines.
    for (const bool multiline : {false, true}) {
        Page page("# c, d\nid,\"x, y\",z,1,2,3,4,5,6,7,again\n8,\"open\nstill, open\",after\nlast,line\n");
        Scintilla::ILexer5 *lexer = highlighter(lmProps.Create(), Language::Csv);
        lexer->PropertySet("separator", ",");
        lexer->PropertySet("comment", "#");
        lexer->PropertySet("quoted", "1");
        lexer->PropertySet("multiline", multiline ? "1" : "0");
        lexer->Lex(0, page.Length(), 0, &page);
        CHECK(page.of("# c, d") == ink_comment && page.of("id") == csv_first && page.of("\"x, y\"") == csv_first + 1);
        CHECK(page.of("again") == csv_first && page.of("7") == csv_last && page.of("last") == csv_first);
        CHECK(page.of("after") == csv_first + 2);
        CHECK(page.of("still, open\"") == (multiline ? csv_first + 1 : -1));
        const std::string whole = page.style;
        for (Sci_Position line = 0; line < 5; ++line) {
            const Sci_Position from = page.LineStart(line);
            page.style.replace(static_cast<size_t>(from), std::string::npos, page.text.size() - static_cast<size_t>(from), '\0');
            for (Sci_Position at = line; at < 5; ++at)
                lexer->Lex(static_cast<Sci_PositionU>(page.LineStart(at)), page.LineStart(at + 1) - page.LineStart(at), 0, &page);
            CHECK(page.style == whole);
        }
        lexer->Release();
    }
}

void test_themes() {
    std::vector<IniProblem> problems;
    const theme::Palette dark = theme::read(theme::supplied[0].text, problems), light = theme::read(theme::supplied[1].text, problems);
    CHECK(problems.empty() && !dark.light() && light.light() && dark.paper.light());
    CHECK(dark.page.back == 0x303841 && dark.keyword == 0xc695c6 && light.page.back == 0xfdf6e3 && light.same != light.ink);
    // Every file names every colour: without any one line, another theme shows through.
    for (const auto &own : theme::supplied) {
        const auto lines = ini_lines(own.text);
        size_t colours = 0;
        for (const auto &l : lines) colours += !l.comment && !l.key.empty();
        CHECK(colours == ini_lines(theme::supplied[0].text).size() - std::count_if(lines.begin(), lines.end(), [](const auto &l) { return l.comment || l.head || l.blank; }));
        CHECK(colours >= 120);
    }
    // Each supplied theme is itself, and is what its name says.
    for (const auto &own : theme::supplied) {
        const theme::Palette shown = theme::read(own.text, problems);
        const std::string name = own.name;
        CHECK(problems.empty() && theme::supplied_as(name) == &own && shown.paper.light());
        CHECK(shown.light() == (name.ends_with("Light") || name.ends_with("Latte")));
        for (const auto &other : theme::supplied) CHECK((&own == &other) == (shown == theme::read(other.text, problems)));
        // The other of its family, on the other side of light.
        const theme::Supplied &pair = theme::counterpart(name, shown.light());
        CHECK(theme::read(pair.text, problems).light() != shown.light());
    }
    CHECK(theme::counterpart("Gruvbox Dark", false).name == std::string("Gruvbox Light") && theme::counterpart("Gruvbox Light", true).name == std::string("Gruvbox Dark"));
    CHECK(theme::counterpart("Catppuccin Latte", true).name == std::string("Catppuccin Mocha") && theme::counterpart("Solarized Light", true).name == std::string("Mariana"));
    CHECK(theme::counterpart("Nord", false).name == std::string("Solarized Light") && theme::counterpart("Mine", true).name == std::string("Mariana"));
    // What a file leaves out is as in the theme that is as light.
    theme::Palette mine = theme::read("[page]\nbackground = #101010\n[code]\nkeyword=#ABC\n", problems);
    theme::Palette want = dark;
    want.page.back = 0x101010, want.keyword = 0xaabbcc;
    CHECK(problems.empty() && mine == want);
    mine = theme::read("[page]\nbackground=#f0f0f0\n", problems);
    want = light;
    want.page.back = 0xf0f0f0;
    CHECK(problems.empty() && mine == want);
    mine = theme::read("keyword=#ffffff\n[page]\ntext=red\ncaret=#12345\nhello\nwords=#ffffff\n[colours]\na=#fff\n", problems);
    std::string all;
    for (const auto &p : problems) all += std::to_string(p.line) + " " + p.text + "\n";
    CHECK(mine == dark);
    CHECK(all == "0 keyword is above the first [section]\n2 text must be a colour such as #6699cc, not “red”\n"
                 "3 caret must be a colour such as #6699cc, not “#12345”\n4 This is not a colour: write name=#rrggbb\n"
                 "5 [page] has no colour words\n6 There is no section [colours] in a theme\n");
    CHECK(theme::supplied_as("Mariana") == theme::supplied && theme::supplied_as("Solarized Light") == theme::supplied + 1 && !theme::supplied_as("dark") && !theme::supplied_as("Mine"));
}

void test_unselected() {
    // As Sublime Text draws them: a page, that of code, and the page in a pane that is not selected.
    const unsigned seen[][3] = {{0xececec, 0x303841, 0xcecfd0}, {0xfdf6e3, 0x303841, 0xddd8c9}, {0xfdf6e3, 0xfdf6e3, 0xf5efdc}, {0x303841, 0x303841, 0x353c45},
        {0x1e1e2e, 0x1e1e2e, 0x232333}, {0x101010, 0x101010, 0x1a1a1a}, {0x272822, 0x272822, 0x2c2d27}, {0x282a36, 0x282a36, 0x2d2f3b},
        {0x2e3440, 0x2e3440, 0x333944}, {0x002b36, 0x002b36, 0x06303b}};
    for (const auto &[page, window, want] : seen) {
        const unsigned got = theme::unselected(page, window);
        for (const int shift : {16, 8, 0}) CHECK(std::abs(int(got >> shift & 255) - int(want >> shift & 255)) <= 1);
    }
}

void test_addresses() {
    // The part between | is what a click on any of its bytes finds.
    auto check = [](const std::string &marked, const std::string &target) {
        const size_t a = marked.find('|'), b = marked.find('|', a + 1);
        const std::string line = marked.substr(0, a) + marked.substr(a + 1, b - a - 1) + marked.substr(b + 1);
        for (size_t at = 0; at < line.size(); ++at) {
            const auto [start, length] = prose::url_at(line, at);
            const bool inside = at >= a && at < b - 1;
            if (inside ? start != a || length != b - 1 - a : length != 0) return false;
        }
        return prose::url_target(std::string_view(line).substr(a, b - 1 - a)) == target;
    };
    CHECK(check("See |https://x.org/a?b=1&c=2#d|.", "https://x.org/a?b=1&c=2#d"));
    CHECK(check("[a link](|http://en.wikipedia.org/wiki/A_(b)|), and", "http://en.wikipedia.org/wiki/A_(b)"));
    CHECK(check("(|www.example.com|)", "http://www.example.com"));
    CHECK(check("url = '|HTTPS://x.org/a|', 1", "HTTPS://x.org/a"));
    CHECK(check("\\href{|https://x.org/a\\_b\\%20c|}{text}", "https://x.org/a_b%20c"));
    CHECK(check("“|https://x.org/ñandú|” dice", "https://x.org/ñandú"));
    CHECK(check("\"|ftp://x.org/f|\\n\"", "ftp://x.org/f"));
    CHECK(check("<|https://x.org/a,b|>", "https://x.org/a,b"));
    for (const char *none : {"https:// x", "xhttps://a.org", "http://", "awww.x.org", "file:///etc/passwd", "", "www. x"})
        for (size_t at = 0; at <= std::strlen(none); ++at) CHECK(!prose::url_at(none, at).length);
}

void test_server_settings() {
    Settings s;
    auto load = [&](const std::string &text) { return s.load(ini_lines(text)); };
    CHECK(load("[server texlab]\ncommand=texlab --log '~/a b'\nfiles=.TEX; *.bib ;Makefile\nsettings={\"a\": \"\\\\s\"}\n"
               "[server x]\nfiles=.h\ncommand=~/x\nlanguage=c\nauto_complete=false\n").empty());
    CHECK(s.servers.size() == 2 && s.servers[0].name == "texlab" && s.servers[1].name == "x");
    CHECK((s.servers[0].argv == std::vector<std::string>{"texlab", "--log", "~/a b"}));
    CHECK(s.servers[0].settings == "{\"a\": \"\\\\s\"}");  // JSON keeps its backslashes.
    CHECK(s.servers[0].serves("/a/B.tex") && s.servers[0].serves("/a/b.BIB") && s.servers[0].serves("/a/Makefile"));
    CHECK(!s.servers[0].serves("/a/tex") && !s.servers[0].serves("/a/b.texx") && !s.servers[0].serves("/a/makefile"));
    CHECK(s.servers[0].language_id("/a/b.tex") == "latex" && s.servers[0].language_id("/a/b.xyz") == "xyz" && s.servers[1].language_id("/a/b.h") == "c");
    CHECK(s.servers[0].auto_complete && !s.servers[1].auto_complete);
    // What is wrong is said, and that server is left out.
    for (const char *bad : {"command=bin/x\nfiles=.c", "command='x\nfiles=.c", "command=\nfiles=.c", "files=.c", "command=x", "command=x\nfiles=", "command=x\nfiles=.py",
                            "command=x\nfiles=.c\nsettings=[1]", "command=x\nfiles=.c\ninit_options={", "command=x\nfiles=.c\nauto_complete=maybe"})
        CHECK(!load(std::string("[server a]\n") + bad + "\n").empty() && s.servers.empty());
    const auto odd = load("[server a]\ncommand=x\nfiles=.c\nfile=.d\n");
    CHECK(odd.size() == 1 && odd[0].line == 3 && odd[0].text.ends_with("did you mean files?"));
    CHECK(load("[server]\n").size() == 1);
    // The example in the defaults is right once it is not a comment.
    std::string example;
    const std::string all = Settings::template_text();
    for (size_t at = all.find("#   [server texlab]"), end = all.find("\n#\n", at); at < end; at = all.find('\n', at) + 1) example += all.substr(at + 4, all.find('\n', at) - at - 3);
    CHECK(load(example).empty() && s.servers.size() == 1 && s.servers[0].serves("a.sty"));
}

void test_settings() {
    auto load = [](const std::string &text, std::vector<IniProblem> *problems = nullptr) {
        Settings s;
        auto found = s.load(ini_lines(text));
        if (problems) *problems = std::move(found);
        return s;
    };
    std::vector<IniProblem> problems;
    // The file of defaults says what holds without any file.
    CHECK(load(Settings::template_text(), &problems) == load(""));
    CHECK(problems.empty());
    CHECK(load(Settings::user_text(), &problems) == load("") && problems.empty());

    const Settings s = load("\xef\xbb\xbf[editor]\r\nfont_size = 13\r\nfont_size=14\n[Python]\nfont_size=10\nty_command=/a\\sb\n[files]\n"
                            "exclude_patterns=*.o; b\\;c ;;\n", &problems);
    CHECK(problems.empty() && s.base.look.size == 14 && s.get(Language::Python).look.size == 10 && s.get(Language::LaTeX).look.size == 14);
    CHECK(s.python.ty_command == "/a b" && s.exclude_patterns == std::vector<std::string>({"*.o", "b;c"}));

    const Settings words = load("[editor]\nadded_words=quikc;Ñandú\nignored_words=wrod\ntheme=Nord\n", &problems);
    CHECK(problems.empty() && words.added_words == std::vector<std::string>({"quikc", "Ñandú"}) && words.ignored_words.size() == 1 && words.theme == "Nord");
    CHECK(Settings::list_value({"a", "b;c", "d"}) == "a;b\\;c;d" && Settings::list_value({}).empty());

    const Settings bad = load("tab_size=2\n[editor]\nfont_size=big\ntab_size=99\nword_wrap=yes\nword_wrp=true\nhello\nruff=true\n"
                              "fallback_encoding=nope\nruler=70\n[Pyton]\nx=1\n[Python]\ntype_checker=mypy\nhot_exit=false\n[sidebar]\nfont_size=3\n", &problems);
    std::string all;
    for (const auto &p : problems) all += std::to_string(p.line) + " " + p.text + "\n";
    for (const char *want : {"0 tab_size is above the first [section]\n", "2 font_size must be a number from 6 to 72, not “big”\n",
                             "3 tab_size must be a number from 1 to 16, not “99”\n", "4 word_wrap must be true or false, not “yes”\n",
                             "5 [editor] has no setting word_wrp: did you mean word_wrap?\n", "6 This is not a setting: write name=value\n",
                             "7 [editor] has no setting ruff: it belongs to [Python]\n", "8 fallback_encoding must be the name of an encoding, not “nope”\n",
                             "10 There is no section [Pyton]\n", "13 type_checker must be ty, pyright or none, not “mypy”\n",
                             "14 [Python] has no setting hot_exit: it belongs to [editor]\n",
                             "16 font_size must be a number from 6 to 32, or 0, not “3”\n"})
        CHECK(all.find(want) != std::string::npos);
    CHECK(problems.size() == 12);
    // What is right in it holds.
    Settings right = load("[editor]\nruler=70\n");
    CHECK(bad == right);

    // Files up to 0.7.1 are reduced to what they change.
    CHECK(Settings::with_value("[editor]\nfont_size=11\n\n[keys]\nquit=\n", "editor", "dictionaries", "fr") == "[editor]\nfont_size=11\ndictionaries=fr\n\n[keys]\nquit=\n");
    CHECK(Settings::with_value("[editor]\n# dictionaries=a\ndictionaries=en_US;fr\nruler=0", "editor", "dictionaries", "") == "[editor]\n# dictionaries=a\ndictionaries=\nruler=0\n");
    CHECK(Settings::with_value("# mine\n", "git", "click_command", "smerge") == "# mine\n\n[git]\nclick_command=smerge\n" && Settings::with_value("", "a", "b", "c") == "[a]\nb=c\n");
    {
        Settings s;
        CHECK(s.load(ini_lines("[editor]\ndictionaries=fr; en_GB\n[LaTeX]\nspell_language=de_DE\n[Python]\nspell_check=false\ndictionaries=\n")).empty());
        CHECK((s.get(Language::Plain).dictionaries == std::vector<std::string>{"fr", "en_GB"}) && s.get(Language::Plain).spell_check);
        CHECK((s.get(Language::LaTeX).dictionaries == std::vector<std::string>{"de_DE"}) && !s.get(Language::Python).spell_check);
        CHECK(s.get(Language::Python).dictionaries.empty());
        CHECK(s.load(ini_lines("[LaTeX]\nspellcheck=false\n")).empty() && !s.get(Language::LaTeX).spell_check && s.get(Language::Markdown).spell_check);
    }
    CHECK(!Settings::only_changes("[editor]\nfont_size=11\n"));
    CHECK(!Settings::only_changes(Settings::user_text()));
    const std::string head = "# STC settings. Save this file to apply changes.\n# Old words.\n\n";
    CHECK(Settings::only_changes(head + "[editor]\nfont_size=11\n") == Settings::user_text());
    const std::string old = head + "[editor]\n# My font.\nfont_face=Mono\nfont_size=11\nruler=100\n\n# A note of mine.\n\n[Python]\nruff=false\n"
                                   "typo here\n# Default.\nformat_on_save=true\n\n[keys]\n" +
                            std::string(Keymap::off_when_commented) + "\nsave=ctrl+s\n# duplicate=ctrl+shift+d\n# toggle_wrap = alt+z, super+shift+w\n"
                                                                    "new_python_file=ctrl+shift+y\nzoom_in=ctrl+=, ctrl+plus, ctrl+kp_add\nbuild=f9\n";
    const auto mine = Settings::only_changes(old);
    CHECK(mine && mine->ends_with("\n[editor]\n# My font.\nfont_face=Mono\nruler=100\n# A note of mine.\n\n[Python]\nruff=false\ntypo here\n"
                                  "\n[keys]\nduplicate=\nbuild=f9\n"));
    CHECK(mine && load(*mine) == load(old) && !Settings::only_changes(*mine));

    Keymap keys;
    auto exists = [](const std::string &c) { return c != "nothing"; };
    // Nor do two commands want the same keys.
    CHECK(keys.load(ini_lines(Settings::template_text()), exists).empty() && keys.load(ini_lines(Settings::template_text(true)), exists).empty());
    auto odd = [&](const std::string &lines) {
        std::string out;
        for (const auto &p : keys.load(ini_lines("[keys]\n" + lines), exists)) out += (p.warning ? "~" : "!") + std::to_string(p.line) + " " + p.text.substr(0, p.text.find(". To settle")) + "\n";
        return out;
    };
    CHECK(keys.label("select_next") != "");
    CHECK(odd("duplicate=ctrl+d\n") == "~1 ctrl+d was a key of select_next, which loses it\n" && keys.label("select_next") == "" && keys.label("duplicate") != "");
    CHECK(odd("duplicate=ctrl+d\nselect_next=\n").empty() && odd("duplicate=Ctrl+D\nselect_next=ctrl+shift+d\n").empty());
    CHECK(odd("duplicate=f11\nselect_next=ctrl+alt+f11, f11\n") == "~2 f11 never runs select_next: it runs duplicate, on line 2\n");
    CHECK(odd("duplicate=f11 a\nselect_next=f11\n") == "~2 f11 a never runs duplicate: f11 runs select_next, on line 3\n");
    CHECK(odd("duplicate=ctrl+g ctrl+x\n") == "~1 ctrl+g ctrl+x was a key of goto_line, which loses it\n");
    CHECK(odd("goto_symbol=ctrl+y\nbuild=ctrl+k\n").find("~1 ctrl+y was a key of redo, which loses it\n~2 ctrl+k was in the keys of travel_to_pane_left and ") == 0);
    CHECK(keys.label("redo") != "" && keys.label("toggle_sidebar") == "");
    const auto wrong = keys.load(ini_lines("[keys]\nsave=ctrl+nonsense\nnothing=f2\nundo=\n"), exists);
    CHECK(wrong.size() == 2 && wrong[0].line == 1 && wrong[1].text == "There is no command nothing");
}

void test_words() {
    const std::string text = "alpha = beta.x\nal\nbeta.gamma(alpha, 12ab, é_1)\n";
    const auto words = pydef::words(text, text.find("al\n"));
    std::string all;
    for (const auto &w : words) all += w.text + (w.attribute ? "." : "") + std::to_string(w.distance) + " ";
    CHECK(all == "alpha14 beta3 x.2 gamma.8 é_127 ");
}

void test_project_file(const fs::path &root) {
    namespace pf = project_file;
    CHECK(pf::named("/a/thesis.project.stc") && !pf::named("/a/.project.stc") && !pf::named("/a/thesis.stc"));
    CHECK(pf::title("/a/my thesis.project.stc") == "my thesis");
    CHECK(pf::with_extension("/a/thesis") == "/a/thesis.project.stc");
    CHECK(pf::with_extension("/a/v1.2") == "/a/v1.2.project.stc");
    CHECK(pf::with_extension("/a/thesis.stc") == "/a/thesis.project.stc");
    CHECK(pf::with_extension("/a/thesis.project") == "/a/thesis.project.stc");
    CHECK(pf::with_extension("/a/thesis.project.stc") == "/a/thesis.project.stc");

    CHECK(pf::to_saved("/a/b/src/x.py", "/a/b") == "src/x.py");
    CHECK(pf::to_saved("/a/b", "/a/b") == ".");
    CHECK(pf::to_saved("/a/bc/x.py", "/a/b") == "/a/bc/x.py");
    CHECK(pf::to_saved("/a/x.py", "") == "/a/x.py");
    CHECK(pf::from_saved(".", "/a/b") == "/a/b");
    CHECK(pf::from_saved("src/x.py", "/a/b") == "/a/b/src/x.py");
    CHECK(pf::from_saved("../x.py", "/a/b") == "/a/x.py");
    CHECK(pf::from_saved("/c/x.py", "/a/b") == "/c/x.py");
    CHECK(pf::from_saved("", "/a/b").empty());

    const std::string id = "0123456789abcdef0123456789abcdef";
    const std::string text = "# note\n[project]\nformat=1\nid=" + id + "\nfolder=.\n";
    CHECK(pf::problem(text).empty() && pf::id_in(text) == id);
    CHECK(pf::problem("[project]\nformat=1\nfolder=.\n").empty());  // Written by hand.
    CHECK(!pf::problem("").empty() && !pf::problem("words\n").empty() && !pf::problem("[project]\nfolder=.\n").empty());
    CHECK(pf::problem("[project]\nformat=2\n").find("newer") != std::string::npos);
    CHECK(pf::id_in("[project]\nformat=1\nid=../../../../tmp/somewhere-else-x\n").empty());

    const fs::path base = pf::canonical(root) / "projects", state = base / "state", here = base / "here", there = base / "there";
    fs::create_directories(here / "src");
    fs::create_directories(there);
    const fs::path file = here / "p.project.stc", other = there / "p.project.stc";
    write(file, text);
    write(here / "src/x.py", "x\n");
    auto place = pf::find_place(state, file, id);
    CHECK(place.id == id && place.before.empty() && place.state == state / "projects" / id);
    pf::remember_place(place, file);
    CHECK(pf::recent(state, 5) == std::vector<fs::path>{file});
    CHECK(pf::recent(state, 0).empty() && pf::recent(state, 5, file).empty());
    bool others = false;
    CHECK(pf::recent(state, 5, {}, 0, &others).empty() && others);
    // A symbolic link is the same project.
    fs::create_symlink(file, base / "link.project.stc");
    CHECK(pf::app_id(base / "link.project.stc") == pf::app_id(file) && pf::app_id(file) != pf::app_id(other));
    // A copy gets an id of its own, a moved file keeps it.
    write(other, text);
    CHECK(pf::find_place(state, other, id).id != id);
    fs::remove(file);
    place = pf::find_place(state, other, id);
    CHECK(place.id == id && place.before == here);
    // The file alone moved: what it names is still in the old folder.
    CHECK(pf::base_folder(other, here, {".", "src/x.py"}) == here);
    CHECK(pf::base_folder(other, here, {"."}) == here);
    fs::create_directories(there / "src");
    write(there / "src/x.py", "x\n");
    CHECK(pf::base_folder(other, here, {".", "src/x.py"}) == there);
    CHECK(pf::base_folder(other, base / "none", {"."}) == there);
    // Unsaved text of a project without its file.
    CHECK(pf::abandoned(state).empty());
    fs::create_directories(state / "projects" / id / "recovery/1-1");
    auto left = pf::abandoned(state);
    CHECK(left.size() == 1 && left[0].second == file);
    pf::remember_place(place, other);
    CHECK(pf::abandoned(state).empty());

    // Another process sees which project is open, and stops seeing it at its end.
    int ready[2], finish[2];
    CHECK(!::pipe(ready) && !::pipe(finish));
    const pid_t child = ::fork();
    if (!child) {
        char c = 0;
        {
            pf::OpenMark mark;
            mark.set(place.state, other, {there});
            mark.set(place.state, other, {there, here / "src"});
            (void)!::write(ready[1], "x", 1);
            (void)!::read(finish[0], &c, 1);
        }
        ::_exit(0);
    }
    char c = 0;
    CHECK(::read(ready[0], &c, 1) == 1);
    CHECK(pf::owner_of(state, there / "src/x.py") == other);
    CHECK(pf::owner_of(state, here / "src/new.py") == other);
    CHECK(!pf::owner_of(state, here / "x.py") && !pf::owner_of(state, base / "there2/x.py"));
    CHECK(::write(finish[1], "x", 1) == 1);
    ::waitpid(child, nullptr, 0);
    CHECK(!pf::owner_of(state, there / "src/x.py"));
    for (int fd : {ready[0], ready[1], finish[0], finish[1]}) ::close(fd);
}

void test_count() {
    const auto count = [](std::string_view text) {
        TextCount c;
        c.add(text);
        return std::pair(c.words, c.chars);
    };
    CHECK(count("") == std::pair(size_t(0), size_t(0)));
    CHECK(count("one") == std::pair(size_t(1), size_t(3)));
    CHECK(count("  two\twords \n") == std::pair(size_t(2), size_t(13)));
    CHECK(count("caf\xc3\xa9 \xe6\xbc\xa2\xe5\xad\x97\r\nx\r\r\n") == std::pair(size_t(3), size_t(11)));
    // The same however the text is cut, against a plain count.
    std::string text;
    unsigned seed = 7;
    for (int i = 0; i < 3000; ++i) {
        seed = seed * 1103515245 + 12345;
        text += std::array{"a", " ", "\r\n", "\r", "\n", "\xc3\xa9", "word", "\t"}[seed >> 16 & 7];
    }
    size_t words = 0, chars = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
        words += !space(text[i]) && (!i || space(text[i - 1]));
        chars += (text[i] & 0xC0) != 0x80 && !(i && text[i] == '\n' && text[i - 1] == '\r');
    }
    for (const size_t part : {text.size(), size_t(1), size_t(7), size_t(255), size_t(256), size_t(1000)}) {
        TextCount c;
        for (size_t at = 0; at < text.size(); at += part) c.add(std::string_view(text).substr(at, part));
        CHECK(c.words == words && c.chars == chars);
    }
}

void test_hard_wrap() {
    using hardwrap::Kind;
    // Every line of the text, at column 20 unless told otherwise.
    auto check = [](std::string text, Kind kind, const std::string &want, int limit = 20) {
        const std::string given = text;
        const auto found = hardwrap::breaks(text, {{0, text.size()}}, kind, limit, 4);
        for (auto it = found.rbegin(); it != found.rend(); ++it) text.replace(it->from, it->to - it->from, "\n" + it->prefix);
        if (text == want) return;
        std::fprintf(stderr, "hard wrap of:\n%s\ngave:\n%s\nnot:\n%s\n", given.c_str(), text.c_str(), want.c_str());
        ++failures;
    };
    auto same = [&](const std::string &text, Kind kind, int limit = 20) { check(text, kind, text, limit); };
    CHECK(hardwrap::columns("a\tb", 4) == 5 && hardwrap::columns("\xc3\xb1\xe4\xb8\xad", 4) == 3 && hardwrap::columns("e\xcc\x81\xff", 4) == 2);
    CHECK(hardwrap::breaks("one two", {{0, 7}}, Kind::Plain, 0, 4).empty() && hardwrap::breaks("one two", {}, Kind::Plain, 3, 4).empty());

    // Exactly at the ruler, one past it, and the short line below left alone.
    same("aaaa bbbb cccc ddddd\nshort\n", Kind::Plain);
    check("aaaa bbbb cccc dddddd\nshort\n", Kind::Plain, "aaaa bbbb cccc\ndddddd\nshort\n");
    check("  aaaa bbbb cccc dddd  eeee ffff gggg hhhh", Kind::Plain, "  aaaa bbbb cccc\n  dddd  eeee ffff\n  gggg hhhh");
    same("aaaa bbbb cccc ddddd   ", Kind::Plain);  // Blanks at the end do not count.
    // Words longer than the limit stay whole.
    same("http://example.org/a/very/long/address", Kind::Plain);
    check("see http://example.org/a/very/long/address now", Kind::Plain, "see\nhttp://example.org/a/very/long/address\nnow");
    check("ñandú ñandú ñandú ña ñandú", Kind::Plain, "ñandú ñandú ñandú ña\nñandú");
    check("\taaaa bbbb cccc dddd", Kind::Plain, "\taaaa bbbb cccc\n\tdddd");
    // Lists, quotations and comments. No line begins like an item by accident.
    check("- aaaa bbbb cccc dddd eeee", Kind::Plain, "- aaaa bbbb cccc\n  dddd eeee");
    check("aaaa bbbb cccc ddd - eeee", Kind::Plain, "aaaa bbbb cccc ddd -\neeee");
    check("aaaa bbbb cccc dddd - eeee", Kind::Plain, "aaaa bbbb cccc\ndddd - eeee");
    check("aaaa bbbb cccc in 12. Dddd", Kind::Plain, "aaaa bbbb cccc\nin 12. Dddd");
    check("# aaaa bbbb cccc dddd eeee", Kind::Plain, "# aaaa bbbb cccc\n# dddd eeee");
    check("aaaa bbbb cccc dddd eeee\r\nx y\r\n", Kind::Plain, "aaaa bbbb cccc dddd\neeee\r\nx y\r\n");
    same("key = aaaa bbbb cccc dddd eeee", Kind::Ini);
    check("; aaaa bbbb cccc dddd eeee", Kind::Ini, "; aaaa bbbb cccc\n; dddd eeee");
    // Of JavaScript, JSON, CSS and HTML only the comments with two slashes.
    check("  // aaaa bbbb cccc dddd", Kind::Code, "  // aaaa bbbb cccc\n  // dddd");
    same("const a = bbbb + cccc + dddd;", Kind::Code);
    same("/* aaaa bbbb cccc dddd eeee */", Kind::Code);
    same("<p>aaaa bbbb cccc dddd eeee</p>", Kind::Code);

    // Only the lines asked for.
    {
        const std::string text = "aaaa bbbb cccc\naaaa bbbb cccc\naaaa bbbb cccc";
        const auto one = hardwrap::breaks(text, {{17, 18}}, Kind::Plain, 10, 4), two = hardwrap::breaks(text, {{0, 0}, {30, 44}}, Kind::Plain, 10, 4);
        CHECK(one.size() == 1 && one[0].from == 24 && one[0].to == 25);
        CHECK(two.size() == 2 && two[0].from == 9 && two[1].from == 39);
    }

    // Python: comments and docstrings, never code.
    same("value = first + second + third + 'aa bb cc dd ee ff'\n", Kind::Python);
    check("    # aaaa bbbb cccc dddd\n", Kind::Python, "    # aaaa bbbb cccc\n    # dddd\n");
    check("#: aaaa bbbb cccc dddd\n", Kind::Python, "#: aaaa bbbb cccc\n#: dddd\n");
    check("x = 1  # aaaa bbbb cccc\n", Kind::Python, "x = 1  # aaaa bbbb\n# cccc\n");
    same("a_long_name = another_one  # aaaa bbbb\n", Kind::Python);
    same("# type: ignore[one, two, three]\n#!/usr/bin/env python3 -s -u\n# aaaa bbbb cccc dddd  # noqa: E501\n", Kind::Python);
    check(R"(def f():
    """Aaaa bbbb cccc dddd.

    Eeee ffff gggg hhhh
    """
    x = '''aaaa bbbb cccc dddd eeee'''
)", Kind::Python, R"(def f():
    """Aaaa bbbb
    cccc dddd.

    Eeee ffff gggg
    hhhh
    """
    x = '''aaaa bbbb cccc dddd eeee'''
)");
    same("def f():\n    'aaaa bbbb cccc dddd eeee'\n", Kind::Python);  // One quote ends with its line.
    same("x = \\\n    '''aaaa bbbb cccc dddd'''\nf(\n    '''aaaa bbbb cccc dddd''')\n", Kind::Python);
    same("'''aaaa bbbb cccc dddd'''  # noqa\n", Kind::Python);
    same("x = '''\n# aaaa bbbb cccc dddd\n'''\n", Kind::Python);
    check(R"("""A.

Args:
    aaaa: bbbb cccc dddd
        eeee ffff gggg hhhh
    b: c

Aaaa bbbb cccc: dddd
""")", Kind::Python, R"("""A.

Args:
    aaaa: bbbb cccc
        dddd
        eeee ffff
        gggg hhhh
    b: c

Aaaa bbbb cccc: dddd
""")");
    same(R"("""A.

>>> aaaa(bbbb, cccc, dddd)
[1, 2, 3, 4, 5, 6, 7, 8]

B::

    aaaa bbbb cccc dddd eeee
""")", Kind::Python);
    check("'''A.\n\n:param x: aaaa bbbb\n'''\n", Kind::Python, "'''A.\n\n:param x: aaaa\n    bbbb\n'''\n", 15);
    // While the text is still being written.
    check("# aaaa bbbb cccc dddd", Kind::Python, "# aaaa bbbb cccc\n# dddd");
    check("'''aaaa bbbb cccc dddd", Kind::Python, "'''aaaa bbbb cccc\ndddd");

    // LaTeX.
    check("% aaaa bbbb cccc dddd\naaaa bbbb % cccc dddd\naaaa bbbb cccc dddd % ee\n", Kind::LaTeX,
          "% aaaa bbbb cccc\n% dddd\naaaa bbbb % cccc\n% dddd\naaaa bbbb cccc dddd\n% ee\n");
    check("aaaa 100\\% bbbb cccc dddd", Kind::LaTeX, "aaaa 100\\% bbbb cccc\ndddd");
    check("aaaa bbbb \\verb|cc dd ee ff| gg", Kind::LaTeX, "aaaa bbbb\n\\verb|cc dd ee ff|\ngg");
    check("aaaa bbbb cccc eee.\\ dddd", Kind::LaTeX, "aaaa bbbb cccc\neee.\\ dddd");
    same("\\begin{verbatim}\naaaa bbbb cccc dddd eeee\n\\end{verbatim}\n% !TEX program = xelatex -x\n", Kind::LaTeX);
    check("aaaa bbbb cccc dddd - eeee", Kind::LaTeX, "aaaa bbbb cccc dddd\n- eeee");
    check("  title = {Aaaa bbbb cccc},", Kind::BibTeX, "  title = {Aaaa bbbb\n  cccc},");

    // Markdown and reStructuredText.
    same(R"(---
title: aaaa bbbb cccc dddd
---
# Aaaa bbbb cccc dddd

```
aaaa bbbb cccc dddd eeee
```

    aaaa bbbb cccc dddd eeee

a | b
--|--
aaaa bbbb cccc | dddd eeee

[ref]: http://zz.yy "aaaa bbbb"
)", Kind::Markdown);
    check("> aaaa bbbb cccc dddd\n\n1. aaaa bbbb cccc dddd\n\n   aaaa bbbb cccc dddd\n", Kind::Markdown,
          "> aaaa bbbb cccc\n> dddd\n\n1. aaaa bbbb cccc\n   dddd\n\n   aaaa bbbb cccc\n   dddd\n");
    same(R"(Aaaa bbbb cccc dddd eeee
========================

.. image:: aaaa bbbb cccc dddd

.. code-block:: python

   aaaa bbbb cccc dddd eeee

====  ====
aaaa  bbbb cccc dddd eeee
====  ====
aaaa  bbbb cccc dddd eeee
====  ====
)", Kind::Rst);
    check(R"(.. note:: aaaa bbbb cccc dddd

Aaaa bbbb::

   aaaa bbbb cccc dddd eeee

aaaa bbbb cccc dddd eeee
)", Kind::Rst, R"(.. note:: aaaa bbbb
   cccc dddd

Aaaa bbbb::

   aaaa bbbb cccc dddd eeee

aaaa bbbb cccc dddd
eeee
)");
    same("-   \n", Kind::Rst);

    // Any text: the breaks are blanks, in order and between words.
    const char *const pieces[] = {" ", " ", "  ", "\n", "\r\n", "\t", "aaa", "bb", "#", "%", "\"\"\"", "'", "\\", "- ", "::", "|", "```", ">", "(", ")", "\xff", "ñ", "1. ", "=="};
    for (unsigned seed = 1; seed < 400; ++seed) {
        std::string text;
        unsigned state = seed * 2654435761u;
        for (int i = 0; i < 120; ++i) text += pieces[(state = state * 1103515245u + 12345u) / 65536 % std::size(pieces)];
        for (Kind kind : {Kind::Plain, Kind::LaTeX, Kind::BibTeX, Kind::Ini, Kind::Markdown, Kind::Rst, Kind::Python}) {
            size_t last = 0;
            for (const auto &b : hardwrap::breaks(text, {{0, text.size() / 2}, {text.size() / 2 + 1, text.size()}}, kind, 12, 4)) {
                CHECK(b.from >= last && b.to > b.from && b.to < text.size() &&
                      text.substr(b.from, b.to - b.from).find_first_not_of(" \t") == std::string::npos);
                last = b.to;
            }
        }
    }
}

void test_remember(const fs::path &dir) {
    const auto keep = [](const char *c) { return CommandMemory::worth_keeping(c); };
    CHECK(keep("ls") && keep("git commit -m 'one; two'") && keep("echo \\\"x") && keep("find . -name '*.py' | wc -l"));
    CHECK(!keep("") && !keep("l") && !keep(" secret") && !keep("# note") && !keep("echo 'open") && !keep("ls \\") && !keep("ls |") && !keep("ls &&"));
    CHECK(!keep("for i in 1 2; do") && !keep("done") && !keep("cat <<EOF") && !keep("a\tb") && !keep(std::string(2000, 'x').c_str()));
    // bash with times, zsh's extended history with a command of two lines and a byte it writes in its own way.
    CHECK(CommandMemory::read_history("#1700000000\nls -la\npwd\n") == (std::vector<std::string>{"ls -la", "pwd"}));
    CHECK(CommandMemory::read_history(": 1700000000:0;make all \n: 1700000001:2;for x\\\ndo ls\\\ndone\n: 1700000002:0;echo \xc3\x83\x81\n: no time\n") ==
          (std::vector<std::string>{"make all", "echo \xc3\xa1", ": no time"}));
    const fs::path own = dir / "made/terminal-commands", history = dir / "history";
    std::ofstream(history) << "git status\ngit push\ncd gone\n";
    CommandMemory m;
    m.load(own, history);
    CHECK(m.size() == 3 && m.suggest("git", "/a") == "git push" && m.suggest("git push", "/a").empty() && m.suggest("x", "/a").empty());
    m.add("git log", "/a");
    m.add("git log", "/a");
    m.add("git diff", "/b");
    m.add(" git secret", "/a");
    CHECK(m.size() == 5 && m.suggest("git ", "/a") == "git log" && m.suggest("git ", "/b") == "git diff" && m.suggest("git ", "/c") == "git diff");
    CHECK(m.suggest("g", "/c", [](const std::string &c) { return c != "git diff"; }) == "git log" && m.suggest(" g", "/a").empty());
    CHECK((fs::status(own).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
    CommandMemory again;
    again.load(own, history);
    CHECK(again.size() == 5 && again.suggest("git ", "/a") == "git log");
    CHECK(again.forget() && !fs::exists(own) && again.size() == 3 && again.suggest("git ", "/a") == "git push" && fs::exists(history));
    // A long file is cut to its newer half.
    std::ofstream many(own);
    for (int i = 0; i < 10001; ++i) many << "1\t/a\tcommand " << i << "\n";
    many.close();
    again.load(own, {});
    again.load(own, {});
    CHECK(again.size() == 5000 && again.suggest("command ", "/a") == "command 10000");
}

void test_selections();  // selections.cpp
void test_counting();    // counting.cpp

static void test_packed() {
    std::string text, noise;
    unsigned x = 7;
    for (int i = 0; i < 40000; ++i) text += "line " + std::to_string(i) + " ñ\n";
    for (int i = 0; i < 200000; ++i) noise += static_cast<char>((x = x * 1103515245 + 12345) >> 16);
    const Packed kept{text}, small = Packed::smaller(kept);
    CHECK(small.packed && small.size == text.size() && small.bytes.size() < text.size() / 3);
    CHECK(small.text() == text && kept.text() == text);
    CHECK(Packed::smaller(small).text() == text);
    for (const std::string &other : {std::string(), std::string("short\n"), noise}) {  // Not worth it.
        const Packed same = Packed::smaller(Packed{other});
        CHECK(!same.packed && same.text() == other);
    }
    Packed broken = small;
    broken.bytes.resize(broken.bytes.size() / 2);
    CHECK(!broken.text());
}

// ------------------------------------------------------- JSON, YAML and the web

// Styles a page from every line on, in pieces, and compares with styling it whole.
void same_from_everywhere(Page &page, Scintilla::ILexer5 *lexer, Sci_Position piece = 3) {
    const std::string whole = page.style;
    const auto lines = static_cast<Sci_Position>(std::count(page.text.begin(), page.text.end(), '\n'));
    for (Sci_Position line = 0; line < lines; ++line) {
        const Sci_Position from = page.LineStart(line);
        page.style.replace(static_cast<size_t>(from), std::string::npos, page.text.size() - static_cast<size_t>(from), '\0');
        for (Sci_Position at = line; page.LineStart(at) < page.Length(); at += piece) {
            const Sci_Position a = page.LineStart(at), z = page.LineStart(at + piece);
            lexer->Lex(static_cast<Sci_PositionU>(a), z - a, a ? static_cast<unsigned char>(page.StyleAt(a - 1)) : 0, &page);
        }
        // The colour of a blank is not seen.
        for (size_t i = 0; i < whole.size(); ++i)
            if (page.text[i] == ' ' || page.text[i] == '\n') page.style[i] = whole[i];
        if (page.style != whole) {
            const size_t at = static_cast<size_t>(std::mismatch(whole.begin(), whole.end(), page.style.begin()).first - whole.begin());
            std::fprintf(stderr, "from line %td, other styles at %zu: %.20s\n", line, at, page.text.c_str() + at);
        }
        CHECK(page.style == whole);
        page.style = whole;
    }
}

void test_web_highlight() {
    const auto lex = [](Page &p, const Lexilla::LexerModule &module, Language language, std::initializer_list<std::pair<int, const char *>> words = {},
                        std::initializer_list<const char *> on = {}) {
        auto *lexer = highlighter(module.Create(), language);
        for (const auto &[n, list] : words) lexer->WordListSet(n, list);
        for (const char *name : on) lexer->PropertySet(name, "1");
        if (is_script(language)) lexer->PropertySet("lexer.cpp.backquoted.strings", "2");
        lexer->Lex(0, p.Length(), 0, &p);
        return lexer;
    };
    {
        Page p("{\n  \"name\": \"x\\ny\", // why\n  \"n\": [1.5e3, true],\n  \"bad\": nope\n}\n");
        auto *lexer = lex(p, lmJSON, Language::Json, {{0, "true false null"}}, {"lexer.json.allow.comments", "lexer.json.escape.sequence"});
        CHECK(p.of("\"name\"") == SCE_JSON_PROPERTYNAME && p.of("\\n") == SCE_JSON_ESCAPESEQUENCE && p.of("// why") == SCE_JSON_LINECOMMENT);
        CHECK(p.of("1.5e3") == SCE_JSON_NUMBER && p.of("true") == SCE_JSON_KEYWORD && p.of("nope") == SCE_JSON_ERROR);
        CHECK(p.of("{") == ink_bracket && p.of("[") == ink_bracket && p.of(",") == ink_separator);
        same_from_everywhere(p, lexer);
        lexer->Release();
    }
    {
        Page p("import a from 'b';\nconst f = async (x) => `v ${x.new + g(1)} w`;\n/* one\n two */ class A { get = /[/]x/g; }\nif (a.default / 2) f(\"q\\n\");\n// last\n`open\nstill ${ {a: 1} } on`\n");
        auto *lexer = lex(p, lmCPP, Language::JavaScript, {{0, "import from if new default"}, {1, "const async class"}, {3, "true"}}, {"lexer.cpp.escape.sequence"});
        CHECK(p.of("import") == SCE_C_WORD && p.of("const") == SCE_C_WORD2 && p.of("'b'") == SCE_C_CHARACTER);
        CHECK(p.of("new") == SCE_C_IDENTIFIER && p.of("default") == SCE_C_IDENTIFIER && p.of("g") == ink_call);
        CHECK(p.of(" two */") == SCE_C_COMMENT && p.of("/[/]x/g") == SCE_C_REGEX && p.of("\\n") == SCE_C_ESCAPESEQUENCE);
        CHECK(p.of("still ") == SCE_C_STRINGRAW && p.of(" on`") == SCE_C_STRINGRAW && p.of("// last") == SCE_C_COMMENTLINE);
        same_from_everywhere(p, lexer);
        lexer->Release();
    }
    {
        Page p("@media (min-width: 3em) {\n  a.big:hover, #top { color: #fff; margin: -1.5px auto; }\n}\n/* so\n on */\nb { content: \"x\"; }\n");
        auto *lexer = lex(p, lmCss, Language::Css);
        CHECK(p.of("a", 2) == SCE_CSS_TAG && p.of("big") == SCE_CSS_CLASS && p.of("top") == SCE_CSS_ID);
        CHECK(p.of("#fff") == ink_number && p.of("-1.5px") == ink_number && p.of("auto") == SCE_CSS_VALUE && p.of(" on */") == SCE_CSS_COMMENT);
        same_from_everywhere(p, lexer);
        lexer->Release();
    }
    {
        Page p("<!DOCTYPE html>\n<html>\n<style media=\"a>b\">\n  /* <b> */\n  p { color: red;\n    margin: 4px }\n</style>\n<p class=\"x\">Text &amp; more { color: red }</p>\n"
               "<script>\n  const a = \"</b>\"; // <style> no\n  f(1);\n</script>\n<STYLE>i { top: 1px }</STYLE><b>end</b>\n<style\n  id=q>\nu { left: 2px }\n");
        auto *lexer = lex(p, lmHTML, Language::Html, {{1, "const"}}, {"fold", "fold.html"});
        CHECK(p.of("</style>") == SCE_H_TAG && p.of("&amp;") == SCE_H_ENTITY && p.of("class") == SCE_H_ATTRIBUTE);
        CHECK(p.of("/* <b> */") == css_in_page + SCE_CSS_COMMENT);
        CHECK(p.of("red") == css_in_page + SCE_CSS_VALUE && p.of("red", 2) == SCE_H_DEFAULT);
        CHECK(p.of("4px") == css_in_page + 24 && p.of("1px") == css_in_page + 24 && p.of("2px") == css_in_page + 24);
        CHECK(p.of("const") == SCE_HJ_KEYWORD && p.of("// <style> no") == SCE_HJ_COMMENTLINE && p.of("end") == SCE_H_DEFAULT);
        same_from_everywhere(p, lexer);
        lexer->Release();
    }
    {
        Page p("%YAML 1.2\n---\n# note\nname: \"a: b\\n\" # more\nlist:\n- one\n- {x: 1, y: [yes, 2024-01-02]}\n- key: 'it''s'\n  url: http://x.org/a#b\n"
               "text: |\n  not: a key\n\n  # nor this\nnext: &here !!str 12\nopen: \"one\n  two: three\"\nlast: *here\n'q k': ~\n- >\n plain\nend: 1.5e-3\n");
        auto *lexer = lex(p, lmProps, Language::Yaml);
        CHECK(p.of("%YAML 1.2") == ink_control && p.of("---") == ink_mark && p.of("# note") == ink_comment && p.of("# more") == ink_comment);
        CHECK(p.of("name") == ink_key && p.of("a: b") == ink_string && p.of("\\n") == ink_escape && p.of("one") == ink_string);
        CHECK(p.of("x") == ink_key && p.of("yes") == ink_constant && p.of("2024-01-02") == ink_number && p.of("''") == ink_escape);
        CHECK(p.of("http://x.org/a#b") == ink_string && p.of("not: a key") == ink_string && p.of("# nor this") == ink_string);
        CHECK(p.of("&here") == ink_name && p.of("!!str") == ink_builtin && p.of("12") == ink_number && p.of("two: three") == ink_string);
        CHECK(p.of("*here") == ink_name && p.of("q k") == ink_key && p.of("~") == ink_constant && p.of("end") == ink_key && p.of("1.5e-3") == ink_number);
        same_from_everywhere(p, lexer, 1);
        lexer->Release();
    }
    // Any bytes at all, cut anywhere, and nothing is read or written outside them.
    uint32_t seed = 5;
    const auto random = [&seed](size_t n) { return (seed = seed * 1103515245 + 12345) / 65536 % n; };
    const std::string_view pieces[] = {"<style>", "</style>", "<style", "<script>", "</script>", "{", "}", "\"", "'", "`", "${", "/*", "*/", "<!--", "-->", "\n", "\r\n", "\r",
                                       " ", ": ", "- ", "|", ">", "#", "a", "1", "\xc3\xb1", "\\", ";", "&", "/", "\t", ",", "[", "]", "%"};
    const std::pair<const Lexilla::LexerModule *, Language> kinds[] = {{&lmJSON, Language::Json}, {&lmCPP, Language::TypeScript}, {&lmCss, Language::Css},
                                                                     {&lmHTML, Language::Html}, {&lmProps, Language::Yaml}};
    for (int round = 0; round < 1500; ++round) {
        std::string text;
        for (size_t n = random(40); n-- > 0;) text += pieces[random(std::size(pieces))];
        const auto &[module, language] = kinds[static_cast<size_t>(round) % std::size(kinds)];
        Page p(text);
        auto *lexer = highlighter(module->Create(), language);
        lexer->PropertySet("fold", "1");
        lexer->PropertySet("fold.html", "1");
        lexer->Lex(0, p.Length(), 0, &p);
        lexer->Fold(0, p.Length(), 0, &p);
        CHECK(p.style.size() == text.size());
        lexer->Release();
        lint::json(text, static_cast<lint::Json>(round % 3));
        lint::yaml(text);
    }
}

void test_lint() {
    using lint::Json;
    // The text that each problem marks, and how its message starts.
    const auto told = [](std::string_view text, const std::vector<lint::Problem> &found) {
        std::string out;
        for (const auto &p : found) {
            CHECK(p.from <= p.to && p.to <= text.size());
            out += (out.empty() ? "" : "; ") + std::string(text.substr(p.from, p.to - p.from)) + (p.warning ? " ? " : " ! ") + p.text.substr(0, 18);
        }
        return out;
    };
    const auto json = [&](std::string_view text, Json kind = Json::strict) { return told(text, lint::json(text, kind)); };
    const auto yaml = [&](std::string_view text) { return told(text, lint::yaml(text)); };
    const auto is = [](const std::string &got, std::string_view wanted) {
        if (got != wanted) std::fprintf(stderr, "got    %s\nwanted %.*s\n", got.c_str(), static_cast<int>(wanted.size()), wanted.data());
        return got == wanted;
    };
    for (const char *good : {"{}", "[]", "1", "\"x\"", " null\n", "{\"a\": [1, -2.5e+3, 0, 0.1, true, false, null, \"\\u00e1\\n\\\"\"], \"b\": {\"a\": {}}}"}) CHECK(is(json(good), ""));
    CHECK(is(json("{\"a\": 1 \"b\": 2}"), "\"b\" ! A comma is missing"));
    CHECK(is(json("{\"a\": 1,}"), ", ! JSON has no comma ") && is(json("[1, 2,\n]"), ", ! JSON has no comma "));
    CHECK(is(json("{,}"), ", ! A value is missing"));
    CHECK(is(json("[1 2]"), "2 ! A comma is missing") && is(json("[1,,2]"), ", ! A value is missing"));
    CHECK(is(json("{\"a\" 1}"), "1 ! A colon is missing") && is(json("{\"a\"}"), "} ! The key before thi") && is(json("{\"a\":}"), "} ! A value is missing"));
    CHECK(is(json("{a: 1}"), "a ! A key is written i") && is(json("{'a': 1}"), "'a' ! JSON takes text in"));
    CHECK(is(json("{\"a\": 1, \"a\": 2}"), "\"a\" ? This key is in the") && is(json("[{\"a\": 1}, {\"a\": 2}]"), ""));
    CHECK(is(json("[1, [2, 3]"), "[ ! This [ is never cl") && is(json("{\"a\": [1}"), "[ ! This [ is never cl") && is(json("1]"), "] ! Nothing is open th"));
    CHECK(is(json("[True, None, NaN, 01, .5, +1, 1., word]"), "True ! This is written in; None ! This is written nu; NaN ! JSON has no NaN.; 01 ! This is not a numb; .5 ! This is not a numb; "
                                                                "+1 ! This is not a numb; 1. ! This is not a numb; word ! Text is written in"));
    CHECK(is(json("[\"open\n, 1]"), "\"open ! The closing quote ") && is(json("[\"a\\q\"]"), "\\q ! JSON has no such e") && is(json("[\"a\tb\"]"), "\t ! A tab in a text is"));
    CHECK(is(json("{} {}"), "{ ! Only one value can") && is(json("{\"a\": 1}\n{\"a\": 2}\n", Json::lines), "") && is(json("1 2\n3", Json::lines), "2 ! Each line holds on"));
    CHECK(is(json("// a\n[1, /* b */ 2,]"), "// a ! JSON has no commen; /* b */ ! JSON has no commen; , ! JSON has no comma ") && is(json("// a\n[1, /* b */ 2,]", Json::comments), ""));
    CHECK(lint::json(std::string(300000, '['), Json::strict).size() == lint::most_problems);
    // The limit holds within one text, and over many lines or brackets.
    std::string many = "[\"", closed = "[", rows;
    for (int i = 0; i < 355; ++i) {
        many += "\\q";
        closed += "{";
        rows += "{\n";
    }
    CHECK(lint::json(many + "\"]", Json::strict).size() == lint::most_problems && lint::json(closed + "]", Json::strict).size() == lint::most_problems);
    CHECK(lint::json(rows, Json::lines).size() == lint::most_problems);
    // A record ends with its line.
    CHECK(is(json("{\"x\":\n42}\n{\"y\": 1}\r\n", Json::lines), "{ ! This { is never cl; } ! Nothing is open th"));
    // The same key, however it is written.
    CHECK(is(json("{\"a\": 1, \"\\u0061\": 2}"), "\"\\u0061\" ? This key is in the") && is(json("{\"\\ud83d\\ude00\": 1, \"\xf0\x9f\x98\x80\": 2}"), "\"\xf0\x9f\x98\x80\" ? This key is in the"));
    CHECK(is(json("{\"\\u00e1\\/\": 1, \"\xc3\xa1/\": 2}"), "\"\xc3\xa1/\" ? This key is in the") && is(json("{\"\\n\": 1, \"n\": 2, \"\\\\n\": 3}"), ""));
    CHECK(lint::json_kind("/a/CAPS.JSONC") == Json::comments && lint::json_kind("B.JSONL") == Json::lines);
    CHECK(lint::json_kind("/a/tsconfig.json") == Json::comments && lint::json_kind("/a/.vscode/settings.json") == Json::comments);
    CHECK(lint::json_kind("/a/b.json") == Json::strict && lint::json_kind("b.jsonl") == Json::lines && lint::json_kind("x.sublime-keymap") == Json::comments);

    for (const char *good : {"a: 1\nb:\n  - x\n  - y: 2\n    z: 3\n", "- &p {a: 1}\n- <<: *p\n  <<: *p\n", "a: |\n  x: : y\n\tb\n", "%YAML 1.2\n---\na: 1\n...\n---\na: 1\n", "on: push\nrun: ${{ matrix.x }}\n",
                             "a: \"\xc3\xb1\"\n", "[a, b, {c: d}]\n"}) CHECK(is(yaml(good), std::string_view(good).find('\t') == std::string_view::npos ? "" : "\tb ! YAML is indented w"));
    CHECK(is(yaml("a: 1\n b: 2\n"), ": 2 ! A colon is not exp") && is(yaml("\xc3\xb1: 1\n\tb: 2\n"), "\tb: 2 ! YAML is indented w"));
    CHECK(is(yaml("a: 1\nb: 2\na: 3\n"), "a ? This key is in the") && is(yaml("- a: 1\n- a: 2\n"), ""));
    // A number is not the text with its digits.
    CHECK(is(yaml("1: a\n\"1\": b\n"), "") && is(yaml("yes: a\n'yes': b\n"), "") && is(yaml("!!str 1: a\n1: b\n"), ""));
    // The same key written in two ways, and two keys that only look alike to some version of YAML.
    for (const char *twice : {"123abc: a\n\"123abc\": b\n", "2026-report: a\n'2026-report': b\n", "!!int 1: a\n1: b\n", "0x10: a\n16: b\n", "+5: a\n5: b\n",
                              "1.50: a\n1.5: b\n", "True: a\ntrue: b\n", "~: a\nnull: b\n", "2026-01-02: a\n2026-01-02: b\n", "12:30: a\n12:30: b\n",
                              "1.2.3: a\n\"1.2.3\": b\n"})
        CHECK(yaml(twice).find("This key is in the") != std::string::npos);
    for (const char *apart : {"1.5: a\n\"1.5\": b\n", "2026-01-02: a\n\"2026-01-02\": b\n", "010: a\n8: b\n", "010: a\n\"010\": b\n", "12:30: a\n\"12:30\": b\n",
                              "1_000: a\n\"1_000\": b\n", "1e3: a\n\"1e3\": b\n", "1: a\n1.0: b\n", "-1: a\n1: b\n", "yes: a\ntrue: b\n", "null: a\n\"null\": b\n"})
        CHECK(is(yaml(apart), ""));
    CHECK(is(yaml("a: 1\n\"a\": 2\n"), "\"a\" ? This key is in the") && is(yaml("1: a\n1: b\n"), "1 ? This key is in the") && is(yaml("\"1\": a\n!!str 1: b\n").substr(0, 7), "!!str 1"));
    CHECK(is(yaml("a: \"open\nb: 2\n"), "\"open ! The closing quote ") && is(yaml("a: [1, 2\nb: 3\n").substr(0, 5), ": 3 !"));
    CHECK(is(yaml("a: *no\n"), "*no ! Nothing above is c") && is(yaml("a: @x\n"), "@x ! Text that starts w"));
    CHECK(is(yaml("a:\n  - b\n c: 1\n").substr(0, 5), "c: 1 ") && is(yaml("a: 1\nb\nc: 2\n").substr(0, 2), "c:"));
    CHECK(is(yaml("a: {{ .Values.x }}\n  b: 1\n{{- if x }}\n"), "") && is(yaml("{% for x in y %}\n- a: [\n"), ""));
}

int main() {
    char *made = g_dir_make_tmp("stc-unit-XXXXXX", nullptr);
    if (!made) return 2;
    const fs::path dir = made;
    g_free(made);
    test_selections();
    test_counting();
    test_packed();
    test_csv();
    test_web_highlight();
    test_lint();
    test_settings();
    test_server_settings();
    test_themes();
    test_unselected();
    test_count();
    test_remember(dir);
    test_hard_wrap();
    test_addresses();
    test_words();
    test_project_file(dir);
    test_replay();
    test_indentation();
    test_stamp(dir);
    test_save(dir);
    test_journal(dir);
    test_journal_versions(dir);
    test_journal_failures(dir);
    test_journal_takeover(dir);
    test_glob();
    test_ignore();
    test_fuzzy();
    test_added_folder_paths();
    test_icons();
    test_line_diff();
    test_undo_hunk();
    test_blocks();
    test_symbols();
    test_pycell();
    test_history(dir);
    test_cite();
    test_ghost();
    test_texpreview();
    test_index(dir);
    test_index_memory(dir);
    test_pattern();
    test_long_names(dir);
    test_search(dir);
    test_json();
    test_utf16();
    test_tex_scan();
    test_tex_graph();
    test_tex_log();
    test_prose();
    test_prose_kinds();
    test_spelling(dir);
    test_git(dir);
    test_process();
    test_stalled_pipe();
    test_interactive_process();
    test_repl_text();
    test_highlight();
    test_pydef();
    test_encodings();
    test_find_ascii();
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (failures) {
        std::fprintf(stderr, "%d unit check(s) failed\n", failures);
        return 1;
    }
    std::puts("All unit checks passed");
    return 0;
}
