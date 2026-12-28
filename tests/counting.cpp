// The characters before a position, as the patch of Scintilla counts them on
// from the last place, against counting from the start of the text.
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <forward_list>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "ScintillaTypes.h"
#include "ILoader.h"
#include "ILexer.h"
#include "Debugging.h"
#include "CharacterType.h"
#include "CharacterCategoryMap.h"
#include "Position.h"
#include "SplitVector.h"
#include "Partitioning.h"
#include "RunStyles.h"
#include "CellBuffer.h"
#include "PerLine.h"
#include "CharClassify.h"
#include "Decoration.h"
#include "CaseFolder.h"
#include "Document.h"

using namespace Scintilla::Internal;
using P = Sci::Position;

namespace {
// Asks in the middle of each change, as the accessibility layer does.
struct Asks final : DocWatcher {
    size_t wrong = 0, asked = 0;
    std::mt19937 *gen = nullptr;
    void look(const Document *doc, P pos) {
        const auto line = doc->SciLineFromPosition(pos);
        const P want = doc->IndexLineStart(line, Scintilla::LineCharacterIndexType::Utf32) + doc->CountCharacters(doc->LineStart(line), pos);
        wrong += doc->CharactersBefore(pos) != want;
        ++asked;
    }
    void NotifyModifyAttempt(Document *, void *) override {}
    void NotifySavePoint(Document *, void *, bool) override {}
    void NotifyModified(Document *doc, DocModification mh, void *) override {
        using enum Scintilla::ModificationFlags;
        if (Scintilla::FlagSet(mh.modificationType, InsertText | BeforeDelete) && (*gen)() % 4) look(doc, mh.position);
        if (Scintilla::FlagSet(mh.modificationType, InsertText | DeleteText) && !((*gen)() % 3))
            look(doc, static_cast<P>((*gen)() % static_cast<unsigned long>(doc->Length() + 1)));
    }
    void NotifyDeleted(Document *, void *) noexcept override {}
    void NotifyStyleNeeded(Document *, void *, P) override {}
    void NotifyErrorOccurred(Document *, void *, Scintilla::Status) override {}
    void NotifyGroupCompleted(Document *, void *) noexcept override {}
};
}  // namespace

void test_counting() {
    std::mt19937 gen(93);
    Asks asks;
    asks.gen = &gen;
    // The last ones are parts of characters, as a file that is not text may have.
    static constexpr std::string_view parts[] = {"a", "bc", "\n", "\r\n", "é", "→x", "🙂", "\t", "one two", "\r", "\xc3", "\xa9", "\xf0\x9f", "\x82\xac", "\xff"};
    for (int round = 0; round < 60; ++round) {
        Document doc(Scintilla::DocumentOption::Default);
        doc.SetDBCSCodePage(Scintilla::CpUtf8);
        doc.AllocateLineCharacterIndex(Scintilla::LineCharacterIndexType::Utf32);
        doc.AddWatcher(&asks, nullptr);
        const size_t kinds = std::size(parts) - (round % 2 ? 0 : 5);
        for (int k = 0; k < 400; ++k) {
            const P length = doc.Length();
            const auto below = [&](P n) { return n > 0 ? static_cast<P>(gen() % static_cast<unsigned long>(n)) : P(0); };
            P at = below(length + 1);
            if (round % 4 < 2) at = doc.MovePositionOutsideChar(at, 1, false);
            switch (gen() % 8) {
            case 0:
                doc.DeleteChars(at, std::min<P>(length - at, 1 + below(9)));
                break;
            case 1:
                doc.Undo();
                break;
            case 2:
                doc.Redo();
                break;
            case 3:
                asks.look(&doc, at);
                break;
            default: {
                std::string text;
                for (size_t n = 1 + gen() % 4; n; --n) text += parts[gen() % kinds];
                if (!(gen() % 60)) text.append(1200, 'x');
                doc.InsertString(at, text);
            }
            }
        }
        doc.RemoveWatcher(&asks, nullptr);
        if (asks.wrong) {
            std::fprintf(stderr, "counting: %zu of %zu differ in round %d\n", asks.wrong, asks.asked, round);
            std::exit(1);
        }
    }
    if (asks.asked < 10000) {
        std::fprintf(stderr, "counting: only %zu places were compared\n", asks.asked);
        std::exit(1);
    }
}
