#pragma once

#include "tools/spawn.hpp"
#include "tools/tex.hpp"

#include <Scintilla.h>
#include <glib.h>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace stc {

namespace fs = std::filesystem;

// A problem from the last build, with the file made absolute.
struct BuildProblem {
    fs::path file;     // Empty when the log names no file.
    int line = 0;      // 1-based; 0 if unknown.
    int column = 0;    // 1-based start of the offending text, from TeX's "l.N" context; 0 if unknown.
    int severity = 1;  // 1 error, 2 warning, 3 information.
    std::string message, context, source;  // source: LaTeX, BibTeX, Biber or STC.
};

// Build state for one main document. Builds of one root run one at a time;
// requests made during a build are merged into a single next build.
struct LatexRoot {
    fs::path main;  // The .tex file passed to latexmk.
    fs::path dir() const { return main.parent_path(); }
    fs::path output(const char *extension) const {
        return main.parent_path() / (main.stem().string() + extension);
    }

    std::unique_ptr<Process> process;
    bool again = false;      // Asked for during a build.
    bool cancelled = false;  // The running build was cancelled.
    int saving = 0;          // Saves to finish before the build starts.
    gint64 started_us = 0, finished_us = 0;
    std::string engine;      // pdflatex, xelatex or lualatex, for the build that ran last.
    std::string output_text;  // latexmk output of the running or last build.
    enum class State { None, Running, Ok, Failed, Cancelled, Missing } state = State::None;
    int exit_status = 0;
    std::vector<BuildProblem> problems;
    // Files and their buffer revisions when the last build started, to tell
    // whether its PDF still matches the text.
    std::vector<fs::path> files;
    std::map<fs::path, size_t> revisions;
    bool pdf_from_failure = false;  // The PDF on disk was written by a failed build.
    gint64 started_wall_us = 0;     // For comparing with file times.
    uint64_t view_from = 0;         // Buffer whose Ctrl+B asked for the build, for showing the PDF.
    bool save_failed = false;
    std::vector<BuildProblem> early;  // Found before the run, such as a missing Biber.
};

// How the main document of a file was found.
struct LatexLookup {
    fs::path root;                  // Empty when not found or ambiguous.
    std::vector<fs::path> options;  // Several documents include the file.
    std::string problem, how;
};

// Labels, bibliography entries and environments of one document, for completion.
struct LatexIndex {
    std::vector<std::pair<tex::Label, fs::path>> labels;
    std::vector<std::pair<tex::BibEntry, fs::path>> entries;
    std::vector<std::string> environments;
    std::vector<fs::path> bibliographies;  // As the document names them.
};

// The misspelled word that suggestions were shown for.
struct SpellTarget {
    uint64_t serial = 0;
    sptr_t start = 0, end = 0;
    std::string word;
};

// A line of the build panel and the problem it shows.
struct BuildLine {
    int problem = -1;  // Index into the shown root's problems, -1 for other lines.
};

// The fields of an inserted snippet, visited with Tab.
struct SnippetField {
    sptr_t start = 0, end = 0;
};

}  // namespace stc
