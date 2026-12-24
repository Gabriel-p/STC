#include "tools/pycell.hpp"

#include <glib.h>

#include <algorithm>
#include <cstdio>

namespace stc::pycell {
namespace {
constexpr size_t kShown = 12;  // Lines of a cell shown in the REPL.

// The lines go to linecache too, so a traceback shows them as they are in the
// editor, saved or not. The frames of this function are left out of it.
constexpr const char *kHelper = R"PY(
def __stc_cell__(code, name, line):
    import ast, linecache, sys, traceback
    scope = sys.modules['__main__'].__dict__
    known = linecache.cache.get(name)
    lines = list(known[2]) if known and known[1] is None else list(linecache.getlines(name))
    new = [part + '\n' for part in code.split('\n')]
    lines += ['\n'] * (line - 1 + len(new) - len(lines))
    lines[line - 1:line - 1 + len(new)] = new
    linecache.cache[name] = (0, None, lines, name)
    if name[:1] != '<':
        scope['__file__'] = name
    try:
        tree = ast.parse('\n' * (line - 1) + code, name)
        last = tree.body.pop() if tree.body and isinstance(tree.body[-1], ast.Expr) else None
        exec(compile(tree, name, 'exec'), scope)
        if last is not None:
            exec(compile(ast.Interactive([last]), name, 'single'), scope)
    except SystemExit:
        raise
    except BaseException as error:
        trace = error.__traceback__.tb_next
        if isinstance(error, SyntaxError) and error.filename == name:
            trace = None
        sys.last_type, sys.last_value, sys.last_traceback = type(error), error, trace
        sys.stdout.flush()
        traceback.print_exception(type(error), error, trace)
)PY";
}  // namespace

std::string literal(std::string_view text) {
    std::string out = "\"";
    char hex[16];
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 0x80) {
            const gunichar u = g_utf8_get_char_validated(text.data() + i, static_cast<gssize>(text.size() - i));
            if (u == static_cast<gunichar>(-1) || u == static_cast<gunichar>(-2)) {
                out += "\\ufffd";
                ++i;
                continue;
            }
            std::snprintf(hex, sizeof hex, u > 0xffff ? "\\U%08x" : "\\u%04x", u);
            out += hex;
            i += static_cast<size_t>(g_unichar_to_utf8(u, nullptr));
            continue;
        }
        ++i;
        if (c == '"' || c == '\\') out += '\\', out += static_cast<char>(c);
        else if (c == '\n') out += "\\n";
        else if (c < 0x20 || c == 0x7f) {
            std::snprintf(hex, sizeof hex, "\\x%02x", c);
            out += hex;
        } else out += static_cast<char>(c);
    }
    return out + "\"";
}

std::string helper() { return "exec(compile(" + literal(kHelper) + ", \"<STC>\", \"exec\"))"; }

std::string run(std::string_view code, std::string_view file, size_t line) {
    std::string text;
    for (char c : code)
        if (c != '\r') text += c;
    return "__stc_cell__(" + literal(text) + ", " + literal(file) + ", " + std::to_string(line) + ")";
}

std::string shown(std::string_view code) {
    std::string out;
    size_t n = 0, rows = 1 + static_cast<size_t>(std::count(code.begin(), code.end(), '\n'));
    const size_t most = rows <= kShown + 1 ? rows : kShown;
    for (size_t from = 0; from <= code.size() && n < most; ++n) {
        const size_t end = std::min(code.find('\n', from), code.size());
        std::string_view row = code.substr(from, end - from);
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        if (n) out += "... ";
        out += row;
        out += '\n';
        from = end + 1;
    }
    if (n < rows) out += "... (" + std::to_string(rows - n) + " more lines)\n";
    return out;
}

}  // namespace stc::pycell
