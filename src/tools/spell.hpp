#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace stc {

// A spelling dictionary through Enchant, which is loaded on first use, so
// STC starts without it and runs where it is not installed.
class Speller {
public:
    // Opens the dictionary for a tag such as en_US. Returns null and sets
    // `error` when Enchant or the dictionary is missing.
    static std::unique_ptr<Speller> open(const std::string &language, std::string &error);
    ~Speller();
    Speller(const Speller &) = delete;
    Speller &operator=(const Speller &) = delete;

    bool check(std::string_view word);  // Answers are cached.
    std::vector<std::string> suggest(std::string_view word);
    void accept(std::string_view word);  // For this session: the personal list and "Ignore".
    const std::string &language() const { return language_; }

private:
    Speller() = default;
    void *broker_ = nullptr, *dict_ = nullptr;
    std::string language_;
    std::unordered_map<std::string, bool> cache_;
};

}  // namespace stc
