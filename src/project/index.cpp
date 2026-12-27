#include "project/index.hpp"

#include "io/priority.hpp"
#include "io/worker.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <dirent.h>
#include <glib.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace stc {

uint64_t char_mask(std::string_view text) {
    uint64_t m = 0;
    for (unsigned char c : text) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        int bit;
        if (c >= 'a' && c <= 'z') bit = c - 'a';
        else if (c >= '0' && c <= '9') bit = 26 + (c - '0');
        else if (c == '_') bit = 36;
        else if (c == '-') bit = 37;
        else if (c == '.') bit = 38;
        else if (c == '/') bit = 39;
        else if (c == ' ') bit = 40;
        else bit = 41 + c % 23;
        m |= uint64_t(1) << bit;
    }
    return m;
}

void FileChunk::add(std::string_view rel) {
    start.push_back(static_cast<uint32_t>(text.size()));
    const auto slash = rel.rfind('/');
    name.push_back(static_cast<uint16_t>(slash == std::string_view::npos ? 0 : std::min<size_t>(slash + 1, 65535)));
    mask.push_back(char_mask(rel));
    text.append(rel);
    text.push_back('\0');
}

struct ProjectIndex::Shared {
    fs::path root;
    ProjectFilter filter;
    size_t limit = 0;
    int delay_us = 0;
    Listener listener;  // Main loop only.
    mutable std::mutex mutex;
    SnapshotPtr current;
    std::atomic<bool> stop{false};
    bool running = false, again = false;  // Guarded by mutex.
    std::atomic<int64_t> finished{0};
    uint64_t version = 0;
    std::thread thread;
};

namespace {
using SharedPtr = std::shared_ptr<ProjectIndex::Shared>;

void publish(const SharedPtr &s, std::shared_ptr<Snapshot> snap) {
    {
        std::lock_guard lock(s->mutex);
        snap->version = ++s->version;
        s->current = snap;
    }
    std::weak_ptr<ProjectIndex::Shared> weak = s;
    on_main([weak, snap] {
        if (auto shared = weak.lock(); shared && shared->listener) shared->listener(snap);
    });
}

std::string read_small(int dir, const char *name) {
    std::string data;
    const int fd = openat(dir, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return data;
    char buffer[16384];
    ssize_t n;
    while ((n = read(fd, buffer, sizeof buffer)) > 0 && data.size() < (1 << 20)) data.append(buffer, n);
    close(fd);
    return data;
}

struct Dir {
    std::string rel;  // "" or "a/b/"
    IgnoreChain chain;
    bool link = false;  // Reached through a symbolic link.
};

// One scan over the tree with a few threads sharing a directory queue.
void scan(const SharedPtr &s, bool progressive) {
    const auto began = std::chrono::steady_clock::now();
    const int root = open(s->root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    auto snap = std::make_shared<Snapshot>();
    snap->root = s->root;
    if (root < 0) {
        snap->complete = true;
        publish(s, snap);
        return;
    }
    std::mutex qm;
    std::condition_variable cv;
    std::deque<Dir> queue;
    // Linked folders wait until the real tree is read, so a folder reachable
    // both ways is always indexed under its real path.
    std::deque<Dir> links;
    int active = 0;
    std::set<std::pair<dev_t, ino_t>> visited;
    std::atomic<size_t> total{0};
    std::atomic<bool> truncated{false};
    std::atomic<bool> starved{false};  // Of memory: what was found so far has to do.
    std::mutex cm;
    std::vector<std::shared_ptr<const FileChunk>> chunks;
    auto last_publish = std::chrono::steady_clock::now();

    IgnoreChain root_chain;
    if (s->filter.gitignore) {
        const std::string exclude = read_small(root, ".git/info/exclude");
        if (!exclude.empty()) {
            auto level = std::make_shared<IgnoreLevel>();
            level->rules = parse_ignore(exclude);
            root_chain = level;
        }
    }
    queue.push_back({"", root_chain});

    auto flush = [&](std::shared_ptr<FileChunk> &chunk) {
        if (!chunk || chunk->size() == 0) return;
        std::shared_ptr<Snapshot> partial;
        {
            std::lock_guard lock(cm);
            chunks.push_back(std::move(chunk));
            const auto now = std::chrono::steady_clock::now();
            if (progressive && now - last_publish > std::chrono::milliseconds(80)) {
                last_publish = now;
                partial = std::make_shared<Snapshot>();
                partial->root = s->root;
                partial->chunks = chunks;
                for (auto &c : chunks) partial->files += c->size();
            }
        }
        chunk = std::make_shared<FileChunk>();
        if (partial) publish(s, partial);
    };

    auto read_dir = [&](const Dir &d, FileChunk &chunk, std::vector<Dir> &subdirs) {
        const int fd = openat(root, d.rel.empty() ? "." : d.rel.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return;
        DIR *dp = fdopendir(fd);
        if (!dp) {
            close(fd);
            return;
        }
        const std::unique_ptr<DIR, void (*)(DIR *)> held(dp, [](DIR *p) { closedir(p); });
        struct stat st;
        if (fstat(fd, &st) != 0) return;
        {
            std::lock_guard lock(qm);
            if (!visited.insert({st.st_dev, st.st_ino}).second) return;
        }
        struct Entry {
            std::string name;
            bool dir, link;
        };
        std::vector<Entry> entries;
        bool has_ignore = false;
        while (dirent *e = readdir(dp)) {
            const char *name = e->d_name;
            if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) continue;
            int type = e->d_type;
            const bool link = type == DT_LNK;
            if (type == DT_LNK || type == DT_UNKNOWN) {
                struct stat target;
                if (fstatat(dirfd(dp), name, &target, 0) != 0) continue;  // Broken link.
                type = S_ISDIR(target.st_mode) ? DT_DIR : S_ISREG(target.st_mode) ? DT_REG : DT_UNKNOWN;
            }
            if (type != DT_DIR && type != DT_REG) continue;
            if (type == DT_REG && !std::strcmp(name, ".gitignore")) has_ignore = true;
            entries.push_back({name, type == DT_DIR, link});
        }
        IgnoreChain chain = d.chain;
        if (has_ignore && s->filter.gitignore) {
            auto rules = parse_ignore(read_small(dirfd(dp), ".gitignore"));
            if (!rules.empty()) {
                auto level = std::make_shared<IgnoreLevel>();
                level->parent = d.chain;
                level->dir = d.rel;
                level->rules = std::move(rules);
                chain = level;
            }
        }
        std::string rel;
        for (auto &[name, is_dir, link] : entries) {
            rel.assign(d.rel).append(name);
            if (s->filter.excluded(rel, is_dir)) continue;
            if (chain && ignored(chain, rel, is_dir)) continue;
            if (is_dir) {
                subdirs.push_back({rel + "/", chain, link});
            } else if (!s->filter.is_binary(rel)) {
                if (total.fetch_add(1) >= s->limit) {
                    truncated = true;
                    return;
                }
                chunk.add(rel);
            }
        }
    };

    auto work = [&] {
        auto chunk = std::make_shared<FileChunk>();
        for (;;) {
            Dir d;
            {
                std::unique_lock lock(qm);
                cv.wait(lock, [&] { return !queue.empty() || active == 0 || s->stop || truncated || starved; });
                if (s->stop || truncated || starved) break;
                if (queue.empty() && active == 0) {
                    if (links.empty()) break;
                    queue.push_back(std::move(links.front()));
                    links.pop_front();
                }
                d = std::move(queue.front());
                queue.pop_front();
                ++active;
            }
            std::vector<Dir> subdirs;
            read_dir(d, *chunk, subdirs);
            if (s->delay_us) g_usleep(s->delay_us);
            {
                std::lock_guard lock(qm);
                for (auto &sub : subdirs) (sub.link ? links : queue).push_back(std::move(sub));
                --active;
            }
            cv.notify_all();
            if (chunk->size() >= 1024) flush(chunk);
        }
        cv.notify_all();
        flush(chunk);
    };
    auto worker = [&] {
        try {
            work();
        } catch (const std::bad_alloc &) {
            {
                std::lock_guard lock(qm);
                starved = true;
            }
            cv.notify_all();
        }
    };
    const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
    std::vector<std::thread> threads;
    try {
        threads.reserve(count);
        for (unsigned i = 1; i < count; ++i) threads.emplace_back(worker);
    } catch (const std::exception &) {
        // Fewer do it too.
    }
    worker();
    for (auto &t : threads) t.join();
    close(root);
    if (s->stop) return;

    // One sorted chunk: stable order for ties, search output and the tree.
    try {
        std::vector<std::string_view> all;
        size_t bytes = 0;
        for (auto &c : chunks) {
            for (size_t i = 0; i < c->size(); ++i) all.push_back(c->path(i));
            bytes += c->text.size();
        }
        std::sort(all.begin(), all.end());
        auto merged = std::make_shared<FileChunk>();
        merged->text.reserve(bytes);
        merged->start.reserve(all.size());
        merged->name.reserve(all.size());
        merged->mask.reserve(all.size());
        for (auto p : all) merged->add(p);
        snap->chunks = {merged};
        snap->files = all.size();
    } catch (const std::bad_alloc &) {
        starved = true;
    }
    snap->starved = starved;
    if (starved) {
        // A whole list from before is better than a part of this one.
        std::lock_guard lock(s->mutex);
        if (s->current && s->current->complete && !s->current->starved) {
            snap->chunks = s->current->chunks;
            snap->files = s->current->files;
        }
    }
    snap->complete = true;
    snap->truncated = truncated;
    snap->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    publish(s, snap);
}

void run(SharedPtr s) {
    lower_thread_priority();  // The scan threads it starts inherit this.
    bool progressive = true;
    {
        std::lock_guard lock(s->mutex);
        progressive = !s->current || !s->current->complete;
    }
    for (;;) {
        try {
            scan(s, progressive);
        } catch (const std::bad_alloc &) {
            // Not even for the news of it. What was listed before stays.
        }
        s->finished = g_get_monotonic_time();
        std::lock_guard lock(s->mutex);
        if (!s->again || s->stop) {
            s->running = false;
            return;
        }
        s->again = false;
        progressive = false;
    }
}
}  // namespace

ProjectIndex::ProjectIndex(fs::path root, ProjectFilter filter, Listener listener, size_t limit, int delay_us)
    : root_(root), shared(std::make_shared<Shared>()) {
    shared->delay_us = delay_us;
    shared->root = std::move(root);
    shared->filter = std::move(filter);
    shared->listener = std::move(listener);
    shared->limit = limit;
    rescan();
}

ProjectIndex::~ProjectIndex() {
    shared->listener = nullptr;
    shared->stop = true;
    if (shared->thread.joinable()) shared->thread.join();
}

SnapshotPtr ProjectIndex::snapshot() const {
    std::lock_guard lock(shared->mutex);
    return shared->current;
}

void ProjectIndex::rescan() {
    std::unique_lock lock(shared->mutex);
    if (shared->running) {
        shared->again = true;
        return;
    }
    shared->running = true;
    lock.unlock();
    if (shared->thread.joinable()) shared->thread.join();
    try {
        shared->thread = std::thread(run, shared);
    } catch (const std::exception &) {  // The next change in the folder tries again.
        lock.lock();
        shared->running = shared->again = false;
    }
}

bool ProjectIndex::scanning() const {
    std::lock_guard lock(shared->mutex);
    return shared->running;
}

int64_t ProjectIndex::finished_us() const {
    return shared->finished;
}

}  // namespace stc
