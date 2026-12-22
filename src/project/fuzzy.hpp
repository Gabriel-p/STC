#pragma once

#include "project/index.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace stc {

// A normalized fuzzy query: lower case ASCII without spaces.
struct FuzzyQuery {
    std::string text;
    uint64_t mask = 0;
    explicit FuzzyQuery(std::string_view query);
    bool empty() const { return text.empty(); }
};

// Scores a subsequence match: higher is better, -1 means no match. Matches at
// word and path segment starts, consecutive runs and characters in the file
// name (from name_start on) score more; gaps cost a little.
int fuzzy_score(const FuzzyQuery &q, std::string_view text, size_t name_start = 0);
// The byte offsets of the best match, for highlighting.
std::vector<uint16_t> fuzzy_positions(const FuzzyQuery &q, std::string_view text, size_t name_start = 0);

// A file that is not (only) in the index: an open buffer or a recent file.
struct FileExtra {
    std::string display;  // Path relative to the project, or ~/… outside it.
    uint16_t name = 0;    // Offset of the file name in display.
    int bonus = 0;
    bool in_project = false;  // display is also an index path.
    std::string base;         // That of the index path's chunk.
};

struct RankedFile {
    int score = 0;
    std::string path;  // Index path or the extra's display text.
    uint16_t name = 0;
    int extra = -1;    // Index into the extras, or -1 for an index file.
    std::string base;  // Of the file's chunk, when not empty.
    std::vector<uint16_t> positions;
};

struct RankResult {
    std::vector<RankedFile> top;
    // Every index match, for refining a longer query (chunk << 32 | item).
    std::vector<uint64_t> matched;
    bool cancelled = false;
};

// Ranks the extras and the index files and keeps the best `limit`. With
// `within`, only those index entries are considered (refinement). Stops early
// when *cancel no longer equals generation.
RankResult rank_files(const FuzzyQuery &q, const Snapshot *snap, const std::vector<FileExtra> &extras, size_t limit,
                      const std::vector<uint64_t> *within = nullptr, const std::atomic<uint64_t> *cancel = nullptr,
                      uint64_t generation = 0, unsigned threads = 1);

// True when every text matching b also matches a (a is a subsequence of b).
bool refines(std::string_view a, std::string_view b);

}  // namespace stc
