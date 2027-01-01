#pragma once

#include "app/window.hpp"

namespace stc {

// The few entry points of VTE 0.52 and later that STC uses, from vte/vte.h.
struct Vte {
    using Spawned = void (*)(GtkWidget *, GPid, GError *, gpointer);
    GtkWidget *(*create)();
    void (*spawn)(GtkWidget *, int pty_flags, const char *folder, char **argv, char **envv, GSpawnFlags, GSpawnChildSetupFunc,
                  gpointer, GDestroyNotify, int timeout, GCancellable *, Spawned, gpointer);
    void (*colours)(GtkWidget *, const GdkRGBA *text, const GdkRGBA *back, const GdkRGBA *palette, gsize count);
    void (*cursor)(GtkWidget *, const GdkRGBA *);
    void (*selection)(GtkWidget *, const GdkRGBA *);
    void (*font)(GtkWidget *, const PangoFontDescription *);
    void (*keep_lines)(GtkWidget *, glong);
    void (*bell)(GtkWidget *, gboolean);
    void (*copy)(GtkWidget *, int format);
    void (*paste)(GtkWidget *);
    void (*select_all)(GtkWidget *);
    void (*unselect_all)(GtkWidget *);
    gboolean (*has_selection)(GtkWidget *);
    gpointer (*pty)(GtkWidget *);
    int (*pty_fd)(gpointer);
    char *(*shell)();
    char *(*text_range)(GtkWidget *, glong row, glong column, glong end_row, glong end_column, gpointer, gpointer, gpointer);
    void (*cursor_at)(GtkWidget *, glong *column, glong *row);
    glong (*cell_width)(GtkWidget *);
    glong (*cell_height)(GtkWidget *);
    glong (*columns)(GtkWidget *);
    glong (*rows)(GtkWidget *);
    void (*feed)(GtkWidget *, const char *, gssize);
    const PangoFontDescription *(*font_of)(GtkWidget *);
};

const Vte *vte();  // Loaded at the first call; null where it is not installed.

// One shell and its tab.
struct Window::Terminal {
    Window *win = nullptr;
    GtkWidget *view = nullptr, *page = nullptr, *tab = nullptr, *label = nullptr;
    GPid pid = 0;
    fs::path folder;  // Where it started, and then where its shell is.
    std::string name;
    std::string given;  // A name the user chose, instead of the folder and program.
    bool started = false;  // Its shell was asked for.
    guint look = 0;
    enum class Drag { None, Pressed, Moves } drag = Drag::None;  // Of its tab.
    double pressed_x = 0, pressed_y = 0;
    guint lift_timer = 0;
    GdkWindow *lifted = nullptr;  // Shows the closed hand.
    void lift();               // Its tab looks picked up.
    void put_down();

    // Its place in the page, for a change of size without jumps.
    GtkWidget *frame = nullptr;
    bool low = false;          // Its text reaches the last row, so it stays at the bottom edge.
    cairo_surface_t *held = nullptr;  // How it looked before, shown until its program has drawn for the new size.
    bool drawn = false;        // It has, at least in part.
    guint held_timer = 0;
    gint64 held_until = 0;     // At the latest.

    // The command being typed, for suggestions (suggest.cpp).
    struct Line {
        bool on = false;       // There is one, and where it starts is known.
        glong row = 0, column = 0;
        std::string prompt;    // What the row has before it, to find it again after it moved.
        std::string right;     // What the shell shows at the right edge.
        bool checked = false;  // What is there is what was typed.
    } line;
    bool unsure = false;       // Keys came before the prompt, so where the command starts is not known yet.
    std::string keys;          // The letters typed since the last Enter,
    bool letters = true;       // unless there were other keys: then these are not all.
    std::string entered_keys;  // The same for the line that was entered.
    bool entered = false;      // Enter was pressed, and the command is still to be read.
    bool settled = false;      // `typed` has every key so far.
    std::string typed, typed_in;
    std::string ghost;         // The rest that is suggested, shown after the cursor.
    int room = 0;              // Cells for it.

    ~Terminal();
    int front() const;         // The process group in the foreground, or -1.
    std::string running() const;  // The program in the foreground, unless that is the shell.
    void place(GdkRectangle *where);
    void settle();             // Its text changed: does it reach the last row, and has the program drawn?
    void hold();
    void release_after(int ms);
    void release();
    void rename();             // Shows where the shell is and what it runs.
    void find_folder();
    void show_end();

    void watch_line();         // Connects what follows.
    bool waits() const;        // The shell itself reads the keys, and edits a line.
    std::string text(glong row, glong column, glong end_row, glong end_column) const;
    void cursor(glong &column, glong &row) const;
    bool find_line(bool above);
    void start_line(glong row, glong column);
    bool recover_line();
    void sent(std::string_view keys);
    void changed();
    void read_entered();
    void suggest();
    void set_ghost(const std::string &rest);
    bool take(bool word);      // Types the suggestion, or its next word.
    void draw_ghost(cairo_t *cr);

    // What Shift with the arrows selects (termselect.cpp).
    struct Cell {
        glong row = 0, column = 0;
        auto operator<=>(const Cell &) const = default;
    };
    struct Row {
        std::vector<std::pair<glong, gunichar>> letters;  // With their columns.
        glong end = 0;
        bool joined = false;   // The next row goes on with it.
    };
    struct Pick {
        bool on = false, own = false;  // `own`: STC is making it now.
        Cell from, to;         // From the cursor of the shell, which stays, to the end that moves.
        glong width = 0;       // Columns then: the places are others after a change of size.
        glong goal = -1;       // The column that Up and Down keep to.
    } pick;
    Row row_of(glong row) const;
    bool command_ends(Cell &first, Cell &last);
    Cell left_of(Cell c) const;
    Cell right_of(Cell c) const;
    gunichar letter_at(Cell c) const;
    int letters_between(Cell from, Cell to);
    bool picks() const;        // The keys are not for a program.
    bool picked();
    void show_pick();
    void unpick();
    bool erase_pick();
    bool pick_key(const GdkEventKey *event, unsigned mods);
};

}  // namespace stc
