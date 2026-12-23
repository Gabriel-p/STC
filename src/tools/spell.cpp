#include "tools/spell.hpp"

#include <dlfcn.h>
#include <glib.h>

#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

namespace stc {
namespace {

// The few entry points of Hunspell's C interface that STC uses.
struct Hunspell {
    void *(*create)(const char *aff, const char *dic);
    void (*destroy)(void *);
    int (*spell)(void *, const char *);
    int (*suggest)(void *, char ***, const char *);
    void (*free_list)(void *, char ***, int);
    char *(*encoding)(void *);
};

const Hunspell *hunspell() {
    static const Hunspell *const api = []() -> const Hunspell * {
        static Hunspell h;
        void *lib = nullptr;
        for (const char *name : {"libhunspell-1.7.so.0", "libhunspell-1.7.so", "libhunspell-1.8.so.0", "libhunspell-1.6.so.0", "libhunspell.so"})
            if ((lib = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
        if (!lib) return nullptr;
        bool ok = true;
        auto get = [&](auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
            ok &= fn != nullptr;
        };
        get(h.create, "Hunspell_create");
        get(h.destroy, "Hunspell_destroy");
        get(h.spell, "Hunspell_spell");
        get(h.suggest, "Hunspell_suggest");
        get(h.free_list, "Hunspell_free_list");
        get(h.encoding, "Hunspell_get_dic_encoding");
        return ok ? &h : nullptr;
    }();
    return api;
}

constexpr size_t kCacheLimit = 100000;
constexpr size_t kLongestWord = 100;  // Hunspell's own limit is near this.

std::string lower(std::string s) {
    for (char &c : s) c = c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

struct Spelling::Dictionary {
    void *handle = nullptr;
    GIConv to = reinterpret_cast<GIConv>(-1), from = reinterpret_cast<GIConv>(-1);  // Unless it is in UTF-8.
    bool utf8 = true;
    std::unordered_map<std::string, bool> cache;

    ~Dictionary() {
        if (handle) hunspell()->destroy(handle);
        if (to != reinterpret_cast<GIConv>(-1)) g_iconv_close(to);
        if (from != reinterpret_cast<GIConv>(-1)) g_iconv_close(from);
    }
    bool convert(GIConv with, std::string_view text, std::string &out) const {
        if (utf8) return out = text, true;
        gsize written = 0;
        char *made = g_convert_with_iconv(text.data(), static_cast<gssize>(text.size()), with, nullptr, &written, nullptr);
        if (!made) return false;
        out.assign(made, written);
        g_free(made);
        return true;
    }
    bool check(const std::string &word) {
        if (const auto it = cache.find(word); it != cache.end()) return it->second;
        std::string asked;
        const bool ok = convert(to, word, asked) && hunspell()->spell(handle, asked.c_str());
        if (cache.size() > kCacheLimit) cache.clear();
        cache.emplace(word, ok);
        return ok;
    }
    std::vector<std::string> suggest(const std::string &word) const {
        std::vector<std::string> out;
        std::string asked;
        if (!convert(to, word, asked)) return out;
        char **list = nullptr;
        const int count = hunspell()->suggest(handle, &list, asked.c_str());
        for (int i = 0; i < count; ++i)
            if (std::string s; convert(from, list[i], s)) out.push_back(std::move(s));
        if (list) hunspell()->free_list(handle, &list, count);
        return out;
    }
};

Spelling::Spelling(std::vector<fs::path> dictionary_folders) : folders(std::move(dictionary_folders)) {}
Spelling::~Spelling() = default;

std::vector<SpellDictionary> find_dictionaries(const std::vector<fs::path> &folders) {
    std::map<std::string, SpellDictionary> found;
    auto scan = [&](const fs::path &folder, bool inside, auto &&self) -> void {
        std::error_code ec;
        std::vector<fs::path> more;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path &path = it->path();
            std::error_code type;
            if (path.extension() == ".dic") {
                fs::path aff = path;
                aff.replace_extension(".aff");
                const std::string name = path.stem().string();
                // Hyphenation patterns have the same ending.
                if (name.starts_with("hyph_") || !fs::exists(aff, type)) continue;
                found.emplace(name, SpellDictionary{name, path, aff});
            } else if (inside && it->is_directory(type)) {
                more.push_back(path);
            }
        }
        std::sort(more.begin(), more.end());
        for (const auto &m : more) self(m, false, self);
    };
    for (const auto &folder : folders)
        if (!folder.empty()) scan(folder, true, scan);
    std::vector<SpellDictionary> out;
    for (auto &[name, dictionary] : found) out.push_back(std::move(dictionary));
    return out;
}

const SpellDictionary *dictionary_named(const std::vector<SpellDictionary> &all, const std::string &name) {
    for (const auto &d : all)
        if (d.name == name) return &d;
    const std::string wanted = lower(name);
    if (wanted.empty()) return nullptr;
    for (const auto &d : all)
        if (lower(d.name) == wanted) return &d;
    // es finds es_ES before es_AR, and es_XX finds es.
    const std::string language = wanted.substr(0, wanted.find('_'));
    const SpellDictionary *near = nullptr;
    for (const auto &d : all) {
        const std::string have = lower(d.name);
        if (have == language + "_" + language || have == language) return &d;
        if (!near && have.starts_with(language + "_")) near = &d;
        if (language == "en" && have == "en_us") near = &d;
    }
    return near;
}

std::string spoken_language(const std::string &name) {
    static const std::pair<const char *, const char *> languages[] = {
        {"af", "Afrikaans"}, {"an", "Aragonese"}, {"be", "Belarusian"}, {"bg", "Bulgarian"}, {"br", "Breton"}, {"bs", "Bosnian"},
        {"ca", "Catalan"}, {"cs", "Czech"}, {"cy", "Welsh"}, {"da", "Danish"}, {"de", "German"}, {"el", "Greek"}, {"en", "English"},
        {"eo", "Esperanto"}, {"es", "Spanish"}, {"et", "Estonian"}, {"eu", "Basque"}, {"fr", "French"}, {"ga", "Irish"}, {"gd", "Scottish Gaelic"},
        {"gl", "Galician"}, {"gn", "Guarani"}, {"gug", "Guarani"}, {"hr", "Croatian"}, {"hu", "Hungarian"}, {"id", "Indonesian"}, {"is", "Icelandic"},
        {"it", "Italian"}, {"la", "Latin"}, {"lb", "Luxembourgish"}, {"lt", "Lithuanian"}, {"lv", "Latvian"}, {"mk", "Macedonian"},
        {"mn", "Mongolian"}, {"nb", "Norwegian Bokmål"}, {"nl", "Dutch"}, {"nn", "Norwegian Nynorsk"}, {"no", "Norwegian"}, {"oc", "Occitan"},
        {"pl", "Polish"}, {"pt", "Portuguese"}, {"ro", "Romanian"}, {"ru", "Russian"}, {"sk", "Slovak"}, {"sl", "Slovenian"}, {"sq", "Albanian"},
        {"sr", "Serbian"}, {"sv", "Swedish"}, {"tr", "Turkish"}, {"uk", "Ukrainian"}, {"uz", "Uzbek"}, {"vi", "Vietnamese"}};
    const std::string low = lower(name), code = low.substr(0, low.find('_'));
    for (const auto &[id, language] : languages)
        if (code == id) return language;
    return {};
}

Spelling::Dictionary *Spelling::open(const std::string &name, std::string &problem) {
    if (const auto near = nearest.find(name); near != nearest.end()) return open(near->second, problem);
    if (const auto it = opened.find(name); it != opened.end() && it->second) return it->second.get();
    const Hunspell *api = hunspell();
    if (!api) {
        problem = "Spelling needs the Hunspell library (libhunspell-1.7-0), which was not found.";
        return nullptr;
    }
    auto missing = [&]() -> Dictionary * {
        problem = "There is no spelling dictionary " + name + ". Spelling: Choose Dictionaries lists those there are.";
        opened[name] = nullptr;
        return nullptr;
    };
    if (opened.count(name)) return missing();
    const auto all = find_dictionaries(folders);
    const SpellDictionary *found = dictionary_named(all, name);
    if (!found) return missing();
    if (found->name != name) return open(nearest[name] = found->name, problem);
    auto made = std::make_unique<Dictionary>();
    if (!(made->handle = api->create(found->aff.c_str(), found->dic.c_str()))) return missing();
    const char *encoding = api->encoding(made->handle);
    if (encoding && g_ascii_strcasecmp(encoding, "UTF-8") && g_ascii_strcasecmp(encoding, "UTF8")) {
        made->utf8 = false;
        const std::string charset = std::string(encoding).starts_with("microsoft-cp") ? "CP" + std::string(encoding).substr(12) : encoding;
        made->to = g_iconv_open(charset.c_str(), "UTF-8");
        made->from = g_iconv_open("UTF-8", charset.c_str());
        if (made->to == reinterpret_cast<GIConv>(-1) || made->from == reinterpret_cast<GIConv>(-1)) return missing();
    }
    return (opened[found->name] = std::move(made)).get();
}

std::vector<Spelling::Dictionary *> Spelling::open_all(const std::vector<std::string> &names, std::string &problem) {
    if (added.exchange(false)) {
        std::erase_if(opened, [](const auto &entry) { return !entry.second; });
        nearest.clear();
    }
    std::vector<Dictionary *> out;
    for (const auto &name : names)
        if (Dictionary *d = open(name, problem); d && std::find(out.begin(), out.end(), d) == out.end()) out.push_back(d);
    return out;
}

Spelling::Result Spelling::check(std::string_view text, const std::vector<prose::Span> &words, const std::vector<std::string> &names) {
    Result result;
    result.words = words.size();
    if (words.empty()) return result;  // Without reading a dictionary for it.
    std::shared_ptr<const std::unordered_set<std::string>> mine;
    {
        std::lock_guard lock(accepting);
        mine = accepted;
    }
    std::lock_guard lock(busy);
    const auto dictionaries = open_all(names, result.problem);
    if (dictionaries.empty()) return result;
    std::string word;
    for (const auto &span : words) {
        if (span.length > kLongestWord) continue;
        word = text.substr(span.start, span.length);
        if (mine->count(word)) continue;
        if (std::none_of(dictionaries.begin(), dictionaries.end(), [&](Dictionary *d) { return d->check(word); })) result.wrong.push_back(span);
    }
    return result;
}

std::vector<std::string> Spelling::suggest(const std::string &word, const std::string &line, const std::string &nearby, const std::vector<std::string> &names) {
    std::lock_guard lock(busy);
    std::string problem;
    std::vector<std::pair<std::pair<size_t, size_t>, Dictionary *>> order;
    for (Dictionary *d : open_all(names, problem)) {
        const auto known = [d](const std::string &text) {
            size_t count = 0;
            for (const auto &span : prose::words(text, prose::Kind::Plain))
                if (span.length <= kLongestWord) count += d->check(text.substr(span.start, span.length));
            return count;
        };
        order.push_back({{known(line), known(nearby)}, d});  // The text around decides when the line does not.
    }
    std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (const auto &[known, d] : order) {
        const size_t most = out.empty() ? 8 : out.size() + 4;
        for (auto &s : d->suggest(word)) {
            if (out.size() >= most) break;
            if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
        }
    }
    return out;
}

void Spelling::accept(const std::vector<std::string> &words) {
    std::lock_guard lock(accepting);
    auto more = std::make_shared<std::unordered_set<std::string>>(*accepted);
    more->insert(words.begin(), words.end());
    accepted = std::move(more);
}

}  // namespace stc
