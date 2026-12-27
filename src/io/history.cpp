#include "io/history.hpp"
#include "io/encoding.hpp"

#include <fcntl.h>
#include <gio/gio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>

namespace stc::history {
namespace {

fs::path folder_of(const fs::path &root, const fs::path &path) {
    char name[24];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(fnv1a(path.string())));
    return root / name;
}

// Compresses or expands. More than `most` bytes count as damage.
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

bool write_new(const fs::path &target, std::string_view bytes) {
    const fs::path temp = target.string() + "." + std::to_string(::getpid()) + ".new";
    const int fd = ::open(temp.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = write_all(fd, bytes);
    int reason = errno;
    if (::close(fd) && ok) {
        ok = false;
        reason = errno;
    }
    if (ok && !::rename(temp.c_str(), target.c_str())) return true;
    if (ok) reason = errno;
    ::unlink(temp.c_str());
    errno = reason;
    return false;
}

bool slurp(const fs::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return !in.bad();
}

using Entry = Version;

// Of a folder, the newest first. The names are <milliseconds>-<size>-<hash>.gz.
std::vector<Entry> entries(const fs::path &folder) {
    std::vector<Entry> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        long long when = 0;
        unsigned long long size = 0, hash = 0;
        int used = 0;
        if (std::sscanf(name.c_str(), "%lld-%llu-%16llx.gz%n", &when, &size, &hash, &used) != 3 || used != static_cast<int>(name.size())) continue;
        Entry e;
        e.when_ms = when;
        e.size = size;
        e.hash = hash;
        e.file = it->path();
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) { return a.when_ms != b.when_ms ? a.when_ms > b.when_ms : a.file > b.file; });
    return out;
}

constexpr int64_t kDay = 24ll * 3600 * 1000;

}  // namespace

bool any(const fs::path &root, const fs::path &path) { return !entries(folder_of(root, path)).empty(); }

std::vector<Version> list(const fs::path &root, const fs::path &path) {
    std::vector<Version> out;
    for (Entry &e : entries(folder_of(root, path))) out.push_back(std::move(e));
    return out;
}

bool add(const fs::path &root, const fs::path &path, std::string_view bytes, int64_t when_ms, const Limits &limits) {
    errno = EFBIG;
    if (bytes.size() > limits.file_bytes) return false;
    const fs::path folder = folder_of(root, path);
    std::vector<Entry> have = entries(folder);
    const uint64_t hash = fnv1a(bytes);
    if (!have.empty() && have[0].hash == hash && have[0].size == bytes.size()) return true;
    if (g_mkdir_with_parents(folder.c_str(), 0700)) return false;
    if (have.empty() && !write_new(folder / "path", path.string())) return false;
    // Two saves within a millisecond keep their order.
    if (!have.empty()) when_ms = std::max(when_ms, have[0].when_ms + 1);
    std::unique_ptr<GZlibCompressor, decltype(&g_object_unref)> zip(g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP, 6), g_object_unref);
    std::string packed;
    if (!convert(G_CONVERTER(zip.get()), bytes, packed, SIZE_MAX)) {
        errno = EIO;
        return false;
    }
    char name[80];
    std::snprintf(name, sizeof name, "%lld-%zu-%016llx.gz", static_cast<long long>(when_ms), bytes.size(), static_cast<unsigned long long>(hash));
    if (!write_new(folder / name, packed)) return false;
    std::error_code ec;
    for (size_t i = 0; i < have.size(); ++i)
        if (i + 1 >= limits.versions || when_ms - have[i].when_ms > limits.days * kDay) fs::remove(have[i].file, ec);
    return true;
}

bool keep_first(const fs::path &root, const fs::path &path, const Limits &limits) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec) {
        errno = ec.value();
        return errno == ENOENT;  // A new file.
    }
    if (size > limits.file_bytes || any(root, path)) return true;
    std::string text;
    errno = 0;
    if (!slurp(path, text)) {
        if (!errno) errno = EIO;
        return false;
    }
    to_utf8(text);
    struct stat st {};
    if (::stat(path.c_str(), &st)) return true;
    return add(root, path, text, int64_t(st.st_mtim.tv_sec) * 1000 + st.st_mtim.tv_nsec / 1000000, limits);
}

bool read(const Version &version, std::string &out) {
    std::string packed;
    if (!slurp(version.file, packed)) return false;
    std::unique_ptr<GZlibDecompressor, decltype(&g_object_unref)> zip(g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP), g_object_unref);
    return convert(G_CONVERTER(zip.get()), packed, out, static_cast<size_t>(version.size)) && out.size() == version.size;
}

void forget(const fs::path &root, const fs::path &path) {
    std::error_code ec;
    fs::remove_all(folder_of(root, path), ec);
}

void moved(const fs::path &root, const fs::path &from, const fs::path &to) {
    std::error_code ec;
    std::vector<std::pair<fs::path, fs::path>> moves;  // A folder here and the new path of its file.
    const std::string below = from.string() + "/";
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::string path;
        if (!slurp(it->path() / "path", path)) continue;
        if (path == from.string()) moves.emplace_back(it->path(), to);
        else if (path.starts_with(below)) moves.emplace_back(it->path(), to / path.substr(below.size()));
    }
    for (const auto &[folder, path] : moves) {
        const fs::path target = folder_of(root, path);
        if (fs::exists(target, ec)) continue;  // That name has a history already.
        fs::rename(folder, target, ec);
        if (!ec) write_new(target / "path", path.string());
    }
}

void prune(const fs::path &root, int64_t now_ms, const Limits &limits) {
    std::error_code ec;
    struct Kept {
        int64_t when_ms;
        uint64_t bytes;
        fs::path file;
    };
    std::vector<Kept> all;
    uint64_t total = 0;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec)) folders.push_back(it->path());
    for (const fs::path &folder : folders) {
        const std::vector<Entry> have = entries(folder);
        for (const Entry &e : have) {
            if (now_ms - e.when_ms > limits.days * kDay) {
                fs::remove(e.file, ec);
                continue;
            }
            const uint64_t bytes = fs::file_size(e.file, ec);
            if (ec) continue;
            total += bytes;
            all.push_back({e.when_ms, bytes, e.file});
        }
    }
    std::sort(all.begin(), all.end(), [](const Kept &a, const Kept &b) { return a.when_ms < b.when_ms; });
    for (size_t i = 0; i < all.size() && total > limits.total_bytes; ++i) {
        if (fs::remove(all[i].file, ec)) total -= all[i].bytes;
    }
    // What a crash left half written goes after a day.
    for (const fs::path &folder : folders) {
        bool versions = false, busy = false;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            if (name.ends_with(".gz")) versions = true;
            struct stat st{};
            if (!name.ends_with(".new") || ::stat(it->path().c_str(), &st)) continue;
            if (now_ms - int64_t(st.st_mtim.tv_sec) * 1000 > kDay) ::unlink(it->path().c_str());
            else busy = true;
        }
        struct stat st{};
        // One just made may be about to get its first version.
        if (!versions && !busy && !::stat(folder.c_str(), &st) && now_ms - int64_t(st.st_mtim.tv_sec) * 1000 > 60000) fs::remove_all(folder, ec);
    }
}

}  // namespace stc::history
