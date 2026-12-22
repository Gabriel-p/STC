#include "project/ignore.hpp"

namespace stc {
namespace {
// Matches a [...] class at p against c. Returns the position after the class,
// or npos for a malformed class that is then taken literally.
size_t match_class(std::string_view p, size_t i, char c, bool &matched) {
    size_t j = i + 1;
    bool negate = false;
    if (j < p.size() && (p[j] == '!' || p[j] == '^')) {
        negate = true;
        ++j;
    }
    bool hit = false, first = true;
    while (j < p.size() && (p[j] != ']' || first)) {
        first = false;
        char lo = p[j];
        if (lo == '\\' && j + 1 < p.size()) lo = p[++j];
        char hi = lo;
        if (j + 2 < p.size() && p[j + 1] == '-' && p[j + 2] != ']') {
            hi = p[j + 2];
            if (hi == '\\' && j + 3 < p.size()) hi = p[++j + 2];
            j += 2;
        }
        if (c >= lo && c <= hi) hit = true;
        ++j;
    }
    if (j >= p.size()) return std::string_view::npos;
    matched = hit != negate && c != '/';
    return j + 1;
}

bool match(std::string_view p, size_t i, std::string_view t, size_t k) {
    while (i < p.size()) {
        const char c = p[i];
        if (c == '*') {
            if (i + 1 < p.size() && p[i + 1] == '*') {
                i += 2;
                if (i < p.size() && p[i] == '/') {
                    // "**/" matches zero or more whole directories.
                    if (match(p, i + 1, t, k)) return true;
                    for (size_t s = k; s < t.size(); ++s)
                        if (t[s] == '/' && match(p, i + 1, t, s + 1)) return true;
                    return false;
                }
                for (size_t s = t.size() + 1; s-- > k;)
                    if (match(p, i, t, s)) return true;
                return false;
            }
            ++i;
            for (size_t s = k;; ++s) {
                if (match(p, i, t, s)) return true;
                if (s >= t.size() || t[s] == '/') return false;
            }
        }
        if (k >= t.size()) return false;
        if (c == '?') {
            if (t[k] == '/') return false;
            ++i;
            ++k;
            continue;
        }
        if (c == '[') {
            bool hit = false;
            const size_t next = match_class(p, i, t[k], hit);
            if (next != std::string_view::npos) {
                if (!hit) return false;
                i = next;
                ++k;
                continue;
            }
        }
        char literal = c;
        if (c == '\\' && i + 1 < p.size()) literal = p[++i];
        if (literal != t[k]) return false;
        ++i;
        ++k;
    }
    return k == t.size();
}

bool rule_matches(const IgnoreRule &r, std::string_view sub, bool is_dir) {
    if (r.dir_only && !is_dir) return false;
    if (r.anchored) return glob_match(r.glob, sub);
    const auto slash = sub.rfind('/');
    return glob_match(r.glob, slash == std::string_view::npos ? sub : sub.substr(slash + 1));
}

// -1 no match, 0 re-included, 1 ignored.
int decide(const std::vector<IgnoreRule> &rules, std::string_view sub, bool is_dir) {
    for (auto it = rules.rbegin(); it != rules.rend(); ++it)
        if (rule_matches(*it, sub, is_dir)) return it->negate ? 0 : 1;
    return -1;
}

std::vector<IgnoreRule> parse_list(const std::vector<std::string> &patterns) {
    std::string text;
    for (const auto &p : patterns) text += p + "\n";
    return parse_ignore(text);
}

const char *default_exclude = R"(
.git/
.hg/
.svn/
.bzr/
CVS/
_darcs/
.Trash/
.Trash-*/
__pycache__/
.mypy_cache/
.pytest_cache/
.ruff_cache/
.ipynb_checkpoints/
.tox/
.nox/
*.pyc
*.pyo
*.o
*.so
*.a
*.class
*.swp
*~
.DS_Store
# Generated TeX output.
_minted-*/
*.aux
*.bbl
*.bcf
*.blg
*.fdb_latexmk
*.fls
*.idx
*.ilg
*.ind
*.lof
*.log
*.lot
*.nav
*.out
*.run.xml
*.snm
*.synctex
*.synctex.gz
*.synctex(busy)
*.toc
*.vrb
*.xdv
*.dvi
*.glg
*.glo
*.gls
*.ist
*.acn
*.acr
*.alg
*.loa
*.lol
*.thm
*.nlo
*.nls
*.auxlock
*.figlist
*.makefile
*.ptc
*.brf
*.pyg
)";

const char *default_binary = R"(
*.pdf
*.png
*.jpg
*.jpeg
*.gif
*.bmp
*.ico
*.tif
*.tiff
*.webp
*.eps
*.zip
*.gz
*.tgz
*.bz2
*.xz
*.zst
*.7z
*.rar
*.tar
*.whl
*.egg
*.jar
*.npy
*.npz
*.pkl
*.pickle
*.joblib
*.h5
*.hdf5
*.hdf
*.nc
*.fits
*.fit
*.fz
*.parquet
*.feather
*.arrow
*.db
*.sqlite
*.sqlite3
*.mat
*.sav
*.ttf
*.otf
*.woff
*.woff2
*.mp3
*.mp4
*.wav
*.ogg
*.avi
*.mov
*.mkv
*.exe
*.dll
*.dylib
*.bin
*.pt
*.pth
*.ckpt
*.onnx
)";
}  // namespace

bool glob_match(std::string_view pattern, std::string_view text) {
    return match(pattern, 0, text, 0);
}

std::vector<IgnoreRule> parse_ignore(std::string_view text) {
    std::vector<IgnoreRule> rules;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string line(text.substr(pos, end - pos));
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // Trailing spaces are dropped unless escaped.
        while (!line.empty() && line.back() == ' ' && !(line.size() > 1 && line[line.size() - 2] == '\\'))
            line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        IgnoreRule r;
        if (line[0] == '!') {
            r.negate = true;
            line.erase(0, 1);
        } else if (line[0] == '\\' && line.size() > 1 && (line[1] == '#' || line[1] == '!')) {
            line.erase(0, 1);
        }
        if (!line.empty() && line.back() == '/') {
            r.dir_only = true;
            line.pop_back();
        }
        if (line.empty()) continue;
        r.anchored = line.find('/') != std::string::npos;
        if (line[0] == '/') line.erase(0, 1);
        if (line.empty()) continue;
        r.glob = std::move(line);
        rules.push_back(std::move(r));
    }
    return rules;
}

int ignore_state(const IgnoreLevel *level, std::string_view rel, bool is_dir) {
    for (; level; level = level->parent.get()) {
        if (level->rules.empty() || !rel.starts_with(level->dir)) continue;
        const int state = decide(level->rules, rel.substr(level->dir.size()), is_dir);
        if (state >= 0) return state;
    }
    return -1;
}

bool rules_match(const std::vector<IgnoreRule> &rules, std::string_view rel, bool is_dir) {
    return decide(rules, rel, is_dir) == 1;
}

ProjectFilter ProjectFilter::defaults(const std::vector<std::string> &extra_exclude,
                                      const std::vector<std::string> &extra_binary, bool gitignore) {
    ProjectFilter f;
    f.exclude = parse_ignore(default_exclude);
    for (auto &r : parse_list(extra_exclude)) f.exclude.push_back(std::move(r));
    f.binary = parse_ignore(default_binary);
    for (auto &r : parse_list(extra_binary)) f.binary.push_back(std::move(r));
    f.gitignore = gitignore;
    return f;
}

bool ProjectFilter::excluded(std::string_view rel, bool is_dir) const {
    return rules_match(exclude, rel, is_dir);
}

bool ProjectFilter::is_binary(std::string_view rel) const {
    return rules_match(binary, rel, false);
}

}  // namespace stc
