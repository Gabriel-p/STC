#pragma once

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

namespace stc {

// Background threads that read and match files give way to the main thread,
// which handles keys and paints. On Linux the nice value belongs to each
// thread, and threads started afterwards inherit it.
inline void lower_thread_priority() {
    const auto tid = static_cast<id_t>(::syscall(SYS_gettid));
    errno = 0;
    const int now = ::getpriority(PRIO_PROCESS, tid);
    if (errno == 0) ::setpriority(PRIO_PROCESS, tid, std::min(now + 10, 19));
}

}  // namespace stc
