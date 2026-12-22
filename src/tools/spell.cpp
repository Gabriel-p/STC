#include "tools/spell.hpp"

#include <dlfcn.h>
#include <sys/types.h>

namespace stc {
namespace {

// The few Enchant 2 entry points STC uses.
struct Enchant {
    void *(*broker_init)();
    void (*broker_free)(void *);
    void *(*request_dict)(void *, const char *);
    void (*free_dict)(void *, void *);
    const char *(*broker_error)(void *);
    int (*check)(void *, const char *, ssize_t);
    char **(*suggest)(void *, const char *, ssize_t, size_t *);
    void (*free_list)(void *, char **);
    void (*add_to_session)(void *, const char *, ssize_t);
};

const Enchant *enchant() {
    static Enchant api;
    static int state = 0;  // 0 not tried, 1 loaded, -1 missing.
    if (state) return state > 0 ? &api : nullptr;
    state = -1;
    void *lib = dlopen("libenchant-2.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return nullptr;
    bool ok = true;
    auto get = [&](auto &fn, const char *name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
        ok &= fn != nullptr;
    };
    get(api.broker_init, "enchant_broker_init");
    get(api.broker_free, "enchant_broker_free");
    get(api.request_dict, "enchant_broker_request_dict");
    get(api.free_dict, "enchant_broker_free_dict");
    get(api.broker_error, "enchant_broker_get_error");
    get(api.check, "enchant_dict_check");
    get(api.suggest, "enchant_dict_suggest");
    get(api.free_list, "enchant_dict_free_string_list");
    get(api.add_to_session, "enchant_dict_add_to_session");
    if (!ok) return nullptr;
    state = 1;
    return &api;
}

constexpr size_t kCacheLimit = 200000;

}  // namespace

std::unique_ptr<Speller> Speller::open(const std::string &language, std::string &error) {
    const Enchant *api = enchant();
    if (!api) {
        error = "Spellchecking needs the Enchant library (libenchant-2-2), which was not found.";
        return nullptr;
    }
    std::unique_ptr<Speller> s(new Speller());
    s->language_ = language;
    s->broker_ = api->broker_init();
    if (!s->broker_) {
        error = "Enchant could not start.";
        return nullptr;
    }
    s->dict_ = api->request_dict(s->broker_, language.c_str());
    if (!s->dict_) {
        error = "No " + language + " spelling dictionary is installed (for example hunspell-" + language.substr(0, 2) +
                ").";
        return nullptr;
    }
    return s;
}

Speller::~Speller() {
    const Enchant *api = enchant();
    if (!api) return;
    if (dict_) api->free_dict(broker_, dict_);
    if (broker_) api->broker_free(broker_);
}

bool Speller::check(std::string_view word) {
    std::string key(word);
    if (auto it = cache_.find(key); it != cache_.end()) return it->second;
    const bool ok = enchant()->check(dict_, key.data(), static_cast<ssize_t>(key.size())) <= 0;
    if (cache_.size() > kCacheLimit) cache_.clear();
    cache_.emplace(std::move(key), ok);
    return ok;
}

std::vector<std::string> Speller::suggest(std::string_view word) {
    std::vector<std::string> out;
    size_t count = 0;
    const std::string w(word);
    char **list = enchant()->suggest(dict_, w.data(), static_cast<ssize_t>(w.size()), &count);
    for (size_t i = 0; list && i < count && out.size() < 12; ++i) out.emplace_back(list[i]);
    if (list) enchant()->free_list(dict_, list);
    return out;
}

void Speller::accept(std::string_view word) {
    const std::string w(word);
    enchant()->add_to_session(dict_, w.data(), static_cast<ssize_t>(w.size()));
    cache_[w] = true;
}

}  // namespace stc
