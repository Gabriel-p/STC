#include "tools/cite.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace stc::cite {
namespace {
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char low(char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c | 32 : c); }
bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char &c : out) c = low(c);
    return out;
}
std::string_view trimmed(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

// %2F in an address.
std::string decoded(std::string_view s) {
    std::string out;
    const auto hex = [](char c) { return digit(c) ? c - '0' : low(c) >= 'a' && low(c) <= 'f' ? low(c) - 'a' + 10 : -1; };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// 1408.4803, with or without v2, or astro-ph/0601001.
std::string arxiv_at(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && digit(s[i])) ++i;
    if (i == 4 && i < s.size() && s[i] == '.') {
        size_t j = i + 1;
        while (j < s.size() && digit(s[j])) ++j;
        if (j - i - 1 >= 4 && j - i - 1 <= 5 && (j == s.size() || !letter(s[j]) || low(s[j]) == 'v')) return std::string(s.substr(0, j));
    }
    for (i = 0; i < s.size() && (letter(s[i]) || s[i] == '-' || s[i] == '.'); ++i) {}
    if (i >= 2 && i < s.size() && s[i] == '/') {
        size_t j = i + 1;
        while (j < s.size() && digit(s[j])) ++j;
        if (j - i - 1 == 7) return std::string(s.substr(0, j));
    }
    return {};
}

// 2015A&A...576A...6P: 19 characters, the year first and a letter last.
std::string bibcode_at(std::string_view s) {
    if (s.size() < 19) return {};
    s = s.substr(0, 19);
    if (!std::all_of(s.begin(), s.begin() + 4, digit) || (s[0] != '1' && s[0] != '2') || !letter(s[4]) || !(letter(s[18]) || s[18] == '.')) return {};
    if (!std::all_of(s.begin(), s.end(), [](char c) { return digit(c) || letter(c) || c == '.' || c == '&'; })) return {};
    return std::string(s);
}

// Where the entries of a .bib file start and end, by their braces.
struct Entry {
    size_t from, to;
};
std::vector<Entry> entries(std::string_view t) {
    std::vector<Entry> out;
    for (size_t i = t.find('@'); i != std::string_view::npos; i = t.find('@', i)) {
        size_t j = i + 1;
        while (j < t.size() && letter(t[j])) ++j;
        size_t open = j;
        while (open < t.size() && space(t[open])) ++open;
        const bool starts = i == 0 || space(t[i - 1]) || t[i - 1] == '}';
        if (!starts || j == i + 1 || open >= t.size() || (t[open] != '{' && t[open] != '(')) {
            ++i;
            continue;
        }
        size_t depth = 0, k = open;
        for (; k < t.size(); ++k) {
            if (t[k] == '\\') ++k;
            else if (t[k] == '{' || (k == open)) ++depth;
            else if (t[k] == '}' || (t[open] == '(' && depth == 1 && t[k] == ')')) {
                if (--depth == 0) break;
            }
        }
        const size_t to = std::min(k + 1, t.size());
        out.push_back({i, to});
        i = to;
    }
    return out;
}

// Pairs of name and value as written, after the key.
std::vector<std::pair<std::string, std::string>> fields(std::string_view entry) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t i = entry.find(',');
    const size_t end = entry.empty() ? 0 : entry.size() - 1;  // Its closing sign.
    while (i < end) {
        ++i;
        const size_t equals = entry.find('=', i);
        if (equals == std::string_view::npos || equals >= end) break;
        const std::string_view name = trimmed(entry.substr(i, equals - i));
        size_t depth = 0, j = equals + 1;
        bool quoted = false;
        for (; j < end; ++j) {
            const char c = entry[j];
            if (c == '\\') ++j;
            else if (c == '{') ++depth;
            else if (c == '}') depth -= depth > 0;
            else if (c == '"' && !depth) quoted = !quoted;
            else if (c == ',' && !depth && !quoted) break;
        }
        j = std::min(j, end);
        out.emplace_back(lower(name), std::string(trimmed(entry.substr(equals + 1, j - equals - 1))));
        i = j;
    }
    return out;
}

std::string plain(std::string value) {
    std::erase_if(value, [](char c) { return c == '{' || c == '}' || c == '"' || c == '\\' || space(c); });
    return lower(value);
}
}  // namespace

const char *const kFetch = R"PY(
import json, os, sys, urllib.error, urllib.parse, urllib.request
kind, ident = sys.argv[1:3]
token = os.environ.get('STC_ADS_TOKEN', '')
test = os.environ.get('STC_CITATION_SERVER', '')  # Stands for all three sites in STC's tests.
AGENT = 'bibtex-client/1.0'

class Stay(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None  # The token goes to no other site.

def get(url, headers={}, data=None, stay=False):
    request = urllib.request.Request(url, data, {'User-Agent': AGENT, **headers})
    opener = urllib.request.build_opener(Stay) if stay else urllib.request.build_opener()
    with opener.open(request, timeout=20) as answer:
        return answer.read(1 << 20).decode('utf-8', 'replace')

def ads(query):
    site = (test or 'https://api.adsabs.harvard.edu') + '/v1/'
    headers = {'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'}
    code = ident
    if query:
        found = json.loads(get(site + 'search/query?' + urllib.parse.urlencode({'q': query, 'fl': 'bibcode', 'rows': 1}), headers, None, True))
        found = found['response']['docs']
        if not found:
            return ''
        code = found[0]['bibcode']
    return json.loads(get(site + 'export/bibtex', headers, json.dumps({'bibcode': [code]}).encode(), True)).get('export', '')

def own():
    if kind == 'doi':
        return get((test or 'https://doi.org') + '/' + urllib.parse.quote(ident, safe='/()<>;:._-'), {'Accept': 'application/x-bibtex; charset=utf-8'})
    return get((test or 'https://arxiv.org') + '/bibtex/' + ident)

try:
    text = ''
    if kind == 'ads':
        text = ads('')
    else:
        if token:
            try:
                text = ads(('doi:"%s"' if kind == 'doi' else 'identifier:"arXiv:%s"') % ident)
            except Exception:
                pass
        if '@' not in text:
            text = own()
    if '@' not in text:
        raise LookupError
    sys.stdout.buffer.write(('ok\n' + text).encode())
except LookupError:
    print('error\nthere is no entry for it')
except urllib.error.HTTPError as e:
    if e.code in (401, 403) and kind == 'ads':
        print('error\nADS did not take the token')
    elif e.code in (400, 404, 406):
        print('error\nthere is no entry for it')
    else:
        print('error\nthe site answered %d %s' % (e.code, e.reason))
except (urllib.error.URLError, OSError) as e:
    print('error\n%s' % getattr(e, 'reason', e))
)PY";

Source identify(std::string_view given) {
    const std::string text = decoded(trimmed(given));
    if (text.empty() || text.size() > 1000) return {};
    const std::string small = lower(text);
    const auto clean_doi = [](std::string id) {
        id = id.substr(0, id.find_first_of(" \t\r\n\"{}|\\^`"));
        id = id.substr(0, id.find_first_of("?#"));
        while (!id.empty() && std::strchr(".,;:'", id.back())) id.pop_back();
        if (!id.empty() && id.back() == ')' && id.find('(') == std::string::npos) id.pop_back();
        return id;
    };
    if (const size_t at = small.find("adsabs.harvard.edu/"); at != std::string::npos) {
        const size_t abs = small.find("/abs/", at);
        const size_t from = abs == std::string::npos ? small.rfind("bibcode=") == std::string::npos ? std::string::npos : small.rfind("bibcode=") + 8 : abs + 5;
        if (from != std::string::npos)
            if (std::string code = bibcode_at(std::string_view(text).substr(from)); !code.empty()) return {Source::Ads, code};
    }
    // arXiv has DOIs of its own, 10.48550/arXiv.<number>.
    for (std::string_view head : {"arxiv.org/abs/", "arxiv.org/pdf/", "arxiv.org/html/", "10.48550/arxiv.", "arxiv:"})
        if (const size_t at = small.find(head); at != std::string::npos) {
            size_t from = at + head.size();
            while (from < text.size() && text[from] == ' ') ++from;
            if (std::string id = arxiv_at(std::string_view(text).substr(from)); !id.empty()) return {Source::Arxiv, id};
        }
    for (size_t at = small.find("10."); at != std::string::npos; at = small.find("10.", at + 1)) {
        size_t j = at + 3;
        while (j < text.size() && (digit(text[j]) || text[j] == '.')) ++j;
        if (j - at - 3 < 4 || j + 1 >= text.size() || text[j] != '/' || (at && (digit(text[at - 1]) || letter(text[at - 1])))) continue;
        if (std::string id = clean_doi(text.substr(at)); id.size() > j - at + 1) return {Source::Doi, id};
    }
    if (text.find_first_of(" \t\n") == std::string::npos) {
        if (std::string code = bibcode_at(text); !code.empty() && text.size() == 19) return {Source::Ads, code};
        if (std::string id = arxiv_at(text); !id.empty() && text.size() <= id.size() + 3) return {Source::Arxiv, id};
    }
    return {};
}

std::string tidy(std::string_view answer) {
    const std::vector<Entry> all = entries(answer);
    if (all.empty()) return {};
    const std::string_view entry = answer.substr(all[0].from, all[0].to - all[0].from);
    if (entry.back() != '}' && entry.back() != ')') return {};
    const size_t open = entry.find_first_of("{(");
    std::string out = lower(trimmed(entry.substr(0, open))) + "{" + key_of(entry);
    const auto list = fields(entry);
    size_t widest = 0;
    for (const auto &[name, value] : list) widest = std::max(widest, name.size());
    for (const auto &[name, value] : list) {
        if (name.empty() || value.empty()) continue;
        std::string flat;  // On one line, and without what doi.org leaves of a web page.
        for (size_t i = 0; i < value.size(); ++i) {
            if (space(value[i])) {
                if (!flat.empty() && flat.back() != ' ') flat += ' ';
            } else if (value.compare(i, 5, "&amp;") == 0) {
                if (name != "url") flat += '\\';
                flat += '&';
                i += 4;
            } else {
                flat += value[i];
            }
        }
        out += ",\n  " + name + std::string(widest - name.size(), ' ') + " = " + flat;
    }
    return out + "\n}\n";
}

std::string key_of(std::string_view entry) {
    const size_t open = entry.find_first_of("{(");
    if (open == std::string_view::npos) return {};
    const size_t end = std::min(entry.find_first_of(",}\n", open + 1), entry.size());
    return std::string(trimmed(entry.substr(open + 1, end - open - 1)));
}

std::string with_key(std::string_view entry, std::string_view key) {
    const size_t open = entry.find_first_of("{(");
    if (open == std::string_view::npos) return std::string(entry);
    const size_t end = std::min(entry.find_first_of(",}\n", open + 1), entry.size());
    return std::string(entry.substr(0, open + 1)) + std::string(key) + std::string(entry.substr(end));
}

std::string existing(std::string_view bib, const Source &source, std::string_view entry) {
    std::string doi = source.kind == Source::Doi ? lower(source.id) : "", arxiv = source.kind == Source::Arxiv ? lower(source.id) : "";
    for (const auto &[name, value] : fields(entry)) {
        if (name == "doi") doi = plain(value);
        if (name == "eprint") arxiv = plain(value);
    }
    if (arxiv.starts_with("arxiv:")) arxiv.erase(0, 6);
    // An entry from arXiv has the DOI that arXiv gives to every paper.
    if (doi.starts_with("10.48550/arxiv.")) arxiv = doi.substr(15), doi.clear();
    for (const Entry &e : entries(bib)) {
        const std::string_view text = bib.substr(e.from, e.to - e.from);
        const std::string key = key_of(text);
        if (key.empty()) continue;
        if (source.kind == Source::Ads && key == source.id) return key;
        for (const auto &[name, value] : fields(text)) {
            if (name != "doi" && name != "eprint" && name != "url" && name != "adsurl") continue;
            const std::string v = plain(value);
            if (!doi.empty() && (name == "doi" || name == "url") && (v == doi || v.ends_with("doi.org/" + doi))) return key;
            if (!arxiv.empty() && (v == arxiv || v == "arxiv:" + arxiv || v.ends_with("/abs/" + arxiv) || v == "10.48550/arxiv." + arxiv)) return key;
            if (source.kind == Source::Ads && v.find("/abs/" + plain(source.id)) != std::string::npos) return key;
        }
    }
    return {};
}

std::string free_key(std::string_view bib, const std::string &key) {
    std::vector<std::string> taken;
    for (const Entry &e : entries(bib)) taken.push_back(lower(key_of(bib.substr(e.from, e.to - e.from))));
    std::string out = key;
    for (char c = 'a'; c <= 'z' && std::find(taken.begin(), taken.end(), lower(out)) != taken.end(); ++c) out = key + c;
    return out;
}

std::string usual_command(std::string_view tex) {
    static constexpr std::array<std::string_view, 7> names{"cite", "citep", "citet", "parencite", "textcite", "autocite", "citealt"};
    std::array<size_t, names.size()> count{};
    for (size_t i = tex.find('\\'); i != std::string_view::npos; i = tex.find('\\', i + 1)) {
        size_t j = i + 1;
        while (j < tex.size() && letter(tex[j])) ++j;
        const auto it = std::find(names.begin(), names.end(), tex.substr(i + 1, j - i - 1));
        if (it != names.end()) ++count[static_cast<size_t>(it - names.begin())];
    }
    const auto most = std::max_element(count.begin(), count.end());
    return std::string(*most ? names[static_cast<size_t>(most - count.begin())] : names[0]);
}

}  // namespace stc::cite
