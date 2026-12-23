// Which lines differ between two texts, as git diff shows them.
//
// Copyright (C) 2003 Davide Libenzi and the later authors of xdiff in git
// Copyright (C) 2026 Gabriel Perren
//
// Based on xdiff, the line comparison of git (https://git-scm.com), which comes
// from LibXDiff. Written anew in C++ for STC in December 2026, keeping its
// steps, limits and order of choices.
//
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// This file is free software; you can redistribute it and/or modify it under
// the terms of the GNU Lesser General Public License as published by the Free
// Software Foundation; either version 2.1 of the License, or (at your option)
// any later version. It is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See LICENSE.LGPL-2.1 for the details. The
// rest of STC is under the MIT License.

#include "project/linediff.hpp"

#include <algorithm>
#include <climits>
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
// Sublime's marks are those of a plain `git diff`, so the steps and the order in
// which equally good answers are taken follow git's xdiff, by Davide Libenzi and
// others (see THIRD_PARTY.txt): lines that cannot match or that say little, such
// as blank ones between rewritten text, are left out; Myers' algorithm runs from
// both ends; blocks that could sit in several places are joined and moved. A
// different order gives other, equally short answers.
constexpr size_t kLeastFew = 1024;  // A line found more often than this always says little.
constexpr int kNear = 100;          // Lines looked at around one that says little.
constexpr int kLongRun = 20, kPatience = 256;  // When a search may settle for a good answer.

// A power of two not far above the square root.
long rough_root(long n) {
    long root = 1;
    for (; n > 0; n >>= 2) root <<= 1;
    return root;
}

struct Side {
    const std::vector<uint64_t> &lines;
    std::vector<char> changed;   // With an unchanged line at the end, as a stop.
    std::vector<uint64_t> kept;  // The lines compared, and where they were.
    std::vector<int> at;

    explicit Side(const std::vector<uint64_t> &all) : lines(all), changed(all.size() + 1, 0) {}
};

enum Worth : char { kNone, kSome, kLittle };  // How often a line occurs on the other side.

// Whether a frequent line stands among lines without a match.
bool among_changes(const std::vector<Worth> &worth, int i) {
    const int last = static_cast<int>(worth.size()) - 1;
    int none = 0, little = 0;
    for (int step : {-1, 1}) {
        int here = 0;
        for (int j = i + step; j >= std::max(0, i - kNear) && j <= std::min(last, i + kNear) && worth[j] != kSome; j += step)
            ++(worth[j] == kNone ? here : little);
        if (!here) return false;
        none += here;
    }
    // The line itself counts once in each direction.
    return (little + 2) * 4 < little + 2 + none;
}

struct Differ {
    Side &a, &b;
    std::vector<int> ahead, back;  // How far each diagonal was reached, from either end.
    int middle = 0;
    long most_cost = 0;

    struct Split {
        int x, y;
        bool best_before, best_after;  // Whether a part must be solved without giving up.
    };

    bool same(int x, int y) const { return a.kept[x] == b.kept[y]; }

    // A point on a short path through the region, met by searching from both ends.
    Split split(int a0, int a1, int b0, int b1, bool best) {
        const int low = a0 - b1, high = a1 - b0, first = a0 - b0, final = a1 - b1;
        const bool odd = (first - final) & 1;
        int f_low = first, f_high = first, b_low = final, b_high = final;
        int *f = ahead.data() + middle, *r = back.data() + middle;
        f[first] = a0;
        r[final] = a1;
        for (long cost = 1;; ++cost) {
            bool run = false;
            if (f_low > low) f[--f_low - 1] = -1;
            else ++f_low;
            if (f_high < high) f[++f_high + 1] = -1;
            else --f_high;
            for (int d = f_high; d >= f_low; d -= 2) {
                int x = f[d - 1] >= f[d + 1] ? f[d - 1] + 1 : f[d + 1];
                const int from = x;
                while (x < a1 && x - d < b1 && same(x, x - d)) ++x;
                run |= x - from > kLongRun;
                f[d] = x;
                if (odd && b_low <= d && d <= b_high && r[d] <= x) return {x, x - d, true, true};
            }
            if (b_low > low) r[--b_low - 1] = INT_MAX;
            else ++b_low;
            if (b_high < high) r[++b_high + 1] = INT_MAX;
            else --b_high;
            for (int d = b_high; d >= b_low; d -= 2) {
                int x = r[d - 1] < r[d + 1] ? r[d - 1] : r[d + 1] - 1;
                const int from = x;
                while (x > a0 && x - d > b0 && same(x - 1, x - d - 1)) --x;
                run |= from - x > kLongRun;
                r[d] = x;
                if (!odd && f_low <= d && d <= f_high && x <= f[d]) return {x, x - d, true, true};
            }
            if (best) continue;
            if (run && cost > kPatience) {
                // One end is far along and just had a long run of equal lines.
                long most = 0;
                Split good{};
                for (int d = f_high; d >= f_low; d -= 2) {
                    const int x = f[d], y = x - d;
                    const long gain = long(x - a0) + (y - b0) - std::abs(d - first);
                    if (gain <= 4 * cost || gain <= most || x < a0 + kLongRun || x >= a1 || y < b0 + kLongRun || y >= b1) continue;
                    int k = 1;
                    while (k <= kLongRun && same(x - k, y - k)) ++k;
                    if (k > kLongRun) most = gain, good = {x, y, true, false};
                }
                if (most) return good;
                for (int d = b_high; d >= b_low; d -= 2) {
                    const int x = r[d], y = x - d;
                    const long gain = long(a1 - x) + (b1 - y) - std::abs(d - final);
                    if (gain <= 4 * cost || gain <= most || x <= a0 || x > a1 - kLongRun || y <= b0 || y > b1 - kLongRun) continue;
                    int k = 0;
                    while (k < kLongRun && same(x + k, y + k)) ++k;
                    if (k == kLongRun) most = gain, good = {x, y, false, true};
                }
                if (most) return good;
            }
            if (cost < most_cost) continue;
            // Too different: the point furthest along from either end.
            long most = -1, least = LONG_MAX;
            int most_x = 0, least_x = 0;
            for (int d = f_high; d >= f_low; d -= 2) {
                int x = std::min(f[d], a1);
                if (x - d > b1) x = b1 + d;
                if (most < 2L * x - d) most = 2L * x - d, most_x = x;
            }
            for (int d = b_high; d >= b_low; d -= 2) {
                int x = std::max(r[d], a0);
                if (x - d < b0) x = b0 + d;
                if (2L * x - d < least) least = 2L * x - d, least_x = x;
            }
            if (long(a1) + b1 - least < most - (long(a0) + b0)) return {most_x, static_cast<int>(most - most_x), true, false};
            return {least_x, static_cast<int>(least - least_x), false, true};
        }
    }

    void region(int a0, int a1, int b0, int b1, bool best) {
        while (true) {
            while (a0 < a1 && b0 < b1 && same(a0, b0)) ++a0, ++b0;
            while (a0 < a1 && b0 < b1 && same(a1 - 1, b1 - 1)) --a1, --b1;
            if (a0 == a1 || b0 == b1) {
                for (; a0 < a1; ++a0) a.changed[a.at[a0]] = 1;
                for (; b0 < b1; ++b0) b.changed[b.at[b0]] = 1;
                return;
            }
            const Split s = split(a0, a1, b0, b1, best);
            // The smaller part first, so that the stack stays small.
            if (long(s.x - a0) + (s.y - b0) < long(a1 - s.x) + (b1 - s.y)) {
                region(a0, s.x, b0, s.y, s.best_before);
                a0 = s.x, b0 = s.y, best = s.best_after;
            } else {
                region(s.x, a1, s.y, b1, s.best_after);
                a1 = s.x, b1 = s.y, best = s.best_before;
            }
        }
    }

    void run() {
        const size_t n = a.lines.size(), m = b.lines.size();
        size_t start = 0, tail = 0;
        while (start < std::min(n, m) && a.lines[start] == b.lines[start]) ++start;
        while (tail < std::min(n, m) - start && a.lines[n - 1 - tail] == b.lines[m - 1 - tail]) ++tail;
        std::unordered_map<uint64_t, std::pair<size_t, size_t>> count;
        for (uint64_t line : a.lines) ++count[line].first;
        for (uint64_t line : b.lines)
            if (const auto it = count.find(line); it != count.end()) ++it->second.second;
        auto keep = [&](Side &side, size_t end, bool other_is_b) {
            const size_t often = std::min<size_t>(rough_root(static_cast<long>(side.lines.size())), kLeastFew);
            std::vector<Worth> worth;
            worth.reserve(end - start);
            for (size_t i = start; i < end; ++i) {
                const auto it = count.find(side.lines[i]);
                const size_t times = it == count.end() ? 0 : other_is_b ? it->second.second : it->second.first;
                worth.push_back(!times ? kNone : times >= often ? kLittle : kSome);
            }
            for (size_t i = start; i < end; ++i) {
                const Worth w = worth[i - start];
                if (w == kNone || (w == kLittle && among_changes(worth, static_cast<int>(i - start)))) {
                    side.changed[i] = 1;
                } else {
                    side.kept.push_back(side.lines[i]);
                    side.at.push_back(static_cast<int>(i));
                }
            }
        };
        keep(a, n - tail, true);
        keep(b, m - tail, false);
        const int x = static_cast<int>(a.kept.size()), y = static_cast<int>(b.kept.size());
        ahead.assign(x + y + 3, 0);
        back.assign(x + y + 3, 0);
        middle = y + 1;
        most_cost = std::max<long>(rough_root(x + y + 3), kPatience);
        region(0, x, 0, y, false);
    }
};

// A run of changed lines, or the empty place before an unchanged one.
struct Block {
    Side &side;
    int start = 0, end = 0;

    explicit Block(Side &s) : side(s) { grow(); }
    void grow() {
        while (side.changed[end]) ++end;
    }
    bool next() {
        if (end == static_cast<int>(side.lines.size())) return false;
        start = ++end;
        grow();
        return true;
    }
    void previous() {
        end = --start;
        while (start > 0 && side.changed[start - 1]) --start;
    }
    // One line up or down, joined with the block that it then touches.
    bool up() {
        if (!start || side.lines[start - 1] != side.lines[end - 1]) return false;
        side.changed[--start] = 1;
        side.changed[--end] = 0;
        while (start > 0 && side.changed[start - 1]) --start;
        return true;
    }
    bool down() {
        if (end == static_cast<int>(side.lines.size()) || side.lines[start] != side.lines[end]) return false;
        side.changed[start++] = 0;
        side.changed[end++] = 1;
        grow();
        return true;
    }
};

// Moves each block as low as it goes, or to where the other side changed too,
// so that lines removed and added at one place make one hunk.
void settle(Side &side, Side &other) {
    Block block(side), beside(other);
    do {
        if (block.start != block.end) {
            int size, highest, matching;
            do {
                size = block.end - block.start;
                matching = -1;
                while (block.up()) beside.previous();
                highest = block.end;
                if (beside.start != beside.end) matching = block.end;
                while (block.down()) {
                    beside.next();
                    if (beside.start != beside.end) matching = block.end;
                }
            } while (size != block.end - block.start);
            if (block.end != highest && matching >= 0)
                while (beside.start == beside.end && block.up()) beside.previous();
        }
        beside.next();
    } while (block.next());
}

std::vector<Hunk> compare(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after) {
    Side a(before), b(after);
    Differ{a, b, {}, {}}.run();
    settle(a, b);
    settle(b, a);
    std::vector<Hunk> out;
    for (size_t i = 0, j = 0; i < before.size() || j < after.size(); ++i, ++j) {
        const size_t i0 = i, j0 = j;
        while (a.changed[i]) ++i;
        while (b.changed[j]) ++j;
        if (i != i0 || j != j0) out.push_back({i0, i - i0, j0, j - j0});
    }
    return out;
}
}  // namespace

std::vector<Hunk> diff_lines(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after) {
    if (before.size() + after.size() > INT_MAX / 2) return {{0, before.size(), 0, after.size()}};
    // Git has no line after the last line end.
    static const uint64_t nothing = line_hashes("")[0];
    if (!before.empty() && !after.empty() && before.back() == nothing && after.back() == nothing) {
        const std::vector<uint64_t> x(before.begin(), before.end() - 1), y(after.begin(), after.end() - 1);
        return compare(x, y);
    }
    return compare(before, after);
}

}  // namespace stc
