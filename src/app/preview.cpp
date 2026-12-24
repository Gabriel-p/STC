// What a formula or a figure will look like, in a card over its code. Formulas
// go through the document's own TeX engine, one at a time and on a worker.
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "tools/spawn.hpp"
#include "tools/tex.hpp"
#include "tools/texpreview.hpp"
#include "theme.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
using Pixbuf = std::shared_ptr<GdkPixbuf>;
constexpr int kTexMs = 15000, kDrawMs = 15000;
constexpr int kWide = 600, kTall = 420;        // Of a card's picture, at most.
constexpr size_t kKept = 100, kLongest = 4 << 20;
constexpr double kMostPixels = 80e6;           // Of a figure that is read.

Pixbuf owned(GdkPixbuf *p) { return p ? Pixbuf(p, [](GdkPixbuf *x) { g_object_unref(x); }) : Pixbuf(); }

// A folder of its own, gone with everything in it.
struct TempFolder {
    fs::path path;
    TempFolder() {
        if (char *made = g_dir_make_tmp("stc-preview-XXXXXX", nullptr)) {
            path = made;
            g_free(made);
        }
    }
    ~TempFolder() {
        std::error_code ec;
        if (!path.empty()) fs::remove_all(path, ec);
    }
};

// No larger than a card takes.
Pixbuf fitted(Pixbuf p, int scale) {
    const int w = gdk_pixbuf_get_width(p.get()), h = gdk_pixbuf_get_height(p.get());
    const double by = std::min({1.0, double(kWide * scale) / w, double(kTall * scale) / h});
    return by >= 1 ? p : owned(gdk_pixbuf_scale_simple(p.get(), std::max(1, int(w * by)), std::max(1, int(h * by)), GDK_INTERP_BILINEAR));
}

// The part that has something, with its black drawn in the colour of the text
// and its white in that of the card. Colours stay.
Pixbuf inked(const Pixbuf &page, unsigned ink, unsigned back) {
    if (!gdk_pixbuf_get_has_alpha(page.get())) return page;
    const int w = gdk_pixbuf_get_width(page.get()), h = gdk_pixbuf_get_height(page.get()), row = gdk_pixbuf_get_rowstride(page.get());
    guchar *data = gdk_pixbuf_get_pixels(page.get());
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            guchar *p = data + y * row + x * 4;
            if (!p[3]) continue;
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            if (std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) > 24) continue;
            const unsigned light = p[1];
            for (int i = 0; i < 3; ++i) {
                const unsigned a = (ink >> (16 - 8 * i)) & 255, b = (back >> (16 - 8 * i)) & 255;
                p[i] = static_cast<guchar>((a * (255 - light) + b * light) / 255);
            }
        }
    if (x1 < 0) return {};
    // Copied: the rest of the page is not kept.
    GdkPixbuf *part = gdk_pixbuf_new_subpixbuf(page.get(), x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    Pixbuf out = owned(gdk_pixbuf_copy(part));
    g_object_unref(part);
    return out;
}

// One page as pixels. `size` is what makes them: a resolution or a longest side.
Pixbuf drawn(const fs::path &pdf, std::vector<std::string> size, bool clear, std::string &problem) {
    static const fs::path program = find_on_path("pdftocairo");
    if (program.empty()) {
        problem = "Showing it needs pdftocairo, of the package poppler-utils.";
        return {};
    }
    const TempFolder folder;
    if (folder.path.empty()) return {};
    SpawnOptions o;
    o.argv = {program.string(), "-png", "-singlefile", "-f", "1", "-l", "1"};
    if (clear) o.argv.push_back("-transp");
    o.argv.insert(o.argv.end(), size.begin(), size.end());
    o.argv.insert(o.argv.end(), {pdf.string(), (folder.path / "page").string()});
    o.cwd = folder.path.string();
    std::string error;
    run_captured(o, kDrawMs, error);
    Pixbuf out = owned(gdk_pixbuf_new_from_file((folder.path / "page.png").c_str(), nullptr));
    if (!out) problem = "This PDF could not be drawn.";
    return out;
}

struct Setting {  // Of a formula.
    std::string light, full;    // Documents: a quick one, and one as the paper's.
    std::string quick, engine;  // Paths of the programs for them.
    fs::path root;              // The folder of the document.
    double dpi = 100;
    int scale = 1;
    unsigned ink = 0, back = 0;
};

Window::Preview formula_picture(const Setting &s) {
    Window::Preview out;
    out.scale = s.scale;
    for (const bool light : {true, false}) {
        const TempFolder folder;
        if (folder.path.empty()) {
            out.problem = "There is no room for temporary files.";
            return out;
        }
        if (const std::string wrong = write_file(folder.path / "formula.tex", light ? s.light : s.full); !wrong.empty()) {
            out.problem = wrong;
            return out;
        }
        SpawnOptions o;
        // A document that is only looked at runs nothing and writes nowhere else.
        o.argv = {light ? s.quick : s.engine, "-no-shell-escape", "-no-parse-first-line", "-interaction=nonstopmode", "-halt-on-error", "formula.tex"};
        o.cwd = folder.path.string();
        const char *inputs = g_getenv("TEXINPUTS");
        o.env = {{"openout_any", "p"}, {"TEXINPUTS", s.root.string() + ":" + (inputs ? inputs : "")}, {"max_print_line", "10000"}};
        std::string error;
        run_captured(o, kTexMs, error);
        std::error_code ec;
        if (const fs::path pdf = folder.path / "formula.pdf"; fs::exists(pdf, ec)) {
            char dpi[G_ASCII_DTOSTR_BUF_SIZE];
            g_ascii_formatd(dpi, sizeof dpi, "%.1f", s.dpi * s.scale);
            out.problem.clear();
            if (const Pixbuf page = drawn(pdf, {"-r", dpi}, true, out.problem)) {
                out.image = inked(page, s.ink, s.back);
                if (out.image) out.image = fitted(out.image, s.scale);
                else out.problem = "There is nothing to see in it.";
            }
            return out;
        }
        std::string said;
        read_file(folder.path / "formula.log", said);
        const std::string why = texpreview::first_error(said);
        if (!why.empty()) out.problem = why;
        else if (out.problem.empty()) out.problem = error.empty() ? "TeX made no page." : "TeX: " + error;
    }
    return out;
}

Window::Preview figure_picture(const fs::path &file, int scale) {
    Window::Preview out;
    out.scale = scale;
    std::string ext = file.extension().string();
    for (char &c : ext) c = static_cast<char>(g_ascii_tolower(c));
    if (ext == ".pdf") {
        const Pixbuf page = drawn(file, {"-scale-to", std::to_string(std::min(kWide, kTall + 100) * scale)}, false, out.problem);
        if (page) out.image = fitted(page, scale);
        out.note = file.filename().string();
        return out;
    }
    if (ext == ".eps" || ext == ".ps") {
        out.problem = "Figures in " + ext.substr(1) + " have no preview.";
        return out;
    }
    int w = 0, h = 0;
    if (!gdk_pixbuf_get_file_info(file.c_str(), &w, &h) || w <= 0 || h <= 0) {
        out.problem = "This picture could not be read.";
        return out;
    }
    out.note = file.filename().string() + " · " + std::to_string(w) + " × " + std::to_string(h);
    if (double(w) * h > kMostPixels) {
        out.problem = "Too large for a preview.";
        return out;
    }
    const double by = std::min({1.0, double(kWide * scale) / w, double(kTall * scale) / h});
    if (by >= 1) out.image = owned(gdk_pixbuf_new_from_file(file.c_str(), nullptr));
    else out.image = owned(gdk_pixbuf_new_from_file_at_scale(file.c_str(), std::max(1, int(w * by)), std::max(1, int(h * by)), true, nullptr));
    if (out.image) {
        if (GdkPixbuf *turned = gdk_pixbuf_apply_embedded_orientation(out.image.get())) out.image = owned(turned);
    } else {
        out.problem = "This picture could not be read.";
    }
    return out;
}

bool is_file(const fs::path &p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
}  // namespace

bool Window::show_preview(Group &g, sptr_t pos, bool from_mouse) {
    Buffer *b = g.shown;
    if (!b || !b->ready || b->reduced || b->repl || (from_mouse && !settings.latex.show_previews)) return false;
    if (b->lang != Language::LaTeX && b->lang != Language::Markdown && b->lang != Language::Rst) return false;
    Editor &e = g.view->edit;
    if (e.send(SCI_GETLENGTH) > static_cast<sptr_t>(kLongest)) return false;
    const std::string text = e.text();
    const auto at = static_cast<size_t>(pos);
    const int scale = gtk_widget_get_scale_factor(e.widget);
    PreviewAsk ask;
    ask.serial = b->serial;
    ask.revision = b->revision;
    ask.group = g.index;
    ask.pos = pos;
    ask.from_mouse = from_mouse;

    // The main document, as far as it is known. Resting the pointer does not
    // look for it in the folders around.
    const bool tex = b->lang == Language::LaTeX;
    const fs::path root = tex && !b->latex_root.empty() ? b->latex_root : b->path;
    const auto found = texpreview::image_at(text, at, tex ? texpreview::Markup::LaTeX : b->lang == Language::Rst ? texpreview::Markup::Rst : texpreview::Markup::Markdown);
    if (found) {
        ask.span = {static_cast<sptr_t>(found->from), static_cast<sptr_t>(found->to)};
        ask.on_white = true;
        if (found->file.find("://") != std::string::npos || found->file.starts_with("data:")) return false;  // On the web: it is not fetched.
        if (b->path.empty() && !fs::path(found->file).is_absolute()) return false;
        std::vector<fs::path> folders{root.parent_path()};
        if (tex) {
            const std::string main = root == b->path ? text : latex_read(root).value_or("");
            for (const auto &f : texpreview::graphics_folders(main)) folders.push_back(root.parent_path() / f);
        }
        if (b->path.parent_path() != folders[0]) folders.push_back(b->path.parent_path());
        fs::path file;
        for (const auto &folder : folders) {
            for (const char *ext : {"", ".pdf", ".png", ".jpg", ".jpeg", ".PDF", ".PNG", ".JPG", ".eps"}) {
                const fs::path one = (folder / (found->file + ext)).lexically_normal();
                if (!is_file(one)) continue;
                file = one;
                break;
            }
            if (!file.empty() || !tex) break;
        }
        if (file.empty()) {
            Preview none;
            none.problem = found->file + " was not found.";
            ask.key = "none " + found->file;
            previews[ask.key] = none;
            preview_ask = std::move(ask);
            answer_preview();
            previews.erase("none " + found->file);
            return true;
        }
        struct stat st {};
        ::stat(file.c_str(), &st);
        ask.key = "figure " + std::to_string(scale) + " " + std::to_string(st.st_mtim.tv_sec) + "." + std::to_string(st.st_mtim.tv_nsec) + " " + file.string();
        ask.make = [file, scale] { return figure_picture(file, scale); };
        ask_preview(std::move(ask));
        return true;
    }
    if (!tex) return false;
    const auto formula = texpreview::formula_at(text, at);
    if (!formula) return false;
    ask.span = {static_cast<sptr_t>(formula->from), static_cast<sptr_t>(formula->to)};
    if (from_mouse && hover_card && ask.serial == (preview_ask ? preview_ask->serial : 0) && !preview_shown.empty() && preview_ask->span == ask.span) return true;

    Setting s;
    const std::string main = root == b->path || root.empty() ? text : latex_read(root).value_or(text);
    const std::string preamble(texpreview::preamble_of(main));
    // Macros may be in files that it reads.
    std::string macros;
    if (!root.empty()) {
        const auto add = [&](const fs::path &p) {
            if (const auto more = latex_read(p); more && macros.size() < (1u << 20)) macros += *more + "\n";
        };
        for (const auto &inc : tex::scan(preamble).includes)
            for (const auto &p : tex::include_candidates(inc, root.parent_path(), root.parent_path()))
                if (is_file(p)) {
                    add(p);
                    break;
                }
        for (size_t p = preamble.find("\\usepackage"); p != std::string::npos; p = preamble.find("\\usepackage", p + 1)) {
            const size_t open = preamble.find('{', p), end = preamble.find('}', p);
            if (open == std::string::npos || end == std::string::npos || end < open) continue;
            const fs::path own = root.parent_path() / (preamble.substr(open + 1, end - open - 1) + ".sty");
            if (own.string().find_first_of("\n,") == std::string::npos && is_file(own)) add(own);
        }
    }
    std::string engine = latex_engine(root);
    if (engine == "lualatex") engine = "xelatex";  // It takes the same fonts, and has no language to run programs with.
    const fs::path program = find_on_path(engine);
    const fs::path quick = engine == "pdflatex" ? program : find_on_path("pdflatex");
    if (program.empty() && quick.empty()) {
        if (!from_mouse) message(engine + " is not installed, which draws the formula.");
        return !from_mouse;
    }
    s.engine = (program.empty() ? quick : program).string();
    s.quick = (quick.empty() ? program : quick).string();
    s.light = texpreview::document(*formula, preamble + "\n" + macros, true);
    s.full = texpreview::document(*formula, preamble.empty() ? "\\documentclass{article}\n\\usepackage{amsmath,amssymb}\n" : preamble, false);
    s.root = root.parent_path();
    s.scale = scale;
    // TeX's 10 points as large as the letters around the formula, or a little more.
    const double points = static_cast<double>(std::max<sptr_t>(6, e.send(SCI_STYLEGETSIZE, STYLE_DEFAULT) + e.send(SCI_GETZOOM)));
    const double screen = gdk_screen_get_resolution(gtk_widget_get_screen(window));
    s.dpi = points / 10 * (screen > 0 ? screen : 96) * 1.2;
    s.ink = theme::now.ink;
    s.back = theme::now.chrome;
    ask.key = "formula " + std::to_string(int(s.dpi * 10)) + " " + std::to_string(scale) + " " + std::to_string(s.ink) + " " + std::to_string(s.back) + " " + s.root.string() + "\n" + s.light + "\n" + s.full;
    ask.make = [s] { return formula_picture(s); };
    if (!from_mouse && !previews.count(ask.key)) message("Drawing the formula…");
    ask_preview(std::move(ask));
    return true;
}

// Shows it, now or when it is made. Only the last one asked for waits.
void Window::ask_preview(PreviewAsk ask) {
    if (ask.from_mouse && hover_card && preview_shown == ask.key && pointer_on_hover()) return;
    preview_ask = std::move(ask);
    if (previews.count(preview_ask->key)) return answer_preview();
    if (preview_busy) return;
    preview_busy = true;
    auto result = std::make_shared<Preview>();
    background([result, make = preview_ask->make] { *result = make(); }, [this, result, key = preview_ask->key, began = g_get_monotonic_time()] {
        if (closed) return;
        preview_busy = false;
        if (trace)
            std::fprintf(stderr, "preview made %dx%d in %ld ms %s\n", result->image ? gdk_pixbuf_get_width(result->image.get()) : 0,
                         result->image ? gdk_pixbuf_get_height(result->image.get()) : 0, long((g_get_monotonic_time() - began) / 1000), result->problem.c_str());
        previews[key] = std::move(*result);
        previews_made.push_back(key);
        while (previews_made.size() > kKept) {
            previews.erase(previews_made.front());
            previews_made.pop_front();
        }
        if (!preview_ask) return;
        if (preview_ask->key == key) answer_preview();
        else if (!previews.count(preview_ask->key)) ask_preview(*std::exchange(preview_ask, std::nullopt));
    });
}

void Window::answer_preview() {
    const PreviewAsk &ask = *preview_ask;
    const auto it = previews.find(ask.key);
    if (it == previews.end() || ask.group >= columns) return;
    Group &g = *groups[static_cast<size_t>(ask.group)];
    if (!g.shown || g.shown->serial != ask.serial || g.shown->revision != ask.revision) return;
    const Preview &p = it->second;
    HoverCard card;
    card.image = p.image;
    card.image_scale = p.scale;
    card.on_white = ask.on_white;
    card.problems.text = p.problem;
    card.note = p.note;
    card.span = ask.span;
    const std::string key = ask.key;
    if (!ask.from_mouse) clear_message();  // "Drawing the formula…"
    show_hover_card(g, ask.pos, card, ask.from_mouse);
    if (hover_card) preview_shown = key;
    if (trace && hover_card) std::fprintf(stderr, "preview shown %s\n", p.image ? "picture" : p.problem.c_str());
}

}  // namespace stc
