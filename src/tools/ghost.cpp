#include "tools/ghost.hpp"

#include <algorithm>

namespace stc::ghost {
namespace {
bool blank(char c) { return c == ' ' || c == '\t'; }
bool word(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}
bool all_blank(std::string_view s) { return std::all_of(s.begin(), s.end(), blank); }

void add(std::vector<Piece> &line, std::string_view text, bool here) {
    if (text.empty()) return;
    if (!line.empty() && line.back().here == here) line.back().text += text;
    else line.push_back({std::string(text), here});
}

// The first line with what is there set apart in it, or nothing if it is not all in it.
std::optional<std::vector<Piece>> woven(std::string_view first, std::string_view after) {
    std::vector<Piece> line;
    if (first.ends_with(after)) {
        add(line, first.substr(0, first.size() - after.size()), false);
        add(line, after, true);
        return line;
    }
    size_t at = 0;
    for (char c : after) {
        const size_t found = first.find(c, at);
        if (found == std::string_view::npos) return std::nullopt;
        add(line, first.substr(at, found - at), false);
        add(line, first.substr(found, 1), true);
        at = found + 1;
    }
    add(line, first.substr(at), false);
    return line;
}
}  // namespace

std::optional<Shown> fit(std::string_view text, std::string_view before, std::string_view after, std::string_view tail) {
    if (!text.starts_with(before) || after.find('\n') != std::string_view::npos) return std::nullopt;
    const std::string_view rest = text.substr(before.size());
    if (rest.empty() || rest == after) return std::nullopt;
    Shown out;
    out.rest = rest;
    const size_t end = std::min(rest.find('\n'), rest.size());
    auto line = woven(rest.substr(0, end), after);
    if (end < rest.size()) {
        // What follows would have to move down.
        if (!all_blank(tail)) return std::nullopt;
        // foo(|) may become foo(, more lines and the bracket.
        if (!line && rest.ends_with(after)) {
            line.emplace();
            add(*line, rest.substr(0, end), false);
        }
        for (size_t from = end + 1; from <= rest.size();) {
            const size_t to = std::min(rest.find('\n', from), rest.size());
            out.below.emplace_back(rest.substr(from, to - from));
            from = to + 1;
        }
    }
    if (!line) return std::nullopt;
    out.line = std::move(*line);
    if (!all_blank(tail)) add(out.line, tail, true);
    return out;
}

Laid lay(const Shown &s, double first, double whole, const std::function<double(const std::string &)> &width) {
    Laid out;
    // The longest start of row, up to a blank if there is one, that fits.
    const auto cut = [&](std::string_view row, double room, bool words_only) {
        if (width(std::string(row)) <= room) return row.size();
        size_t fits = 0, any = 0;
        for (size_t i = 0; i < row.size();) {
            size_t next = i + 1;
            while (next < row.size() && (row[next] & 0xc0) == 0x80) ++next;
            if (width(std::string(row.substr(0, next))) > room) break;
            any = next;
            if (next < row.size() && blank(row[next])) fits = next;
            i = next;
        }
        return fits || words_only ? fits : std::max<size_t>(any, 1);
    };
    const auto rows = [&](std::string_view row) {
        do {
            const size_t n = cut(row, whole, false);
            out.below.emplace_back(row.substr(0, n));
            row.remove_prefix(n);
            while (n && !row.empty() && blank(row[0])) row.remove_prefix(1);
        } while (!row.empty());
    };
    if (s.line.size() == 1 && !s.line[0].here) {
        std::string_view row = s.line[0].text;
        const size_t n = cut(row, first, true);
        if (n) out.line.push_back({std::string(row.substr(0, n)), false});
        row.remove_prefix(n);
        while (!row.empty() && blank(row[0])) row.remove_prefix(1);
        if (!row.empty()) rows(row);
    } else {
        out.line = s.line;
    }
    for (const std::string &row : s.below) rows(row);
    return out;
}

bool secret(const std::filesystem::path &file) {
    std::string name = file.filename().string(), ending = file.extension().string();
    for (std::string *s : {&name, &ending})
        std::transform(s->begin(), s->end(), s->begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    const auto one_of = [](const std::string &s, std::initializer_list<std::string_view> these) { return std::find(these.begin(), these.end(), s) != these.end(); };
    if (name.starts_with(".env") || name.starts_with("id_rsa") || name.starts_with("id_dsa") || name.starts_with("id_ecdsa") || name.starts_with("id_ed25519") ||
        name.starts_with("credentials") || name.starts_with("secrets"))
        return true;
    if (one_of(name, {".netrc", ".pgpass", ".npmrc", ".pypirc", ".git-credentials", ".htpasswd", ".my.cnf"})) return true;
    if (one_of(ending, {".env", ".pem", ".key", ".p12", ".pfx", ".ppk", ".gpg", ".asc", ".kdbx"})) return true;
    return std::any_of(file.begin(), file.end(), [&](const std::filesystem::path &part) { return one_of(part.string(), {".ssh", ".gnupg", ".aws", ".password-store"}); });
}

size_t next_word(std::string_view rest) {
    size_t i = 0;
    while (i < rest.size() && (blank(rest[i]) || rest[i] == '\n')) ++i;
    if (i == rest.size()) return i;
    const bool letters = word(rest[i]);
    while (i < rest.size() && word(rest[i]) == letters && !blank(rest[i]) && rest[i] != '\n') ++i;
    return i;
}

size_t replaced(const Shown &s, size_t bytes) {
    if (bytes >= s.rest.size()) bytes = s.rest.size();
    size_t at = 0, out = 0;
    for (const Piece &p : s.line) {
        if (at >= bytes) break;
        if (p.here) out += std::min(p.text.size(), bytes - at);
        at += p.text.size();
    }
    return out;
}

bool open_end(std::string_view tail) {
    size_t i = 0;
    const auto skip = [&](std::string_view these) {
        while (i < tail.size() && these.find(tail[i]) != std::string_view::npos) ++i;
    };
    skip(" \t");
    skip(")}]\"'`$*_");
    skip(" \t");
    if (i < tail.size() && std::string_view(":{;,").find(tail[i]) != std::string_view::npos) ++i;
    skip(" \t");
    return i == tail.size();
}

const char *const kFetch = R"PY(
import base64, hashlib, json, os, platform, re, shutil, sys, tarfile, tempfile, time, urllib.error, urllib.request
folder = sys.argv[1]
NAME = 'copilot-language-server'
# Where GitHub publishes it. Its releases on GitHub are the same files, but the
# list of them refuses an address that asked some dozens of times in an hour.
site = os.environ.get('STC_COPILOT_SERVER', '') or 'https://registry.npmjs.org'

def say(*words):
    print(*words, flush=True)

def get(url):
    return urllib.request.urlopen(urllib.request.Request(url, None, {'User-Agent': 'editor'}), timeout=30)

temp = None
try:
    kind = {'x86_64': 'x64', 'aarch64': 'arm64'}.get(platform.machine())
    if not kind:
        raise LookupError('GitHub has no server for this kind of computer, ' + platform.machine())
    latest = json.loads(get('%s/@github/%s-linux-%s/latest' % (site, NAME, kind)).read(1 << 22))
    version, address = latest['version'], latest['dist']['tarball']
    if not re.fullmatch(r'\d+(\.\d+)*', version) or not address.startswith(site + '/'):
        raise LookupError('the answer makes no sense')
    if os.access(os.path.join(folder, version, NAME), os.X_OK):
        say('same', version)
        sys.exit()
    how, _, digest = latest['dist'].get('integrity', '').partition('-')
    if how != 'sha512':
        raise LookupError('there is no checksum for it')
    os.makedirs(folder, exist_ok=True)
    for d in os.listdir(folder):  # Of a download that was cut off.
        if d.startswith('new-') and time.time() - os.path.getmtime(os.path.join(folder, d)) > 86400:
            shutil.rmtree(os.path.join(folder, d), ignore_errors=True)
    temp = tempfile.mkdtemp(prefix='new-', dir=folder)
    archive, got, told, seen = os.path.join(temp, 'server.tgz'), 0, -1, hashlib.sha512()
    with get(address) as source, open(archive, 'wb') as out:
        size = int(source.headers.get('Content-Length') or 0)
        if size > 1 << 30 or shutil.disk_usage(folder).free < 3 * size:
            raise LookupError('there is no room for it on the disk')
        say('size', round(size / 1e6))
        while part := source.read(1 << 18):
            got += len(part)
            if got > max(size, 1 << 20):
                raise LookupError('it is larger than announced')
            seen.update(part)
            out.write(part)
            if size and got * 20 // size != told:
                told = got * 20 // size
                say('got', round(got / 1e6))
    if base64.b64encode(seen.digest()).decode() != digest:
        raise LookupError('its checksum is not the right one')
    program = os.path.join(temp, NAME)
    with tarfile.open(archive) as t, t.extractfile('package/' + NAME) as source, open(program, 'wb') as out:
        shutil.copyfileobj(source, out, 1 << 20)
    os.remove(archive)
    os.chmod(program, 0o755)
    os.chmod(temp, 0o755)
    target = os.path.join(folder, version)
    shutil.rmtree(target, ignore_errors=True)
    os.rename(temp, target)
    temp = None
    # Another STC may still run the one before.
    old = sorted((d for d in os.listdir(folder) if re.fullmatch(r'\d+(\.\d+)*', d)), key=lambda d: [int(n) for n in d.split('.')])
    for d in old[:-2]:
        shutil.rmtree(os.path.join(folder, d), ignore_errors=True)
    say('ok', version)
except KeyError:
    say('error', 'the answer makes no sense')
except LookupError as e:
    say('error', e)
except urllib.error.HTTPError as e:
    say('error', 'the site answered %d %s' % (e.code, e.reason))
except (OSError, ValueError, TypeError, tarfile.TarError) as e:
    say('error', getattr(e, 'reason', None) or e)
finally:
    if temp:
        shutil.rmtree(temp, ignore_errors=True)
)PY";

}  // namespace stc::ghost
