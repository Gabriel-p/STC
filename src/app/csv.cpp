// Tables: finding a file's separator, the name of the field under the caret
// or the pointer, lining columns up, checking them, and SQL queries. What a
// table is made of is in tools/csv.cpp; its colours are in editor/highlight.cpp.
#include "app/window.hpp"
#include "editor/highlight.hpp"
#include "tools/spawn.hpp"

#include <glib/gstdio.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace stc {
namespace {
constexpr sptr_t kHead = 64 << 10;        // Read to find the separator.
constexpr sptr_t kLongLine = 256 << 10;   // Longer ones name no field.
constexpr sptr_t kMostBytes = 64 << 20;   // For commands that read all of it.
constexpr int kQueryMs = 60000;

// Fields and records arrive and leave separated by the characters ASCII has
// for that, so only STC reads and writes the file's own format.
constexpr const char *kQuery = R"PY(import math, re, sqlite3, statistics, sys

def main(path, named, query):
    with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
        rows = [r.split("\x1f") for r in f.read().split("\x1e")]
    first = rows.pop(0) if named == "1" else None
    count = max(map(len, rows + ([first] if first else [])), default=0)
    names, taken = [], set()
    for i in range(count):
        base = name = (first[i] if first and i < len(first) else "") or f"a{i + 1}"
        n = 1
        while name.lower() in taken:
            n += 1
            name = f"{base}_{n}"
        taken.add(name.lower())
        names.append(name)
    quote = lambda name: '"' + name.replace('"', '""') + '"'

    # The text of each number, to write it as the file does: 1.50, not 1.5.
    written = {}
    def value(text):
        if text == "":
            return None
        if text[0] not in "0123456789+-.":
            return text
        try:
            number = int(text)
            if str(number) == text and abs(number) < 1 << 63:
                return number
            if text.lstrip("+-")[:1] == "0" and number:
                return text  # 007 is a name.
        except ValueError:
            pass
        try:
            number = float(text)
        except ValueError:
            return text
        if not math.isfinite(number) or "_" in text:
            return text
        if written.setdefault(number, text) != text:
            written[number] = None
        return number
    def show(v):
        if v is None:
            return ""
        if isinstance(v, float):
            return written.get(v) or repr(v)
        return str(v)

    db = sqlite3.connect(":memory:")
    if hasattr(db, "setlimit"):
        db.setlimit(sqlite3.SQLITE_LIMIT_ATTACHED, 0)
    db.text_factory = lambda b: b.decode("utf-8", "surrogateescape")
    db.execute(f"CREATE TABLE t ({', '.join(map(quote, names))})")
    pad = [None] * count
    db.executemany(f"INSERT INTO t VALUES ({', '.join('?' * count)})",
                   (([value(x) for x in r] + pad)[:count] for r in rows))

    class Gather:
        def __init__(self): self.all = []
        def step(self, v):
            if isinstance(v, (int, float)): self.all.append(v)
    class Median(Gather):
        def finalize(self): return statistics.median(self.all) if self.all else None
    class Stdev(Gather):
        def finalize(self): return statistics.stdev(self.all) if len(self.all) > 1 else None
    db.create_aggregate("median", 1, Median)
    db.create_aggregate("stdev", 1, Stdev)
    def of(f):
        def call(*a):
            try: return f(*a)
            except (TypeError, ValueError, ZeroDivisionError, OverflowError): return None
        return call
    for name, n, f in (("sqrt", 1, math.sqrt), ("log10", 1, math.log10), ("ln", 1, math.log), ("exp", 1, math.exp),
                       ("pow", 2, math.pow), ("sin", 1, math.sin), ("cos", 1, math.cos), ("tan", 1, math.tan),
                       ("radians", 1, math.radians), ("degrees", 1, math.degrees)):
        db.create_function(name, n, of(f))
    db.create_function("regexp", 2, lambda p, v: v is not None and re.search(p, str(v)) is not None)

    # a1, a2 … name the columns by place and NR the row. FROM t may be left out.
    query = query.strip().rstrip(";").strip()
    if not re.match(r"(?i)(select|with|values)\b", query):
        query = "SELECT " + (query if not re.match(r"(?i)(where|group|order|limit)\b", query) else "* " + query)
    lower = {n.lower() for n in names}
    out, depth, at, source = [], 0, None, False
    for m in re.finditer(r"""'(?:[^']|'')*'|"(?:[^"]|"")*"|`[^`]*`|\[[^\]]*\]|\w+|\s+|.""", query, re.S):
        word = m.group()
        if word == "(": depth += 1
        elif word == ")": depth -= 1
        elif depth == 0 and word.lower() == "from": source = True
        elif depth == 0 and at is None and word.lower() in ("where", "group", "having", "order", "limit", "window", "union", "except", "intersect"):
            at = len(out)
        place = re.fullmatch(r"[aA]([1-9]\d*)", word)
        if place and word.lower() not in lower:
            if int(place[1]) > count:
                raise ValueError(f"there is no column {word}: the table has {count}")
            word = quote(names[int(place[1]) - 1])
        elif word.lower() == "nr" and "nr" not in lower:
            word = "rowid"
        out.append(word)
    if not source and re.match(r"(?i)select\b", query):
        out.insert(len(out) if at is None else at, " FROM t ")
    done = db.execute("".join(out))
    if done.description is None:
        raise ValueError("this is not a query")
    back = dict(zip(names, first or []))
    if "rowid" not in lower:
        back["rowid"] = "NR"
    head = [back.get(d[0]) or d[0].replace('"', "") for d in done.description]
    lines = ["\x1f".join(head)] if first or not all(n in names for n in head) else []
    lines += ["\x1f".join(map(show, r)) for r in done]
    return "\x1e".join(["ok", str(int(bool(lines) and (bool(first) or not all(n in names for n in head))))] + lines)

try:
    out = main(*sys.argv[1:4])
except Exception as e:
    out = "error\x1e" + str(e)
sys.stdout.buffer.write(out.encode("utf-8", "surrogateescape"))
)PY";

std::vector<std::string_view> cut(std::string_view text, char at) {
    std::vector<std::string_view> out;
    for (;;) {
        const size_t end = text.find(at);
        out.push_back(text.substr(0, end));
        if (end == std::string_view::npos) return out;
        text.remove_prefix(end + 1);
    }
}

bool may_hold_a_table(const fs::path &path) {
    std::string ext = path.extension().string();
    for (char &c : ext) c = g_ascii_tolower(c);
    return ext.empty() || ext == ".txt" || ext == ".dat" || ext == ".data" || ext == ".cat" || ext == ".out" || ext == ".lst";
}

std::string line_text(Editor &e, sptr_t line) {
    const sptr_t from = e.send(SCI_POSITIONFROMLINE, line), end = e.send(SCI_GETLINEENDPOSITION, line);
    if (end <= from || end - from > kLongLine) return {};
    return {reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, static_cast<uptr_t>(from), end - from)), static_cast<size_t>(end - from)};
}

std::string counted(size_t n, const char *what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
}  // namespace

// Tells the document's lexer how its table is written, looking for the
// separator the first time.
void Window::csv_setup(Editor &e, Buffer *b) {
    if (b->table.separator.empty()) {
        const std::string ext = b->path.extension().string();
        const auto kind = ext == ".tsv" || ext == ".tab" ? csv::Kind::tsv : csv::Kind::csv;
        b->table = *csv::detect(e.text_head(kHead), e.send(SCI_GETLENGTH) > kHead, kind);
        if (trace) std::fprintf(stderr, "csv separator %s\n", csv::separator_name(b->table.separator).c_str());
    }
    b->table.comment = settings.csv.comment_prefix;
    b->table.multiline = settings.csv.allow_newlines && b->table.quoted;
    b->table_named = SIZE_MAX;
    e.set_dialect(b->table);
}

// Before a file that says nothing of its kind is first shown.
void Window::csv_recognize(Buffer *b) {
    if (!settings.csv.autodetect || b->lang != Language::Plain || b->reduced || b->preview || b->repl || b->results ||
        b->setup_done || force_plain || b->path.empty() || !may_hold_a_table(b->path))
        return;
    with_doc(b, [&](Editor &e) {
        if (auto d = csv::detect(e.text_head(kHead), e.send(SCI_GETLENGTH) > kHead, csv::Kind::other)) {
            b->table = *d;
            b->lang = Language::Csv;
        }
    });
    if (trace && b->lang == Language::Csv)
        std::fprintf(stderr, "csv recognized %s\n", csv::separator_name(b->table.separator).c_str());
}

// The field at a position: its place and name, and what is wrong with the line.
std::string Window::csv_field(Editor &e, Buffer *b, sptr_t pos, bool warn) {
    const sptr_t line = e.line_of(pos), start = e.send(SCI_POSITIONFROMLINE, line);
    const std::string text = line_text(e, line);
    if (text.empty()) return {};
    csv::State state;
    if (b->table.multiline) {
        const auto packed = static_cast<uint32_t>(e.send(SCI_PRIVATELEXERCALL, kCsvState, line));
        state = {packed >> 1, (packed & 1) != 0};
    }
    if (!state.open && b->table.is_comment(text)) return {};
    if (b->table_named != b->revision) {
        // The first line of the table, with the comment above it.
        b->table_named = b->revision;
        std::string head, above;
        const sptr_t last = std::min<sptr_t>(e.send(SCI_GETLINECOUNT), 1000);
        for (sptr_t i = 0; i < last; ++i) {
            head = line_text(e, i);
            if (csv::trimmed(head).empty()) continue;
            if (!b->table.is_comment(head)) break;
            above = std::exchange(head, {}) + "\n";
        }
        b->table_columns = 0;
        if (!head.empty()) {
            csv::State s;
            std::vector<csv::Field> fields;
            csv::split(head, b->table, s, fields);
            b->table_columns = s.open ? 0 : fields.size();
        }
        b->table_names = csv::column_names(above + head, b->table);
    }
    std::vector<csv::Field> fields;
    const bool sound = csv::split(text, b->table, state, fields);
    const auto at = static_cast<size_t>(pos - start);
    const csv::Field *in = nullptr;
    for (const auto &f : fields)
        if (at >= f.begin) in = &f;
    if (!in) return {};
    std::string out = "Field " + std::to_string(in->column + 1);
    if (in->column < b->table_names.size() && !b->table_names[in->column].empty()) {
        const std::string &name = b->table_names[in->column];
        const size_t most = 40;
        const size_t end = name.size() <= most ? name.size()
                                               : static_cast<size_t>(g_utf8_find_prev_char(name.c_str(), name.c_str() + most) - name.c_str());
        out += ": " + name.substr(0, end) + (end < name.size() ? "…" : "");
    }
    if (warn && !sound) out += "\nThe double quotes of this line do not match.";
    else if (warn && !b->table.multiline && b->table_columns && fields.size() != b->table_columns)
        out += "\nThis line has " + counted(fields.size(), "field") + ", the first has " + std::to_string(b->table_columns) + ".";
    return out;
}

// The shown buffer when it is a table that commands can read.
Buffer *Window::csv_shown(bool change) {
    Buffer *b = current().shown;
    if (!b) return nullptr;
    if (b->lang != Language::Csv || b->table.separator.empty()) {
        message("This file is not shown as a table. \"CSV: Choose Separator…\" makes it one.");
        return nullptr;
    }
    if (change && b->preview) {
        message("This is a read-only preview.");
        return nullptr;
    }
    if (b->reduced || current().view->edit.send(SCI_GETLENGTH) > kMostBytes) {
        message("This table is too large for that.");
        return nullptr;
    }
    return b;
}

// An empty separator is found from the text.
void Window::csv_use(uint64_t serial, const std::string &separator) {
    Buffer *b = current().shown;
    if (!b || b->serial != serial) return;
    b->table = separator.empty() ? csv::Dialect{} : csv::dialect_for(separator);
    b->table_chosen = !separator.empty();
    set_language(b, Language::Csv);
    if (b->lang != Language::Csv) return;
    message("Separator: " + csv::separator_name(b->table.separator) + ".");
    schedule_session();
}

// The selected text, when fields can be separated by it.
std::string Window::csv_selected() {
    std::string selected = current().view->edit.selected();
    const bool tab = selected.find_first_not_of('\t') == std::string::npos, space = selected.find_first_not_of(' ') == std::string::npos;
    if (selected.empty() || selected.size() > 16 || selected.find_first_of("\r\n\"") != std::string::npos) return {};
    return tab ? "\t" : space ? " " : selected;
}

void Window::csv_use_selected() {
    Buffer *b = current().shown;
    if (!b || b->repl || b->results) return message("Open a file first.");
    const std::string selected = csv_selected();
    if (selected.empty()) return message("Select the character or text between two fields first.");
    csv_use(b->serial, selected);
}

void Window::csv_choose() {
    Buffer *b = current().shown;
    if (!b || b->repl || b->results) return message("Open a file first.");
    auto use = [this, of = b->serial](const std::string &separator) { csv_use(of, separator); };
    palette_items.clear();
    if (const std::string selected = csv_selected(); !csv::trimmed(selected).empty())
        palette_items.push_back({"Selected text: " + selected, "", [use, selected] { use(selected); }});
    const std::string in_use = b->lang == Language::Csv ? b->table.separator : "";
    const std::tuple<const char *, const char *, const char *> choices[] = {
        {"Comma", ",", "\"a, b\" is one field"}, {"Semicolon", ";", "\"a; b\" is one field"}, {"Tab", "\t", "quotes are text"},
        {"Bar |", "|", "quotes are text"}, {"Spaces", " ", "any number of spaces or tabs"}, {"Colon", ":", "quotes are text"}};
    for (const auto &[title, separator, hint] : choices)
        palette_items.push_back({title, std::string(hint) + (in_use == separator ? " · in use" : ""),
                                 [use, separator = std::string(separator)] { use(separator); }});
    palette_items.push_back({"Detect", "from the text", [use] { use(""); }});
    gtk_entry_set_placeholder_text(GTK_ENTRY((palette ? void() : build_palette(), palette_entry)), "What separates the fields?");
    show_palette(PaletteMode::Items);
}

void Window::csv_rewrite(bool align) {
    Buffer *b = csv_shown(true);
    if (!b) return;
    Editor &e = current().view->edit;
    const std::string text = e.text();
    size_t bad = 0;
    const auto out = align ? csv::aligned(text, b->table, bad) : csv::shrunk(text, b->table, bad);
    if (!out) {
        e.send(SCI_GOTOLINE, bad);
        return message("Line " + std::to_string(bad + 1) + ": its double quotes do not match. Nothing was changed.");
    }
    if (*out == text) return message(align ? "The columns are lined up already." : "There are no spaces to take out.");
    // The caret stays in its field.
    const sptr_t pos = e.send(SCI_GETCURRENTPOS), line = e.line_of(pos), top = e.send(SCI_GETFIRSTVISIBLELINE);
    const auto within = static_cast<size_t>(pos - e.send(SCI_POSITIONFROMLINE, line));
    std::vector<csv::Field> fields;
    csv::State state;
    size_t field = 0;
    csv::split(line_text(e, line), b->table, state, fields);
    while (field + 1 < fields.size() && fields[field + 1].begin <= within) ++field;
    e.send(SCI_BEGINUNDOACTION);
    e.send(SCI_TARGETWHOLEDOCUMENT);
    e.send(SCI_REPLACETARGET, out->size(), *out);
    e.send(SCI_ENDUNDOACTION);
    state = {};
    csv::split(line_text(e, line), b->table, state, fields);
    e.send(SCI_GOTOPOS, e.send(SCI_POSITIONFROMLINE, line) + static_cast<sptr_t>(field < fields.size() ? fields[field].begin : 0));
    e.send(SCI_SETFIRSTVISIBLELINE, top);
    message(align ? "Columns lined up with spaces. Undo or \"CSV: Shrink Columns\" takes them out." : "Spaces around the fields taken out.");
}

void Window::csv_check() {
    Buffer *b = csv_shown(false);
    if (!b) return;
    const csv::Report r = csv::check(current().view->edit.text(), b->table);
    csv_mark(b, r);
    if (r.problems.empty())
        return message("CSV: " + counted(r.rows, "row") + " of " + counted(r.columns, "field") + ", no errors.");
    message("CSV: " + counted(r.problems.size(), "line") + " with errors in " + counted(r.rows, "row") + ".");
    show_diagnostic_list();
    gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "Lines with errors in this table");
}

// Underlines the lines with errors, where the list of problems and F8 find them.
void Window::csv_mark(Buffer *b, const csv::Report &r) {
    constexpr size_t most = 1000;
    std::vector<Diagnostic> found;
    with_doc(b, [&](Editor &e) {
        for (const auto &p : r.problems) {
            if (found.size() == most) break;
            Diagnostic d;
            d.start = e.send(SCI_POSITIONFROMLINE, p.line);
            d.end = e.send(SCI_GETLINEENDPOSITION, p.line);
            d.message = p.text;
            d.message[0] = g_ascii_toupper(d.message[0]);
            d.source = "CSV";
            found.push_back(std::move(d));
        }
    });
    if (found == b->diagnostics) return;
    b->diagnostics = std::move(found);
    draw_diagnostics(b);
    if (trace) std::fprintf(stderr, "csv marks %zu\n", b->diagnostics.size());
}

// After edits in a table with errors marked.
void Window::csv_check_again(Buffer *b) {
    constexpr sptr_t quick = 4 << 20;
    std::string text;
    bool large = false;
    with_doc(b, [&](Editor &e) {
        large = e.send(SCI_GETLENGTH) > quick;
        if (!large) text = e.text();
    });
    if (!large) csv_mark(b, csv::check(text, b->table));
}

void Window::csv_query() {
    Buffer *b = csv_shown(false);
    if (!b) return;
    if (csv_querying) return message("A query is running.");
    const fs::path python = find_on_path("python3");
    if (python.empty()) return message("Queries need python3, which is not on PATH.");
    std::string text;
    with_doc(b, [&](Editor &e) { text = e.text(); });
    const csv::Dialect d = b->table;
    std::string head = text.substr(0, static_cast<size_t>(kHead));
    const std::vector<std::string> names = csv::column_names(head, d);
    std::string prompt = "SQL on this table, for example: SELECT a1, a2 WHERE a2 > 10 ORDER BY a1\n";
    if (names.empty()) {
        prompt += "The columns are a1, a2, a3…, NR is the row and the table is t.";
    } else {
        prompt += "Columns: ";
        for (size_t i = 0; i < names.size(); ++i) {
            if (i == 12 || prompt.size() > 400) {
                prompt += "…";
                break;
            }
            prompt += (i ? ", " : "") + names[i];
        }
        prompt += "\nThey are also a1, a2, a3…, NR is the row and the table is t. Write names with other signs as \"B-V\".";
    }
    const auto query = ask_text("Query with SQL", prompt, csv_last_query);
    if (!query || csv::trimmed(*query).empty()) return;
    csv_last_query = *query;
    csv_querying = true;
    message("Running the query…");
    struct Run {
        std::string text, query, out, error;
        csv::Dialect d;
        bool named = false;
    };
    auto run = std::make_shared<Run>();
    run->text = std::move(text);
    run->query = *query;
    run->d = d;
    run->named = !names.empty();
    background([run, python] {
        // The table in the neutral form. Names from a comment go first.
        std::string data;
        std::vector<std::string> names;
        const std::vector<csv::Record> all = csv::records(run->text, run->d);
        const auto first = std::find_if(all.begin(), all.end(), [](const csv::Record &r) { return !r.comment && !r.blank; });
        const bool above = run->named && first != all.end() && csv::column_names(first->fields.empty() ? "" : std::string_view(run->text).substr(
                               static_cast<size_t>(first->fields[0].data() - run->text.data()),
                               first->end - static_cast<size_t>(first->fields[0].data() - run->text.data())), run->d).empty();
        auto add = [&](const std::vector<std::string> &fields) {
            if (!data.empty()) data += '\x1e';
            for (size_t i = 0; i < fields.size(); ++i) {
                if (i) data += '\x1f';
                for (char c : fields[i])
                    if (c != '\x1e' && c != '\x1f') data += c;
            }
        };
        if (above) add(csv::column_names(std::string_view(run->text).substr(0, first->end), run->d));
        std::vector<std::string> fields;
        for (const auto &r : all) {
            if (r.comment || r.blank) continue;
            fields.clear();
            for (const auto &f : r.fields) fields.push_back(csv::unquoted(f, run->d));
            add(fields);
        }
        run->text.clear();
        char *path = nullptr;
        GError *problem = nullptr;
        const int fd = g_file_open_tmp("stc-query-XXXXXX", &path, &problem);
        if (fd < 0) {
            run->error = problem->message;
            g_clear_error(&problem);
            return;
        }
        size_t at = 0;
        while (at < data.size()) {
            const ssize_t n = ::write(fd, data.data() + at, data.size() - at);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            at += static_cast<size_t>(n);
        }
        ::close(fd);
        if (at < data.size()) {
            run->error = std::strerror(errno);
        } else {
            SpawnOptions o;
            o.argv = {python.string(), "-I", "-c", kQuery, path, run->named ? "1" : "0", run->query};
            o.cwd = "/";
            run->out = run_captured(o, kQueryMs, run->error);
        }
        g_unlink(path);
        g_free(path);
    }, [this, run] {
        if (closed) return;
        csv_querying = false;
        const std::vector<std::string_view> rows = cut(run->out, '\x1e');
        if (run->error.empty() && rows.size() > 1 && rows[0] == "error") run->error = std::string(rows[1]);
        else if (run->error.empty() && (rows.size() < 2 || rows[0] != "ok")) run->error = "it gave no answer";
        if (!run->error.empty()) {
            if (trace) std::fprintf(stderr, "csv query failed\n");
            return message("The query failed: " + run->error + ".");
        }
        csv::Dialect d = run->d;
        if (!d.quoted && !d.blanks()) d = run->d;
        std::string out;
        for (size_t i = 2; i < rows.size(); ++i) {
            const auto fields = cut(rows[i], '\x1f');
            for (size_t k = 0; k < fields.size(); ++k) out += (k ? d.separator : "") + csv::quoted(std::string(fields[k]), d);
            out += '\n';
        }
        const size_t found = rows.size() - 2 - (rows[1] == "1" ? 1 : 0);
        new_file();
        Buffer *b = current().shown;
        b->table = d;
        b->table_chosen = true;
        set_language(b, Language::Csv);
        Editor &e = current().view->edit;
        e.send(SCI_ADDTEXT, out.size(), out);
        e.send(SCI_GOTOPOS, 0);
        if (trace) std::fprintf(stderr, "csv query rows=%zu\n", found);
        message("Query: " + counted(found, "row") + ".");
    });
}

// Comment and line end settings changed.
void Window::csv_settings() {
    for (auto &b : buffers) {
        if (b->lang != Language::Csv || !b->ready || b->reduced ||
            (b->table.comment == settings.csv.comment_prefix && b->table.multiline == (settings.csv.allow_newlines && b->table.quoted)))
            continue;
        with_doc(b.get(), [&](Editor &e) {
            setup(e, b.get());
            gtk_widget_queue_draw(e.widget);
        });
    }
}

}  // namespace stc
