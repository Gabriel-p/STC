#pragma once

// Tables of delimited text: CSV, TSV and the like. No GTK and no editor here.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace stc::csv {

struct Dialect {
    std::string separator;  // Any text. A single space stands for a run of spaces or tabs.
    bool quoted = false;    // "a, b" is one field.
    bool multiline = false;  // Quoted fields may hold line ends.
    std::string comment;    // Lines that start with it are not part of the table. Empty: none are.

    bool operator==(const Dialect &) const = default;
    bool blanks() const { return separator == " "; }
    bool is_comment(std::string_view line) const { return !comment.empty() && line.starts_with(comment); }
};

// The dialect for a separator: only commas and semicolons come with quotes.
Dialect dialect_for(std::string separator);
std::string separator_name(const std::string &separator);  // "comma", "tab", ….

// What a line leaves for the next one: the field a quote is still open in.
struct State {
    uint32_t column = 0;
    bool open = false;
};

struct Field {
    size_t begin = 0, end = 0;  // In the line, with quotes and spaces, without the separator.
    uint32_t column = 0;
};

// Splits a line given without its end. False when its quotes do not match.
bool split(std::string_view line, const Dialect &d, State &state, std::vector<Field> &out);

enum class Kind { csv, tsv, other };
// The dialect of a text by its beginning. `cut`: more text follows. A .csv or
// .tsv file always has one; for other files the text must look like a table.
std::optional<Dialect> detect(std::string_view head, bool cut, Kind kind);

// Every record of a text, as it is written, by its fields. Comments are
// records of one field with `comment` set.
struct Record {
    std::vector<std::string_view> fields;
    size_t line = 0;  // Counted from 0.
    size_t end = 0;   // Where its line end starts in the text.
    bool comment = false, blank = false, broken = false;  // broken: its quotes do not match.
};
std::vector<Record> records(std::string_view text, const Dialect &d);

std::string_view trimmed(std::string_view field);
std::string unquoted(std::string_view field, const Dialect &d);        // Its value.
std::string quoted(const std::string &value, const Dialect &d);        // Its text, with quotes where it needs them.
size_t width(std::string_view field);                                  // In columns.

// The text with its columns lined up with spaces, or with the spaces around
// fields taken out. On broken quotes, `bad` is the line, from 0, and nothing is returned.
std::optional<std::string> aligned(std::string_view text, const Dialect &d, size_t &bad);
std::optional<std::string> shrunk(std::string_view text, const Dialect &d, size_t &bad);

struct Problem {
    size_t line = 0;
    std::string text;
};
struct Report {
    size_t rows = 0, columns = 0;  // Records without comments and blank lines; fields of the first.
    std::vector<Problem> problems;
};
Report check(std::string_view text, const Dialect &d);

// The names of the columns, empty when the first record holds numbers. A
// comment just above it with as many fields names them too.
std::vector<std::string> column_names(std::string_view head, const Dialect &d);

}  // namespace stc::csv
