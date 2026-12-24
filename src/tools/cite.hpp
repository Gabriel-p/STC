#pragma once

#include <string>
#include <string_view>
#include <vector>

// Bibliography entries from the identifier of a paper. Without GTK, so it can
// be unit tested.
namespace stc::cite {

struct Source {
    enum Kind { None, Doi, Arxiv, Ads } kind = None;
    std::string id;  // As its site writes it.
};
// From a DOI, an arXiv number or an ADS bibcode, alone or within an address.
Source identify(std::string_view text);

// A Python program that prints the entry. Its arguments are doi, arxiv or ads
// and the identifier. The environment gives STC_ADS_TOKEN.
extern const char *const kFetch;

// The first entry in an answer, one field on each line. Empty when there is none.
std::string tidy(std::string_view answer);
std::string key_of(std::string_view entry);
std::string with_key(std::string_view entry, std::string_view key);

// The key of the entry of a .bib file that is about the same paper, or empty.
std::string existing(std::string_view bib, const Source &source, std::string_view entry = {});
// The key, or one with a letter after it when the file has another entry with it.
std::string free_key(std::string_view bib, const std::string &key);

// The command that a document cites with most: cite, citep, autocite…
std::string usual_command(std::string_view tex);

}  // namespace stc::cite
