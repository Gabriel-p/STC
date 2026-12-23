#pragma once

#include "tools/prose.hpp"

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace stc {

// A Hunspell dictionary: NAME.dic with NAME.aff beside it.
struct SpellDictionary {
    std::string name;  // en_US
    std::filesystem::path dic, aff;
};

// Those in the folders and in the folders right inside them, by name. The first
// folder that has a name wins.
std::vector<SpellDictionary> find_dictionaries(const std::vector<std::filesystem::path> &folders);
// The one meant by a name: also es-AR, or es for es_ES. Null if there is none.
const SpellDictionary *dictionary_named(const std::vector<SpellDictionary> &all, const std::string &name);
// "Spanish" for es_AR; empty when the name does not start with a known language.
std::string spoken_language(const std::string &name);

// Spelling with any number of dictionaries. A word is right if one of them has
// it. The Hunspell library is loaded on first use, so STC starts without it and
// runs where it is not installed. Reading a dictionary takes tens of
// milliseconds, and so do suggestions: only accept() is for the main thread.
class Spelling {
public:
    explicit Spelling(std::vector<std::filesystem::path> dictionary_folders);
    ~Spelling();
    Spelling(const Spelling &) = delete;

    struct Result {
        std::vector<prose::Span> wrong;
        size_t words = 0;
        std::string problem;  // Why there are fewer dictionaries than asked for.
    };
    Result check(std::string_view text, const std::vector<prose::Span> &words, const std::vector<std::string> &names);
    // The dictionary that knows most of the words nearby comes first.
    std::vector<std::string> suggest(const std::string &word, const std::string &line, const std::string &nearby, const std::vector<std::string> &names);
    void accept(const std::vector<std::string> &words);  // Your own words, in place of those given before.
    void look_again() { added = true; }  // A dictionary that was missing may be there now.

private:
    struct Dictionary;
    Dictionary *open(const std::string &name, std::string &problem);
    std::vector<Dictionary *> open_all(const std::vector<std::string> &names, std::string &problem);

    const std::vector<std::filesystem::path> folders;
    std::mutex busy;  // Hunspell works on one word at a time.
    std::map<std::string, std::unique_ptr<Dictionary>> opened;  // Null if missing.
    std::map<std::string, std::string> nearest;  // The dictionary that stands in for one that is missing.
    std::atomic<bool> added = false;
    std::mutex accepting;
    std::shared_ptr<const std::unordered_set<std::string>> accepted = std::make_shared<std::unordered_set<std::string>>();
};

}  // namespace stc
