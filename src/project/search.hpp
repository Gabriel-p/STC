#pragma once

#include "io/disk.hpp"
#include "project/pattern.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace stc {

struct SearchOptions {
    std::string pattern;
    bool regex = false, case_sensitive = false, whole_word = false;
    bool replace = false;  // Give every match its replacement: as typed, or expanded for a regex.
    std::string replacement;
    bool find_only = false;  // Search all the same, without replacing, if the replacement is not valid.
    uint32_t context = 0;  // Lines to show around each match.
    size_t max_matches = 100000;
    int delay_us = 0;  // Per file, for tests that cancel a running search.
};

struct SearchMatch {
    uint32_t column = 0, length = 0;  // Bytes from the line start.
    std::string text;                 // The matched text, to recheck before replacing.
    std::string replacement;
    std::string after;                // What follows it in those lines, if its line has a `last`.
};

struct SearchLine {
    uint32_t line = 0;      // 0-based.
    std::string text;       // Possibly shortened for display.
    uint32_t shown_from = 0;  // Bytes of the line cut from the front of text.
    std::vector<SearchMatch> matches;  // Empty for a line of context.
    size_t start = 0;                  // Of the line, in the text searched.
    uint32_t last = 0;                 // Where replacing its matches changes more lines, the last of them.
    bool joined = false;               // It is one of those, and has matches too.
};

struct SearchFile {
    std::string path;   // As given in the source (relative or absolute).
    bool buffer = false;  // Searched an open buffer's current text.
    Stamp stamp;        // Disk version searched.
    uint64_t serial = 0, revision = 0;  // Of the buffer.
    size_t matches = 0;
    std::vector<SearchLine> lines;
};

// Searches files on several threads. Results come out in source order.
class TextSearch {
public:
    struct Source {
        std::string path;                         // Relative to root, or absolute.
        std::shared_ptr<const std::string> text;  // Unsaved text; null reads the disk.
        uint64_t buffer = 0, revision = 0;        // Which text that is.
    };
    TextSearch(fs::path root, std::vector<Source> sources, SearchOptions options, unsigned threads = 0);
    ~TextSearch();
    TextSearch(const TextSearch &) = delete;

    const std::string &error() const { return error_; }  // In the pattern or the replacement; no search ran.
    bool replacing() const { return options.replace; }
    // Moves finished results, in order, into out: at most `most` files with
    // matches. Returns true once every source is done (or the search was
    // cancelled) and all results are taken.
    bool take(std::vector<SearchFile> &out, size_t most = SIZE_MAX);
    void cancel();
    // The same search in one text, for at most so long. None if it did not finish.
    static std::optional<SearchFile> again(const SearchOptions &options, std::string text, int64_t us);
    bool cancelled() const { return stop; }
    size_t searched() const { return finished; }
    size_t total() const { return sources.size(); }
    size_t matches() const { return found; }
    bool limited() const { return limit_hit; }
    bool leaves_empty() const { return pattern && pattern->may_be_empty(); }  // Only matches with letters are results.
    size_t skipped() const { return binary; }   // Files that are not text.
    size_t oversized() const { return large; }  // Too large to search.
    // Files that may hold matches nobody was told of. Complete once take() is.
    struct Trouble {
        size_t unread = 0;   // Could not be read.
        size_t partial = 0;  // The pattern was given up in them; what came before is in the results.
        std::string example, reason;  // One of them, a partial one if there is any.
    };
    Trouble trouble() const;

private:
    void worker();
    void search_one(size_t index, Finder *matcher);
    bool match_text(const std::string &data, SearchFile &file, Finder *matcher);
    void note_trouble(const std::string &path, const std::string &reason, bool partial);
    void join_lines(std::string_view text, SearchFile &file) const;
    void add_context(std::string_view text, SearchFile &file) const;

    fs::path root;
    std::vector<Source> sources;
    SearchOptions options;
    std::string error_;
    std::unique_ptr<Pattern> pattern;  // None for plain text.
    std::unique_ptr<Replacement> replacement;  // For a regular expression.
    std::vector<std::unique_ptr<SearchFile>> results;
    std::unique_ptr<std::atomic<uint8_t>[]> done;
    std::atomic<size_t> cursor{0};
    std::atomic<size_t> found{0}, binary{0}, large{0};
    mutable std::mutex trouble_mutex;
    Trouble troubles;
    std::atomic<bool> stop{false}, limit_hit{false};
    size_t next_taken = 0;
    std::atomic<size_t> finished{0};  // Files searched to the end.
    std::atomic<unsigned> running{0};  // Workers that have not returned.
    std::vector<std::thread> threads;
};

// The Where field: comma separated folders and globs; a leading '-' excludes.
// Patterns without a slash match file and folder names, others the path. With
// both folders and globs, a file must be in one of the folders and match one
// of the globs, as in Sublime.
struct WhereFilter {
    std::vector<std::string> folders;           // In the project: "src/".
    std::vector<std::string> include, exclude;  // Globs.
    std::vector<fs::path> places;               // Absolute files, and folders outside the project, from "/…" or "~/…".
    // Folders of the project named by their place, as "/…", "~/…" or "./src/". Only
    // those are meant, and not others of the same name as with "src/".
    std::vector<std::string> inside;
    std::vector<std::string> left_out;          // Files and folders named so after '-'.
    std::vector<std::string> missing;           // Places that are not there.
    bool open_files = false, current_file = false;  // "<open files>", "<current file>"
    bool project = false;                       // "<open folders>": the project, beside the places.
    // The project's folder, to place absolute paths inside it.
    explicit WhereFilter(const std::string &text, const fs::path &project_root = {});
    // base: the folder that rel is in.
    bool accepts(std::string_view rel, std::string_view base = {}) const;  // A path in the project.
    bool matches(std::string_view rel, std::string_view base = {}) const;  // The globs alone, for files elsewhere.
    // Whether the project's own files are searched at all.
    bool whole_project() const { return project || !folders.empty() || !inside.empty() || (places.empty() && !open_files && !current_file); }
};

}  // namespace stc
