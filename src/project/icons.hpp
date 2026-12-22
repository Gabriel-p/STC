#pragma once

#include <string_view>

namespace stc {

// The icon of a file in data/icons, by its name: "python" for setup.py.
// Files STC knows nothing about get "default".
std::string_view icon_for(std::string_view name);

}  // namespace stc
