#pragma once

#include "app/keymap.hpp"
#include "app/latex.hpp"
#include "app/python.hpp"
#include "app/repl.hpp"
#include "app/settings.hpp"
#include "editor/count.hpp"
#include "editor/editor.hpp"
#include "io/packed.hpp"
#include "io/disk.hpp"
#include "io/journal.hpp"
#include "project/projectfile.hpp"
#include "project/fuzzy.hpp"
#include "project/git.hpp"
#include "project/linediff.hpp"
#include "project/index.hpp"
#include "project/search.hpp"
#include "tools/csv.hpp"
#include "tools/pydef.hpp"
#include "tools/prose.hpp"
#include "tools/remember.hpp"
#include "tools/spell.hpp"
#include "tools/lint.hpp"
#include "theme.hpp"

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace stc {
bool sounds_wrong(const std::string &message);  // messages.cpp
// Small files, in preferences.cpp. Writing gives back what went wrong, or nothing.
std::string when_text(int64_t ms_since_1970);  // localhistory.cpp
void destroy_once_closed(GtkWidget *menu);  // menu.cpp
bool read_file(const fs::path &path, std::string &out);
std::string write_file(const fs::path &path, const std::string &text);


// What a process shows. Only the first keeps the session, or its project.
enum class WindowKind { Session, Separate, NewProject, Settings };

// The columns of the side bar's tree.
enum TreeColumn { kTreeName, kTreeRel, kTreeDir, kTreeLoaded, kTreeIgnored, kTreeColumns };

struct ViewState {
    sptr_t anchor = 0, caret = 0, line = 0, x = 0;
    std::vector<sptr_t> folds = {};  // The lines that others are folded under.
};

// One editable text, shared by every tab that shows it.
// What the find bar selected last in a buffer.
struct FoundIn {
    sptr_t from = -1, to = -1;
    size_t revision = 0;
};

struct Buffer {
    uint64_t serial = 0;
    std::string id;       // Journal name.
    fs::path path;        // Empty for untitled or read-only copies.
    int untitled = 0;
    std::string label;    // Display name override.
    sptr_t doc = 0;       // Owned Scintilla document, 0 until loaded.
    fs::path origin;      // File to read when path is empty (disk copies).
    bool loading = false, ready = false, setup_done = false, from_journal = false, failed = false;
    bool wide = false;  // Its widest line did not fit the view that last showed it.
    // The widest line, found by measure_lines, and the revision it is from.
    size_t measured = SIZE_MAX;
    sptr_t widest_line = 0, widest_columns = 0;
    int widest_px = 1;  // As last measured in a view.
    bool crashed = false;
    bool bom = false, reduced = false, preview = false, wrap = false;
    bool minimap = true;
    bool hard_wrap = false;  // Break its long lines at the ruler while typing.
    // What the line being typed was broken into, below it: each line with the
    // blanks that were there and the length of what the break added.
    struct Rest {
        std::string text, blanks;
        size_t prefix = 0;
    };
    std::vector<Rest> hard_rest;
    sptr_t hard_line = -1;
    std::vector<std::pair<sptr_t, sptr_t>> pasted;  // Where the paste under way put its text: start and length.
    std::string charset;  // What its file is written as; empty for UTF-8.
    int eol = SC_EOL_LF;
    Indentation indent;
    Language lang = Language::Plain;
    Stamp disk;           // Disk version the text is based on.
    Stamp kept_as;        // The one that a save made and gave to the local history.
    std::shared_future<bool> kept;  // Whether that has it, once it is known.
    bool dirty = false, saving = false, conflict = false;
    bool gone = false;    // Its file was deleted or moved by another program.
    // Closing its tab would lose text, also when the file that had it is gone.
    bool unsaved() const { return dirty || (gone && !preview); }
    struct Format {
        std::string charset;
        bool bom = false;
        bool operator==(const Format &) const = default;
    };
    Format format() const { return {charset, bom}; }
    Format saving_format;  // Of the running save. The file has it once that has succeeded.
    // Text that a save writes though it may no longer be the one in the editor.
    struct Saved {
        std::string text;
        size_t revision = 0;
        int at = -1;  // Its step of the undo history, or -1 once that is gone.
        std::optional<Format> format;  // From Save with Encoding.
    };
    size_t saving_revision = 0;   // Of the text that the running save writes.
    size_t saved_revision = 0;    // Of the one that the last save wrote.
    fs::path saving_to;           // Its file, which is not path yet in Save As.
    bool formatting = false;      // That save waits for Ruff, and has written nothing yet.
    std::optional<Saved> queued;  // For Ctrl+S during a save: the text of that moment.
    // That save cannot begin yet: the text is still being compared with its file
    // after a start, or Save As from another tab is replacing that.
    bool held = false;
    bool settling = false;        // From the start of its loading until when_settled.
    bool save_loaded = false;     // It was asked for before its unsaved text was read, which it writes.
    bool asking = false;          // That save has a question for you. It still runs until you answer.
    std::string partial;          // Why the last edits are not in the recovered text. You decide whether it replaces its file.
    std::optional<Saved> agreed;  // For Quit, while it waits for its turn: the text that the answer was about.
    bool reloading = false;    // Its text is being read again from the disk.
    bool verifying = false;    // Its file may have other bytes with the same time, and is being read.
    bool discarded = false;    // And the one that is still shown was given up, so it must not be saved.
    bool highlighted = false;  // The find bar has marked matches in it.
    FoundIn found;             // What it selected in it last.
    Editor::Spans gold;        // The matches it has filled, as they are selected.
    size_t gold_revision = 0;  // Of the text that these are places in.
    // What the find bar keeps to (inselection.cpp), in the order of the text and apart.
    Editor::Spans scope;
    uint64_t scope_id = 0;     // 0 for the whole text.
    bool scope_moved = false;  // Its marks are to be drawn again.
    size_t revision = 0;
    // Its words and characters, and the text they are of.
    size_t words = 0, chars = 0, counted = SIZE_MAX;
    sptr_t counted_doc = 0;
    // Lines of the version its change marks compare with, or null (changes.cpp).
    std::shared_ptr<const std::vector<uint64_t>> base;
    bool base_stale = true, diff_busy = false;
    bool base_git = false;  // They are from git's index.
    // Its text as it was opened, for the marks when git does not know the file, now
    // or later on. Null until the text is changed, and as_opened tells that it is
    // still the same.
    std::shared_ptr<const Packed> opened;
    bool as_opened = false;
    gint64 changes_after = 0;  // When a large text just shown may be compared.
    size_t diffed = SIZE_MAX;  // The revision marked.
    // Changes whose old text is shown between the lines, by their first line in
    // the version compared with, and that version while there are any (hunks.cpp).
    std::set<size_t> open_hunks;
    std::shared_ptr<const std::string> base_text;
    // Bookmarks (bookmarks.cpp). They are markers of its document.
    struct Cut {  // Text that went, and which of its lines had one, from its first.
        sptr_t at = 0, span = 0, step = -1;  // Of the undo history.
        std::string text;  // Empty if it was too long to keep.
        std::vector<sptr_t> lines, gone;  // All, and those that went with their lines.
        bool used = false;  // Its lines are in another place now, and may still come back by Undo.
    };
    bool bookmarked = false;               // It has some.
    std::vector<sptr_t> kept_bookmarks;    // Of the session, until its text is loaded.
    std::vector<Cut> cuts;                 // The last ones, as the text may come back.
    std::optional<Cut> cutting;            // For the text that is about to go.
    bool cut_now = false;                  // The last edit was the last of cuts.
    std::optional<std::pair<sptr_t, sptr_t>> jump;  // Line and column after loading.
    sptr_t jump_select = 0;  // Bytes to select from the jump target.
    std::vector<std::function<void()>> when_ready;  // Run once the text is loaded.
    std::vector<std::function<void()>> when_settled;  // After those, or once it is known that it cannot be loaded.
    std::vector<std::function<void(bool ok)>> after_save;  // Run once the next save ends, or a reload that leaves nothing to save.
    std::string save_note;  // Added to the message of the next save.
    bool save_behind = false;  // It writes the text of a moment that has passed.
    bool results = false;  // The Find Results buffer.
    bool user_settings = false;  // settings-user.ini, checked while it is typed in.
    // Python language services (python.cpp).
    PythonWorkspace *workspace = nullptr;  // Set while the servers track this buffer.
    int lsp_version = 0;
    std::vector<TextChange> lsp_changes;   // Not yet sent.
    bool lsp_reset = false;                // Send the whole text instead.
    std::vector<Diagnostic> diagnostics;
    bool utf8_warned = false;
    // LaTeX (latex.cpp).
    fs::path latex_root;  // Main document, when found.
    bool latex_root_known = false;
    std::vector<SnippetField> fields;  // Snippet fields still to visit; the last is the exit.
    size_t field = 0;
    // Tables (csv.cpp).
    csv::Dialect table;         // How it is written, once known.
    bool table_chosen = false;  // By you, so the session keeps it.
    bool table_guessed = false;  // From the text of a file with another ending.
    std::vector<std::string> table_names;  // Of the columns, as of this revision.
    size_t table_columns = 0, table_named = SIZE_MAX;
    // Spelling (spelling.cpp).
    int misspelled = -1;       // Words, or -1 when it is not checked.
    size_t spelled = SIZE_MAX;  // The revision checked, as what and with which words.
    Language spelled_as = Language::Plain;
    uint64_t spell_generation = 0;
    bool spell_busy = false;
    std::string spell_language;  // From a comment in a LaTeX file.
    std::unique_ptr<Repl> repl;  // Set for a REPL tab (repl.cpp).
    // Recovery journal state.
    JournalMeta meta;     // For buffers restored from a journal.
    uint64_t gen = 0;     // 0: nothing on disk.
    bool need_base = false;
    std::string unkept;   // Why the last try to keep its text failed.
    // The undo step whose text a running save writes, and the one that is on
    // the disk, or -1 for none. Scintilla's save point is at the last step asked
    // for meanwhile, so that what is typed next is a step of its own.
    struct SaveMark {
        int before = -1, at = 0;
    };
    std::optional<SaveMark> save_mark;
    std::string pending;
    uint64_t logged = 0;

    ~Buffer();
    std::string name() const;
};
using BufferPtr = std::shared_ptr<Buffer>;

struct Tab {
    BufferPtr buf;
    ViewState state;
    bool placed = false;
    bool transient = false;  // A preview, replaced by the next one until kept.
    GtkWidget *box = nullptr, *label = nullptr, *close = nullptr;
};

struct Window;

struct Group;

// One Scintilla view with its own line layouts, caret and style state. A group
// keeps a few of them so switching back to a recent tab shows an already laid
// out view instead of re-laying out a swapped document.
struct View {
    Editor edit;
    Group *group = nullptr;
    Buffer *buf = nullptr;  // Attached buffer, or null for the blank document.
    sptr_t doc = 0;         // The document attached when buf was bound.
    bool styled = false;
    unsigned kinds = 0;  // The look_version whose letters for kinds of completions are registered.
    bool hscroll = false;  // Horizontal scrollbar shown: only for wide lines.
    // Width of the widest line in this view, and what it was measured for.
    int content = -1;
    std::array<size_t, 4> content_for{};
    Language style_lang = Language::Plain;
    bool paper = false;  // Shown on the light page of Markdown and .txt files.
    unsigned look_version = 0;
    guint tick = 0;
    bool pasting = false;
    // Of a tab that runs Python: whether it goes along with the output, which
    // lasts until one scrolls up, and what was last seen: the line and its row
    // at the top, all rows and those of the view. `moved` is set by what scrolls.
    bool follow = true, moved = false;
    struct Seen {
        std::pair<sptr_t, sptr_t> top{0, 0};
        sptr_t rows = 0, screen = 0;
    } seen;
    guint follow_tick = 0;
    gint64 last_edit = 0;
    uint64_t used = 0;  // Last time shown, for reuse.
    std::pair<sptr_t, sptr_t> brackets{-1, -1};  // Underlined.
    bool fold_arrows = false;  // The pointer is at the line numbers (folding.cpp).
    // Selections before each Expand Selection, for the way back, and the last
    // one it made (selecting.cpp).
    using Selections = std::vector<std::pair<sptr_t, sptr_t>>;  // Anchors and carets.
    std::vector<Selections> grown;
    Selections grown_to;
    size_t grown_revision = 0;
    // The same before each command that adds places to edit, for Undo Selection.
    struct Picked {
        Selections places;
        sptr_t main = 0;
        bool known = false, words = false;  // Of Ctrl+D: Editor::word_mode, if it counted.
    };
    std::vector<Picked> picked;
    Selections picked_to;
    size_t picked_revision = 0;
    uint64_t picked_serial = 0;
};

// A small overview of the shown buffer beside the text, with a shade over the
// part the editor shows (minimap.cpp).
struct Minimap {
    GtkWidget *frame = nullptr, *area = nullptr;
    Buffer *buf = nullptr;  // Buffer drawn, or null for an empty overview.
    bool waiting = false;   // Attach the shown buffer after the next frame.
    guint idle = 0;         // Attaches it in the idle time after that frame.
    sptr_t top = -1;        // First document line drawn.
    double shade_y = 0, shade_h = 0;
    bool hover = false, dragging = false;
    bool narrow = false;    // The group is too narrow for an overview.
    guint narrow_idle = 0;
    double drag_y = 0;
    double drag_place = 0;  // Rows above the shade when the drag began.
    double wheel = 0;       // Unused smooth-scroll distance.
    // Colours of the editor's styles, read again when the language or look changes.
    Language lang = Language::Plain;
    unsigned look_version = 0;
    bool inked = false;
    bool styling = false;   // The overview is styling lines it is about to draw.
    std::array<uint32_t, 256> ink{};
    // Selection, find highlight and diagnostic colours, read with the styles.
    uint32_t match = 0, info = 0, warning = 0, error = 0;
    sptr_t selected_first = -1, selected_last = -1;  // Lines with selected text, as drawn.
    // The overview without its shade, which stays as it is while the editor scrolls:
    // only what changed is drawn again, and what comes into sight.
    struct Unref {
        void operator()(cairo_surface_t *s) const { cairo_surface_destroy(s); }
    };
    std::unique_ptr<cairo_surface_t, Unref> picture;
    struct Drawn {  // What it was drawn for.
        int width = 0, height = 0, scale = 0, tab = 0;
        unsigned back = 0, selected = 0, words = 0;
        bool results = false;
        bool operator==(const Drawn &) const = default;
    } drawn;
    sptr_t drawn_top = 0, drawn_first = -1, drawn_last = -1;  // Its first line, and the lines with selected text in it.
    sptr_t stale_first = 0, stale_end = kAllLines;  // Lines to draw again.
    static constexpr sptr_t kAllLines = sptr_t(1) << 48;
    void stale(sptr_t first, sptr_t end) {
        if (first >= end) return;
        if (stale_first >= stale_end) stale_first = first, stale_end = end;
        else stale_first = std::min(stale_first, first), stale_end = std::max(stale_end, end);
    }
    // Reused between draws: one line's styled text and the marks of each style.
    std::vector<char> styled;
    std::array<std::vector<std::array<float, 3>>, 256> marks;  // x, y and width of each run.
};

// Whose the widgets of a sheet are: the editor, its minimap and its scroll bar.
// Their callbacks have this and not the group, as sheets change hands (beside.cpp).
struct Sheet {
    Group *group = nullptr;
};

struct Group {
    Window *win = nullptr;
    int index = 0;
    std::vector<std::unique_ptr<View>> views;
    View *view = nullptr;  // The visible view.
    GtkWidget *box = nullptr, *strip = nullptr, *scroller = nullptr, *stack = nullptr;
    GtkWidget *area = nullptr;      // Below the tab bar: the sheets shown side by side, mostly one.
    GtkWidget *row = nullptr;       // Its own sheet: the stack, the minimap and the scroll bar.
    std::unique_ptr<Sheet> sheet;
    // Tabs shown side by side (beside.cpp). Of a pane: the other sheets, and the
    // texts of all of them with its own.
    std::vector<Group *> sides;
    std::vector<Buffer *> beside;
    // Of a sheet beside a pane: that pane, and the text of its tab.
    Group *home = nullptr;
    Buffer *want = nullptr;
    bool aside = false;             // Another pane is the selected one.
    GtkWidget *bar = nullptr;       // Tab bar: the scrolled tabs and the + button.
    GtkWidget *vbar = nullptr;      // Vertical scrollbar, right of the minimap.
    GtkAdjustment *vadj = nullptr;
    bool vbar_busy = false;         // The scrollbar is following the editor.
    // The rows of it with a match, and with a selected one, and what they were
    // worked out for.
    struct ScrollMarks {
        uint64_t serial = 0, version = 0;
        size_t revision = 0;
        int height = 0;
        double lines = 0;
        std::vector<int> found, selected;
    } scroll_marks;
    std::unique_ptr<Minimap> map;
    std::vector<Tab> tabs;
    int active = -1;
    Buffer *shown = nullptr;
    std::vector<Buffer *> recent;  // Most recently selected first.
};

// A node of the layout tree: a group, or a divider with two parts. Each new
// pane splits the cell of the group it comes from, as Origami does in Sublime.
struct Pane {
    Group *group = nullptr;   // Set for a leaf.
    bool vertical = false;    // A divider with its parts above and below.
    double ratio = 0.5;       // The first part's share.
    int extent = 0;           // The room that both had when it was last placed or moved.
    std::unique_ptr<Pane> first, second;
    Pane *parent = nullptr;
    GtkWidget *paned = nullptr;
};

enum class Direction { Left, Right, Up, Down };

struct Command {
    std::string id, title;
    bool text = false;  // Edits text: leave the key to a focused entry.
    std::function<void()> run;
};

struct PaletteItem {
    std::string title, hint;
    std::function<void()> run;
    sptr_t line = -1;  // Symbols: the line to preview.
    sptr_t at = -1;    // Problems: the position to go to while the list is open.
    std::function<void()> show = {};  // Themes: what to do while the item is selected.
    bool start = false;               // The list opens with this one selected.
    std::string also = {};            // Another name to find it by, not shown.
};

// One cached Go to File ranking, for refining and for Backspace.
struct GotoCache {
    std::string query;
    uint64_t version = 0;
    std::vector<RankedFile> top;
    std::vector<uint64_t> matched;
};

// A line of the Find Results buffer and where it leads.
struct ResultRef {
    int file = -1;  // Index into result_files, -1 for other lines.
    uint32_t line = 0, column = 0, length = 0;
    bool header = false, context = false;
};

struct Window {
    // place: where the settings open, a section such as "keys" or a line.
    Window(GtkApplication *app, bool with_files, WindowKind kind, const fs::path &project = {}, const std::string &place = {});
    ~Window();
    void stop_timers();

    GtkApplication *app;
    const WindowKind kind;
    GtkWidget *window = nullptr, *overlay = nullptr;
    // Editor groups, laid out by a tree of dividers (layout.cpp).
    enum class Layout { Columns, Rows, Grid };  // Presets that build a tree.
    static constexpr int kMaxGroups = 8;
    std::unique_ptr<Pane> panes;
    GtkWidget *groups_area = nullptr;  // Holds the group boxes and the dividers between them.
    bool ratios_pending = false;       // Apply the dividers' ratios at the next allocation.
    bool layout_building = false;
    gint64 layout_settle_us = 0;  // Until then panes may be at passing sizes.
    GtkWidget *mode = nullptr, *mode_button = nullptr, *status = nullptr, *indent_label = nullptr, *position = nullptr,
              *encoding = nullptr, *place_rule = nullptr, *counts = nullptr;
    GtkWidget *said = nullptr, *indent_button = nullptr, *encoding_button = nullptr;
    GtkWidget *bar_item(const char *name, void (*click)(Window *));
    void light_up(GtkWidget *item);
    static void set_clickable(GtkWidget *item, bool on);
    Settings settings;
    Keymap keymap;
    std::vector<Command> commands;
    std::map<std::string, size_t> command_index;
    fs::path config_dir, state_dir;
    fs::path own_state;  // Session and unsaved text of this window: state_dir, or the project's folder in it.
    std::unique_ptr<Journal> journal;
    std::vector<std::unique_ptr<Group>> groups;
    std::vector<std::unique_ptr<Group>> side_groups;  // Sheets beside a pane, and spare ones.
    std::vector<BufferPtr> buffers;
    Editor util;
    sptr_t blank = 0;
    int focus = 0, columns = 1;  // columns: the number of groups shown, whatever the layout.
    uint64_t serial = 0;
    int untitled_count = 0;
    unsigned look_version = 1;
    int zoom = 0;             // Shared by every view.
    uint64_t view_clock = 0;  // Orders views by last use.
    std::deque<fs::path> recent_files, closed_files;
    guint journal_timer = 0, retry_timer = 0, session_timer = 0;
    bool terminals_left = false;  // It was asked whether to stop their programs.
    bool quitting = false, quit_requested = false, quit_signal = false, closed = false;
    bool session_enabled = true, dialog_open = false;
    bool force_plain = false, force_wrap = false;  // STC_PLAIN / STC_WRAP benchmark modes.
    // Trace hooks for the benchmark harness.
    bool trace = false;
    gint64 key_time = 0, loaded_time = 0, frame_start = 0;
    bool changed = false, painted = false;
    size_t revision = 0;

    // Layout and tabs (layout.cpp, window.cpp).
    Group &current() { return *groups[focus]; }
    Group &ensure_group(int index);
    void build_sheet(Group &g);
    // Tabs side by side in one pane (beside.cpp).
    std::vector<Group *> every_group() const;  // Panes, shown or not, and the sheets beside them.
    Group *group_at_index(int index);
    Tab *tab_of(Group &g);
    static void own_sheet(Group &g);
    static void arrange_sheets(Group &g);
    void beside_changed(Group &g);
    Group *show_beside(Group &g, int index);
    void leave_beside(Group &side);
    void show_alone(Group &g);
    void settle_beside(Group &g);
    static Group *side_showing(Group &g, const Buffer *b);
    static Group *last_side(Group &g);
    void bring_forward(Group &side);
    void toggle_beside(Group &g, int index);
    void show_neighbour_beside(int step);
    void open_beside(const fs::path &path, sptr_t line, sptr_t column, const std::vector<Buffer *> &shown);
    void set_layout(Layout kind, int count, bool quiet = false);
    void build_layout();
    void apply_ratios();
    void layout_changed(bool quiet);
    Pane *pane_of(Group &g);
    Group *neighbour(Group &g, Direction d);
    Group *create_pane(Group &from, Direction d, bool with_tab);  // Null at the group limit.
    void merge_group(Group &from, Group &into);  // Its tabs join another group; it leaves the layout.
    void destroy_pane(Direction d);
    void travel_to_pane(Direction d);
    void carry_file_to_pane(Direction d, bool clone);
    void create_pane_with_file(Direction d);
    void zoom_pane(double fraction);
    void even_out_panes();
    std::string layout_spec() const;
    bool restore_layout(const std::string &spec);
    void ensure_groups(int count, bool with_tabs = false);  // Shows at least count groups, adding panes to the right.
    void close_group(int index);    // Its tabs join the neighbour that takes its space.
    std::vector<Group *> shown_groups(Group *first = nullptr);
    std::vector<Group *> ordered_groups();  // As on the screen: left to right, top to bottom.
    void focus_group(int index);
    bool attach(Group &g, Buffer *b);  // True when the view was newly bound.
    View &add_view(Group &g);
    void release_views(Group &g, Buffer *b);  // Null releases every hidden view.
    void update_hscroll(Group &g);
    // Finds the widest line of a buffer in the idle time, a part per pass.
    struct LineScan {
        uint64_t serial = 0;  // Buffer being read, 0 for none.
        size_t revision = 0;
        sptr_t at = 0, line = 0, columns = 0, best_line = 0, best = 0;
    } line_scan;
    guint line_scan_timer = 0;
    gint64 line_scan_after = 0;
    void measure_lines(Buffer *b);
    bool measure_part();
    void sync_vbar(Group &g);  // Matches the scrollbar to the editor's scroll.
    void show(Group &g, int index);
    bool show_tab_in(Group &g);  // The tab of the group, in its view. True when that was newly bound.
    void select(Group &g, int index);
    void save_state(Group &g);
    void restore_state(Group &g, Tab &t);
    int add_tab(Group &g, BufferPtr b, int at = -1);
    void update_tab(Group &g, int index);
    void update_tabs(Buffer *b);
    void scroll_to_tab(Group &g);
    bool close_tab(Group &g, int index);  // False if it stays for good.
    void drop_tab(Group &g, int index);
    void move_tab(int from_group, int index, int to_group);
    // Dragging tabs between and within panes (tabdrag.cpp).
    Group *drag_group = nullptr;  // Group of the tab being dragged.
    Buffer *drag_buffer = nullptr;
    int drag_width = 0;
    bool drop_pending = false;
    // The space that opens in a tab bar where the dragged tab would land.
    struct TabSlot {
        Group *group = nullptr;
        int at = 0;  // Before this tab.
        GtkWidget *box = nullptr;
        double from = 0, to = 0, width = 0;
        gint64 start = 0;
    };
    std::vector<TabSlot> tab_slots;  // One open, and those sliding shut.
    guint slot_tick = 0, slot_leave = 0;
    bool drag_files = false;  // Files from another program are over the window.
    void file_drop_target(GtkWidget *widget);  // Anywhere else in the window.
    Group &group_at(GtkWidget *widget, int x, int y);
    void drop_files(Group &g, int at, const std::vector<std::string> &uris);
    GtkWidget *drag_over = nullptr;  // The bar or editor that last took a drag motion. Only compared.
    void open_tab_slot(Group &g, int at, bool slide);
    void close_tab_slots(bool slide);
    void clear_tab_slots();
    bool slide_tab_slots();
    void tab_drag_source(GtkWidget *tab);
    void tab_drop_target(GtkWidget *widget, Group &g, bool editor);
    int drop_index(Group &g, GtkWidget *widget, int x);
    void place_tab(Group *from, Buffer *b, Group &to, int at);  // Moves a dropped tab there.
    void reorder_tab(Group &g, int from, int to);
    // Closes those tabs, until one asks and is cancelled.
    void close_tabs(Group &g, int from, const std::function<bool(const Buffer &)> &which);
    void cycle_tab(int step);
    // The window (window.cpp).
    bool slanted = false;  // Italics are loaded after the first frame.
    guint slant_timer = 0;
    void title();
    void refresh();
    void message(const std::string &text);  // At the bottom, for some seconds.
    void brief_message(const std::string &text);
    guint message_timer = 0;
    bool message_shown = false;  // Else the bottom has the counts of the file there.
    void clear_message();
    // Lines, words and characters of the file shown (count.cpp).
    struct Counting {
        uint64_t serial = 0;  // Of the buffer.
        size_t revision = 0;
        sptr_t doc = 0, at = 0;
        TextCount so_far;
    } counting;
    guint count_timer = 0;
    void show_counts();
    void count_text(Buffer *b);
    bool count_part();
    int message_ms = 0;          // For how long, when it waits for the window to be looked at.
    gint64 last_active_us = 0;   // When the window lost the focus.
    void time_message();
    Buffer *active_buffer();
    Group *group_showing(Buffer *b);
    bool key(GdkEventKey *event);
    void notify(Group &g, View &v, SCNotification *n);
    void after_paint();
    void apply_look(Group &g, bool force);
    void set_margins(Group &g);
    void apply_settings();
    GtkCssProvider *style = nullptr;  // The style sheet, in the colours of the theme.
    bool apply_theme();  // Whether other colours are in force now.
    void restyle();      // Every view, after another look or theme.
    // Themes (themes.cpp).
    std::string theme_tried;  // The one selected in the list of themes while it is open.
    GFileMonitor *theme_monitor = nullptr;
    guint theme_timer = 0, settle_timer = 0;
    fs::path themes_folder() const;
    fs::path theme_path(const std::string &name) const;
    bool has_theme(const std::string &name) const;
    theme::Palette read_theme(const std::string &name, std::vector<IniProblem> &problems) const;
    std::vector<std::string> theme_names() const;
    void set_theme(const std::string &name);
    void choose_theme();
    void edit_theme();
    void mark_pane();  // Shows which pane is the selected one.
    void take_name();  // Of a separate window (projects.cpp).
    void note_used();
    void write_themes();
    void watch_themes();
    void themes_changed();
    void set_dirty(Buffer *b, bool dirty);
    void set_gone(Buffer *b, bool gone);
    bool is_disk_text(Buffer *b);
    void set_line_ends(Buffer *b, const Editor &e, int eol);  // For what is typed from now on.
    static void put_save_point(const Buffer *b, const Editor &e);
    void mark_save(Buffer *b, Editor &e);
    void end_save_mark(Buffer *b, bool saved);
    void note_step(Buffer *b, const Editor &e, int kind);
    bool journal_works() const { return journal && journal->ok(); }
    template <typename F> void with_doc(Buffer *b, F &&f) {
        if (Group *g = group_showing(b)) {
            f(g->view->edit);
            return;
        }
        Buffer *outer = util_buffer;
        struct Back {  // Also when there is no memory for what f does.
            Window *w;
            Buffer *outer;
            ~Back() {
                w->util.send(SCI_SETDOCPOINTER, 0, outer ? outer->doc : w->blank);
                w->util_buffer = outer;
            }
        } back{this, outer};
        util_buffer = b;  // Changes made through util reach the language servers.
        util.send(SCI_SETDOCPOINTER, 0, b->doc);
        f(util);
    }
    Buffer *util_buffer = nullptr;

    // Marks on changed lines (changes.cpp).
    guint changes_timer = 0;
    bool shows_changes(const Buffer *b) const;
    void schedule_changes(bool stale);
    void keep_opened(Buffer *b, Editor &e, const SCNotification *n);
    void set_opened(Buffer *b, std::string text);
    void read_opened_soon(Buffer *b);
    void update_changes(Buffer *b);
    bool draw_changes(Buffer *b, const std::vector<std::pair<sptr_t, int>> &marks);  // Lines and marker bits.

    // The old text of a change, and undoing it (hunks.cpp).
    void with_hunks(Buffer *b, std::function<void(Editor &, const std::string &old, const std::string &now, const std::vector<Hunk> &)> then,
                    int tries = 3);
    void toggle_inline_diff(sptr_t line = -1);  // Of the caret's line, unless one is given.
    void hide_inline_diffs(Buffer *b);
    void draw_inline_diffs(Buffer *b, const std::vector<Hunk> &hunks);
    void revert_hunk();
    void room_for_old(const Buffer *b);  // In every view of it, while it shows any.

    // Bookmarks (bookmarks.cpp).
    std::vector<sptr_t> bookmarks_of(Buffer *b);
    void put_bookmarks(Buffer *b, const std::vector<sptr_t> &lines);
    void bookmarks_changed(Buffer *b, const Editor &e);
    void follow_bookmarks(Buffer *b, const std::vector<sptr_t> &lines, const std::string &before);
    void cut_bookmarks(Buffer *b, const Editor &e, const SCNotification *n);    // Before text goes.
    void shift_bookmarks(Buffer *b, const Editor &e, const SCNotification *n);  // After an edit.
    void toggle_bookmark();
    void clear_bookmarks();
    void select_bookmarks();
    void next_bookmark(bool back);

    // Folding (folding.cpp).
    void fold_line(Group &g, sptr_t line, bool folded);
    void fold_here(bool folded);
    void fold_all(bool folded);
    void folds_changed(Group &g);
    void show_folded_caret(Group &g);  // Opens what the caret went into.
    void fold_pointer(View &v, double x);
    bool fold_click(Group &g, double x, double y);  // On the sign after a folded line.
    static std::vector<sptr_t> folds_of(const Editor &e);
    static void restore_folds(const Editor &e, const std::vector<sptr_t> &lines);

    // Selections and what was copied (selecting.cpp).
    void expand_selection();
    void shrink_selection();
    void pick(const std::function<void(Editor &)> &run);  // Runs a command that Undo Selection takes back.
    void undo_selection();
    bool match_case() const;  // The find bar's Aa, which counts for Ctrl+D and Alt+F3 too.
    struct Copy {
        std::string text;
        std::vector<std::string> parts;  // Of each selection, if there were several.
    };
    std::deque<Copy> copies;  // The last one first.
    void note_copy(Copy copy);
    void paste_and_indent();
    void paste_from_history();

    // Copies of files at each save (localhistory.cpp).
    std::unique_ptr<Serial> keeper;  // Writes them.
    bool history_pruned = false, history_fails = false;  // Told once, until it works again.
    fs::path history_folder() const { return state_dir / "history"; }
    bool keeps_history(const Buffer *b) const;
    std::shared_future<bool> keep_version(const fs::path &path, std::shared_ptr<const std::string> text, int trouble = 0);  // An errno, of the version before.
    void show_local_history();
    void show_version(uint64_t serial, const fs::path &version, const std::string &when, bool restore);
    void forget_local_history();

    // Buffers and files (files.cpp).
    BufferPtr make_buffer();
    BufferPtr find_buffer(const fs::path &path);
    void open_path(fs::path path, sptr_t line = 0, sptr_t column = 0, int group = -1);
    void new_file(Group *into = nullptr);  // An untitled tab in that group, or the current one.
    Scintilla::ILoader *make_loader(uint64_t size);
    void load(const BufferPtr &b);
    void load_failed(const BufferPtr &b);
    void settled(const BufferPtr &b);
    // Its unsaved text is in the recovery log only.
    static bool unread(const Buffer *b) { return !b->ready && b->from_journal; }
    // Whether something that was asked for has not reached its file, or failed to.
    static bool under_way(const Buffer *b) { return b->saving || b->held || b->queued || b->save_loaded; }
    // Loads tabs that came back unsaved and were not shown yet, then goes on. With
    // the name of one whose text could not be read, or none.
    void when_recovered(const std::vector<BufferPtr> &of, std::function<void(const std::string &failed)> then);
    void loaded(const BufferPtr &b);
    void setup(Editor &e, Buffer *b);
    void set_language(Buffer *b, Language lang);
    void forget(Buffer *b);
    void save(const BufferPtr &b, bool as = false, std::optional<Buffer::Format> format = {});
    // from: the text of an earlier moment, which is taken, instead of the current one.
    void start_save(const BufferPtr &b, fs::path target, bool overwrite, Buffer::Saved *from = nullptr);
    struct SaveRun;
    void run_save(const std::shared_ptr<SaveRun> &run);
    void save_finished(const std::shared_ptr<SaveRun> &run);
    void save_queued(const BufferPtr &b);
    void release_held();
    // For what uses the files: writes what is unsaved in these now, and goes on once
    // that and the saves under way have ended. With what went wrong, or nothing.
    // texts: those of an earlier moment, which are written instead.
    struct Taken {
        std::weak_ptr<Buffer> of;
        Buffer::Saved text;
    };
    void once_saved(const std::vector<BufferPtr> &of, std::function<void(const std::string &problem)> then, const std::vector<Taken> *texts = nullptr);
    std::vector<Taken> take_unsaved();
    void save_taken(const BufferPtr &b, const Buffer::Saved &text);
    // What was asked for and waits for a save, or until a dialog is closed. Each
    // is done alone, in this order: the first ones need the text and the tab that
    // the last ones take away. Quitting comes after all of them.
    struct Wish {
        enum What { Save, SaveAs, Revert, Close } what;
        std::weak_ptr<Buffer> of;
    };
    std::vector<Wish> wishes;
    std::vector<std::shared_ptr<SaveRun>> unsettled;  // Ended with a question, during another one.
    guint wish_timer = 0;
    bool wished(Wish::What what, const Buffer *b) const;
    void wish(Wish::What what, const BufferPtr &b);
    void next_wish();
    struct AfterRead {
        std::function<void()> then;
        bool looked;  // At the disk.
        bool last;    // And once more at these, after the others were read.
        std::vector<std::weak_ptr<Buffer>> of;
    };
    std::vector<AfterRead> after_reads;
    // Once every tab without changes has the text on the disk. Those of the kind of b are looked at last.
    void when_read(const Buffer *b, std::function<void()> then);
    void check_file(const BufferPtr &b);
    void verify_file(const BufferPtr &b, const Stamp &now);
    void changed_outside(const BufferPtr &b);
    bool reading() const;
    void wish_later();
    void give_up(const Buffer *b);  // After Cancel, or a save that failed.
    void cancel_quit();
    void drop_agreed(Buffer *b);  // Something newer was saved, or read.
    void save_all();
    void revert(const BufferPtr &b, bool asked = true);
    void compare_with_disk(const BufferPtr &b);
    void check_disk();
    bool confirm_close(const BufferPtr &b);
    std::optional<fs::path> choose_path(bool saving, const Buffer *b);
    // Enter gives fallback, and so does Escape unless closing says otherwise.
    int ask(const std::string &title, const std::string &detail,
            std::initializer_list<std::pair<const char *, int>> buttons, int fallback, int closing = -1);
    void request_quit(bool signal);
    void finish_quit();
    void remember_recent(const fs::path &path);
    bool is_open(const BufferPtr &b) const;
    void forget_problems(Buffer *b);  // They were about the file as something else.
    std::vector<BufferPtr> other_texts_of(const fs::path &path, const Buffer *b);
    bool being_replaced(const Buffer *b);
    BufferPtr text_of(const fs::path &path);
    BufferPtr moved_to(const fs::path &path);
    void take_along(const BufferPtr &b, const fs::path &path);
    bool only_previewed(const Buffer *b) const;
    // The open files by name and by number on the disk, for one loop that opens
    // many: looking at every open file for each would take the square of them.
    struct OpenFiles {
        std::unordered_map<std::string, BufferPtr> by_path;
        std::unordered_multimap<uint64_t, std::pair<fs::path, BufferPtr>> by_number;
        bool stale = true;
        void add(const BufferPtr &b);
    };
    OpenFiles *opening = nullptr;
    struct OpeningMany {
        explicit OpeningMany(Window *w) : window(w), before(std::exchange(w->opening, &files)) {}
        ~OpeningMany() { window->opening = before; }
        OpeningMany(const OpeningMany &) = delete;
        Window *window;
        OpenFiles files;
        OpenFiles *before;
    };
    bool may_replace(const fs::path &target, const Buffer *b);  // Tells if not.
    std::string take_tabs(const BufferPtr &b);

    // Recovery journal (files.cpp).
    void journal_record(Buffer *b, const SCNotification *n);
    void schedule_flush();
    void flush_journal();
    bool checkpoint(Buffer *b);
    void journal_clean(Buffer *b);
    JournalMeta meta_for(Buffer *b);

    // Session (session.cpp).
    void schedule_session();
    void write_session();
    std::string session_data(bool with_tabs = true);
    void restore_session(std::vector<Journal::Orphan> orphans, bool with_files);
    bool left_empty = false;  // The last session ended without any tab in its first pane.
    std::vector<std::string> startup_notes;  // Shown together once the window opens,
    std::string startup_text;                // and not replaced by the first file.
    void journal_failures();  // Reports failed journal writes and retries them.
    void not_kept(const std::vector<std::pair<Buffer *, std::string>> &failed);
    // The mark in the bottom bar while unsaved text cannot be kept.
    void show_unkept();
    GtkWidget *unkept_label = nullptr;
    std::string unkept_said;

    // Project files (projects.cpp). A window either shows the plain session or
    // one project file, which it keeps up to date. Each has a process of its own.
    fs::path project_file;
    fs::path project_before;   // The folder it was in before, if it moved.
    std::string project_id;
    std::string project_text;  // As last read or sent to be written.
    std::string project_held;  // Why the file is not saved on its own any more, if so.
    bool project_failed = false;  // Said that the last save failed.
    struct ProjectDisk;
    std::shared_ptr<ProjectDisk> project_disk;
    project_file::OpenMark project_mark;
    GApplication *own_app = nullptr;      // Holds the name of a separate window.
    GApplication *project_app = nullptr;  // Holds the project's name after Save Project As.
    // What a project names but is not there, such as on a drive that is not
    // connected, stays in its file.
    std::vector<fs::path> absent_folders;
    struct AbsentTab {
        int group;
        fs::path path;
        std::string state;
        bool wrap, hard_wrap, minimap;
        std::string bookmarks;
    };
    std::vector<AbsentTab> absent_tabs;
    std::string abandoned_projects;  // Names of those whose unsaved text came here.
    void load_project(const fs::path &file);
    void mark_project();  // Tells other windows which folders this one has.
    void save_project(bool asked);
    void save_project_as();
    bool open_project(const fs::path &file);  // In its own window. False if it is not a project file.
    void choose_project();
    void recent_projects();
    void use_folder(const fs::path &dir);  // Open Folder: never replaces what a project has.
    bool launch(const std::vector<std::string> &args);  // Another STC process.
    void remember_last();        // What the next start without files opens again.
    bool project_closing = false;  // Close Project: the plain window takes this one's place.

    // Restarts, other builds, crash reports and the start guard (lifecycle.cpp).
    void build_notice(const std::string &build);
    void restart();
    void start_guard(std::vector<std::string> &notes);
    void start_guard_done();
    void crash_reports(std::vector<std::string> &notes);
    std::string restart_target;  // Launch path of the build named by the last notice.
    guint start_guard_timer = 0;
    int start_attempts = 0, start_settled = 0;

    // settings-user.ini and the file with the defaults (preferences.cpp).
    fs::path settings_path() const;
    fs::path defaults_path() const;
    std::vector<IniProblem> read_settings(const std::string &text, Settings &into, Keymap &keys) const;
    void load_settings();
    std::vector<IniProblem> settings_problems;  // In the file, when it was last read.
    Stamp settings_stamp;
    std::string rename_settings();
    std::string split_settings();
    std::string rename_theme();
    void apply_new_settings();
    bool has_setting(const std::string &section, const std::string &key) const;  // In the user's file.
    bool change_setting(const std::string &section, const std::string &key, const std::string &value);
    bool change_settings(const std::vector<std::array<std::string, 3>> &all);  // Each a section, a key and a value.
    bool settings_accepted(const BufferPtr &b);
    void mark_settings(Buffer *b, const std::vector<IniProblem> &problems);
    // The settings' window closes with the last window of the editor. Those have
    // names on the session bus: a window apart takes one when it opens the settings.
    void follow_editors();
    void editors_changed();
    std::set<std::string> editors;
    GDBusConnection *editors_bus = nullptr;
    guint editors_watch = 0, editors_timer = 0;
    void recheck_soon();  // Marks what is wrong in the tab again once typing pauses.
    guint settings_timer = 0, alert_timer = 0;
    void settings_alert();
    void alert_soon();
    void settings_changed_outside();
    void open_settings(const std::string &place);  // In the window that all of STC shares for them.
    void show_settings(const std::string &place);  // In this one.
    void write_defaults();
    // Follows what other windows and programs save.
    GFileMonitor *settings_monitor = nullptr;
    guint settings_watch_timer = 0;
    void watch_settings(guint delay_ms);

    // Where the caret was (places.cpp).
    struct CaretPlace {
        uint64_t serial = 0;  // Of its buffer, 0 for none.
        fs::path path;
        sptr_t pos = 0, line = 0;
        size_t revision = 0;
        gint64 since = 0;  // When the caret came to this line.
    };
    CaretPlace place;  // Where it is.
    std::vector<CaretPlace> places_back, places_forward;  // The nearest one last.
    void note_place();
    void shift_places(const Buffer *b, const SCNotification *n);
    void jump(bool back);

    // Commands (commands.cpp).
    void register_commands();
    void add_command(const std::string &id, const std::string &title, std::function<void()> run, bool text = false);
    std::string way_to(const std::string &command) const;  // Its keys, or its title when it has none.
    bool run_command(const std::string &id);

    // Find bar (find.cpp).
    GtkWidget *find_bar = nullptr, *find_entry = nullptr, *replace_entry = nullptr,
              *replace_row = nullptr, *find_count = nullptr, *case_toggle = nullptr,
              *regex_toggle = nullptr, *word_toggle = nullptr, *scope_toggle = nullptr;
    sptr_t find_origin = 0;
    guint highlight_timer = 0;
    GtkWidget *body_box = nullptr;
    void build_find_bar();
    void show_find(bool replace);
    void hide_find();
    int search_flags();
    enum class After { Any, Empty, Match };  // What Replace just did where the caret is.
    bool find_step(bool forward, bool from_selection_start = false, After after = After::Any);
    // The match that the find bar selected, and how to find it once more: from
    // its place alone a pattern may match the same letters in another way.
    struct FoundMatch {
        uint64_t serial = 0;
        size_t revision = 0;
        std::string pattern;
        int flags = 0;
        sptr_t origin = 0, limit = 0, from = -1, to = -1;
        bool after_empty = false;
        uint64_t scope = 0;
    } found_match;
    // Only in the selected text (inselection.cpp).
    struct Offered {
        uint64_t serial = 0;
        size_t revision = 0;
        Editor::Spans parts;
    } offered;  // What was selected before the find bar moved the selection.
    uint64_t scopes = 0;          // Counted for scope_id.
    bool replacing_here = false;  // The find bar is changing the text.
    Editor::Spans chosen_text(Group &g) const;
    void offer_scope();
    void set_scope(Group &g, Editor::Spans parts);
    void sync_scope();
    void toggle_scope();
    void clear_scopes();
    void shift_scope(Buffer *b, const SCNotification *n);
    void redraw_scope(Group &g);
    void trace_scope(const Buffer &b) const;
    void find_incremental();
    uint64_t find_tab = 0;  // The buffer that the find bar is about.
    void find_in_shown();
    // What was looked for lately, for the fields (searched.cpp).
    enum class Searched { Find, Replace, Where };
    struct SearchedField {
        Searched kind = Searched::Find;
        int at = -1;           // Which one of the list it shows, or -1 for what was typed.
        std::string typed;     // That, to come back to.
        std::string rested;    // What was kept as the typing rested.
    };
    std::map<GtkWidget *, SearchedField> searched_fields;
    bool searched_moves = false;
    void add_searched(GtkWidget *entry, Searched kind);
    void set_searched(GtkWidget *entry, const std::string &text);
    bool searched_key(GtkWidget *entry, const GdkEventKey *event);
    void keep_searched(GtkWidget *entry, bool rests = false);
    void rest_searched();
    guint searched_timer = 0;
    void searched_menu(GtkWidget *entry, const GdkEvent *event);
    void say_found();
    // The matches of the find bar's text in one buffer, looked for a part at a time.
    struct FindScan {
        uint64_t serial = 0;  // Buffer, 0 for none.
        size_t revision = 0;
        std::string pattern;
        int flags = 0;
        uint64_t scope = 0;
        Editor::Spans parts;  // Only in these, if there are any.
        size_t part = 0;
        sptr_t at = 0, cleared = 0;  // Where the search goes on, and where older marks may begin.
        bool after_empty = false, slow = false;
        bool done = false, partial = false, gave_up = false;
        std::string why;       // For the label when there are none.
        Editor::Spans found;   // In the order of the text.
        gint64 painted = 0;
    } find_scan;
    guint find_idle = 0;
    bool find_whole = false;  // Ctrl+D or Alt+F3 began at a caret, so only whole words count.
    void highlight_matches(guint rest = 0);
    void mark_matches(bool quick = false);  // `quick`: a shorter first part.
    void scan_matches(Editor &e, int64_t us);
    gboolean scan_more();
    void stop_scan();
    bool scanned(const Buffer *b) const;
    bool listed_in(const Group &g) const;
    void show_count(const Group &g);
    void trace_count(const Group &g, bool edited) const;
    void matches_edited(Group &g);
    void find_follows();
    void clear_highlights(Group &g);
    void fill_selected(Group &g, Editor::Spans spans);
    void check_selected(Group &g);
    // They are also marked on the scrollbar (scrollmarks.cpp).
    void build_scroll_marks(Group &g);
    void marks_changed();
    uint64_t marks_version = 1;
    void replace_one();
    void replace_all();
    size_t replace_matches(Editor &e, const std::string &pattern, int flags, const std::string &replacement, std::string &problem,
                           const Editor::Spans *parts = nullptr);
    bool many_places(size_t places);  // Asks before thousands of carets.
    void find_all();
    void find_under();
    // Where the selected word appears.
    struct WordMarks {
        uint64_t serial = 0;  // Buffer marked, 0 for none.
        size_t revision = 0;
        std::string word;
        int indicator = 0;
        sptr_t at = 0, count = 0;
        sptr_t first = -1;  // The first place of a name, underlined once there is another.
    } word_marks;
    guint word_idle = 0;
    bool find_showing() const;
    void mark_words(Group &g);
    void scan_words();
    void clear_words();
    // The same for the name at the caret, underlined.
    guint occurrence_timer = 0;
    int occurrence_asked = 0;  // Drops answers to earlier questions.
    bool names_marked(const Group &g) const;
    void mark_names_soon(Group &g);
    void mark_names();
    // Brackets and quotes (brackets.cpp).
    bool type_bracket(guint32 typed);
    // Breaking lines at the ruler (hardwrap.cpp).
    void toggle_hard_wrap();
    void apply_hard_wrap();  // To the selected lines, once.
    int wrap_column(const Buffer &b) const;  // 0 if its lines cannot be broken.
    bool can_hard_wrap(const Buffer &b, const Editor &e);  // Else says why not.
    void show_hard_wrap();   // In the bar at the bottom, while it is on.
    void hard_wrap_typed(Buffer *b, Editor &e, int ch);
    void hard_wrap_pasted(Buffer *b, Editor &e);
    bool erase_pair();
    void match_brackets(View &v);

    // Palette (palette.cpp).
    enum class PaletteMode { Commands, Goto, Line, Items };
    GtkWidget *palette = nullptr, *palette_entry = nullptr, *palette_list = nullptr, *palette_events = nullptr;
    PaletteMode palette_mode = PaletteMode::Commands;
    std::vector<PaletteItem> palette_items;
    std::vector<size_t> palette_shown;
    ViewState palette_saved;
    void build_palette();
    void ensure_find() { if (!find_bar) build_find_bar(); }
    void show_palette(PaletteMode mode, const std::string &initial = {});
    void show_items(const std::string &hint);  // Of palette_items, filled before.
    void hide_palette(bool accept);
    void filter_palette();
    void show_item_place();
    bool palette_moved = false;  // The list of problems moved the caret.
    void move_palette(int step);
    void activate_palette(bool beside = false);
    // The tab that another pane showed before a preview of Go to File took its place.
    struct LentPane {
        Group *group = nullptr;
        Buffer *shown = nullptr;
        std::vector<Buffer *> recent;
    } palette_lent;
    void give_pane_back();
    void leave_preview(Group &g);
    void preview_line();
    // Go to File over the project index.
    std::vector<FileExtra> goto_extras;
    std::vector<fs::path> goto_paths;  // Absolute path of each extra.
    std::vector<RankedFile> goto_shown;
    std::deque<GotoCache> goto_cache;
    std::shared_ptr<std::atomic<uint64_t>> goto_generation = std::make_shared<std::atomic<uint64_t>>(0);
    std::string goto_pending;  // Query being ranked in the background.
    // The palette list is drawn directly: only the visible rows are laid out.
    std::vector<std::pair<std::string, std::string>> palette_markup;  // Title and hint per row.
    int palette_selected = -1, palette_top = 0, palette_row_height = 0;
    double palette_scroll = 0;  // Unused smooth-scroll distance.
    void draw_palette_list(cairo_t *cr);
    View *palette_kept = nullptr;   // Editor that keeps its focused look under the palette.
    bool palette_grabbing = false;  // Focus is moving into the palette.
    bool palette_native = false;
    bool palette_clipped = false;  // Its window, on X11, clips the shadow.
    // A shadow is drawn outside its widget's window, where GTK neither clears
    // it nor draws it again when the widget moves or goes. See shadow_moved.
    GdkRectangle palette_shadow{}, hover_shadow{};
    void shadow_moved(GdkRectangle &last, const GdkRectangle &now);
    GtkWidget *palette_holder = nullptr;
    void scroll_palette_to(int index);
    Group *palette_group = nullptr;
    Buffer *palette_origin = nullptr;  // Active buffer when Go to File opened.
    Buffer *palette_preview = nullptr;  // Transient preview made by this palette.
    guint preview_timer = 0;
    bool palette_changed = false;
    bool palette_hiding = false;  // Hiding moves focus, which must not hide again.
    size_t palette_visible_rows = 0;
    gint64 palette_key = 0;  // Key time of the query being shown, for the trace.
    std::string palette_query;
    std::vector<PaletteItem> symbol_items;
    enum class GotoKind { Files, Symbols, Line } goto_kind = GotoKind::Files;
    void set_rows(size_t count, const std::function<void(size_t, std::string &, std::string &)> &fill);
    void filter_goto();
    void show_goto(const GotoCache &result);
    void collect_extras();
    void schedule_goto_preview(int delay_ms);
    void goto_preview();
    void build_symbols();
    void filter_symbols(const std::string &query);
    fs::path goto_target(size_t row) const;

    // The names that the project's files define (symbols.cpp).
    struct SymbolCache;
    std::shared_ptr<SymbolCache> symbol_cache;
    bool symbols_busy = false;
    void goto_project_symbol();

    // Project folder, sidebar and index (project.cpp).
    fs::path project_root;
    fs::path tree_root;  // Folder shown in the side bar: the project, or one browsed to.
    GtkWidget *tree_box = nullptr, *tree_where = nullptr, *tree_up = nullptr,
              *tree_back = nullptr;
    std::unique_ptr<ProjectIndex> index;
    SnapshotPtr files;       // Of every folder in the project.
    SnapshotPtr main_files;  // Of project_root alone.
    // Folders added beside the first. In the side bar's tree their rows are
    // keyed by absolute path, which `tree_root / key` leaves as it is.
    struct MoreFolder {
        fs::path path;
        std::unique_ptr<ProjectIndex> index;
        std::shared_ptr<const FileChunk> files;  // Once listed; paths start with the folder's name.
    };
    std::vector<std::unique_ptr<MoreFolder>> more_folders;
    uint64_t merges = 0;
    void add_folder(const fs::path &dir);
    void remove_folder(const fs::path &dir);
    void add_folder_row(const fs::path &dir);
    size_t folder_key_size(const std::string &rel) const;  // Of the added folder's path and a slash, 0 in the first.
    void more_files(MoreFolder &folder, const SnapshotPtr &snap);
    void merge_files();
    void files_changed();
    fs::path project_folder(const fs::path &path) const;  // The project's folder that holds path, or empty.
    std::vector<fs::path> choose_folders(const char *title, const char *accept, bool several);
    std::deque<fs::path> recent_folders;
    GtkWidget *side_paned = nullptr, *sidebar = nullptr, *tree = nullptr;
    GtkWidget *tree_scroller = nullptr, *sidebar_empty = nullptr;  // Folder tree, or what shows without a folder.
    bool sidebar_right = false, sidebar_place_pending = false;
    void build_sidebar_frame();
    void place_sidebar();           // Puts the side bar on its side at its width.
    void fill_sidebar_empty(std::optional<std::vector<fs::path>> projects = {});
    struct Recents {
        std::vector<fs::path> projects, folders;
        bool operator==(const Recents &) const = default;
    };
    Recents recents_shown;
    void recents_soon();  // Lists them again if they are others by then.
    Recents recents_now(std::vector<fs::path> projects) const;
    bool recents_reading = false, recents_again = false;
    guint recents_timer = 0;
    GtkTreeStore *tree_store = nullptr;
    std::map<std::string, GFileMonitor *> monitors;  // Expanded folders.
    std::set<std::string> tree_dirty;
    std::map<std::string, IgnoreChain> tree_rules;
    std::map<std::string, unsigned> tree_refresh_serial;  // Newest refresh per folder.
    guint tree_timer = 0, rescan_timer = 0;
    bool sidebar_hidden = false, tree_selecting = false;
    // Icons in the tree and the usage monitor below it (sidebar.cpp).
    std::map<std::string, std::shared_ptr<cairo_surface_t>> icons;  // By name, look and scale. Null when missing.
    cairo_surface_t *tree_icon(const std::string &name, bool dir, bool open, bool faded);
    struct Usage {
        long busy = 0, total = 0;  // Processor time so far.
        int cpu = -1;              // Percent, or -1 before the second reading.
        double disk = 0, disk_total = 0, disk_free = 0;  // In 10^9 bytes, as disks are sold and file managers count.
        double memory = 0, memory_total = 0;  // GiB in use and installed.
    } usage;
    GtkWidget *monitor = nullptr;
    guint monitor_timer = 0;
    int monitor_row = 19;
    bool monitor_visible = true;
    void build_monitor();
    void show_monitor(bool visible);
    void start_monitor();
    bool read_usage();  // False when what is shown stays the same.
    void draw_monitor(cairo_t *cr);
    int monitor_height() const;
    void tip_monitor();
    // The disk with the project, or with the home folder.
    fs::path disk_of;
    gint64 disk_read_us = 0;
    bool disk_reading = false;
    void read_disk_use();
    // The side bar's tree (project.cpp).
    bool hidden_files = true;  // Names starting with a dot are listed in the side bar.
    void show_hidden_files(bool visible);
    // The row under the pointer lights up, and fades once the pointer leaves.
    struct RowGlow {
        std::string row;  // A tree path.
        double level = 0;
        bool on = false;
    };
    std::vector<RowGlow> row_glows;
    guint glow_tick = 0;
    gint64 glow_time = 0;
    void glow_row(int x, int y);  // In the tree's own coordinates; off with x < 0.
    bool fade_rows();
    void draw_glows(cairo_t *cr);
    int sidebar_width = 240;
    ProjectFilter filter;
    void open_folder(const fs::path &dir);
    void show_pending();  // After a folder-only request: show the restored tab.
    void close_folder();
    void build_sidebar();
    void show_sidebar(bool visible);
    void fill_dir(GtkTreeIter *parent, const std::string &rel, bool ignored);
    void refresh_dir(const std::string &rel);
    bool find_row(const std::string &rel, GtkTreeIter *out);
    void watch_dir(const std::string &rel);
    void unwatch_below(const std::string &rel);
    IgnoreChain rules_for(const std::string &dir);
    // follow: only selects the row, in a side bar that shows the project.
    void reveal(const fs::path &path, bool follow = false);
    void follow_file();      // Selects the active file soon.
    fs::path followed;       // The file last selected.
    guint follow_timer = 0;
    void apply_sidebar_font();
    GtkCssProvider *side_font = nullptr;
    int side_font_shown = 0;
    void show_tree(const fs::path &root);
    void browse_folder(const fs::path &dir);
    bool tree_in_project() const;
    void tree_menu(GtkTreePath *path, const GdkEvent *event);
    std::optional<std::string> ask_text(const std::string &title, const std::string &prompt,
                                        const std::string &initial, int select_to = -1);
    bool confirm(const std::string &title, const std::string &detail, const char *action);
    void moved_on_disk(const fs::path &from, const fs::path &to);
    std::vector<BufferPtr> open_under(const fs::path &where) const;
    bool being_written(const fs::path &where);
    void close_deleted(const fs::path &where);
    void schedule_rescan(int delay_ms);
    void index_updated(const SnapshotPtr &snap);
    void note_saved(const fs::path &path);
    void maybe_rescan();
    static std::string home_path(const fs::path &path);  // ~/… in the home folder.
    std::string display_path(const fs::path &path) const;  // Project-relative or ~/…
    std::optional<std::string> project_relative(const fs::path &path) const;
    std::optional<std::string> tree_key(const fs::path &path) const;  // Its row in the side bar.
    // Marks for unsaved and uncommitted files (marks.cpp), by row.
    std::unordered_map<std::string, unsigned char> tree_marks;
    std::set<std::string> tree_fresh;  // Folders that are new to git, whose files all are.
    GtkCellRenderer *mark_cell = nullptr;
    guint marks_timer = 0;
    void build_marks(GtkTreeViewColumn *column);
    void size_marks();
    unsigned char row_mark(GtkTreeIter *row, bool *is_dir) const;
    void mark_tree_soon();
    void mark_tree();
    // Files of no folder, above the folders (openfiles.cpp).
    struct OpenRow {
        int pane;
        uint64_t serial;  // Of its buffer.
        std::string name, tip;
        bool repl;
        GtkWidget *box = nullptr, *label = nullptr, *mark = nullptr;
    };
    std::vector<OpenRow> open_rows;
    GtkWidget *open_files = nullptr;  // Made with the first of them.
    guint open_files_timer = 0;
    uint64_t open_active = 0;
    int open_focus = 0;
    std::string open_listed;
    bool outside_folders(const Buffer *b) const;
    void open_files_soon();
    void list_open_files();
    void add_open_row(GtkWidget *box, OpenRow &r);
    void mark_open_files(bool fresh);
    // Files clicked in the tree, whose tab the next one replaces (project.cpp).
    void preview_file(const fs::path &path);
    void keep_tab(Buffer *b);  // Ends the transient state of b's tabs.
    void close_preview(Group &g, Buffer *b);
    BufferPtr open_hidden(const fs::path &path, Group &g);  // Loads without showing.

    // Find in Files (search_panel.cpp).
    GtkWidget *search_bar = nullptr, *search_entry = nullptr, *where_entry = nullptr, *search_go = nullptr,
              *search_replace = nullptr, *search_case = nullptr, *search_regex = nullptr,
              *search_word = nullptr, *search_context = nullptr, *search_status = nullptr;
    std::vector<std::unique_ptr<ProjectIndex>> search_places;  // Folders outside the project, for the next search.
    uint64_t search_from = 0;  // Serial of the file shown when the bar opened.
    const Buffer *searched_from() const;
    void add_where(const std::string &item);
    void add_where_folders();
    void where_menu();
    std::string where_text(const fs::path &folder) const;
    bool list_places(const std::vector<fs::path> &places);
    std::unique_ptr<TextSearch> file_search;
    SearchOptions search_options;
    std::string search_where;
    BufferPtr results;
    std::vector<std::string> result_files;
    std::vector<ResultRef> result_refs;  // By results line.
    std::vector<SearchFile> search_found;  // Kept for Replace.
    std::set<std::string> replace_left_out;  // Those of them that the preview has no mark for.
    bool choose_replacements(const std::string &notes);  // The preview (replacepreview.cpp). False to cancel.
    TextSearch::Trouble search_trouble;    // Of the last search, and whether it stopped at the limit.
    bool search_cut = false;
    guint search_timer = 0;
    // Results are written a few hundred files at a time, so typing and
    // painting continue while they stream in; this continues a large batch.
    guint search_idle = 0;
    // Opens the files of a replacement, some at a time, and tells if there are more.
    std::function<bool()> replace_some;
    void replace_soon(guint delay);
    guint replace_idle = 0;
    bool replacing = false;  // Until the last of them has its changes.
    // Save All came meanwhile: what the replacement changes from then on is saved after it.
    bool save_replaced = false;
    bool replaced_saves = false;  // Some of them are being saved.
    gint64 search_started = 0;
    size_t search_files = 0, search_matches = 0;
    bool search_waiting = false, search_replace_after = false, search_done = false;
    void build_search_bar();
    void show_search();
    void hide_search();
    void start_search(bool then_replace);
    void poll_search();
    void finish_search();
    void show_search_going(bool going);
    void cancel_search(bool summary);  // With what it found so far, or for another search.
    void append_results(const std::string &text, const std::vector<std::tuple<sptr_t, sptr_t, int>> &marks);
    void jump_to_result(sptr_t line);
    void replace_in_files();
    void step_result(int direction);
    size_t result_cursor = 0;
    void apply_replacements(const BufferPtr &b, const SearchFile &file, const SearchOptions &options, int &done, int &skipped);

    // Suggestions of GitHub Copilot (copilot.cpp).
    struct Copilot;
    struct CopilotDelete {
        void operator()(Copilot *c) const;
    };
    std::unique_ptr<Copilot, CopilotDelete> copilot;  // While the settings have it on.
    GtkWidget *copilot_label = nullptr;
    std::string copilot_said;
    void copilot_settings();  // After they were read.
    void copilot_status();
    void copilot_menu();
    void copilot_turn_on();
    void copilot_suggest();
    void copilot_edited(const Buffer *b, const SCNotification *n);
    void copilot_sync();
    void copilot_hide();
    void copilot_forget(const Buffer *b);
    bool copilot_key(guint key, unsigned mods);  // Whether it was for the suggestion shown.
    void copilot_draw(const View &v, cairo_t *cr);

    // Python language services (python.cpp).
    std::vector<std::unique_ptr<PythonWorkspace>> workspaces;
    GtkWidget *python_label = nullptr;
    Buffer *status_shown = nullptr;  // Buffer the Python status describes.
    guint lsp_flush_timer = 0, completion_timer = 0, status_idle = 0;
    gint64 lsp_pending_since = 0;  // When the oldest unsent change was made.
    gint64 last_edit_us = 0;       // Last edit to a buffer with language servers.
    guint diagnostics_timer = 0;
    std::set<uint64_t> diagnostics_pending;  // Buffer serials with marks to redraw.
    bool python_state_loaded = false;
    std::map<std::string, std::string> python_choices;  // "<root>|interpreter", "|checker" and "|trusted".
    // Completion: the request in flight and the list shown.
    int64_t completion_id = 0;
    LspClient *completion_server = nullptr;
    sptr_t completion_start = -1;
    Buffer *completion_buffer = nullptr;
    std::vector<json::Value> completion_items;
    bool completion_incomplete = false;  // The server has more for a longer word.
    std::vector<size_t> completion_shown;
    int64_t hover_id = 0;
    LspClient *hover_server = nullptr;
    void python_track(Buffer *b);  // Starts tracking after the first frame has painted.
    void python_track_now(Buffer *b);
    std::vector<uint64_t> track_queue;  // Buffer serials waiting for python_track_now.
    guint track_idle = 0;
    bool first_paint = false;
    gint64 first_paint_us = 0;
    void python_untrack(Buffer *b);
    void python_replaced(Buffer *b);  // The document object changed (revert).
    fs::path python_root(const fs::path &file) const;
    PythonWorkspace &python_workspace(const fs::path &root);
    void launch_server(PythonWorkspace &ws, int which, const fs::path &tool, LspClient::Spec spec);
    // Servers for other files, as [server NAME] of the settings has them (servers.cpp).
    static bool general(const Buffer *b) { return b && b->workspace && !b->workspace->general.empty(); }
    std::vector<ServerPrefs> servers_for(const Buffer *b) const;  // The two at most that a file has.
    bool has_servers(const Buffer *b) const;  // Python included.
    fs::path server_root(const fs::path &file, const std::vector<ServerPrefs> &servers) const;
    PythonWorkspace &general_workspace(const fs::path &root, std::vector<ServerPrefs> servers);
    void start_general_servers(PythonWorkspace &ws);
    void retrack_servers();  // After the settings changed.
    // The server that answers for a file: the type checker of a Python one, or
    // the first that can.
    static LspClient *server_for(const Buffer *b, const char *needs);
    void server_char_added(Group &g, int ch);
    void server_complete(bool asked);
    void request_completion(Buffer *b, LspClient *s, sptr_t start, bool asked, json::Value context);
    bool latex_asks_server(Editor &e, sptr_t pos);  // Not for the words of the text.
    void server_saved(Buffer *b);
    void server_menu();
    void set_up_servers();
    // The interpreter for files in a folder; search_path replaces STC's own PATH.
    PythonEnv resolve_python(const fs::path &folder, const std::string &search_path = {});
    std::string python_choice(const fs::path &root, const std::string &name) const;
    void load_python_state();
    void save_python_choice(const fs::path &root, const std::string &key, const std::string &value);
    fs::path find_tool(const std::string &name, PythonWorkspace &ws, const std::string &setting) const;
    bool python_trusted(const fs::path &root) const;
    void start_python_servers(PythonWorkspace &ws);
    void restart_python_servers(PythonWorkspace &ws);
    void restart_python_servers(const fs::path &root);
    void open_in_server(PythonWorkspace &ws, int which, Buffer *b);
    void lsp_record(Buffer *b, Editor &e, const SCNotification *n);
    void schedule_lsp_flush();
    void lsp_flush(Buffer *b);
    void lsp_flush_all();
    json::Value lsp_position(Editor &e, sptr_t pos, bool utf8);
    sptr_t lsp_offset(Editor &e, const json::Value &position, bool utf8);
    void defer_diagnostics(Buffer *b);
    void show_pending_diagnostics();
    void publish_diagnostics(PythonWorkspace &ws, int which, const json::Value &params);
    void clear_diagnostics(PythonWorkspace &ws, int which);
    void draw_diagnostics(Buffer *b);
    void symbol_room(View &v, const Buffer *b);
    void python_status();
    void schedule_python_status();
    Buffer *python_buffer(LspClient **server = nullptr, bool want_types = true, const char *needs = nullptr);
    // Features.
    void complete(bool asked);
    void completion_typed(Group &g);
    void completion_selected(Group &g);
    void show_hover(Group &g, sptr_t pos, bool from_mouse);
    // The settings files of ty, Ruff and Pyright, in the folders of the open
    // Python files and above them (toolconfig.cpp).
    std::map<fs::path, GFileMonitor *> config_monitors;
    std::map<fs::path, bool> config_files;    // Those seen in the folders watched, and whether they are there.
    std::set<fs::path> config_changed;
    guint config_timer = 0;
    void watch_configs_soon();
    void watch_configs();
    void unwatch_configs();
    void tell_configs();
    // Help while typing (assist.cpp).
    GtkWidget *signature_card = nullptr, *detail_card = nullptr;
    guint signature_timer = 0, detail_timer = 0;
    int64_t signature_id = 0;
    LspClient *signature_server = nullptr;
    sptr_t signature_open = -1;     // The bracket of the call shown, or -1.
    sptr_t signature_refused = -1;  // Of the call whose card Escape closed.
    std::string signature_text;
    void hide_signature();
    void signature_soon(guint delay_ms);
    void ask_signature(bool asked);
    void show_signature(Group &g, sptr_t open, const json::Value &help);
    void place_signature(Group &g);
    void hide_detail();
    void detail_soon();
    void show_detail();
    GtkWidget *completion_list();
    void kind_letters(View &v);
    struct WordCache {
        size_t revision = 0;
        std::vector<pydef::Word> words;
    };
    std::map<uint64_t, WordCache> word_cache;  // By buffer serial.
    void complete_from_words(Group &g, bool asked);
    void code_font(GtkWidget *label, const Editor &e);
    static std::string doc_text(const json::Value &documentation);
    // The card over a name, and definitions found without a server (hover.cpp).
    struct HoverProblems {
        std::string text;
        std::vector<std::pair<std::string, std::function<void()>>> fixes;  // Links that correct them.
    };
    struct HoverCard {
        HoverProblems problems;
        std::string code, docs, note;
        bool python = true;  // The code, so that it is coloured.
        std::function<void()> definition, references;
        std::vector<std::pair<std::string, std::function<void()>>> places;  // When a name has several.
        // Or a picture (preview.cpp) or a text, about more than one word.
        std::shared_ptr<GdkPixbuf> image = {};
        int image_scale = 1;
        bool on_white = false;
        std::pair<sptr_t, sptr_t> span{-1, -1};
    };
    static HoverCard problem_card(const HoverProblems &p) {
        HoverCard card;
        card.problems = p;
        return card;
    }
    struct Found {
        fs::path path;        // Empty for an untitled file.
        uint64_t serial = 0;  // Of its buffer, when open.
        pydef::Definition at;
    };
    void stop_name_search();
    struct NameSearch;
    std::shared_ptr<NameSearch> name_search;
    guint name_timer = 0;
    GtkWidget *hover_card = nullptr;
    GdkRectangle hover_name{}, hover_place{};  // The name the card is about, in the overlay.
    guint hover_watch = 0;
    int hover_misses = 0;
    sptr_t hover_target = -1;  // The name a card's link acts on, instead of the caret's.
    void show_hover_card(Group &g, sptr_t pos, const HoverCard &card, bool from_mouse);
    void hide_hover();
    bool pointer_on_hover();
    void hover_by_name(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse);
    void hover_nothing(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse);
    void show_hover_text(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse);
    int hover_asked = 0;  // Counts the cards asked for: an answer for an earlier one is dropped.
    void find_by_name(const std::string &name, Buffer *from, bool project, std::function<void(std::vector<Found>)> done);
    void open_found(const Found &f);
    std::string name_at(Editor &e, sptr_t pos);
    static bool names_itself(Editor &e, sptr_t pos);  // The name in `def name` or `class name`.
    std::string python_markup(const std::string &code);
    // What the servers offer for the text (python.cpp).
    // What a server proposes for the problems at a place: its title and its action.
    struct Fix {
        std::string title, kind;
        json::Value action;
        int server = 0;
    };
    void find_fixes(Buffer *b, sptr_t from, sptr_t to, bool quick_only, int timeout_ms, std::function<void(std::vector<Fix>)> done);
    void apply_fix(const Fix &fix, uint64_t serial, size_t revision);
    void goto_definition();
    void find_references();
    void show_diagnostic_list();
    void next_diagnostic(int direction);
    void diagnostic_at_caret();
    // Puts the import statements in order. late: the text changed meanwhile or
    // Ruff did not answer in time.
    void sort_imports(const BufferPtr &b, std::function<void(bool sorted, bool late)> done);
    void format_python(const BufferPtr &b, std::function<void(bool formatted, bool late)> done);
    bool apply_text_edits(Buffer *b, const json::Value &edits, bool utf8);
    // With an origin, the edit is refused if that buffer changed since `revision`.
    bool apply_workspace_edit(const json::Value &edit, bool utf8, const Buffer *origin = nullptr, size_t revision = 0);
    void quick_fix();
    void organize_imports();
    void choose_interpreter();
    void choose_checker();
    void show_python_log();
    void show_log(const std::string &text, const std::string &name);  // In a new tab.
    // Ruff may still be starting when a file is saved.
    struct RuffWait {
        std::weak_ptr<Buffer> buf;
        gint64 until = 0;
        std::function<void()> then;
    };
    std::vector<RuffWait> ruff_waits;
    guint ruff_timer = 0;
    void when_ruff_ready(const BufferPtr &b, std::function<void()> then);
    bool formats_on_save(const Buffer *b, const fs::path &target) const;
    std::string unformatted_reason(const Buffer *b) const;  // Why a save cannot format, if it cannot.
    void save_with_format(const BufferPtr &b, fs::path target, bool overwrite);
    // ty and Ruff, installed with uv or pipx for this user (python.cpp).
    std::unique_ptr<Process> tool_install;
    std::string tool_install_output;
    void install_python_tools();
    void run_tool_install(std::vector<std::vector<std::string>> steps, size_t step, std::string names);

    // LaTeX (latex.cpp).
    std::vector<std::unique_ptr<LatexRoot>> latex_roots;
    LatexRoot *last_latex_root = nullptr;
    std::map<std::string, std::string> latex_choices;  // "<file>|root", "<main>|engine", "<folder>|trusted".
    bool latex_state_loaded = false;
    GtkWidget *latex_label = nullptr;
    guint latex_idle = 0, inverse_timer = 0, latex_settle_timer = 0;
    std::map<fs::path, std::pair<std::string, std::vector<tex::BibEntry>>> bib_cache;  // By file, with a version stamp.
    bool completion_native = false;  // The completion list came from the LaTeX index.
    // Bottom panel, for the build output.
    GtkWidget *body_paned = nullptr;
    GtkWidget *panel_stack = nullptr, *panel_split = nullptr, *build_box = nullptr, *build_title = nullptr;
    std::unique_ptr<Editor> build_view;
    LatexRoot *build_shown = nullptr;
    std::vector<BuildLine> build_lines;
    size_t build_cursor = 0;
    bool step_build = false;  // "Next result" steps through build problems instead of Find Results.
    GFileMonitor *inverse_monitor = nullptr;
    struct InverseRead {
        fs::path file;
        int looks = 0;
    };
    std::vector<InverseRead> inverse_reads;  // Taken, and perhaps not written to the end.
    unsigned inverse_count = 0;
    void inverse_request(const std::string &text);
    void wait_for_inverse();
    gint64 last_typed_us = 0;
    gint64 last_key_us = 0;  // Any key press in the window.
    bool dead_key = false;   // The last one was an accent waiting for its letter.
    // Deferred work such as the first overview and menu filling waits for a pause.
    bool typing_recently() const { return g_get_monotonic_time() - last_key_us < 200000; }
    bool latex_fresh_shown = false;  // The status shows a build whose PDF matches the text.
    void load_latex_state();
    void save_latex_choice(const fs::path &file, const std::string &name, const std::string &value);
    std::string latex_choice(const fs::path &file, const std::string &name);
    std::optional<std::string> latex_read(const fs::path &path);  // Open buffer text, else the file.
    std::optional<tex::FileFacts> latex_head_facts(const fs::path &path);  // Root comment and \documentclass.
    LatexLookup latex_lookup(const fs::path &file);
    LatexRoot &latex_root_object(const fs::path &main);
    // Runs `then` with the main document of b; with ask, asks when several fit.
    void latex_with_root(Buffer *b, bool ask, std::function<void(LatexRoot &)> then);
    void latex_choose_root();
    void latex_choose_engine();
    void latex_trust();
    std::vector<fs::path> latex_participants(const LatexRoot &r, tex::FileFacts *merged, std::vector<std::string> *missing);
    void latex_build();
    struct BuildWish {
        std::weak_ptr<Buffer> from;
        std::string name;
        std::vector<Taken> texts;  // Those of when it was asked for, if taken.
        bool taken = false;
    };
    void latex_request_build(LatexRoot &r, const std::shared_ptr<BuildWish> &wanted);
    void latex_start(LatexRoot &r);
    void latex_cancel();
    void latex_finished(LatexRoot &r);
    void latex_show_results(LatexRoot &r, bool failed);
    void latex_mark(Buffer *b);
    bool latex_stale(const LatexRoot &r) const;
    void latex_status();
    int panel_height = 0;  // Of the panel and its divider, as last seen; 0 until then.
    bool panel_placed = false;
    int panel_drawn = 0;  // For the trace.
    bool panel_starting = false;  // Shown before the first frame, at a height that is asked for.
    int panel_room = 0, panel_seen = 0;  // The height it shares with the editors, and its own when last laid out.
    guint panel_again = 0;               // Puts both dividers back after the window changed its size.
    bool panel_put = false, split_put = false;  // Done, and what GTK made of it is not seen yet.
    double messages_at = 0.5;  // The part of the width that the terminal has beside the messages,
    int split_width = 0;       // and that width when both were last laid out.
    int split_seen = -1;       // Where the divider was then.
    void measure_panel();
    void settle_panel();
    void hold_panel();
    void place_panel();
    void ensure_panel();
    bool panel_showing(GtkWidget *child) const;
    void show_panel(GtkWidget *child, bool visible);
    void style_output(Editor &e);
    void ensure_build_panel();
    // What was said at the bottom, and what the tools did (messages.cpp).
    struct Note {
        gint64 when = 0;  // Seconds since 1970, the last time.
        std::string from, text;
        bool wrong = false;
        int times = 1;
    };
    std::deque<Note> notes;
    GtkWidget *notes_box = nullptr;
    std::unique_ptr<Editor> notes_view;
    guint notes_timer = 0;
    void note(const std::string &from, const std::string &text, bool wrong = false);
    void ensure_messages_panel();
    void style_messages();
    void fill_messages();
    void show_messages(bool visible);
    // Terminals, in the same place (terminal.cpp).
    struct Terminal;
    struct TerminalDelete {
        void operator()(Terminal *t) const;
    };
    std::vector<std::unique_ptr<Terminal, TerminalDelete>> terminals;
    size_t terminal_at = 0;  // The one in front.
    GtkWidget *terminal_box = nullptr, *terminal_tabs = nullptr, *terminal_pages = nullptr;
    // Its tabs are in the bar on top or in a column at the left.
    GtkWidget *terminal_bar = nullptr, *terminal_side = nullptr, *terminal_scroller = nullptr, *terminal_more = nullptr, *terminal_hide = nullptr;
    void place_terminal_tabs();
    void terminal_bar_menu(GdkEventButton *event);
    Terminal *terminal_shown() const;
    Terminal *terminal_focused() const;
    fs::path terminal_folder();  // For one that is not asked for a folder.
    void ensure_terminal_panel();
    void style_terminal(Terminal &t);
    void style_terminals();
    Terminal &add_terminal(const fs::path &folder, const std::string &given = {});  // Its shell starts when it is first in front.
    void start_shell(Terminal &t);
    void new_terminal(const fs::path &folder);
    void select_terminal(Terminal *t);
    void terminal_tab_drag(Terminal &t, GtkWidget *name);
    void drag_terminal(Terminal &t, double x, double y);  // The pointer is there among the tabs.
    void close_terminal(Terminal *t, bool ask_first);
    void close_terminals();
    void last_terminal_closed(bool had_focus);
    void name_terminal(Terminal *t);
    std::string terminal_programs(int &count) const;  // What runs in them, for a question.
    // Those of the last session, until the panel is first shown.
    struct KeptTerminal {
        fs::path folder;
        std::string given;
    };
    std::vector<KeptTerminal> kept_terminals;
    size_t kept_front = 0;
    bool kept_shown = false, kept_messages = false;
    guint kept_timer = 0;
    std::vector<KeptTerminal> terminals_to_keep(size_t &front, bool &shown);
    void bring_terminals();
    void bring_terminals_soon();
    void show_terminal();
    void open_terminal(const fs::path &folder);
    bool leave_terminals();  // Asks when programs still run in them.
    bool terminal_key(Terminal &t, GdkEventKey *event);
    bool terminal_edit(const char *what);  // copy, paste or select_all. False when none has the focus.
    void terminal_menu(Terminal *t, GdkEventButton *event, bool bar);
    // The commands typed in them, which are suggested again (suggest.cpp).
    CommandMemory remembered;
    bool commands_loaded = false;
    void load_commands();
    void forget_commands();
    void show_build_panel(bool visible, bool focus);
    void toggle_build_panel();
    void build_set_text(const std::string &text);
    void build_append(const std::string &chunk);
    void build_fill(LatexRoot &r);
    void build_jump_line(sptr_t line);
    void latex_jump(LatexRoot &r, int index);
    void latex_step_problem(int direction);
    std::string latex_viewer_kind() const;
    void latex_forward_search(bool after_build);
    fs::path inverse_file() const;
    void latex_inverse_setup();
    void start_inverse_watch();
    void inverse_requests();
    LatexIndex latex_index(const LatexRoot &r);
    void latex_goto_definition();
    void latex_char_added(Group &g, int ch);
    void latex_complete(bool asked);
    void latex_completion_selected(Group &g);
    void insert_snippet(Editor &e, Buffer *b, sptr_t start, sptr_t end, const std::string &snippet);
    bool next_field(int direction);
    void shift_positions(Buffer *b, const SCNotification *n);
    void latex_loaded(Buffer *b);
    void latex_saved(Buffer *b);

    // Formulas and figures as they will look (preview.cpp).
    struct Preview {
        std::shared_ptr<GdkPixbuf> image;
        std::string problem, note;
        int scale = 1;  // Pixels of the image to one of the window's.
    };
    struct PreviewAsk {  // The last one. An older answer is kept but not shown.
        std::string key;
        uint64_t serial = 0;
        size_t revision = 0;
        int group = 0;
        sptr_t pos = 0;
        std::pair<sptr_t, sptr_t> span;
        bool on_white = false, from_mouse = false;
        std::function<Preview()> make;  // Any thread.
    };
    std::map<std::string, Preview> previews;  // By what they were made from.
    std::deque<std::string> previews_made;
    std::optional<PreviewAsk> preview_ask;
    std::string preview_shown;  // The key of the one in the card.
    bool preview_busy = false;  // One is made at a time.
    bool show_preview(Group &g, sptr_t pos, bool from_mouse);  // False when there is none there.
    void ask_preview(PreviewAsk ask);
    std::string latex_engine(const fs::path &main);  // That a build of it uses.
    void answer_preview();
    // Entries from a DOI, arXiv or ADS (citation.cpp).
    bool citing = false;
    void add_citation();
    void find_citation(uint64_t serial, const fs::path &bib);
    void put_citation(uint64_t serial, const std::string &key);
    std::string add_entry(const fs::path &bib, const std::string &entry);  // What went wrong, or nothing.
    std::optional<std::pair<sptr_t, sptr_t>> cite_argument(Editor &e, sptr_t pos);  // Between the braces.

    // Spelling (spelling.cpp).
    std::shared_ptr<Spelling> spelling;  // Made at the first check.
    std::vector<fs::path> spell_folders;
    uint64_t spell_generation = 1;  // Changes with the dictionaries and the accepted words.
    bool spelling_off = false;      // Until STC restarts.
    std::string spell_problem;
    SpellTarget spell_target;
    guint spell_timer = 0;
    GtkWidget *spell_label = nullptr;
    GtkWidget *wrap_label = nullptr;
    void start_spelling();
    std::optional<prose::Kind> prose_kind(const Buffer *b) const;  // Nothing when it is not checked.
    std::vector<std::string> spell_names(const Buffer *b) const;
    void schedule_spell(guint delay_ms);
    void spell_shown();
    void spell_check(Buffer *b);
    void mark_misspelled(Buffer *b, const std::vector<prose::Span> &words);
    void show_misspelled();
    void next_misspelled(int direction);
    std::optional<std::pair<sptr_t, sptr_t>> misspelled_at(const Editor &e, sptr_t at) const;
    std::vector<std::string> accepted_words() const;
    void accept_word(const std::string &word, bool add);  // Adds or ignores it, in the settings.
    void find_suggestions(View &v, std::pair<sptr_t, sptr_t> at, std::function<void(const std::vector<std::string> &)> show);
    void replace_misspelled(View &v, const std::string &choice);
    void spell_suggest();
    void spell_selected(Group &g, const SCNotification *n);
    void toggle_spelling();
    void choose_dictionaries();
    void use_dictionaries(const std::vector<std::string> &names);
    void add_dictionary();

    // Who changed a line (blame.cpp).
    void blame_line();
    // The git branch (branch.cpp).
    GtkWidget *branch_box = nullptr, *branch_name = nullptr, *branch_count = nullptr;
    git::Status branch_status;  // As shown, without its files.
    // Where a folder is and the repository that has it, by the folder's name
    // here, and what git says of each repository, by its top folder.
    struct RepoPlace {
        fs::path folder, top;  // Through symbolic links. No top outside a repository.
    };
    std::map<std::string, RepoPlace> repo_places;
    std::map<std::string, git::Status> repos;
    // Of a folder that is not among them yet: its repository and branch, read
    // without git. No top outside a repository.
    std::string branch_near;
    git::Status branch_read;
    GFileMonitor *git_monitor = nullptr;  // Of the .git of the branch shown.
    fs::path git_watched;
    guint git_timer = 0;
    bool branch_stale = true, branch_busy = false;
    guint branch_timer = 0;
    gint64 branch_after = 0, branch_due = 0;
    void build_branch(GtkWidget *bar);
    void read_branch();
    void watch_git(const fs::path &top);
    fs::path branch_folder();
    std::vector<std::string> git_folders();  // Of the file shown, first, and those listed in the side bar.
    void schedule_branch(bool stale, guint delay_ms = 200);  // A file just opened is on the screen by then.
    void update_branch();
    void show_branch(long took_us);
    void open_git_program();
    bool run_program(const char *setting, const std::string &command, const std::vector<std::pair<std::string, std::string>> &values, const fs::path &folder);

    // JSON and YAML (lint.cpp).
    bool lints(const Buffer *b) const;
    void lint_soon(const Buffer *b, guint delay_ms = 400);
    void lint_now(Buffer *b);
    void lint_mark(Buffer *b, const std::vector<lint::Problem> &problems);
    guint lint_timer = 0;
    std::vector<uint64_t> lint_queue;  // By serial.

    // Tables (csv.cpp).
    void csv_setup(Editor &e, Buffer *b);
    void csv_recognize(Buffer *b);
    std::string csv_field(Editor &e, Buffer *b, sptr_t pos, bool warn);
    Buffer *csv_shown(bool change);
    void csv_choose();
    void csv_use(uint64_t serial, const std::string &separator);
    std::string csv_selected();
    void csv_use_selected();
    void csv_mark(Buffer *b, const csv::Report &r);
    void csv_check_again(Buffer *b);
    void csv_rewrite(bool align);
    void csv_check();
    void csv_query();
    void csv_settings();
    std::string csv_last_query;
    bool csv_querying = false;

    // Minimap (minimap.cpp).
    bool minimap_waiting = false;
    void minimap_after_paint();
    void build_minimap(Group &g);
    void minimap_follow(Group &g);  // Shows g's buffer once the editor has painted.
    void minimap_attach(Group &g);
    void minimap_sync(Group &g, bool redraw = false);
    void minimap_changed(Group &g, const SCNotification &n);
    void minimap_selection(Group &g);
    void minimap_rows(Group &g, sptr_t first, sptr_t last);  // Scrolls the minimap and moves its shade.
    void minimap_scroll_to(Group &g, double y);
    bool minimap_on(const Group &g) const;  // As its tab says, if there is room.
    void place_minimap(Group &g);
    void show_minimaps();

    // The menu behind the gear button (menu.cpp).
    GtkWidget *main_menu = nullptr, *gear = nullptr, *sidebar_button = nullptr, *terminal_button = nullptr;
    GtkWidget *bottom_bar = nullptr, *gear_box = nullptr;  // The side bar's button is at its side.
    void build_menu();
    std::vector<std::pair<GtkWidget *, std::function<void()>>> menu_fills;  // Menus still to fill.
    guint menu_fill_idle = 0;
    gint64 menu_fill_after = 0;
    void fill_menus(size_t most);
    void schedule_menu_fill();
    void popup_gear();
    void show_about();
    void tab_menu(Group &g, int index, GdkEventButton *event);
    void pane_menu(Group &g, GdkEventButton *event);  // For the empty part of its tab bar.
    struct MenuWord {
        bool found = false;  // Whether the suggestions came in time.
        std::vector<std::string> suggestions;
    };
    guint menu_wait = 0;
    uint64_t menu_serial = 0;
    void editor_menu(View &v, GdkEventButton *event);  // Right click in the text.
    void show_editor_menu(View &v, const GdkEvent *event, const std::string &address, const std::optional<MenuWord> &word);
    void open_address(const std::string &address);
    void syntax_menu();
    void indent_menu();
    void encoding_menu();
    void bar_menu(GtkWidget *menu, GtkWidget *item);
    void unlight_once_closed(GtkWidget *menu, GtkWidget *item);
    void update_menu_checks();
    std::vector<std::pair<GtkWidget *, std::function<bool()>>> menu_checks;  // Check items and their state.
    std::vector<std::pair<GtkWidget *, std::string>> menu_keys;  // Key labels and their commands.
    void refresh_menu_keys();
    bool menu_updating = false;

    // Python runs and prompts in tabs (repl.cpp).
    std::weak_ptr<Buffer> last_repl;
    void python_run(bool interactive);
    void python_start(const std::weak_ptr<Buffer> &of, const std::string &name, int from);
    int repl_group(int from);
    void open_repl(bool interactive, const fs::path &file, int from);
    BufferPtr make_repl(const fs::path &file, const fs::path &cwd);  // Without a file, a prompt.
    void launch_repl(const BufferPtr &b, const fs::path &file, const fs::path &folder);
    void start_repl(const BufferPtr &b, const fs::path &file, const fs::path &folder, std::vector<std::string> base);
    // Code of a file in a REPL (cells.cpp).
    void run_cell(bool advance);
    BufferPtr cell_repl(const fs::path &file, int from);
    void feed_cells(Buffer *b);
    void repl_write(Buffer *b, const std::string &text);
    void repl_output(Buffer *b, const ReplText::Edit &edit);
    void repl_ended(Buffer *b);
    void repl_scroll(View &v);
    void repl_looked(View &v);  // Notes whether one scrolled away from the end.
    void repl_follow(View &v);  // Back to the end when wrapping or a new size took it away.
    // Their text from one session to the next (replkeep.cpp).
    fs::path repl_text_file(const std::string &id) const { return state_dir / "python" / (id + ".txt"); }
    bool keeps_repls() const { return !project_file.empty() || (session_enabled && settings.remember_session); }
    guint repl_timer = 0;
    void repl_changed(Buffer *b);
    void keep_repls(bool all);
    void repl_new_ids();
    BufferPtr bring_repl(const std::string &id, bool prompt, bool running, const fs::path &cwd, const fs::path &file);
    void fill_repl(const BufferPtr &b);
    void repl_guard(Buffer *b);  // Locks the text while the caret is in the output.
    std::string repl_input(Buffer *b);
    void repl_set_input(const std::string &text);
    void repl_enter();
    bool repl_key(guint key, unsigned mods);  // True when it was handled.
    bool repl_escape();
    BufferPtr command_repl();
    void repl_clear();
    void python_interrupt();
    void python_kill();
    bool repl_open_location(Buffer *b, const std::string &text, bool own_code);
    void repl_traceback();
    void repl_menu(View &v, GdkEventButton *event);  // Right click in the text (menu.cpp).
};

int run_picker(GtkWidget *picker);  // A file chooser: its answer.
GtkWidget *plus_icon();  // The + of the tab bars and the side bar, drawn.

Window *instance(GApplication *app, bool with_files);
void mark_used(GApplication *app, const std::string &state);  // What note_used says (main.cpp).
GApplication *second_name(const std::string &id);  // For a window that already has one (main.cpp).
void serve(GApplication *app);  // Answers what other launches ask of the application (main.cpp).
std::string escape_markup(std::string_view text);
inline std::string first_line(const std::string &s) { return s.substr(0, s.find('\n')); }
GtkWidget *card_label(const std::string &markup, const char *name, int columns = 84);  // Wraps.
void fonts_ready();  // Waits until the bundled fonts are registered (main.cpp).

// Converts a captureless lambda to a GLib callback.
template <typename F> GCallback callback(F f) {
    return reinterpret_cast<GCallback>(+f);
}

std::string grouped(size_t n);  // 12,345
std::string plural(size_t n, const char *word);  // 1 file, 2 files

// The text of a label that ends in … when the window is narrow, down to a
// number of characters.
void set_shrinking(GtkWidget *label, const std::string &text, int least);

}  // namespace stc
