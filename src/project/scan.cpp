#include "scan.hpp"

#include <glib.h>
#include <string>

namespace stc {

__attribute__((optimize("O3"))) size_t find_ascii(std::string_view text, std::string_view needle, bool fold, bool last) {
    const size_t size = needle.size();
    if (!size || text.size() < size) return std::string_view::npos;
    std::string wanted(needle);
    if (fold)
        for (char &c : wanted) c = static_cast<char>(g_ascii_tolower(c));
    // Setting this bit turns capitals into small letters. Only letters may have it set.
    auto bit = [&](char c) -> unsigned char { return fold && g_ascii_isalpha(c) ? 0x20 : 0; };
    const unsigned char first = static_cast<unsigned char>(wanted[0]), end = static_cast<unsigned char>(wanted[size - 1]);
    const unsigned char first_bit = bit(wanted[0]), end_bit = bit(wanted[size - 1]);
    const auto *data = reinterpret_cast<const unsigned char *>(text.data());
    const size_t places = text.size() - size + 1;
    auto matches = [&](size_t at) {
        for (size_t i = 0; i < size; ++i)
            if ((data[at + i] | bit(wanted[i])) != static_cast<unsigned char>(wanted[i])) return false;
        return true;
    };
    constexpr size_t block = 64;
    const size_t blocks = (places + block - 1) / block;
    for (size_t n = 0; n < blocks; ++n) {
        const size_t start = (last ? blocks - 1 - n : n) * block, stop = start + block < places ? start + block : places;
        if (stop - start == block) {
            const unsigned char *a = data + start, *z = a + size - 1;
            unsigned char any = 0;
            for (size_t i = 0; i < block; ++i)
                any |= static_cast<unsigned char>(((a[i] | first_bit) == first) & ((z[i] | end_bit) == end));
            if (!any) continue;
        }
        if (last) {
            for (size_t at = stop; at-- > start;)
                if (matches(at)) return at;
        } else {
            for (size_t at = start; at < stop; ++at)
                if (matches(at)) return at;
        }
    }
    return std::string_view::npos;
}

}  // namespace stc
