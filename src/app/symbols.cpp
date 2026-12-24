// Go to Symbol in Project: every function, class, section, label and
// bibliography entry of the project's files, in one list.
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "tools/symbols.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {

// What each file had when it was last read. Only the worker uses it while one
// runs.
struct Window::SymbolCache {
    struct File {
        uint64_t size = 0;
        int64_t mtime_ns = 0;
        std::vector<symbols::Symbol> found;
    };
    std::unordered_map<std::string, File> files;
};

namespace {
constexpr size_t kMostFiles = 30000, kMostSymbols = 100000;
constexpr uint64_t kLargestFile = 8u << 20;

struct FileSymbols {
    std::string path;
    uint64_t serial = 0;  // Of its buffer, for text that has no file.
    std::string shown;    // Where it is, for the list.
    std::string text;     // Of an open file.
    symbols::Kind kind;
    bool open = false;
    std::vector<symbols::Symbol> found;
};
}  // namespace

void Window::goto_project_symbol() {
    if (symbols_busy) return;
    auto list = std::make_shared<std::vector<FileSymbols>>();
    std::set<std::string> seen;
    // The file shown comes first, then the other open ones, as they are now.
    const Buffer *front = current().shown;
    const auto add_open = [&](Buffer *b) {
        const symbols::Kind kind = b->lang == Language::Python ? symbols::Kind::Python : b->lang == Language::LaTeX ? symbols::Kind::LaTeX
                                   : b->lang == Language::BibTeX ? symbols::Kind::BibTeX : symbols::Kind::None;
        if (!b->ready || !b->doc || b->repl || b->results || b->preview || kind == symbols::Kind::None) return;
        // Files of other folders are not of the project.
        if (b != front && !b->path.empty() && !project_root.empty() && project_folder(b->path).empty()) return;
        FileSymbols f;
        f.path = b->path.string();
        f.serial = b->serial;
        f.shown = b->path.empty() ? b->name() : display_path(b->path);
        f.kind = kind;
        f.open = true;
        with_doc(b, [&](Editor &e) {
            if (e.send(SCI_GETLENGTH) <= static_cast<sptr_t>(kLargestFile)) f.text = e.text();
        });
        if (!f.path.empty()) seen.insert(f.path);
        list->push_back(std::move(f));
    };
    if (front) add_open(const_cast<Buffer *>(front));
    for (auto &b : buffers)
        if (b.get() != front) add_open(b.get());
    const bool listing = !project_root.empty() && (!files || !files->complete);
    if (!project_root.empty() && files)
        for (const auto &chunk : files->chunks)
            for (size_t i = 0; i < chunk->size() && list->size() < kMostFiles; ++i) {
                const std::string_view rel = chunk->path(i);
                const symbols::Kind kind = symbols::kind_of(rel);
                if (kind == symbols::Kind::None) continue;
                std::string path = chunk_file(project_root, *chunk, rel).string();
                if (seen.count(path)) continue;
                FileSymbols f;
                f.path = std::move(path);
                f.shown = chunk->base.empty() ? std::string(rel) : display_path(f.path);
                f.kind = kind;
                list->push_back(std::move(f));
            }
    if (list->empty()) return message(project_root.empty() ? "Open a folder, or a Python or LaTeX file, to go to its symbols." : "The project has no Python or LaTeX files.");
    if (!symbol_cache) symbol_cache = std::make_shared<SymbolCache>();
    symbols_busy = true;
    if (list->size() > 2000) message("Reading the symbols of " + std::to_string(list->size()) + " files…");
    background([list, cache = symbol_cache] {
        size_t total = 0;
        for (FileSymbols &f : *list) {
            if (total >= kMostSymbols) break;
            if (f.open) {
                f.found = symbols::find(f.text, f.kind);
                std::string().swap(f.text);
            } else {
                const Stamp now = Stamp::of(f.path);
                if (!now.exists || now.size > kLargestFile) continue;
                SymbolCache::File &known = cache->files[f.path];
                if (known.size != now.size || known.mtime_ns != now.mtime_ns || !now.size) {
                    std::ifstream in(f.path, std::ios::binary);
                    std::string text((std::istreambuf_iterator<char>(in)), {});
                    known.found = to_utf8(text) ? symbols::find(text, f.kind) : std::vector<symbols::Symbol>{};
                    known.size = now.size;
                    known.mtime_ns = now.mtime_ns;
                }
                f.found = known.found;
            }
            total += f.found.size();
        }
    }, [this, list, listing, began = g_get_monotonic_time()] {
        symbols_busy = false;
        if (closed || quitting) return;
        palette_items.clear();
        for (const FileSymbols &f : *list)
            for (const symbols::Symbol &s : f.found) {
                if (palette_items.size() >= kMostSymbols) break;
                std::string hint = s.what + (s.within.empty() ? "" : " in " + s.within) + " · " + f.shown + ":" + std::to_string(s.line + 1);
                palette_items.push_back({s.name, std::move(hint), [this, path = f.path, serial = f.serial, line = s.line, column = s.column] {
                    Found place;
                    place.path = path;
                    place.serial = serial;
                    place.at.line = line;
                    place.at.column = column;
                    if (trace) std::fprintf(stderr, "goto project symbol %s:%zu\n", path.c_str(), line + 1);
                    open_found(place);
                }});
            }
        if (trace) std::fprintf(stderr, "project symbols %zu in %zu files us=%ld\n", palette_items.size(), list->size(), long(g_get_monotonic_time() - began));
        if (palette_items.empty()) return message("No functions, classes, sections or labels were found.");
        show_items(listing ? "Go to a symbol of the project, which is still being listed" : "Go to a function, class, section or label of the project");
    });
}

}  // namespace stc
