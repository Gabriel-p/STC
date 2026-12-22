#pragma once

#include <string_view>

namespace stc {

// The first or last place of an ASCII needle, ignoring the case of ASCII
// letters with fold. Looks at 64 bytes at a time. npos when there is none.
size_t find_ascii(std::string_view text, std::string_view needle, bool fold, bool last);

}  // namespace stc
