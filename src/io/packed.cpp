#include "io/packed.hpp"

#include <memory>

namespace stc {

bool convert(GConverter *with, std::string_view in, std::string &out, size_t most) {
    out.clear();
    std::string part(64 << 10, '\0');
    for (bool done = false; !done;) {
        gsize read = 0, wrote = 0;
        GError *error = nullptr;
        const GConverterResult r = g_converter_convert(with, in.data(), in.size(), part.data(), part.size(), G_CONVERTER_INPUT_AT_END, &read, &wrote, &error);
        if (r == G_CONVERTER_ERROR) {
            g_clear_error(&error);
            return false;
        }
        in.remove_prefix(read);
        out.append(part, 0, wrote);
        if (out.size() > most) return false;
        done = r == G_CONVERTER_FINISHED;
    }
    return true;
}

Packed Packed::smaller(const Packed &from) {
    constexpr size_t kSmall = 64 << 10;
    if (from.packed || from.size < kSmall) return from;
    // The fastest level: it takes a third of the time and leaves little more.
    std::unique_ptr<GZlibCompressor, decltype(&g_object_unref)> zip(g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_RAW, 1), g_object_unref);
    Packed out{std::string()};
    if (!convert(G_CONVERTER(zip.get()), from.bytes, out.bytes, from.size)) return from;
    out.bytes.shrink_to_fit();
    out.size = from.size;
    out.packed = true;
    return out;
}

std::optional<std::string> Packed::text() const {
    if (!packed) return bytes;
    std::unique_ptr<GZlibDecompressor, decltype(&g_object_unref)> zip(g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_RAW), g_object_unref);
    std::string out;
    out.reserve(size);
    if (!convert(G_CONVERTER(zip.get()), bytes, out, size) || out.size() != size) return std::nullopt;
    return out;
}

}  // namespace stc
