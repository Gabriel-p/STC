#include "project/fuzzy.hpp"

#include <algorithm>
#include <climits>
#include <thread>
#include <unordered_map>

namespace stc {
namespace {
constexpr int kMatch = 16, kGapStart = -3, kGapExtend = -1, kConsecutive = 5, kFirst = 2;
constexpr int kNone = INT_MIN / 4;
constexpr size_t kLongest = 1024;  // Longer texts match on their last part.

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
}

int bonus_at(std::string_view t, size_t j, size_t name_start) {
    int b = 0;
    const char c = t[j];
    const char prev = j ? t[j - 1] : '/';
    if (prev == '/') b = 10;
    else if (prev == '_' || prev == '-' || prev == '.' || prev == ' ' || prev == ':' || prev == '\\') b = 8;
    else if (prev >= 'a' && prev <= 'z' && c >= 'A' && c <= 'Z') b = 7;
    else if (!(prev >= '0' && prev <= '9') && c >= '0' && c <= '9') b = 3;
    if (j >= name_start) b += 4;
    return b;
}

// Fills rows of best scores: M[i][j] is the best score with query character i
// matched at text position j. Each row only spans the columns where its
// character can match: between its earliest (greedy forward) and latest
// (greedy backward) positions. full receives every row when given.
int align(const FuzzyQuery &q, std::string_view t, size_t name_start, std::vector<int> *full,
          std::vector<int> *full_run = nullptr) {
    const size_t m = q.text.size(), n = t.size();
    if (m == 0) return 0;
    if (m > n || m > 128) return -1;
    size_t lo[128], hi[128];
    for (size_t i = 0, j = 0; i < m; ++i, ++j) {
        while (j < n && lower(t[j]) != q.text[i]) ++j;
        if (j >= n) return -1;
        lo[i] = j;
    }
    for (size_t i = m, j = n; i-- > 0;) {
        do --j; while (lower(t[j]) != q.text[i]);
        hi[i] = j;
    }
    int bonus[kLongest];
    for (size_t j = lo[0]; j <= hi[m - 1]; ++j) bonus[j] = bonus_at(t, j, name_start);
    int rows[2][kLongest], runs[2][kLongest];
    int *prev = rows[0], *cur = rows[1];
    int *prev_run = runs[0], *cur_run = runs[1];  // Bonus of the run's first character.
    if (full) full->assign(m * n, kNone);
    if (full_run) full_run->assign(m * n, 0);
    int best = kNone;
    size_t plo = 0, phi = 0;
    for (size_t i = 0; i < m; ++i) {
        const char qc = q.text[i];
        best = kNone;
        if (i == 0) {
            for (size_t j = lo[0]; j <= hi[0]; ++j) {
                cur[j] = lower(t[j]) == qc ? kMatch + bonus[j] * kFirst : kNone;
                cur_run[j] = bonus[j];
                best = std::max(best, cur[j]);
            }
        } else {
            auto at = [&](size_t k) { return k >= plo && k <= phi ? prev[k] : kNone; };
            int gap = kNone;  // Best prev[k] + gap cost for a match after a gap.
            for (size_t j = plo + 1; j <= hi[i]; ++j) {
                if (j >= 2) {
                    const int open = at(j - 2);
                    gap = std::max(gap == kNone ? kNone : gap + kGapExtend, open == kNone ? kNone : open + kGapStart);
                }
                if (j < lo[i]) continue;
                int v = kNone, run = bonus[j];
                if (lower(t[j]) == qc) {
                    const int diagonal = at(j - 1);
                    if (gap != kNone) v = gap + kMatch + bonus[j];
                    if (diagonal != kNone) {
                        // A consecutive run keeps the bonus of its first character.
                        const int carried = std::max({bonus[j], prev_run[j - 1], kConsecutive});
                        if (diagonal + kMatch + carried >= v) {
                            v = diagonal + kMatch + carried;
                            run = std::max(bonus[j], prev_run[j - 1]);
                        }
                    }
                }
                cur[j] = v;
                cur_run[j] = run;
                best = std::max(best, v);
            }
        }
        if (full) std::copy(cur + lo[i], cur + hi[i] + 1, full->begin() + i * n + lo[i]);
        if (full_run) std::copy(cur_run + lo[i], cur_run + hi[i] + 1, full_run->begin() + i * n + lo[i]);
        if (best == kNone) return -1;
        plo = lo[i];
        phi = hi[i];
        std::swap(prev, cur);
        std::swap(prev_run, cur_run);
    }
    return std::max(best, 1);
}

bool subsequence(const std::string &q, std::string_view t) {
    size_t i = 0;
    for (size_t j = 0; j < t.size() && i < q.size(); ++j)
        if (lower(t[j]) == q[i]) ++i;
    return i == q.size();
}

struct Candidate {
    int score;
    int rank;  // Extras keep their order; index files come after.
    uint32_t chunk, item;
    std::string_view path;
};

bool better(const Candidate &a, const Candidate &b) {
    if (a.score != b.score) return a.score > b.score;
    if (a.rank != b.rank) return a.rank < b.rank;
    if (a.path.size() != b.path.size()) return a.path.size() < b.path.size();
    return a.path < b.path;
}
}  // namespace

FuzzyQuery::FuzzyQuery(std::string_view query) {
    for (char c : query)
        if (c != ' ' && c != '\t') text.push_back(lower(c));
    mask = char_mask(text);
}

namespace {
int score_text(const FuzzyQuery &q, std::string_view text, size_t name_start, bool check_mask) {
    if (q.empty()) return 0;
    if (text.size() > kLongest) {
        const size_t cut = text.size() - kLongest;
        text.remove_prefix(cut);
        name_start = name_start > cut ? name_start - cut : 0;
    }
    if (check_mask && (char_mask(text) & q.mask) != q.mask) return -1;
    return align(q, text, name_start, nullptr);
}
}  // namespace

int fuzzy_score(const FuzzyQuery &q, std::string_view text, size_t name_start) {
    return score_text(q, text, name_start, true);
}

std::vector<uint16_t> fuzzy_positions(const FuzzyQuery &q, std::string_view text, size_t name_start) {
    std::vector<uint16_t> out;
    size_t cut = 0;
    if (text.size() > kLongest) {
        cut = text.size() - kLongest;
        text.remove_prefix(cut);
        name_start = name_start > cut ? name_start - cut : 0;
    }
    std::vector<int> M, R;
    if (q.empty() || !subsequence(q.text, text) || align(q, text, name_start, &M, &R) < 0) return out;
    const size_t m = q.text.size(), n = text.size();
    // Trace back from the best end position.
    size_t j = 0;
    int v = kNone;
    for (size_t k = 0; k < n; ++k)
        if (M[(m - 1) * n + k] > v) {
            v = M[(m - 1) * n + k];
            j = k;
        }
    out.resize(m);
    for (size_t i = m; i-- > 0;) {
        out[i] = static_cast<uint16_t>(j + cut);
        if (i == 0) break;
        const int here = M[i * n + j];
        const int b = bonus_at(text, j, name_start);
        size_t from = j;
        if (j >= 1 && M[(i - 1) * n + j - 1] != kNone
            && M[(i - 1) * n + j - 1] + kMatch + std::max({b, R[(i - 1) * n + j - 1], kConsecutive}) == here) {
            from = j - 1;
        } else {
            for (size_t k = j >= 2 ? j - 2 : 0; k + 2 <= j; --k) {
                const int p = M[(i - 1) * n + k];
                if (p != kNone && p + kGapStart + kGapExtend * int(j - 2 - k) + kMatch + b == here) {
                    from = k;
                    break;
                }
                if (k == 0) break;
            }
            if (from == j) {  // Fallback: any earlier match.
                for (size_t k = j; k-- > 0;)
                    if (M[(i - 1) * n + k] != kNone) {
                        from = k;
                        break;
                    }
            }
        }
        j = from;
    }
    return out;
}

bool refines(std::string_view a, std::string_view b) {
    size_t i = 0;
    for (size_t j = 0; j < b.size() && i < a.size(); ++j)
        if (a[i] == b[j]) ++i;
    return i == a.size();
}

RankResult rank_files(const FuzzyQuery &q, const Snapshot *snap, const std::vector<FileExtra> &extras, size_t limit,
                      const std::vector<uint64_t> *within, const std::atomic<uint64_t> *cancel, uint64_t generation,
                      unsigned threads) {
    RankResult result;
    std::vector<Candidate> found;
    std::unordered_multimap<std::string_view, std::string_view> skip;  // Index paths shown as extras, and their bases.
    for (size_t i = 0; i < extras.size(); ++i) {
        const auto &e = extras[i];
        if (e.in_project) skip.emplace(e.display, e.base);
        const int s = fuzzy_score(q, e.display, e.name);
        if (s < 0) continue;
        found.push_back({s + e.bonus, static_cast<int>(i), UINT32_MAX, static_cast<uint32_t>(i), e.display});
    }
    auto skipped = [&](std::string_view path, const FileChunk &c) {
        if (skip.empty()) return false;
        const auto [from, to] = skip.equal_range(path);
        return std::any_of(from, to, [&](const auto &item) { return item.second == c.base; });
    };
    // Index entries as one virtual list.
    std::vector<size_t> offsets;  // Start of each chunk in the list.
    size_t total = 0;
    if (snap) {
        for (auto &c : snap->chunks) {
            offsets.push_back(total);
            total += c->size();
        }
    }
    size_t count = within ? within->size() : total;
    auto locate = [&](size_t i, uint32_t &chunk, uint32_t &item) {
        if (within) {
            chunk = static_cast<uint32_t>((*within)[i] >> 32);
            item = static_cast<uint32_t>((*within)[i]);
            return;
        }
        const auto it = std::upper_bound(offsets.begin(), offsets.end(), i) - 1;
        chunk = static_cast<uint32_t>(it - offsets.begin());
        item = static_cast<uint32_t>(i - *it);
    };
    if (q.empty() && !within && snap && limit) {
        // Every file matches with the same score: keep the shortest paths in
        // a bounded heap instead of ranking them all. `matched` stays empty,
        // so an empty query is never refined.
        std::vector<Candidate> heap;
        heap.reserve(limit + 1);
        for (uint32_t ci = 0; ci < snap->chunks.size(); ++ci) {
            const FileChunk &c = *snap->chunks[ci];
            for (uint32_t item = 0; item < c.size(); ++item) {
                const Candidate cand{0, INT_MAX, ci, item, c.path(item)};
                if (heap.size() == limit && !better(cand, heap.front())) continue;
                if (skipped(cand.path, c)) continue;
                heap.push_back(cand);
                std::push_heap(heap.begin(), heap.end(), better);
                if (heap.size() > limit) {
                    std::pop_heap(heap.begin(), heap.end(), better);
                    heap.pop_back();
                }
            }
        }
        found.insert(found.end(), heap.begin(), heap.end());
        count = 0;  // Nothing left to score.
    }
    struct Part {
        std::vector<Candidate> found;
        std::vector<uint64_t> matched;
        bool cancelled = false;
    };
    auto work = [&](size_t begin, size_t end, Part &part) {
        for (size_t i = begin; i < end; ++i) {
            if ((i & 4095) == 0 && cancel && cancel->load(std::memory_order_relaxed) != generation) {
                part.cancelled = true;
                return;
            }
            uint32_t chunk, item;
            locate(i, chunk, item);
            if (chunk >= snap->chunks.size()) continue;
            const FileChunk &c = *snap->chunks[chunk];
            if (item >= c.size() || (c.mask[item] & q.mask) != q.mask) continue;
            const std::string_view path = c.path(item);
            const int s = score_text(q, path, c.name[item], false);
            if (s < 0) continue;
            if (skipped(path, c)) continue;
            part.matched.push_back(uint64_t(chunk) << 32 | item);
            part.found.push_back({s, INT_MAX, chunk, item, path});
        }
    };
    threads = std::max(1u, std::min<unsigned>(threads, static_cast<unsigned>(count / 8192 + 1)));
    std::vector<Part> parts(threads);
    if (threads == 1) {
        work(0, count, parts[0]);
    } else {
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < threads; ++t)
            pool.emplace_back(work, count * t / threads, count * (t + 1) / threads, std::ref(parts[t]));
        work(0, count / threads, parts[0]);
        for (auto &t : pool) t.join();
    }
    for (auto &p : parts) {
        if (p.cancelled) result.cancelled = true;
        if (found.empty()) found = std::move(p.found);
        else found.insert(found.end(), p.found.begin(), p.found.end());
        result.matched.insert(result.matched.end(), p.matched.begin(), p.matched.end());
    }
    if (result.cancelled) return result;
    const size_t keep = std::min(limit, found.size());
    std::partial_sort(found.begin(), found.begin() + keep, found.end(), better);
    found.resize(keep);
    for (auto &c : found) {
        RankedFile r;
        r.score = c.score;
        r.path = std::string(c.path);
        if (c.chunk == UINT32_MAX) {
            r.extra = static_cast<int>(c.item);
            r.name = extras[c.item].name;
        } else {
            r.name = snap->chunks[c.chunk]->name[c.item];
            r.base = snap->chunks[c.chunk]->base;
        }
        r.positions = fuzzy_positions(q, r.path, r.name);
        result.top.push_back(std::move(r));
    }
    return result;
}

}  // namespace stc
