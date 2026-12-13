module;

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include <uv.h>

module lighter.internal.uv;

import loia.core;
import loia.containers.hash;
import lighter.core;

namespace lighter::uv {

namespace {

uv_once_t g_spawn_mutex_once = UV_ONCE_INIT;
uv_mutex_t g_spawn_mutex;

void init_spawn_mutex() noexcept { lighter::check(::uv_mutex_init(&g_spawn_mutex) == 0, "uv_mutex_init failed"); }

using registry_type = loia::HashSet<const uv_handle_t *>;
using orphan_registry_type = loia::HashMap<const uv_handle_t *, LoopCloseFallback::deleter>;

registry_type &fallback_handles() noexcept {
    static thread_local registry_type late_closed_handles;
    return late_closed_handles;
}

orphan_registry_type &fallback_orphans() noexcept {
    static thread_local orphan_registry_type orphaned_handles;
    return orphaned_handles;
}

} // namespace

Error spawn(uv_loop_t &loop, uv_process_t &process, const uv_process_options_t &options) noexcept {
    detail::check_assert(options.file != nullptr, "uv::spawn options.file is null");
    ::uv_once(&g_spawn_mutex_once, init_spawn_mutex);
    ::uv_mutex_lock(&g_spawn_mutex);
    const auto err = status_to_error(::uv_spawn(&loop, &process, &options));
    ::uv_mutex_unlock(&g_spawn_mutex);
    return err;
}

void LoopCloseFallback::mark(const uv_handle_t *handle) noexcept {
    auto &orphans = fallback_orphans();
    if (auto it = orphans.find(handle); it != orphans.end()) {
        auto release = it->second;
        orphans.erase(it);
        release(handle);
        return;
    }
    loia::ignore = fallback_handles().insert(handle);
}

bool LoopCloseFallback::take(const uv_handle_t *handle) noexcept { return fallback_handles().erase(handle) != 0; }

void LoopCloseFallback::adopt(const uv_handle_t *handle, deleter release) noexcept {
    loia::ignore = fallback_orphans().insert_or_assign(handle, release);
}

} // namespace lighter::uv
