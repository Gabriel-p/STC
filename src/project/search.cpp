#include "project/search.hpp"

#include "io/encoding.hpp"
#include "io/priority.hpp"

#include "project/ignore.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glib.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

namespace stc {
namespace {
constexpr size_t kLargest = 64u << 20;  // Larger files are skipped.
constexpr size_t kShown = 300;          // Displayed bytes of a long line.
constexpr int64_t kLongest = 10000000;   // µs to look for one match before a file is given up.

enum class Reading { Whole, Gone, NotText, Large, Failed };

Reading read_file(const fs::path &path, std::string &data, Stamp &stamp) {
    const Descriptor fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (fd < 0) return errno == ENOENT || errno == ENOTDIR ? Reading::Gone : Reading::Failed;
    struct stat st;
    if (fstat(fd, &st) != 0) return Reading::Failed;
    if (!S_ISREG(st.st_mode)) return Reading::NotText;
    if (static_cast<size_t>(st.st_size) > kLargest) return Reading::Large;
    stamp = Stamp::of(st);
    data.resize(st.st_size);
    size_t got = 0;
    while (got < data.size()) {
        const ssize_t n = read(fd, data.data() + got, data.size() - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return Reading::Failed;
        if (n == 0) break;
        got += n;
    }
    data.resize(got);
    return Reading::Whole;
}

std::string_view strip_bom(const std::string &data) {
    std::string_view v = data;
    if (v.starts_with("\xef\xbb\xbf")) v.remove_prefix(3);
    return v;
}
}  // namespace

TextSearch::TextSearch(fs::path root_dir, std::vector<Source> list, SearchOptions opts, unsigned count)
    : root(std::move(root_dir)), sources(std::move(list)), options(std::move(opts)) {
    if (options.pattern.empty()) {
        error_ = "Nothing to find.";
        return;
    }
    if (options.regex || !options.case_sensitive || options.whole_word) {
        pattern = std::make_unique<Pattern>(options.pattern, options.regex, options.case_sensitive, options.whole_word);
        error_ = pattern->error();
        if (!error_.empty()) return;
        if (options.regex && options.replace) {
            replacement = std::make_unique<Replacement>(options.replacement, *pattern);
            if (!replacement->error().empty() && !options.find_only) {
                error_ = replacement->error();
                return;
            }
            options.replace = replacement->error().empty();
        }
    }
    results.resize(sources.size());
    done.reset(new std::atomic<uint8_t>[sources.size() + 1]);
    for (size_t i = 0; i < sources.size(); ++i) done[i] = 0;
    if (!count) count = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    count = std::max<unsigned>(1, std::min<size_t>(count, sources.size() / 4 + 1));
    running = count;
    for (unsigned i = 0; i < count; ++i)
        threads.emplace_back([this] {
            worker();
            running.fetch_sub(1, std::memory_order_release);
        });
}

TextSearch::~TextSearch() {
    stop = true;
    for (auto &t : threads)
        if (t.joinable()) t.join();
}

void TextSearch::cancel() {
    stop = true;
}

void TextSearch::worker() {
    lower_thread_priority();
    std::unique_ptr<Finder> matcher;
    for (;;) {
        if (stop) return;
        const size_t i = cursor.fetch_add(1);
        if (i >= sources.size()) return;
        try {
            if (pattern && !matcher) matcher = std::make_unique<Finder>(*pattern);
            search_one(i, matcher.get());
        } catch (const std::bad_alloc &) {
            results[i].reset();
            note_trouble(sources[i].path, "there is not enough memory", false);
        }
        if (options.delay_us) g_usleep(options.delay_us);
        done[i].store(1, std::memory_order_release);
        if (!stop) ++finished;
    }
}

void TextSearch::search_one(size_t index, Finder *matcher) {
    const Source &src = sources[index];
    auto file = std::make_unique<SearchFile>();
    file->path = src.path;
    bool ok;
    if (src.text) {
        file->buffer = true;
        file->serial = src.buffer;
        file->revision = src.revision;
        ok = match_text(*src.text, *file, matcher);
        if (ok && options.replace && !options.find_only) join_lines(strip_bom(*src.text), *file);
    } else {
        std::string data;
        const fs::path where = src.path.starts_with("/") ? fs::path(src.path) : root / src.path;
        switch (read_file(where, data, file->stamp)) {
        case Reading::Whole: break;
        case Reading::Gone: return;  // Deleted since the project was listed.
        case Reading::NotText: ++binary; return;
        case Reading::Large: ++large; return;
        case Reading::Failed: note_trouble(src.path, describe_errno(errno), false); return;
        }
        const bool wide = data.starts_with("\xff\xfe") || data.starts_with("\xfe\xff");
        if (wide) to_utf8(data);
        // A NUL early in the file marks it as binary.
        if (std::memchr(data.data(), 0, std::min<size_t>(data.size(), 8192))) {
            ++binary;
            return;
        }
        // Most files do not hold the text at all, which their bytes show soonest.
        if (!wide && !pattern && is_ascii(options.pattern) &&
            !memmem(data.data(), data.size(), options.pattern.data(), options.pattern.size()))
            return;
        if (!wide) to_utf8(data);
        ok = match_text(data, *file, matcher);
        if (ok && options.replace && !options.find_only) join_lines(strip_bom(data), *file);
        if (ok && file->matches && options.context) add_context(strip_bom(data), *file);
    }
    if (ok && file->matches && options.context && src.text) add_context(strip_bom(*src.text), *file);
    if (ok && file->matches) results[index] = std::move(file);
}

std::optional<SearchFile> TextSearch::again(const SearchOptions &options, std::string text, int64_t us) {
    SearchOptions same = options;
    same.find_only = false;
    same.context = 0;
    same.delay_us = 0;
    TextSearch search({}, {{"text", std::make_shared<const std::string>(std::move(text))}}, same, 1);
    if (!search.error().empty()) return std::nullopt;
    std::vector<SearchFile> out;
    const gint64 end = g_get_monotonic_time() + us;
    while (!search.take(out)) {
        if (g_get_monotonic_time() > end) search.cancel();
        g_usleep(200);
    }
    const Trouble trouble = search.trouble();
    if (search.cancelled() || trouble.partial || trouble.unread) return std::nullopt;
    return out.empty() ? SearchFile{} : std::move(out.front());
}

bool TextSearch::match_text(const std::string &data, SearchFile &file, Finder *matcher) {
    const std::string_view text = strip_bom(data);
    const char *base = text.data();
    size_t line_no = 0, counted = 0;  // Lines before position `counted`.
    // The line of the last match. The next one is often in it, and a line may be the whole file.
    const char *line_start = nullptr, *line_stop = nullptr;
    auto add = [&](size_t start, size_t length, std::string becomes) {
        if (found.fetch_add(1) >= options.max_matches) {
            limit_hit = true;
            stop = true;
            return false;
        }
        // Count newlines up to the match.
        for (const char *p = base + counted, *end = base + start;
             (p = static_cast<const char *>(std::memchr(p, '\n', end - p))); ++p)
            ++line_no;
        counted = start;
        if (!line_start || base + start > line_stop) {
            line_start = base + start;
            while (line_start > base && line_start[-1] != '\n') --line_start;
            line_stop = static_cast<const char *>(std::memchr(base + start, '\n', text.size() - start));
            if (!line_stop) line_stop = base + text.size();
        }
        const char *line_end = line_stop;
        if (line_end > line_start && line_end[-1] == '\r') --line_end;
        const uint32_t column = static_cast<uint32_t>(base + start - line_start);
        if (file.lines.empty() || file.lines.back().line != line_no) {
            SearchLine l;
            l.line = static_cast<uint32_t>(line_no);
            l.start = static_cast<size_t>(line_start - base);
            const size_t full = line_end - line_start;
            size_t from = 0;
            if (full > kShown) from = column > 80 ? column - 80 : 0;
            // Keep whole UTF-8 characters.
            while (from > 0 && (static_cast<unsigned char>(line_start[from]) & 0xC0) == 0x80) --from;
            size_t to = std::min(full, from + kShown);
            while (to < full && (static_cast<unsigned char>(line_start[to]) & 0xC0) == 0x80) ++to;
            l.text.assign(line_start + from, to - from);
            l.shown_from = static_cast<uint32_t>(from);
            file.lines.push_back(std::move(l));
        }
        SearchMatch m;
        m.column = column;
        m.length = static_cast<uint32_t>(length);
        m.text.assign(base + start, length);
        m.replacement = std::move(becomes);
        file.lines.back().matches.push_back(std::move(m));
        ++file.matches;
        return true;
    };
    if (!matcher) {
        const std::string &needle = options.pattern;
        size_t pos = 0;
        while (pos + needle.size() <= text.size()) {
            const void *hit = memmem(base + pos, text.size() - pos, needle.data(), needle.size());
            if (!hit) break;
            const size_t at = static_cast<const char *>(hit) - base;
            if (!add(at, needle.size(), options.replace ? options.replacement : std::string())) return false;
            pos = at + needle.size();
            if (stop) return false;
        }
        return true;
    }
    matcher->rest();
    const Finder::Limits limits{kLongest, &stop};
    for (size_t pos = 0; !stop;) {
        const auto result = matcher->first(text, pos, limits, Finder::Empty::Never);
        if (result == Finder::Result::TooHard && !stop) note_trouble(file.path, "the pattern takes too many steps there", true);
        if (result != Finder::Result::Found) break;
        const size_t from = matcher->from(), to = matcher->to();
        // Only the search is a pattern without regular expressions, not what was typed to replace it.
        std::string becomes = !options.replace ? std::string() : options.regex ? matcher->expand(text, *replacement) : options.replacement;
        if (to <= pos) break;
        if (to > from && !add(from, to - from, std::move(becomes))) break;
        pos = to;
    }
    return !stop || limit_hit;
}

void TextSearch::note_trouble(const std::string &path, const std::string &reason, bool partial) {
    std::lock_guard lock(trouble_mutex);
    if (partial ? !troubles.partial : !troubles.partial && !troubles.unread) {
        troubles.example = path;
        troubles.reason = reason;
    }
    ++(partial ? troubles.partial : troubles.unread);
}

TextSearch::Trouble TextSearch::trouble() const {
    std::lock_guard lock(trouble_mutex);
    return troubles;
}

// A match that spans lines changes all of them, also what is left of its last one,
// where the next match may be. The question before Replace shows these as one.
void TextSearch::join_lines(std::string_view text, SearchFile &file) const {
    const auto cut = [&](size_t from, size_t to) {
        size_t end = std::min(to, from + kShown);
        while (end < to && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) ++end;
        return std::string(text.substr(from, end - from)) + (end < to ? "…" : "");
    };
    // The lines after the one where it starts. A line end that is there again after it leaves the next alone.
    const auto more = [](const SearchMatch &m) {
        const auto ends = static_cast<uint32_t>(std::count(m.text.begin(), m.text.end(), '\n'));
        return ends && m.text.back() == '\n' && m.replacement.ends_with('\n') ? ends - 1 : ends;
    };
    for (size_t i = 0; i < file.lines.size();) {
        SearchLine &first = file.lines[i];
        uint32_t last = first.line;
        size_t next = i;
        for (; next < file.lines.size() && (next == i || file.lines[next].line <= last); ++next)
            for (const auto &m : file.lines[next].matches) last = std::max(last, file.lines[next].line + more(m));
        if (last > first.line) {
            first.last = last;
            SearchMatch *before = nullptr;
            size_t end = 0;
            for (size_t k = i; k < next; ++k) {
                file.lines[k].joined = k > i;
                for (auto &m : file.lines[k].matches) {
                    const size_t start = file.lines[k].start + m.column;
                    if (before) before->after = cut(end, std::max(end, start));
                    before = &m;
                    end = start + m.length;
                }
            }
            if (!before->text.ends_with('\n') || !before->replacement.ends_with('\n')) {
                size_t stop = std::min(text.find('\n', end), text.size());
                if (stop > end && text[stop - 1] == '\r') --stop;
                before->after = cut(end, stop);
            }
        }
        i = next;
    }
}

// Puts up to `context` lines before and after each matching line in the results.
void TextSearch::add_context(std::string_view text, SearchFile &file) const {
    std::vector<SearchLine> out;
    auto end_of = [&](size_t start) { return std::min(text.find('\n', start), text.size()); };
    auto line_at = [&](size_t start, uint32_t number) {
        SearchLine l;
        l.line = number;
        l.start = start;
        size_t end = end_of(start);
        if (end > start && text[end - 1] == '\r') --end;
        size_t to = std::min(end, start + kShown);
        while (to < end && (static_cast<unsigned char>(text[to]) & 0xC0) == 0x80) ++to;
        l.text.assign(text.substr(start, to - start));
        return l;
    };
    uint32_t last = 0;
    for (size_t i = 0; i < file.lines.size(); ++i) {
        SearchLine &hit = file.lines[i];
        const int64_t above = out.empty() ? -1 : int64_t(out.back().line);
        std::vector<SearchLine> before;
        size_t start = hit.start;
        for (uint32_t n = 1; n <= options.context && start > 0 && int64_t(hit.line) - int64_t(n) > above; ++n) {
            const size_t previous = start > 1 ? text.rfind('\n', start - 2) : std::string_view::npos;
            start = previous == std::string_view::npos ? 0 : previous + 1;
            before.push_back(line_at(start, hit.line - n));
        }
        for (auto l = before.rbegin(); l != before.rend(); ++l) out.push_back(std::move(*l));
        const uint32_t number = hit.line;
        // A match may span lines; the lines after it follow its first one, and
        // for Replace all those that it changes.
        if (!hit.joined) last = hit.last;
        const uint32_t most = options.context + (last > number ? last - number : 0);
        size_t next = end_of(hit.start);
        out.push_back(std::move(hit));
        for (uint32_t n = 1; n <= most && next + 1 < text.size(); ++n) {
            if (i + 1 < file.lines.size() && number + n >= file.lines[i + 1].line) break;
            out.push_back(line_at(next + 1, number + n));
            next = end_of(next + 1);
        }
    }
    file.lines = std::move(out);
}

bool TextSearch::take(std::vector<SearchFile> &out, size_t most) {
    if (!error_.empty()) return true;
    size_t taken = 0;
    while (next_taken < sources.size() && taken < most && done[next_taken].load(std::memory_order_acquire)) {
        if (results[next_taken]) {
            out.push_back(std::move(*results[next_taken]));
            results[next_taken].reset();
            ++taken;
        }
        ++next_taken;
    }
    if (next_taken >= sources.size()) return true;
    if (!stop || taken >= most) return false;
    // Cancelled or limited: finish with whatever completed, once the workers
    // have returned. Joining here could make the caller wait for low-priority
    // threads on a busy machine, so it polls instead.
    if (running.load(std::memory_order_acquire) > 0) return false;
    while (next_taken < sources.size() && taken < most) {
        if (done[next_taken].load(std::memory_order_acquire) && results[next_taken]) {
            out.push_back(std::move(*results[next_taken]));
            results[next_taken].reset();
            ++taken;
        }
        ++next_taken;
    }
    return next_taken >= sources.size();
}

WhereFilter::WhereFilter(const std::string &text, const fs::path &root) {
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(',', pos);
        if (end == std::string::npos) end = text.size();
        std::string item = text.substr(pos, end - pos);
        pos = end + 1;
        const auto a = item.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        item = item.substr(a, item.find_last_not_of(" \t") - a + 1);
        if (item == "<open files>") {
            open_files = true;
            continue;
        }
        if (item == "<current file>") {
            current_file = true;
            continue;
        }
        if (item == "<open folders>" || item == "<project>") {
            project = true;
            continue;
        }
        bool negative = false;
        if (item[0] == '-') {
            negative = true;
            item.erase(0, 1);
        }
        const bool home = item == "~" || item.starts_with("~/");
        // "/src" and "./src" also mean src at the top of the project.
        std::error_code none;
        const bool top = !root.empty() && item.size() > 1 && item.starts_with("/") && !fs::exists(item, none) && fs::exists(root / item.substr(1), none);
        if (home || item.starts_with("./") || item.starts_with("/")) {
            fs::path path = home ? fs::path(g_get_home_dir()) / item.substr(std::min<size_t>(2, item.size()))
                                 : item.starts_with("./") ? (root.empty() ? fs::path("/") : root) / item.substr(2)
                                 : top ? root / item.substr(1) : fs::path(item);
            path = path.lexically_normal();
            if (!path.has_filename() && path.has_parent_path()) path = path.parent_path();
            std::error_code ec;
            const auto status = fs::status(path, ec);
            const std::string rel = root.empty() ? std::string() : path.lexically_relative(root).string();
            const bool in_project = !rel.empty() && rel != ".." && !rel.starts_with("../");
            if (fs::exists(status) && !(root.empty() && item.starts_with("./"))) {
                if (negative) left_out.push_back(path.string());
                else if (in_project && fs::is_directory(status)) inside.push_back(path.string());  // Also the first folder of several.
                else places.push_back(path);
                continue;
            }
            if (home || item.find_first_of("*?[") == std::string::npos) {
                if (!negative) missing.push_back(item);
                continue;
            }
        }
        // Globs that begin so are for the top of a folder too, and not any depth.
        const bool at_top = item.starts_with("./") || item.starts_with("/");
        item.erase(0, std::min(item.find_first_not_of('/', item.starts_with("./") ? 1 : 0), item.size()));
        if (item.empty()) continue;
        if (at_top) item.insert(0, "./");
        if (negative) exclude.push_back(item);
        else if (item.ends_with("/")) folders.push_back(item);
        else include.push_back(item);
    }
}

namespace {
bool where_matches(const std::string &pattern, std::string_view rel) {
    const bool at_top = pattern.starts_with("./");
    std::string p = at_top ? pattern.substr(2) : pattern;
    const bool dir = p.ends_with('/');
    if (dir) p.pop_back();
    const bool path = at_top || p.find('/') != std::string::npos;
    if (dir || path) {
        // A folder: any directory prefix of the path.
        size_t slash = 0;
        while ((slash = rel.find('/', slash)) != std::string_view::npos) {
            const std::string_view prefix = rel.substr(0, slash);
            const auto last = prefix.rfind('/');
            const std::string_view segment = last == std::string_view::npos ? prefix : prefix.substr(last + 1);
            if (glob_match(p, path ? prefix : segment)) return true;
            ++slash;
        }
        if (dir) return false;
        return glob_match(p, rel);
    }
    // A name: the file name or any folder on the way.
    size_t from = 0;
    for (;;) {
        const size_t slash = rel.find('/', from);
        if (glob_match(p, rel.substr(from, slash == std::string_view::npos ? slash : slash - from))) return true;
        if (slash == std::string_view::npos) return false;
        from = slash + 1;
    }
}
}  // namespace

static std::string joined(std::string_view base, std::string_view rel) {
    return base.empty() || rel.starts_with('/') ? std::string(rel) : std::string(base) + "/" + std::string(rel);
}

// Whether one of these is the file, or a folder that it is in.
static bool one_has(const std::vector<std::string> &exact, const std::string &path) {
    return std::any_of(exact.begin(), exact.end(), [&](const std::string &p) { return path.starts_with(p) && (path.size() == p.size() || path[p.size()] == '/' || p.ends_with('/')); });
}

bool WhereFilter::accepts(std::string_view rel, std::string_view base) const {
    if (!project && (!folders.empty() || !inside.empty()) &&
        std::none_of(folders.begin(), folders.end(), [&](const std::string &p) { return where_matches(p, rel); }) &&
        (inside.empty() || !one_has(inside, joined(base, rel))))
        return false;
    return matches(rel, base);
}

bool WhereFilter::matches(std::string_view rel, std::string_view base) const {
    if (!left_out.empty() && one_has(left_out, joined(base, rel))) return false;
    for (const auto &p : exclude)
        if (where_matches(p, rel)) return false;
    return include.empty() ||
           std::any_of(include.begin(), include.end(), [&](const std::string &p) { return where_matches(p, rel); });
}

}  // namespace stc
