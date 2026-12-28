// Moving many selections at each edit, as the patch of Scintilla does it,
// against moving all of them one by one.
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Debugging.h"
#include "Position.h"
#include "Selection.h"

using namespace Scintilla::Internal;
using P = Sci::Position;

namespace {
void check(bool ok, const char *what, int round) {
    if (ok) return;
    std::fprintf(stderr, "selections: %s in round %d\n", what, round);
    std::exit(1);
}

// What Scintilla does for each new range, and for ranges that became the same.
struct Plain {
    std::vector<SelectionRange> ranges;
    size_t main = 0;
    void add(SelectionRange range) {
        for (size_t i = 0; i < ranges.size();) {
            if (i != main && ranges[i].Trim(range)) {
                ranges.erase(ranges.begin() + static_cast<std::ptrdiff_t>(i));
                if (main > i) --main;
            } else {
                ++i;
            }
        }
        ranges.push_back(range);
        main = ranges.size() - 1;
    }
    void once() {
        for (size_t i = 0; i + 1 < ranges.size(); ++i) {
            if (!ranges[i].Empty()) continue;
            for (size_t j = i + 1; j < ranges.size();) {
                if (ranges[i] == ranges[j]) {
                    ranges.erase(ranges.begin() + static_cast<std::ptrdiff_t>(j));
                    if (main >= j) --main;
                } else {
                    ++j;
                }
            }
        }
    }
    void move(bool insertion, P at, P length) {
        for (auto &r : ranges) r.MoveForInsertDelete(insertion, at, length);
    }
};
}  // namespace

void test_selections() {
    std::mt19937 gen(92);
    auto below = [&](P n) { return n > 0 ? static_cast<P>(gen() % static_cast<unsigned long>(n)) : P(0); };
    for (int round = 0; round < 150; ++round) {
        Plain plain;
        const size_t count = 60 + static_cast<size_t>(below(300));
        P at = below(5);
        for (size_t i = 0; i < count; ++i) {
            const P end = at + (below(2) ? below(6) : 0);
            SelectionRange r = below(2) ? SelectionRange(at, end) : SelectionRange(end, at);
            if (at == end && !below(6)) r.caret.SetVirtualSpace(below(4)), r.anchor = r.caret;
            plain.ranges.push_back(r);
            at = end + below(below(2) ? 6 : 2);
        }
        P length = at + 5;
        if (!below(8))  // Some that overlap.
            for (int i = 0; i < 3; ++i) plain.ranges[static_cast<size_t>(below(static_cast<P>(count)))] = SelectionRange(below(length), below(length));
        if (below(2)) std::shuffle(plain.ranges.begin(), plain.ranges.end(), gen);
        Selection fast;
        fast.SetSelection(plain.ranges[0]);
        for (size_t i = 1; i < count; ++i) fast.AddSelectionWithoutTrim(plain.ranges[i]);
        plain.main = static_cast<size_t>(below(static_cast<P>(count)));
        fast.SetMain(plain.main);
        for (int k = 0; k < 300; ++k) {
            const auto any = [&] { return static_cast<size_t>(below(static_cast<P>(plain.ranges.size()))); };
            const bool insertion = below(2);
            const P where = below(4) ? below(2) ? plain.ranges[any()].caret.Position() : plain.ranges[any()].anchor.Position() : below(length);
            P size = 1 + below(below(6) ? 4 : 40);
            if (!insertion) size = std::min(size, length - where);
            if (size <= 0) continue;
            plain.move(insertion, where, size);
            fast.MovePositions(insertion, where, size);
            length += insertion ? size : -size;
            check(fast.MainCaret() == plain.ranges[plain.main].caret.Position(), "the main caret differs", round);
            if (!below(3)) {
                const size_t r = any();
                check(fast.Range(r) == plain.ranges[r], "a range differs", round);
                if (!below(2)) fast.Range(r) = plain.ranges[r] = SelectionRange(below(9) ? plain.ranges[r].Start() : SelectionPosition(below(length)));
            }
            if (!below(80)) {
                plain.once();
                fast.RemoveDuplicates();
                check(fast.Main() == plain.main, "the main selection differs", round);
            }
            if (!below(60)) check(fast.RangesCopy() == plain.ranges, "the ranges differ", round);
        }
        check(fast.RangesCopy() == plain.ranges, "the ranges differ at the end", round);
    }
    for (int round = 0; round < 2000; ++round) {
        Plain plain;
        Selection fast;
        P at = below(9);
        const SelectionRange start(at, at + below(4));
        fast.SetSelection(start);
        plain.ranges.push_back(start);
        for (int i = 0; i < 30; ++i) {
            at = below(12) ? at + below(12) : below(200);
            const SelectionRange r = below(2) ? SelectionRange(at, at + below(4)) : SelectionRange(at + below(4), at);
            fast.AddSelection(r);
            plain.add(r);
            if (!below(25)) {
                const P where = below(200);
                fast.MovePositions(true, where, 3);
                plain.move(true, where, 3);
            }
        }
        check(fast.RangesCopy() == plain.ranges && fast.Main() == plain.main, "adding differs", round);
    }
}
