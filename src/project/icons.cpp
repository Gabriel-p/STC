#include "project/icons.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>

namespace stc {
namespace {
struct Kind {
    const char *icon, *names;  // Names or extensions, separated by spaces.
};

constexpr Kind whole_names[] = {
    {"git", ".gitignore .gitattributes .gitmodules .gitconfig .gitkeep .mailmap"},
    {"cmake", "cmakelists.txt cmakecache.txt"},
    {"docker", "dockerfile .dockerignore docker-compose.yml docker-compose.yaml compose.yaml"},
    {"editorconfig", ".editorconfig"},
    {"license", "license license.txt license.md licence copying copying.lesser ofl.txt"},
    {"settings", "makefile gnumakefile latexmkrc .latexmkrc pipfile .flake8 .coveragerc .pylintrc .clang-format .clang-tidy"},
    {"shell", ".bashrc .bash_profile .profile .zshrc .zprofile .zshenv .env"},
    {"vim", ".vimrc"},
    {"public_key", "id_rsa.pub id_ed25519.pub"},
    {"npm", "package.json .npmrc .npmignore"},
    {"lock", "package-lock.json"},
};

constexpr Kind extensions[] = {
    {"python", "py pyi pyw pyx pxd pyc ipynb"},
    {"tex", "tex ltx sty cls bib bst bbl dtx ins tikz"},
    {"text", "txt rst rest"},
    {"log", "log blg out"},
    {"markdown", "md markdown mdown mkd mdx rmd qmd"},
    {"json", "json jsonl ndjson geojson"},
    {"yaml", "yaml yml"},
    {"toml", "toml"},
    {"xml", "xml xsl xsd plist ui"},
    {"html", "html htm xhtml"},
    {"css", "css"},
    {"sass", "sass scss"},
    {"js", "js mjs cjs"},
    {"typescript", "ts mts"},
    {"jsx", "jsx"},
    {"tsx", "tsx"},
    {"c", "c"},
    {"cheader", "h"},
    {"cpp", "cpp cc cxx c++"},
    {"cppheader", "hpp hh hxx h++"},
    {"cmake", "cmake"},
    {"csharp", "cs"},
    {"fixedform-fortran", "f for ftn f77"},
    {"modern-fortran", "f90 f95 f03 f08"},
    {"shell", "sh bash zsh fish ksh"},
    {"powershell", "ps1"},
    {"r", "r rdata rds"},
    {"julia", "jl"},
    {"matlab", "m mat"},
    {"perl", "pl pm"},
    {"php", "php"},
    {"ruby", "rb"},
    {"rust", "rs"},
    {"go", "go"},
    {"java", "java jar"},
    {"kotlin", "kt"},
    {"swift", "swift"},
    {"haskell", "hs"},
    {"lua", "lua"},
    {"sql", "sql db sqlite sqlite3"},
    {"csv", "csv tsv tab psv ecsv dat"},
    {"excel", "xls xlsx ods"},
    {"word", "doc docx odt rtf"},
    {"powerpoint", "ppt pptx odp"},
    {"pdf", "pdf"},
    {"archive", "zip gz tgz tar bz2 xz 7z rar zst whl deb"},
    {"image", "png jpg jpeg gif bmp tif tiff webp ico xcf eps ps"},
    {"svg", "svg"},
    {"audio", "mp3 wav ogg flac m4a"},
    {"video", "mp4 mkv avi mov webm"},
    {"font", "ttf otf woff woff2 pfb"},
    {"settings", "ini cfg conf desktop service properties stc"},
    {"lock", "lock"},
    {"diff", "diff patch"},
    {"graphviz", "dot gv"},
    {"jinja", "j2 jinja jinja2"},
    {"sublime", "sublime-settings sublime-project sublime-workspace sublime-keymap sublime-commands sublime-snippet"},
    {"vim", "vim"},
    {"source", "asm s d"},
    {"binary", "so o a exe dll bin npy npz pkl pickle h5 hdf5 fits fit parquet"},
};

using Table = std::unordered_map<std::string_view, std::string_view>;
template <size_t n>
Table table(const Kind (&kinds)[n]) {
    Table out;
    for (const Kind &k : kinds) {
        std::string_view rest = k.names;
        while (!rest.empty()) {
            const size_t end = std::min(rest.find(' '), rest.size());
            out.emplace(rest.substr(0, end), k.icon);
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
    }
    return out;
}
}  // namespace

std::string_view icon_for(std::string_view name) {
    static const Table names = table(whole_names), endings = table(extensions);
    std::string lower(name);
    for (char &c : lower)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (const auto it = names.find(lower); it != names.end()) return it->second;
    const size_t dot = lower.rfind('.');
    if (dot != std::string::npos)
        if (const auto it = endings.find(std::string_view(lower).substr(dot + 1)); it != endings.end()) return it->second;
    return "default";
}

}  // namespace stc
