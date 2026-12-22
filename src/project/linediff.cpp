#include "project/linediff.hpp"

#include <algorithm>
#include <functional>
#include <unordered_map>

namespace stc {

std::vector<uint64_t> line_hashes(std::string_view text) {
    std::vector<uint64_t> out;
    const std::hash<std::string_view> hash;
    size_t from = 0;
    while (true) {
        size_t end = text.find_first_of("\r\n", from);
        if (end == std::string_view::npos) {
            out.push_back(hash(text.substr(from)));
            return out;
        }
        out.push_back(hash(text.substr(from, end - from)));
        from = end + (text.substr(end, 2) == "\r\n" ? 2 : 1);
    }
}

namespace {
constexpr int kMostEdits = 600;  // Of one region, before it is cut at lines that occur once.

struct Differ {
    const std::vector<uint64_t> &a, &b;
    std::vector<Hunk> out;

    void add(size_t a0, size_t a1, size_t b0, size_t b1) {
        if (a0 == a1 && b0 == b1) return;
        if (!out.empty() && out.back().old_at + out.back().old_count == a0 && out.back().new_at + out.back().new_count == b0) {
            out.back().old_count += a1 - a0;
            out.back().new_count += b1 - b0;
        } else {
            out.push_back({a0, a1 - a0, b0, b1 - b0});
        }
    }

    // Myers' algorithm. False when the region needs too many edits.
    bool shortest(size_t a0, size_t a1, size_t b0, size_t b1) {
        const int n = static_cast<int>(a1 - a0), m = static_cast<int>(b1 - b0);
        const int most = std::min(kMostEdits, n + m);
        std::vector<int> reach(2 * most + 3, 0);
        const int mid = most + 1;
        std::vector<std::vector<int>> steps;  // reach[-d..d] before step d.
        int edits = -1;
        for (int d = 0; d <= most && edits < 0; ++d) {
            steps.emplace_back(reach.begin() + mid - d, reach.begin() + mid + d + 1);
            for (int k = -d; k <= d; k += 2) {
                int x = k == -d || (k != d && reach[mid + k - 1] < reach[mid + k + 1]) ? reach[mid + k + 1]
                                                                                       : reach[mid + k - 1] + 1;
                int y = x - k;
                while (x < n && y < m && x >= 0 && y >= 0 && a[a0 + x] == b[b0 + y]) ++x, ++y;
                reach[mid + k] = x;
                if (k == n - m && x >= n) {
                    edits = d;
                    break;
                }
            }
        }
        if (edits < 0) return false;
        // Back from the end, one edit per step.
        std::vector<Hunk> found;
        int x = n, y = m;
        for (int d = edits; d > 0; --d) {
            const auto &before = steps[d];  // before[k + d] is diagonal k.
            const int k = x - y;
            const auto at = [&](int diagonal) { return before[diagonal + d]; };
            const bool down = k == -d || (k != d && at(k - 1) < at(k + 1));
            const int from_x = at(down ? k + 1 : k - 1), from_y = from_x - (down ? k + 1 : k - 1);
            if (down) found.push_back({a0 + from_x, 0, b0 + from_y, 1});
            else found.push_back({a0 + from_x, 1, b0 + from_y, 0});
            x = from_x;
            y = from_y;
        }
        for (auto it = found.rbegin(); it != found.rend(); ++it)
            add(it->old_at, it->old_at + it->old_count, it->new_at, it->new_at + it->new_count);
        return true;
    }

    // Lines that occur once on both sides, in the same order on both.
    std::vector<std::pair<size_t, size_t>> anchors(size_t a0, size_t a1, size_t b0, size_t b1) const {
        struct Seen {
            int before = 0, after = 0;
            size_t at = 0;
        };
        std::unordered_map<uint64_t, Seen> seen;
        for (size_t i = a0; i < a1; ++i) {
            Seen &s = seen[a[i]];
            ++s.before;
            s.at = i;
        }
        for (size_t i = b0; i < b1; ++i)
            if (const auto it = seen.find(b[i]); it != seen.end()) ++it->second.after;
        // The longest run with rising places in a.
        std::vector<std::pair<size_t, size_t>> pairs;
        std::vector<size_t> tails, previous;
        for (size_t i = b0; i < b1; ++i) {
            const auto it = seen.find(b[i]);
            if (it == seen.end() || it->second.before != 1 || it->second.after != 1) continue;
            const size_t at = it->second.at;
            const auto slot = std::lower_bound(tails.begin(), tails.end(), at,
                                               [&](size_t p, size_t value) { return pairs[p].first < value; });
            previous.push_back(slot == tails.begin() ? SIZE_MAX : *(slot - 1));
            pairs.emplace_back(at, i);
            if (slot == tails.end()) tails.push_back(pairs.size() - 1);
            else *slot = pairs.size() - 1;
        }
        std::vector<std::pair<size_t, size_t>> run;
        for (size_t p = tails.empty() ? SIZE_MAX : tails.back(); p != SIZE_MAX; p = previous[p]) run.push_back(pairs[p]);
        std::reverse(run.begin(), run.end());
        return run;
    }

    void region(size_t a0, size_t a1, size_t b0, size_t b1, bool cut) {
        while (a0 < a1 && b0 < b1 && a[a0] == b[b0]) ++a0, ++b0;
        while (a0 < a1 && b0 < b1 && a[a1 - 1] == b[b1 - 1]) --a1, --b1;
        if (a0 == a1 || b0 == b1) return add(a0, a1, b0, b1);
        if (shortest(a0, a1, b0, b1)) return;
        const auto fixed = cut ? anchors(a0, a1, b0, b1) : std::vector<std::pair<size_t, size_t>>();
        if (fixed.empty()) return add(a0, a1, b0, b1);
        for (const auto &[i, j] : fixed) {
            region(a0, i, b0, j, false);
            a0 = i + 1;
            b0 = j + 1;
        }
        region(a0, a1, b0, b1, false);
    }

    // An added or removed block that could also sit lower goes as low as it
    // can, as in git: a new function then starts with its own first line.
    void settle() {
        for (size_t i = 0; i < out.size(); ++i) {
            Hunk &h = out[i];
            if (h.old_count && h.new_count) continue;
            const auto &side = h.new_count ? b : a;
            const size_t at = h.new_count ? h.new_at : h.old_at, count = h.new_count + h.old_count;
            const size_t room = (i + 1 < out.size() ? out[i + 1].new_at - 1 : b.size()) - (h.new_at + h.new_count);
            size_t slide = 0;
            while (slide < room && side[at + slide] == side[at + slide + count]) ++slide;
            h.old_at += slide;
            h.new_at += slide;
        }
    }
};
}  // namespace

std::vector<Hunk> diff_lines(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after) {
    Differ d{before, after, {}};
    d.region(0, before.size(), 0, after.size(), true);
    d.settle();
    return std::move(d.out);
}

}  // namespace stc
