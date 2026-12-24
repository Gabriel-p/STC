// The side bar's icons, and the processor, memory and disk monitor at its foot.
#include "app/process.hpp"
#include "app/window.hpp"
#include "io/worker.hpp"
#include "theme.hpp"

#include <sys/statvfs.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace stc {
namespace {
constexpr int kIconWidth = 18, kIconHeight = 16;
constexpr int kLowRow = 19, kPad = 12, kEdge = 7;
constexpr int kAbove = 7;  // More room over the monitor.
constexpr guint kSampleMs = 2000;
constexpr gint64 kDiskUs = 30 * G_USEC_PER_SEC;

void source(cairo_t *cr, unsigned c, double alpha = 1) {
    cairo_set_source_rgba(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0, alpha);
}

fs::path icon_folder() {
    static const fs::path found = process::data_file("icons");
    return found;
}

void folder_shape(cairo_t *cr, bool open) {
    source(cr, theme::now.faint);
    cairo_new_path(cr);
    // The back with its tab.
    cairo_move_to(cr, 2, 13);
    cairo_line_to(cr, 2, 3.5);
    cairo_line_to(cr, 7, 3.5);
    cairo_line_to(cr, 8.5, 5);
    cairo_line_to(cr, 15, 5);
    if (!open) {
        cairo_line_to(cr, 15, 13);
        cairo_close_path(cr);
        cairo_fill(cr);
        return;
    }
    cairo_line_to(cr, 15, 7);
    cairo_line_to(cr, 5, 7);
    cairo_line_to(cr, 2.6, 13);
    cairo_close_path(cr);
    cairo_fill(cr);
    // The front, leaning.
    cairo_move_to(cr, 5.8, 8);
    cairo_line_to(cr, 17, 8);
    cairo_line_to(cr, 14.6, 13);
    cairo_line_to(cr, 3.6, 13);
    cairo_close_path(cr);
    cairo_fill(cr);
}

std::string gigabytes(double value) {
    char text[32];
    std::snprintf(text, sizeof text, value < 10 ? "%.1f" : "%.0f", value);
    return text;
}

std::string disk_size(double value) { return value < 1000 ? gigabytes(value) + " GB" : gigabytes(value / 1000) + " TB"; }
}  // namespace

// Each icon is read once, the first time a row shows it.
cairo_surface_t *Window::tree_icon(const std::string &name, bool dir, bool open, bool faded) {
    const int scale = gtk_widget_get_scale_factor(window);
    const std::string key = (dir ? open ? "/open" : "/closed" : name) + (faded ? "~" : "@") + std::to_string(scale);
    if (const auto it = icons.find(key); it != icons.end()) return it->second.get();
    auto &kept = icons[key];
    cairo_surface_t *from = nullptr;
    double file_scale = 1;
    if (!dir) {
        const fs::path folder = icon_folder();
        if (scale > 1) {
            from = cairo_image_surface_create_from_png((folder / (name + "@2x.png")).c_str());
            file_scale = 2;
        } else {
            from = cairo_image_surface_create_from_png((folder / (name + ".png")).c_str());
        }
        if (cairo_surface_status(from) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(from);
            if (name != "default") kept = std::shared_ptr<cairo_surface_t>(
                cairo_surface_reference(tree_icon("default", false, false, faded)), cairo_surface_destroy);
            return kept.get();
        }
    }
    cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kIconWidth * scale, kIconHeight * scale);
    cairo_surface_set_device_scale(image, scale, scale);
    cairo_t *cr = cairo_create(image);
    if (faded) cairo_push_group(cr);
    if (dir) {
        folder_shape(cr, open);
    } else {
        cairo_scale(cr, 1 / file_scale, 1 / file_scale);
        cairo_set_source_surface(cr, from, 0, 0);
        cairo_paint(cr);
        cairo_surface_destroy(from);
    }
    if (faded) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, 0.4);
    }
    cairo_destroy(cr);
    kept = std::shared_ptr<cairo_surface_t>(image, cairo_surface_destroy);
    return image;
}

// The size of the side bar's text, from [sidebar] font_size.
void Window::apply_sidebar_font() {
    if (settings.sidebar_font == side_font_shown) return;
    side_font_shown = settings.sidebar_font;
    GdkScreen *screen = gtk_widget_get_screen(window);
    if (!side_font) {
        side_font = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(side_font), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    const std::string size = std::to_string(settings.sidebar_font) + "pt;}";
    const std::string css = settings.sidebar_font ? "#sidebar, #sidebar label, #sidebar button, #sidebar treeview {font-size:" + size : "";
    gtk_css_provider_load_from_data(side_font, css.c_str(), -1, nullptr);
    // The monitor's rows grow with their text. Its style changes later, so the
    // size is named here.
    monitor_row = kLowRow;
    if (settings.sidebar_font) {
        PangoLayout *text = gtk_widget_create_pango_layout(monitor, "Memory");
        PangoFontDescription *font = pango_font_description_copy(pango_context_get_font_description(pango_layout_get_context(text)));
        pango_font_description_set_size(font, settings.sidebar_font * PANGO_SCALE);
        pango_layout_set_font_description(text, font);
        int high = 0;
        pango_layout_get_pixel_size(text, nullptr, &high);
        pango_font_description_free(font);
        g_object_unref(text);
        monitor_row = std::max(kLowRow, high + 2);
    }
    gtk_widget_set_size_request(monitor, -1, monitor_height());
    size_marks();
    if (tree) gtk_tree_view_columns_autosize(GTK_TREE_VIEW(tree));
    if (trace) std::fprintf(stderr, "side bar font=%d row=%d\n", settings.sidebar_font, monitor_row);
}

int Window::monitor_height() const { return kAbove + 3 * monitor_row + 2 * kEdge; }

// ── Usage monitor ───────────────────────────────────────────────────────

void Window::build_monitor() {
    monitor = gtk_drawing_area_new();
    gtk_widget_set_size_request(monitor, -1, monitor_height());
    gtk_widget_set_no_show_all(monitor, true);
    gtk_widget_set_visible(monitor, monitor_visible);
    gtk_box_pack_end(GTK_BOX(sidebar), monitor, false, false, 0);
    g_signal_connect(monitor, "draw", callback([](GtkWidget *, cairo_t *cr, Window *w) -> gboolean {
        w->draw_monitor(cr);
        return true;
    }), this);
}

void Window::show_monitor(bool visible) {
    monitor_visible = visible;
    gtk_widget_set_visible(monitor, visible);
    if (visible) start_monitor();
    else if (monitor_timer) g_source_remove(std::exchange(monitor_timer, 0));
    if (trace) std::fprintf(stderr, "monitor %s\n", visible ? "shown" : "hidden");
    update_menu_checks();
}

// Waits a moment after the first frame, so that the first keys do not find
// STC drawing this. The processor's share needs two readings.
void Window::start_monitor() {
    if (closed || monitor_timer || !monitor_visible || !first_paint) return;
    monitor_timer = g_timeout_add_full(G_PRIORITY_LOW, 600, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->typing_recently()) return G_SOURCE_CONTINUE;
        const bool first = !w->usage.total;
        if (gtk_widget_get_mapped(w->monitor) && w->read_usage()) gtk_widget_queue_draw(w->monitor);
        if (first) return G_SOURCE_CONTINUE;
        w->monitor_timer = g_timeout_add_full(G_PRIORITY_LOW, kSampleMs, [](gpointer again) -> gboolean {
            auto *win = static_cast<Window *>(again);
            // Not while the side bar is hidden, nor between two keys.
            if (gtk_widget_get_mapped(win->monitor) && !win->typing_recently() && win->read_usage())
                gtk_widget_queue_draw(win->monitor);
            return G_SOURCE_CONTINUE;
        }, w, nullptr);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

bool Window::read_usage() {
    const Usage before = usage;
    if (FILE *f = std::fopen("/proc/stat", "re")) {
        long v[8] = {};
        if (std::fscanf(f, "cpu %ld %ld %ld %ld %ld %ld %ld %ld", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8) {
            long total = 0;
            for (long part : v) total += part;
            const long busy = total - v[3] - v[4];  // All but idle and waiting for the disk.
            if (before.total && total > before.total)
                usage.cpu = static_cast<int>(std::clamp(std::lround(100.0 * double(busy - before.busy) / double(total - before.total)), 0L, 100L));
            usage.busy = busy;
            usage.total = total;
        }
        std::fclose(f);
    }
    if (FILE *f = std::fopen("/proc/meminfo", "re")) {
        char line[128];
        double installed = 0, available = -1;
        while ((!installed || available < 0) && std::fgets(line, sizeof line, f)) {
            long kb = 0;
            if (std::sscanf(line, "MemTotal: %ld", &kb) == 1) installed = double(kb) / (1 << 20);
            else if (std::sscanf(line, "MemAvailable: %ld", &kb) == 1) available = double(kb) / (1 << 20);
        }
        std::fclose(f);
        if (installed > 0 && available >= 0) {
            usage.memory_total = installed;
            usage.memory = installed - available;
        }
    }
    read_disk_use();
    const bool changed = usage.cpu != before.cpu || gigabytes(usage.memory) != gigabytes(before.memory);
    if (changed) tip_monitor();
    return changed;
}

// Every half minute, and on a worker: a network folder may take long to answer.
void Window::read_disk_use() {
    const fs::path of = project_root.empty() ? fs::path(g_get_home_dir()) : project_root;
    const gint64 now = g_get_monotonic_time();
    if (disk_reading || (of == disk_of && now - disk_read_us < kDiskUs)) return;
    disk_reading = true;
    disk_of = of;
    disk_read_us = now;
    auto got = std::make_shared<struct statvfs>();
    auto read = std::make_shared<bool>(false);
    background([of, got, read] { *read = statvfs(of.c_str(), got.get()) == 0; }, [this, of, got, read] {
        disk_reading = false;
        if (closed) return;
        const double unit = double(got->f_frsize) / 1e9;
        const double total = *read ? double(got->f_blocks) * unit : 0, used = total - (*read ? double(got->f_bfree) * unit : 0);
        const bool same = gigabytes(used) == gigabytes(usage.disk) && total == usage.disk_total;
        usage.disk = used;
        usage.disk_total = total;
        usage.disk_free = *read ? double(got->f_bavail) * unit : 0;
        tip_monitor();
        if (!same) gtk_widget_queue_draw(monitor);
        if (trace) std::fprintf(stderr, "usage disk=%.1f of %.1f free=%.1f at %s\n", usage.disk, usage.disk_total, usage.disk_free, of.c_str());
    });
}

void Window::tip_monitor() {
    if (usage.memory_total > 0) {
        const std::string tip = (usage.cpu < 0 ? "" : "Processor: " + std::to_string(usage.cpu) + "% of " +
                                                          std::to_string(g_get_num_processors()) + " cores in use\n") +
                                "Memory: " + gigabytes(usage.memory_total - usage.memory) + " GB of " +
                                gigabytes(usage.memory_total) + " GB available" +
                                (usage.disk_total <= 0 ? "" : "\nDisk: " + disk_size(usage.disk_free) + " of " + disk_size(usage.disk_total) +
                                                                  " free, where " + home_path(disk_of) + " is");
        gtk_widget_set_tooltip_text(monitor, tip.c_str());
        if (trace) std::fprintf(stderr, "usage cpu=%d memory=%.1f of %.1f\n", usage.cpu, usage.memory, usage.memory_total);
    }
}

void Window::draw_monitor(cairo_t *cr) {
    const int width = gtk_widget_get_allocated_width(monitor);
    source(cr, theme::now.line);
    cairo_rectangle(cr, 0, 0, width, 1);
    cairo_fill(cr);
    if (usage.memory_total <= 0) return;  // Not read yet.
    const std::string cpu = usage.cpu < 0 ? "–" : std::to_string(usage.cpu) + "%";
    const std::string memory = gigabytes(usage.memory) + " / " + gigabytes(usage.memory_total) + " GB";
    // Both numbers in the unit of the larger: "0.4 / 1.0 TB".
    const double disk_unit = usage.disk_total < 1000 ? 1 : 1000;
    const std::string disk = usage.disk_total <= 0 ? "–" : gigabytes(usage.disk / disk_unit) + " / " + disk_size(usage.disk_total);
    // The side bar's own font: another size would be one more face to load.
    PangoLayout *text = gtk_widget_create_pango_layout(monitor, "Memory");
    int label = 0, high = 0, value = 0;
    pango_layout_get_pixel_size(text, &label, &high);
    for (const std::string &shown : {cpu, memory, disk}) {
        int w = 0;
        pango_layout_set_text(text, shown.c_str(), -1);
        pango_layout_get_pixel_size(text, &w, nullptr);
        value = std::max(value, w);
    }
    auto row = [&](int index, const char *name, const std::string &shown, double share) {
        const double top = kAbove + kEdge + index * monitor_row, middle = top + monitor_row / 2.0;
        source(cr, theme::now.faint);
        pango_layout_set_text(text, name, -1);
        cairo_move_to(cr, kPad, std::round(middle - high / 2.0));
        pango_cairo_show_layout(cr, text);
        int w = 0;
        pango_layout_set_text(text, shown.c_str(), -1);
        pango_layout_get_pixel_size(text, &w, nullptr);
        source(cr, theme::now.soft);
        cairo_move_to(cr, width - kPad - w, std::round(middle - high / 2.0));
        pango_cairo_show_layout(cr, text);
        const double left = kPad + label + 10, right = width - kPad - value - 10, size = right - left;
        if (size < 16) return;  // A narrow side bar keeps the numbers.
        auto bar = [&](double length) {
            cairo_new_path(cr);
            cairo_arc(cr, left + 2, middle, 2, G_PI / 2, 3 * G_PI / 2);
            cairo_arc(cr, left + length - 2, middle, 2, -G_PI / 2, G_PI / 2);
            cairo_close_path(cr);
            cairo_fill(cr);
        };
        source(cr, theme::now.field);
        bar(size);
        if (share <= 0) return;
        source(cr, share >= 0.95 ? theme::now.red : share >= 0.8 ? theme::now.orange : theme::now.accent_bright);
        bar(std::max(4.0, size * std::min(share, 1.0)));
    };
    row(0, "CPU", cpu, usage.cpu / 100.0);
    row(1, 2 * kPad + label + value + 6 > width ? "RAM" : "Memory", memory, usage.memory / usage.memory_total);
    // Of what you may use: a part is kept for the system.
    row(2, "Disk", disk, usage.disk_total <= 0 ? 0 : usage.disk / std::max(1e-9, usage.disk + usage.disk_free));
    g_object_unref(text);
}

}  // namespace stc
