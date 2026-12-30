#pragma once

#include "tools/prose.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// LaTeX project facts and build output, without GTK or Scintilla, so they can be
// unit tested. Text is UTF-8; lines count from 0.
namespace stc::tex {

namespace fs = std::filesystem;

enum class IncludeKind { Input, Include, Subfile, Import };

struct Include {
    IncludeKind kind = IncludeKind::Input;
    std::string name;  // As written, without quotes; \import joins its folder and file.
    size_t line = 0;
};

struct Label {
    std::string key;
    size_t line = 0;
    std::string context;  // The line, trimmed and clipped, for completion hints.
};

struct FileFacts {
    bool document = false;     // \documentclass outside comments.
    std::string magic_root;    // % !TEX root = …
    std::string magic_program; // % !TEX program = … (or TS-program)
    std::vector<Include> includes;
    std::vector<std::string> bibliographies;  // Database names as written; .bib is added when missing.
    bool biblatex = false;
    std::string bib_backend;   // For biblatex: biber unless backend= says otherwise.
    std::vector<Label> labels;
    std::vector<std::string> environments;  // \newenvironment and \newtheorem names.
};

FileFacts scan(std::string_view text);

// The packages and classes that it loads, as "name.sty" and "name.cls". Most are
// not files of the project.
std::vector<std::string> loaded_packages(std::string_view text);

// Removes a comment from a line: from the first unescaped %.
std::string_view strip_comment(std::string_view line);

struct BibEntry {
    std::string key, type, author, title, year;
    size_t line = 0;
};

std::vector<BibEntry> scan_bib(std::string_view text);

// Candidate paths for an include, in the order TeX would try them. \input and
// \include resolve against the root's folder, where TeX runs, then against the
// including file's folder; \subfile and \import against the including file's.
std::vector<fs::path> include_candidates(const Include &inc, const fs::path &including_dir, const fs::path &root_dir);

// Files reached from a root through includes, the root first. Each file is read
// once, so include cycles end. `read` returns nullopt for missing files.
struct Graph {
    std::vector<fs::path> files;
    std::vector<std::string> missing;  // Includes that resolved to no file.
    bool cycle = false;
};
Graph include_graph(const fs::path &root, const std::function<std::optional<std::string>(const fs::path &)> &read);

// A build problem from the TeX log, the BibTeX log or latexmk.
struct Problem {
    std::string file;  // As in the log: relative to the build folder or absolute. Empty if unknown.
    int line = 0;      // 1-based; 0 if unknown.
    int severity = 1;  // 1 error, 2 warning, 3 badbox or other information.
    std::string message;
    std::string context;  // Following lines that explain an error, such as "l.12 \foo".
};

// Parses a TeX log written with -file-line-error and a large max_print_line.
std::vector<Problem> parse_log(std::string_view log);
// Parses a BibTeX .blg.
std::vector<Problem> parse_blg(std::string_view blg);

// Prose words in one line of LaTeX, for spellchecking: byte offsets and lengths.
// Commands, the arguments of commands such as \cite, \ref and \begin, comments,
// numbers with units, acronyms and camel-case names are skipped. `skip` marks
// bytes to leave out, such as those of not_prose;
// when it is empty, $…$ on the line counts as math.
using Span = prose::Span;
std::vector<Span> prose_words(std::string_view line, const std::vector<bool> &skip = {});

// The bytes of a whole document that are not prose: math, code, comments and
// the arguments of the commands above, across lines.
std::vector<bool> not_prose(std::string_view text);
// de_DE for "% !TEX spellcheck = de_DE" in the first lines, or nothing.
std::string spell_language(std::string_view text);

}  // namespace stc::tex
