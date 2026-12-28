#pragma once

#include <gio/gio.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace stc {

// Compresses or expands. More than `most` bytes count as damage.
bool convert(GConverter *with, std::string_view in, std::string &out, size_t most);

// A text that is kept and rarely read. Large ones may be compressed.
struct Packed {
    std::string bytes;
    size_t size = 0;
    bool packed = false;

    explicit Packed(std::string text) : bytes(std::move(text)), size(bytes.size()) {}
    // Any thread. Leaves a small text, and one that cannot be compressed, as it is.
    static Packed smaller(const Packed &from);
    std::optional<std::string> text() const;
};

}  // namespace stc
