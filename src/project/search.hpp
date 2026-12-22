#pragma once

#include "io/disk.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

typedef struct _GRegex GRegex;

namespace stc {

struct SearchOptions {
    std::string pattern;
    bool regex = false, case_sensitive = false, whole_word = false;
    bool replace = false;  // Expand `replacement` for every match.
    std::string replacement;
    uint32_t context = 0;  // Lines to show around each match.
    size_t max_matches = 100000;
    int delay_us = 0;  // Per file, for tests that cancel a running search.
};

struct SearchMatch {
    uint32_t column = 0, length = 0;  // Bytes from the line start.
    std::string text;                 // The matched text, to recheck before replacing.
    std::string replacement;
};

struct SearchLine {
    uint32_t line = 0;      // 0-based.
    std::string text;       // Possibly shortened for display.
    uint32_t shown_from = 0;  // Bytes of the line cut from the front of text.
    std::vector<SearchMatch> matches;  // Empty for a line of context.
    size_t start = 0;                  // Of the line, in the text searched.
};

struct SearchFile {
    std::string path;   // As given in the source (relative or absolute).
    bool buffer = false;  // Searched an open buffer's current text.
    Stamp stamp;        // Disk version searched.
    size_t matches = 0;
    std::vector<SearchLine> lines;
};

// Searches files on several threads. Results come out in source order.
class TextSearch {
public:
    struct Source {
        std::string path;                         // Relative to root, or absolute.
        std::shared_ptr<const std::string> text;  // Unsaved text; null reads the disk.
    };
    TextSearch(fs::path root, std::vector<Source> sources, SearchOptions options, unsigned threads = 0);
    ~TextSearch();
    TextSearch(const TextSearch &) = delete;

    const std::string &error() const { return error_; }  // Pattern error; no search ran.
    // Moves finished results, in order, into out: at most `most` files with
    // matches. Returns true once every source is done (or the search was
    // cancelled) and all results are taken.
    bool take(std::vector<SearchFile> &out, size_t most = SIZE_MAX);
    void cancel();
    bool cancelled() const { return stop; }
    size_t searched() const { return finished; }
    size_t total() const { return sources.size(); }
    size_t matches() const { return found; }
    bool limited() const { return limit_hit; }
    size_t skipped() const { return binary; }  // Binary or unreadable files.

private:
    void worker();
    void search_one(size_t index);
    bool match_text(const std::string &data, SearchFile &file);
    void add_context(std::string_view text, SearchFile &file) const;

    fs::path root;
    std::vector<Source> sources;
    SearchOptions options;
    std::string error_;
    GRegex *regex = nullptr, *raw = nullptr;
    std::vector<std::unique_ptr<SearchFile>> results;
    std::unique_ptr<std::atomic<uint8_t>[]> done;
    std::atomic<size_t> cursor{0};
    std::atomic<size_t> found{0}, binary{0};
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
    std::vector<fs::path> places;               // Absolute folders and files, from "/…" or "~/…".
    std::vector<std::string> missing;           // Absolute paths that are not there.
    bool open_files = false, current_file = false;  // "<open files>", "<current file>"
    bool project = false;                       // "<open folders>": the project, beside the places.
    // The project's folder, to place absolute paths inside it.
    explicit WhereFilter(const std::string &text, const fs::path &project_root = {});
    bool accepts(std::string_view rel) const;   // A path in the project.
    bool matches(std::string_view rel) const;   // The globs alone, for files elsewhere.
    // Whether the project's own files are searched at all.
    bool whole_project() const { return project || !folders.empty() || (places.empty() && !open_files && !current_file); }
};

}  // namespace stc
