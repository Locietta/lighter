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

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

export module lighter.internal.uv;

import loia.core;
import loia.mem;
import loia.text;
import loia.containers.hash;
import lighter.core;

// ============================================================================
// Re-exported libuv & socket C types and enum enumerators
// ============================================================================

export {

    // Handles, loop, and requests
    using ::uv_async_t;
    using ::uv_buf_t;
    using ::uv_check_t;
    using ::uv_connect_t;
    using ::uv_cpu_info_t;
    using ::uv_dir_t;
    using ::uv_dirent_t;
    using ::uv_dirent_type_t;
    using ::uv_env_item_t;
    using ::uv_file;
    using ::uv_fs_event_t;
    using ::uv_fs_poll_t;
    using ::uv_fs_t;
    using ::uv_getaddrinfo_t;
    using ::uv_getnameinfo_t;
    using ::uv_gid_t;
    using ::uv_handle_t;
    using ::uv_idle_t;
    using ::uv_loop_t;
    using ::uv_os_fd_t;
    using ::uv_os_sock_t;
    using ::uv_pid_t;
    using ::uv_pipe_t;
    using ::uv_poll_t;
    using ::uv_prepare_t;
    using ::uv_process_options_t;
    using ::uv_process_t;
    using ::uv_random_t;
    using ::uv_req_t;
    using ::uv_rusage_t;
    using ::uv_shutdown_t;
    using ::uv_signal_t;
    using ::uv_stat_t;
    using ::uv_statfs_t;
    using ::uv_stdio_container_t;
    using ::uv_stream_t;
    using ::uv_tcp_t;
    using ::uv_thread_t;
    using ::uv_timer_t;
    using ::uv_timespec_t;
    using ::uv_timeval_t;
    using ::uv_tty_t;
    using ::uv_udp_send_t;
    using ::uv_udp_t;
    using ::uv_uid_t;
    using ::uv_utsname_t;
    using ::uv_work_t;
    using ::uv_write_t;

    // Enums
    using ::uv_clock_id;
    using ::uv_errno_t;
    using ::uv_fs_type;
    using ::uv_handle_type;
    using ::uv_membership;
    using ::uv_poll_event;
    using ::uv_process_flags;
    using ::uv_req_type;
    using ::uv_run_mode;
    using ::uv_stdio_flags;
    using ::uv_tcp_flags;
    using ::uv_udp_flags;

    // Callbacks
    using ::uv_after_work_cb;
    using ::uv_alloc_cb;
    using ::uv_async_cb;
    using ::uv_check_cb;
    using ::uv_close_cb;
    using ::uv_connect_cb;
    using ::uv_connection_cb;
    using ::uv_exit_cb;
    using ::uv_fs_cb;
    using ::uv_idle_cb;
    using ::uv_poll_cb;
    using ::uv_prepare_cb;
    using ::uv_read_cb;
    using ::uv_shutdown_cb;
    using ::uv_thread_cb;
    using ::uv_timer_cb;
    using ::uv_udp_recv_cb;
    using ::uv_udp_send_cb;
    using ::uv_walk_cb;
    using ::uv_work_cb;
    using ::uv_write_cb;

    // Socket address structs
    using ::addrinfo;
    using ::sockaddr;
    using ::sockaddr_in;
    using ::sockaddr_in6;
    using ::sockaddr_storage;

    // Raw libuv C helpers used directly by IO implementation units
    using ::uv_buf_init;
    using ::uv_tcp_getsockname;
    using ::uv_translate_sys_error;

    // Run modes
    using ::UV_RUN_DEFAULT;
    using ::UV_RUN_NOWAIT;
    using ::UV_RUN_ONCE;

    // Handle types
    using ::UV_ASYNC;
    using ::UV_CHECK;
    using ::UV_FILE;
    using ::UV_IDLE;
    using ::UV_NAMED_PIPE;
    using ::UV_POLL;
    using ::UV_PREPARE;
    using ::UV_PROCESS;
    using ::UV_SIGNAL;
    using ::UV_STREAM;
    using ::UV_TCP;
    using ::UV_TIMER;
    using ::UV_TTY;
    using ::UV_UDP;
    using ::UV_UNKNOWN_HANDLE;

    // Common errno enumerators
    using ::UV_EALREADY;
    using ::UV_EBUSY;
    using ::UV_ECANCELED;
    using ::UV_EINVAL;
    using ::UV_ENOBUFS;
    using ::UV_ENOMEM;
    using ::UV_ENOTCONN;
    using ::UV_EOF;

    // Poll events
    using ::UV_DISCONNECT;
    using ::UV_PRIORITIZED;
    using ::UV_READABLE;
    using ::UV_WRITABLE;

    // TCP / UDP / Pipe flags & membership
    using ::UV_JOIN_GROUP;
    using ::UV_LEAVE_GROUP;
    using ::UV_PIPE_NO_TRUNCATE;
    using ::UV_TCP_IPV6ONLY;
    using ::UV_UDP_IPV6ONLY;
    using ::UV_UDP_MMSG_CHUNK;
    using ::UV_UDP_MMSG_FREE;
    using ::UV_UDP_PARTIAL;
    using ::UV_UDP_RECVMMSG;
    using ::UV_UDP_REUSEADDR;
#if UV_VERSION_HEX >= ((1 << 16) | (49 << 8))
    using ::UV_TCP_REUSEPORT;
    using ::UV_UDP_REUSEPORT;
#endif

    // Process & stdio flags
    using ::UV_CREATE_PIPE;
    using ::UV_IGNORE;
    using ::UV_INHERIT_FD;
    using ::UV_INHERIT_STREAM;
    using ::UV_NONBLOCK_PIPE;
    using ::UV_OVERLAPPED_PIPE;
    using ::UV_PROCESS_DETACHED;
    using ::UV_PROCESS_SETGID;
    using ::UV_PROCESS_SETUID;
    using ::UV_PROCESS_WINDOWS_HIDE;
    using ::UV_PROCESS_WINDOWS_HIDE_CONSOLE;
    using ::UV_PROCESS_WINDOWS_HIDE_GUI;
    using ::UV_PROCESS_WINDOWS_VERBATIM_ARGUMENTS;
    using ::UV_READABLE_PIPE;
    using ::UV_WRITABLE_PIPE;
#if UV_VERSION_HEX >= ((1 << 16) | (48 << 8))
    using ::UV_PROCESS_WINDOWS_FILE_PATH_EXACT_NAME;
#endif

    // Dirent types
    using ::UV_DIRENT_BLOCK;
    using ::UV_DIRENT_CHAR;
    using ::UV_DIRENT_DIR;
    using ::UV_DIRENT_FIFO;
    using ::UV_DIRENT_FILE;
    using ::UV_DIRENT_LINK;
    using ::UV_DIRENT_SOCKET;
    using ::UV_DIRENT_UNKNOWN;

} // export

#if defined(NDEBUG)
#define LIGHTER_UV_INLINE inline __attribute__((always_inline))
#else
#define LIGHTER_UV_INLINE inline
#endif

export namespace lighter { namespace uv {

// ============================================================================
// Macro-origin constants exposed cleanly across module boundaries
// ============================================================================

inline constexpr u32 k_version_hex = UV_VERSION_HEX;

inline constexpr i32 k_af_unspec = AF_UNSPEC;
inline constexpr i32 k_af_inet = AF_INET;
inline constexpr i32 k_af_inet6 = AF_INET6;

inline constexpr i32 k_fs_copyfile_excl = UV_FS_COPYFILE_EXCL;
inline constexpr i32 k_fs_copyfile_ficlone = UV_FS_COPYFILE_FICLONE;
inline constexpr i32 k_fs_copyfile_ficlone_force = UV_FS_COPYFILE_FICLONE_FORCE;

inline constexpr i32 k_fs_symlink_dir = UV_FS_SYMLINK_DIR;
inline constexpr i32 k_fs_symlink_junction = UV_FS_SYMLINK_JUNCTION;

inline constexpr i32 k_fs_o_append = UV_FS_O_APPEND;
inline constexpr i32 k_fs_o_creat = UV_FS_O_CREAT;
inline constexpr i32 k_fs_o_direct = UV_FS_O_DIRECT;
inline constexpr i32 k_fs_o_directory = UV_FS_O_DIRECTORY;
inline constexpr i32 k_fs_o_dsync = UV_FS_O_DSYNC;
inline constexpr i32 k_fs_o_excl = UV_FS_O_EXCL;
inline constexpr i32 k_fs_o_exlock = UV_FS_O_EXLOCK;
inline constexpr i32 k_fs_o_filemap = UV_FS_O_FILEMAP;
inline constexpr i32 k_fs_o_noatime = UV_FS_O_NOATIME;
inline constexpr i32 k_fs_o_noctty = UV_FS_O_NOCTTY;
inline constexpr i32 k_fs_o_nofollow = UV_FS_O_NOFOLLOW;
inline constexpr i32 k_fs_o_nonblock = UV_FS_O_NONBLOCK;
inline constexpr i32 k_fs_o_random = UV_FS_O_RANDOM;
inline constexpr i32 k_fs_o_rdonly = UV_FS_O_RDONLY;
inline constexpr i32 k_fs_o_rdwr = UV_FS_O_RDWR;
inline constexpr i32 k_fs_o_sequential = UV_FS_O_SEQUENTIAL;
inline constexpr i32 k_fs_o_short_lived = UV_FS_O_SHORT_LIVED;
inline constexpr i32 k_fs_o_symlink = UV_FS_O_SYMLINK;
inline constexpr i32 k_fs_o_sync = UV_FS_O_SYNC;
inline constexpr i32 k_fs_o_temporary = UV_FS_O_TEMPORARY;
inline constexpr i32 k_fs_o_trunc = UV_FS_O_TRUNC;
inline constexpr i32 k_fs_o_wronly = UV_FS_O_WRONLY;

inline constexpr i32 k_priority_low = UV_PRIORITY_LOW;
inline constexpr i32 k_priority_below_normal = UV_PRIORITY_BELOW_NORMAL;
inline constexpr i32 k_priority_normal = UV_PRIORITY_NORMAL;
inline constexpr i32 k_priority_above_normal = UV_PRIORITY_ABOVE_NORMAL;
inline constexpr i32 k_priority_high = UV_PRIORITY_HIGH;
inline constexpr i32 k_priority_highest = UV_PRIORITY_HIGHEST;

#if UV_VERSION_HEX >= ((1 << 16) | (49 << 8))
inline constexpr u32 k_tcp_reuseport = UV_TCP_REUSEPORT;
inline constexpr u32 k_udp_reuseport = UV_UDP_REUSEPORT;
inline constexpr bool k_has_reuseport = true;
#else
inline constexpr u32 k_tcp_reuseport = 0;
inline constexpr u32 k_udp_reuseport = 0;
inline constexpr bool k_has_reuseport = false;
#endif

#if UV_VERSION_HEX >= ((1 << 16) | (48 << 8))
inline constexpr u32 k_process_windows_file_path_exact_name = UV_PROCESS_WINDOWS_FILE_PATH_EXACT_NAME;
#else
inline constexpr u32 k_process_windows_file_path_exact_name = 0;
#endif

// ============================================================================
// Handle / stream / request concepts and casting helpers
// ============================================================================

template <typename T>
using bare_t = loia::remove_cv_t<loia::remove_reference_t<T>>;

template <typename T>
concept handle_like = is_one_of<bare_t<T>, uv_handle_t, uv_stream_t, uv_tcp_t, uv_pipe_t, uv_udp_t, uv_poll_t, uv_timer_t, uv_idle_t,
                                uv_prepare_t, uv_check_t, uv_process_t, uv_async_t>;

template <typename T>
concept stream_like = is_one_of<bare_t<T>, uv_stream_t, uv_tcp_t, uv_pipe_t>;

template <typename T>
concept req_like = is_one_of<bare_t<T>, uv_req_t, uv_fs_t, uv_work_t, uv_write_t, uv_udp_send_t, uv_connect_t>;

LIGHTER_UV_INLINE uv_loop_t &from_native_loop(void *native) noexcept {
    detail::check_assert(native != nullptr, "native EventLoop handle is null");
    return *static_cast<uv_loop_t *>(native);
}

LIGHTER_UV_INLINE const uv_loop_t &from_native_loop(const void *native) noexcept {
    detail::check_assert(native != nullptr, "native EventLoop handle is null");
    return *static_cast<const uv_loop_t *>(native);
}

template <handle_like H>
LIGHTER_UV_INLINE uv_handle_t *as_handle(H &handle) noexcept {
    if constexpr (loia::SameAs<bare_t<H>, uv_handle_t>) {
        return &handle;
    } else {
        return reinterpret_cast<uv_handle_t *>(&handle);
    }
}

template <handle_like H>
LIGHTER_UV_INLINE const uv_handle_t *as_handle(const H &handle) noexcept {
    if constexpr (loia::SameAs<bare_t<H>, uv_handle_t>) {
        return &handle;
    } else {
        return reinterpret_cast<const uv_handle_t *>(&handle);
    }
}

template <stream_like S>
LIGHTER_UV_INLINE uv_stream_t *as_stream(S &stream) noexcept {
    if constexpr (loia::SameAs<bare_t<S>, uv_stream_t>) {
        return &stream;
    } else {
        return reinterpret_cast<uv_stream_t *>(&stream);
    }
}

template <stream_like S>
LIGHTER_UV_INLINE const uv_stream_t *as_stream(const S &stream) noexcept {
    if constexpr (loia::SameAs<bare_t<S>, uv_stream_t>) {
        return &stream;
    } else {
        return reinterpret_cast<const uv_stream_t *>(&stream);
    }
}

template <typename StatusT>
LIGHTER_UV_INLINE Error status_to_error(StatusT status) noexcept {
    if (static_cast<i64>(status) < 0) {
        return Error(static_cast<i32>(status));
    }
    return {};
}

/// A native event worker whose startup can fail even in exception-free builds.
/// The owner must wake it before joining and releasing its event handles.
struct WorkerThread {
    constexpr WorkerThread() noexcept = default;
    WorkerThread(const WorkerThread &) = delete;
    WorkerThread &operator=(const WorkerThread &) = delete;

    inline ~WorkerThread() noexcept { detail::check_assert(!running, "WorkerThread destroyed while still running"); }

    template <auto Run, typename T>
    [[nodiscard]] inline Error start(T *arg) noexcept {
        detail::check_assert(!running, "WorkerThread already running");
        const auto status = ::uv_thread_create(&thread, [](void *ptr) { Run(static_cast<T *>(ptr)); }, arg);
        running = status == 0;
        return status_to_error(status);
    }

    inline void join() noexcept {
        if (!running) {
            return;
        }
        lighter::check(::uv_thread_join(&thread) == 0, "cannot join native event worker");
        running = false;
    }

private:
    uv_thread_t thread{};
    bool running = false;
};

// ============================================================================
// libuv handle, loop, stream, udp, process, net, fs, and sys wrappers
// ============================================================================

template <handle_like H>
LIGHTER_UV_INLINE bool is_active(const H &handle) noexcept {
    return ::uv_is_active(as_handle(handle)) != 0;
}

/// Whether the handle is referenced, i.e. currently counts as work that keeps
/// uv_run() from returning.
template <handle_like H>
LIGHTER_UV_INLINE bool has_ref(const H &handle) noexcept {
    return ::uv_has_ref(as_handle(handle)) != 0;
}

template <stream_like S>
LIGHTER_UV_INLINE bool is_readable(const S &stream) noexcept {
    return ::uv_is_readable(as_stream(stream)) != 0;
}

template <stream_like S>
LIGHTER_UV_INLINE bool is_writable(const S &stream) noexcept {
    return ::uv_is_writable(as_stream(stream)) != 0;
}

template <handle_like H>
LIGHTER_UV_INLINE bool is_closing(const H &handle) noexcept {
    return ::uv_is_closing(as_handle(handle)) != 0;
}

template <handle_like H>
LIGHTER_UV_INLINE void ref(H &handle) noexcept {
    ::uv_ref(as_handle(handle));
}

template <handle_like H>
LIGHTER_UV_INLINE void unref(H &handle) noexcept {
    ::uv_unref(as_handle(handle));
}

template <handle_like H>
LIGHTER_UV_INLINE void close(H &handle, uv_close_cb cb = nullptr) noexcept {
    ::uv_close(as_handle(handle), cb);
}

template <req_like R>
LIGHTER_UV_INLINE Error cancel(R &req) noexcept {
    return status_to_error(::uv_cancel(reinterpret_cast<uv_req_t *>(&req)));
}

LIGHTER_UV_INLINE Error loop_init(uv_loop_t &loop) noexcept { return status_to_error(::uv_loop_init(&loop)); }

LIGHTER_UV_INLINE Error loop_close(uv_loop_t &loop) noexcept { return status_to_error(::uv_loop_close(&loop)); }

LIGHTER_UV_INLINE i32 run(uv_loop_t &loop, uv_run_mode mode) noexcept { return ::uv_run(&loop, mode); }

LIGHTER_UV_INLINE void stop(uv_loop_t &loop) noexcept { ::uv_stop(&loop); }

LIGHTER_UV_INLINE void walk(uv_loop_t &loop, uv_walk_cb cb, void *arg) noexcept {
    detail::check_assert(cb != nullptr, "uv::walk callback is null");
    ::uv_walk(&loop, cb, arg);
}

LIGHTER_UV_INLINE void idle_init(uv_loop_t &loop, uv_idle_t &handle) noexcept { [[maybe_unused]] i32 rc = ::uv_idle_init(&loop, &handle); }

LIGHTER_UV_INLINE void idle_start(uv_idle_t &handle, uv_idle_cb cb) noexcept {
    detail::check_assert(cb != nullptr, "uv::idle_start callback is null");
    [[maybe_unused]] i32 rc = ::uv_idle_start(&handle, cb);
}

LIGHTER_UV_INLINE void idle_stop(uv_idle_t &handle) noexcept { [[maybe_unused]] i32 rc = ::uv_idle_stop(&handle); }

LIGHTER_UV_INLINE void async_init(uv_loop_t &loop, uv_async_t &handle, uv_async_cb cb) noexcept {
    const i32 rc = ::uv_async_init(&loop, &handle, cb);
    lighter::check(rc == 0, "uv_async_init failed");
}

LIGHTER_UV_INLINE void async_send(uv_async_t &handle) noexcept {
    const i32 rc = ::uv_async_send(&handle);
    lighter::check(rc == 0, "uv_async_send failed");
}

LIGHTER_UV_INLINE void prepare_init(uv_loop_t &loop, uv_prepare_t &handle) noexcept {
    [[maybe_unused]] i32 rc = ::uv_prepare_init(&loop, &handle);
}

LIGHTER_UV_INLINE void prepare_start(uv_prepare_t &handle, uv_prepare_cb cb) noexcept {
    detail::check_assert(cb != nullptr, "uv::prepare_start callback is null");
    [[maybe_unused]] i32 rc = ::uv_prepare_start(&handle, cb);
}

LIGHTER_UV_INLINE void prepare_stop(uv_prepare_t &handle) noexcept { [[maybe_unused]] i32 rc = ::uv_prepare_stop(&handle); }

LIGHTER_UV_INLINE void check_init(uv_loop_t &loop, uv_check_t &handle) noexcept {
    [[maybe_unused]] i32 rc = ::uv_check_init(&loop, &handle);
}

LIGHTER_UV_INLINE void check_start(uv_check_t &handle, uv_check_cb cb) noexcept {
    detail::check_assert(cb != nullptr, "uv::check_start callback is null");
    [[maybe_unused]] i32 rc = ::uv_check_start(&handle, cb);
}

LIGHTER_UV_INLINE void check_stop(uv_check_t &handle) noexcept { [[maybe_unused]] i32 rc = ::uv_check_stop(&handle); }

LIGHTER_UV_INLINE void timer_init(uv_loop_t &loop, uv_timer_t &handle) noexcept {
    [[maybe_unused]] i32 rc = ::uv_timer_init(&loop, &handle);
}

LIGHTER_UV_INLINE void timer_start(uv_timer_t &handle, uv_timer_cb cb, u64 timeout, u64 repeat) noexcept {
    detail::check_assert(cb != nullptr && !is_closing(handle), "uv::timer_start invalid state");
    [[maybe_unused]] i32 rc = ::uv_timer_start(&handle, cb, timeout, repeat);
}

LIGHTER_UV_INLINE void timer_stop(uv_timer_t &handle) noexcept { [[maybe_unused]] i32 rc = ::uv_timer_stop(&handle); }

LIGHTER_UV_INLINE Error poll_init_socket(uv_loop_t &loop, uv_poll_t &handle, uv_os_sock_t socket) noexcept {
    return status_to_error(::uv_poll_init_socket(&loop, &handle, socket));
}

LIGHTER_UV_INLINE Error poll_start(uv_poll_t &handle, i32 events, uv_poll_cb cb) noexcept {
    detail::check_assert(cb != nullptr, "uv::poll_start callback is null");
    return status_to_error(::uv_poll_start(&handle, events, cb));
}

LIGHTER_UV_INLINE Error poll_stop(uv_poll_t &handle) noexcept { return status_to_error(::uv_poll_stop(&handle)); }

LIGHTER_UV_INLINE Error queue_work(uv_loop_t &loop, uv_work_t &req, uv_work_cb work_cb, uv_after_work_cb after_work_cb) noexcept {
    detail::check_assert(work_cb != nullptr, "uv::queue_work callback is null");
    return status_to_error(::uv_queue_work(&loop, &req, work_cb, after_work_cb));
}

template <stream_like S>
LIGHTER_UV_INLINE Error read_start(S &stream, uv_alloc_cb alloc_cb, uv_read_cb read_cb) noexcept {
    detail::check_assert(alloc_cb != nullptr, "uv::read_start alloc_cb is null");
    detail::check_assert(read_cb != nullptr, "uv::read_start read_cb is null");
    return status_to_error(::uv_read_start(as_stream(stream), alloc_cb, read_cb));
}

template <stream_like S>
LIGHTER_UV_INLINE void read_stop(S &stream) noexcept {
    [[maybe_unused]] i32 rc = ::uv_read_stop(as_stream(stream));
}

template <stream_like S>
LIGHTER_UV_INLINE Error write(uv_write_t &req, S &stream, loia::Span<const uv_buf_t> bufs, uv_write_cb cb) noexcept {
    detail::check_assert(!bufs.empty(), "uv::write requires non-empty buffers");
    return status_to_error(::uv_write(&req, as_stream(stream), bufs.data(), static_cast<u32>(bufs.size()), cb));
}

template <stream_like Server, stream_like Client>
LIGHTER_UV_INLINE Error accept(Server &server, Client &client) noexcept {
    return status_to_error(::uv_accept(as_stream(server), as_stream(client)));
}

template <stream_like S>
LIGHTER_UV_INLINE Error listen(S &stream, i32 backlog, uv_connection_cb cb) noexcept {
    detail::check_assert(cb != nullptr, "uv::listen callback is null");
    return status_to_error(::uv_listen(as_stream(stream), backlog, cb));
}

LIGHTER_UV_INLINE Error pipe_init(uv_loop_t &loop, uv_pipe_t &handle, i32 ipc) noexcept {
    return status_to_error(::uv_pipe_init(&loop, &handle, ipc));
}

LIGHTER_UV_INLINE Error pipe_open(uv_pipe_t &handle, uv_file fd) noexcept { return status_to_error(::uv_pipe_open(&handle, fd)); }

LIGHTER_UV_INLINE Error pipe_bind2(uv_pipe_t &handle, const char *name, usize namelen, u32 flags) noexcept {
    detail::check_assert(name != nullptr && namelen > 0, "uv::pipe_bind2 invalid name");
    return status_to_error(::uv_pipe_bind2(&handle, name, namelen, flags));
}

LIGHTER_UV_INLINE Error pipe_connect2(uv_connect_t &req, uv_pipe_t &handle, const char *name, usize namelen, u32 flags,
                                      uv_connect_cb cb) noexcept {
    detail::check_assert(cb != nullptr && name != nullptr && namelen > 0, "uv::pipe_connect2 invalid arguments");
    return status_to_error(::uv_pipe_connect2(&req, &handle, name, namelen, flags, cb));
}

LIGHTER_UV_INLINE Error tcp_init(uv_loop_t &loop, uv_tcp_t &handle) noexcept { return status_to_error(::uv_tcp_init(&loop, &handle)); }

LIGHTER_UV_INLINE Error tcp_open(uv_tcp_t &handle, uv_os_sock_t sock) noexcept { return status_to_error(::uv_tcp_open(&handle, sock)); }

LIGHTER_UV_INLINE Error tcp_nodelay(uv_tcp_t &handle, bool enable) noexcept {
    return status_to_error(::uv_tcp_nodelay(&handle, enable ? 1 : 0));
}

LIGHTER_UV_INLINE Error tcp_bind(uv_tcp_t &handle, const sockaddr *addr, u32 flags) noexcept {
    detail::check_assert(addr != nullptr, "uv::tcp_bind addr is null");
    return status_to_error(::uv_tcp_bind(&handle, addr, flags));
}

LIGHTER_UV_INLINE Error tcp_connect(uv_connect_t &req, uv_tcp_t &handle, const sockaddr *addr, uv_connect_cb cb) noexcept {
    detail::check_assert(addr != nullptr && cb != nullptr, "uv::tcp_connect invalid arguments");
    return status_to_error(::uv_tcp_connect(&req, &handle, addr, cb));
}

template <stream_like S>
LIGHTER_UV_INLINE Result<usize> try_write(S &stream, loia::Span<const uv_buf_t> bufs) noexcept {
    detail::check_assert(!bufs.empty(), "uv::try_write requires non-empty buffers");
    const i32 rc = ::uv_try_write(as_stream(stream), bufs.data(), static_cast<u32>(bufs.size()));
    if (rc < 0) {
        return outcome_error(Error(rc));
    }
    return static_cast<usize>(rc);
}

/// Bytes queued by uv_write() that the kernel has not accepted yet.
template <stream_like S>
LIGHTER_UV_INLINE usize stream_write_queue_size(const S &stream) noexcept {
    return ::uv_stream_get_write_queue_size(as_stream(stream));
}

template <stream_like S>
LIGHTER_UV_INLINE Error stream_set_blocking(S &stream, bool enabled) noexcept {
    return status_to_error(::uv_stream_set_blocking(as_stream(stream), enabled ? 1 : 0));
}

LIGHTER_UV_INLINE Error udp_init(uv_loop_t &loop, uv_udp_t &handle) noexcept { return status_to_error(::uv_udp_init(&loop, &handle)); }

LIGHTER_UV_INLINE Error udp_init_ex(uv_loop_t &loop, uv_udp_t &handle, u32 flags) noexcept {
    return status_to_error(::uv_udp_init_ex(&loop, &handle, flags));
}

LIGHTER_UV_INLINE Error udp_open(uv_udp_t &handle, uv_os_sock_t sock) noexcept { return status_to_error(::uv_udp_open(&handle, sock)); }

LIGHTER_UV_INLINE Error udp_bind(uv_udp_t &handle, const sockaddr *addr, u32 flags) noexcept {
    detail::check_assert(addr != nullptr, "uv::udp_bind addr is null");
    return status_to_error(::uv_udp_bind(&handle, addr, flags));
}

LIGHTER_UV_INLINE Error udp_connect(uv_udp_t &handle, const sockaddr *addr) noexcept {
    return status_to_error(::uv_udp_connect(&handle, addr));
}

LIGHTER_UV_INLINE Error udp_recv_start(uv_udp_t &handle, uv_alloc_cb alloc_cb, uv_udp_recv_cb recv_cb) noexcept {
    detail::check_assert(alloc_cb != nullptr && recv_cb != nullptr, "uv::udp_recv_start invalid callbacks");
    return status_to_error(::uv_udp_recv_start(&handle, alloc_cb, recv_cb));
}

LIGHTER_UV_INLINE void udp_recv_stop(uv_udp_t &handle) noexcept {
    detail::check_assert(handle.type == UV_UDP, "uv::udp_recv_stop requires UV_UDP handle");
    ::uv_udp_recv_stop(&handle);
}

LIGHTER_UV_INLINE Error udp_send(uv_udp_send_t &req, uv_udp_t &handle, loia::Span<const uv_buf_t> bufs, const sockaddr *addr,
                                 uv_udp_send_cb cb) noexcept {
    detail::check_assert(!bufs.empty(), "uv::udp_send requires non-empty buffers");
    return status_to_error(::uv_udp_send(&req, &handle, bufs.data(), static_cast<u32>(bufs.size()), addr, cb));
}

LIGHTER_UV_INLINE Result<usize> udp_try_send(uv_udp_t &handle, loia::Span<const uv_buf_t> bufs, const sockaddr *addr) noexcept {
    detail::check_assert(!bufs.empty(), "uv::udp_try_send requires non-empty buffers");
    const i32 rc = ::uv_udp_try_send(&handle, bufs.data(), static_cast<u32>(bufs.size()), addr);
    if (rc < 0) {
        return outcome_error(Error(rc));
    }
    return static_cast<usize>(rc);
}

LIGHTER_UV_INLINE Error udp_getsockname(const uv_udp_t &handle, sockaddr &name, i32 &namelen) noexcept {
    return status_to_error(::uv_udp_getsockname(&handle, &name, &namelen));
}

LIGHTER_UV_INLINE Error udp_getpeername(const uv_udp_t &handle, sockaddr &name, i32 &namelen) noexcept {
    return status_to_error(::uv_udp_getpeername(&handle, &name, &namelen));
}

LIGHTER_UV_INLINE Error udp_set_membership(uv_udp_t &handle, const char *multicast_addr, const char *interface_addr,
                                           uv_membership membership) noexcept {
    return status_to_error(::uv_udp_set_membership(&handle, multicast_addr, interface_addr, membership));
}

LIGHTER_UV_INLINE Error udp_set_source_membership(uv_udp_t &handle, const char *multicast_addr, const char *interface_addr,
                                                  const char *source_addr, uv_membership membership) noexcept {
    return status_to_error(::uv_udp_set_source_membership(&handle, multicast_addr, interface_addr, source_addr, membership));
}

LIGHTER_UV_INLINE Error udp_set_multicast_loop(uv_udp_t &handle, bool on) noexcept {
    return status_to_error(::uv_udp_set_multicast_loop(&handle, on ? 1 : 0));
}

LIGHTER_UV_INLINE Error udp_set_multicast_ttl(uv_udp_t &handle, i32 ttl) noexcept {
    return status_to_error(::uv_udp_set_multicast_ttl(&handle, ttl));
}

LIGHTER_UV_INLINE Error udp_set_multicast_interface(uv_udp_t &handle, const char *interface_addr) noexcept {
    return status_to_error(::uv_udp_set_multicast_interface(&handle, interface_addr));
}

LIGHTER_UV_INLINE Error udp_set_broadcast(uv_udp_t &handle, bool on) noexcept {
    return status_to_error(::uv_udp_set_broadcast(&handle, on ? 1 : 0));
}

LIGHTER_UV_INLINE Error udp_set_ttl(uv_udp_t &handle, i32 ttl) noexcept { return status_to_error(::uv_udp_set_ttl(&handle, ttl)); }

LIGHTER_UV_INLINE bool udp_using_recvmmsg(const uv_udp_t &handle) noexcept { return ::uv_udp_using_recvmmsg(&handle) != 0; }

LIGHTER_UV_INLINE usize udp_get_send_queue_size(const uv_udp_t &handle) noexcept { return ::uv_udp_get_send_queue_size(&handle); }

LIGHTER_UV_INLINE usize udp_get_send_queue_count(const uv_udp_t &handle) noexcept { return ::uv_udp_get_send_queue_count(&handle); }

/// uv_spawn internally registers a SIGCHLD handler in a process-global
/// red-black tree that is NOT thread-safe. Serialise all spawn calls
/// so that concurrent Event-loops on different threads do not race.
Error spawn(uv_loop_t &loop, uv_process_t &process, const uv_process_options_t &options) noexcept;

LIGHTER_UV_INLINE Error process_kill(uv_process_t &process, i32 signum) noexcept {
    return status_to_error(::uv_process_kill(&process, signum));
}

LIGHTER_UV_INLINE uv_buf_t buf_init(char *base, u32 len) noexcept { return ::uv_buf_init(base, len); }

LIGHTER_UV_INLINE Error ip4_addr(const char *ip, i32 port, sockaddr_in &out) noexcept {
    detail::check_assert(ip != nullptr, "uv::ip4_addr ip is null");
    return status_to_error(::uv_ip4_addr(ip, port, &out));
}

LIGHTER_UV_INLINE Error ip6_addr(const char *ip, i32 port, sockaddr_in6 &out) noexcept {
    detail::check_assert(ip != nullptr, "uv::ip6_addr ip is null");
    return status_to_error(::uv_ip6_addr(ip, port, &out));
}

LIGHTER_UV_INLINE Error ip4_name(const sockaddr_in &src, char *dst, usize size) noexcept {
    detail::check_assert(dst != nullptr && size > 0, "uv::ip4_name invalid buffer");
    return status_to_error(::uv_ip4_name(&src, dst, size));
}

LIGHTER_UV_INLINE Error ip6_name(const sockaddr_in6 &src, char *dst, usize size) noexcept {
    detail::check_assert(dst != nullptr && size > 0, "uv::ip6_name invalid buffer");
    return status_to_error(::uv_ip6_name(&src, dst, size));
}

LIGHTER_UV_INLINE loia::StrView strerror(i32 code) noexcept {
    const char *msg = ::uv_strerror(code);
    return msg == nullptr ? loia::StrView{} : loia::StrView(msg);
}

LIGHTER_UV_INLINE void fs_req_cleanup(uv_fs_t &req) noexcept { ::uv_fs_req_cleanup(&req); }

LIGHTER_UV_INLINE Error fs_unlink(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_unlink path is null");
    return status_to_error(::uv_fs_unlink(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_mkdir(uv_loop_t &loop, uv_fs_t &req, const char *path, i32 mode, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_mkdir path is null");
    return status_to_error(::uv_fs_mkdir(&loop, &req, path, mode, cb));
}

LIGHTER_UV_INLINE Error fs_stat(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_stat path is null");
    return status_to_error(::uv_fs_stat(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_copyfile(uv_loop_t &loop, uv_fs_t &req, const char *path, const char *new_path, i32 flags,
                                    uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr && new_path != nullptr, "uv::fs_copyfile null path");
    return status_to_error(::uv_fs_copyfile(&loop, &req, path, new_path, flags, cb));
}

LIGHTER_UV_INLINE Error fs_mkdtemp(uv_loop_t &loop, uv_fs_t &req, const char *tpl, uv_fs_cb cb) noexcept {
    detail::check_assert(tpl != nullptr, "uv::fs_mkdtemp tpl is null");
    return status_to_error(::uv_fs_mkdtemp(&loop, &req, tpl, cb));
}

LIGHTER_UV_INLINE Error fs_mkstemp(uv_loop_t &loop, uv_fs_t &req, const char *tpl, uv_fs_cb cb) noexcept {
    detail::check_assert(tpl != nullptr, "uv::fs_mkstemp tpl is null");
    return status_to_error(::uv_fs_mkstemp(&loop, &req, tpl, cb));
}

LIGHTER_UV_INLINE Error fs_rmdir(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_rmdir path is null");
    return status_to_error(::uv_fs_rmdir(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_scandir(uv_loop_t &loop, uv_fs_t &req, const char *path, i32 flags, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_scandir path is null");
    return status_to_error(::uv_fs_scandir(&loop, &req, path, flags, cb));
}

LIGHTER_UV_INLINE Error fs_scandir_next(uv_fs_t &req, uv_dirent_t &ent) noexcept { return Error(::uv_fs_scandir_next(&req, &ent)); }

LIGHTER_UV_INLINE Error fs_opendir(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_opendir path is null");
    return status_to_error(::uv_fs_opendir(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_readdir(uv_loop_t &loop, uv_fs_t &req, uv_dir_t &dir, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_readdir(&loop, &req, &dir, cb));
}

LIGHTER_UV_INLINE Error fs_closedir(uv_loop_t &loop, uv_fs_t &req, uv_dir_t &dir, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_closedir(&loop, &req, &dir, cb));
}

LIGHTER_UV_INLINE Error fs_fstat(uv_loop_t &loop, uv_fs_t &req, uv_file file, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_fstat(&loop, &req, file, cb));
}

LIGHTER_UV_INLINE Error fs_lstat(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_lstat path is null");
    return status_to_error(::uv_fs_lstat(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_rename(uv_loop_t &loop, uv_fs_t &req, const char *path, const char *new_path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr && new_path != nullptr, "uv::fs_rename null path");
    return status_to_error(::uv_fs_rename(&loop, &req, path, new_path, cb));
}

LIGHTER_UV_INLINE Error fs_fsync(uv_loop_t &loop, uv_fs_t &req, uv_file file, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_fsync(&loop, &req, file, cb));
}

LIGHTER_UV_INLINE Error fs_fdatasync(uv_loop_t &loop, uv_fs_t &req, uv_file file, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_fdatasync(&loop, &req, file, cb));
}

LIGHTER_UV_INLINE Error fs_ftruncate(uv_loop_t &loop, uv_fs_t &req, uv_file file, i64 off, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_ftruncate(&loop, &req, file, off, cb));
}

LIGHTER_UV_INLINE Error fs_sendfile(uv_loop_t &loop, uv_fs_t &req, uv_file out_file, uv_file in_file, i64 in_offset, usize length,
                                    uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_sendfile(&loop, &req, out_file, in_file, in_offset, length, cb));
}

LIGHTER_UV_INLINE Error fs_access(uv_loop_t &loop, uv_fs_t &req, const char *path, i32 mode, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_access path is null");
    return status_to_error(::uv_fs_access(&loop, &req, path, mode, cb));
}

LIGHTER_UV_INLINE Error fs_chmod(uv_loop_t &loop, uv_fs_t &req, const char *path, i32 mode, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_chmod path is null");
    return status_to_error(::uv_fs_chmod(&loop, &req, path, mode, cb));
}

LIGHTER_UV_INLINE Error fs_utime(uv_loop_t &loop, uv_fs_t &req, const char *path, f64 atime, f64 mtime, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_utime path is null");
    return status_to_error(::uv_fs_utime(&loop, &req, path, atime, mtime, cb));
}

LIGHTER_UV_INLINE Error fs_futime(uv_loop_t &loop, uv_fs_t &req, uv_file file, f64 atime, f64 mtime, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_futime(&loop, &req, file, atime, mtime, cb));
}

LIGHTER_UV_INLINE Error fs_lutime(uv_loop_t &loop, uv_fs_t &req, const char *path, f64 atime, f64 mtime, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_lutime path is null");
    return status_to_error(::uv_fs_lutime(&loop, &req, path, atime, mtime, cb));
}

LIGHTER_UV_INLINE Error fs_link(uv_loop_t &loop, uv_fs_t &req, const char *path, const char *new_path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr && new_path != nullptr, "uv::fs_link null path");
    return status_to_error(::uv_fs_link(&loop, &req, path, new_path, cb));
}

LIGHTER_UV_INLINE Error fs_symlink(uv_loop_t &loop, uv_fs_t &req, const char *path, const char *new_path, i32 flags, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr && new_path != nullptr, "uv::fs_symlink null path");
    return status_to_error(::uv_fs_symlink(&loop, &req, path, new_path, flags, cb));
}

LIGHTER_UV_INLINE Error fs_readlink(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_readlink path is null");
    return status_to_error(::uv_fs_readlink(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_realpath(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_realpath path is null");
    return status_to_error(::uv_fs_realpath(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_fchmod(uv_loop_t &loop, uv_fs_t &req, uv_file file, i32 mode, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_fchmod(&loop, &req, file, mode, cb));
}

LIGHTER_UV_INLINE Error fs_chown(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_uid_t uid, uv_gid_t gid, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_chown path is null");
    return status_to_error(::uv_fs_chown(&loop, &req, path, uid, gid, cb));
}

LIGHTER_UV_INLINE Error fs_fchown(uv_loop_t &loop, uv_fs_t &req, uv_file file, uv_uid_t uid, uv_gid_t gid, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_fchown(&loop, &req, file, uid, gid, cb));
}

LIGHTER_UV_INLINE Error fs_lchown(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_uid_t uid, uv_gid_t gid, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_lchown path is null");
    return status_to_error(::uv_fs_lchown(&loop, &req, path, uid, gid, cb));
}

LIGHTER_UV_INLINE Error fs_statfs(uv_loop_t &loop, uv_fs_t &req, const char *path, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_statfs path is null");
    return status_to_error(::uv_fs_statfs(&loop, &req, path, cb));
}

LIGHTER_UV_INLINE Error fs_open(uv_loop_t &loop, uv_fs_t &req, const char *path, i32 flags, i32 mode, uv_fs_cb cb) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_open path is null");
    return status_to_error(::uv_fs_open(&loop, &req, path, flags, mode, cb));
}

LIGHTER_UV_INLINE Error fs_read(uv_loop_t &loop, uv_fs_t &req, uv_file file, const uv_buf_t bufs[], u32 nbufs, i64 offset,
                                uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_read(&loop, &req, file, bufs, nbufs, offset, cb));
}

LIGHTER_UV_INLINE Error fs_write(uv_loop_t &loop, uv_fs_t &req, uv_file file, const uv_buf_t bufs[], u32 nbufs, i64 offset,
                                 uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_write(&loop, &req, file, bufs, nbufs, offset, cb));
}

LIGHTER_UV_INLINE Error fs_close(uv_loop_t &loop, uv_fs_t &req, uv_file file, uv_fs_cb cb) noexcept {
    return status_to_error(::uv_fs_close(&loop, &req, file, cb));
}

// --- System / OS utility wrappers ---

LIGHTER_UV_INLINE Error resident_set_memory(usize &rss) noexcept { return status_to_error(::uv_resident_set_memory(&rss)); }

LIGHTER_UV_INLINE Error getrusage(uv_rusage_t &usage) noexcept { return status_to_error(::uv_getrusage(&usage)); }

LIGHTER_UV_INLINE Error cpu_info(uv_cpu_info_t *&infos, i32 &count) noexcept { return status_to_error(::uv_cpu_info(&infos, &count)); }

LIGHTER_UV_INLINE void free_cpu_info(uv_cpu_info_t *infos, i32 count) noexcept { ::uv_free_cpu_info(infos, count); }

LIGHTER_UV_INLINE Error os_uname(uv_utsname_t &buf) noexcept { return status_to_error(::uv_os_uname(&buf)); }

LIGHTER_UV_INLINE Error os_gethostname(char *buf, usize &size) noexcept {
    detail::check_assert(buf != nullptr, "uv::os_gethostname buf is null");
    return status_to_error(::uv_os_gethostname(buf, &size));
}

LIGHTER_UV_INLINE Error uptime(f64 &value) noexcept { return status_to_error(::uv_uptime(&value)); }

LIGHTER_UV_INLINE Error os_homedir(char *buf, usize &size) noexcept {
    detail::check_assert(buf != nullptr, "uv::os_homedir buf is null");
    return status_to_error(::uv_os_homedir(buf, &size));
}

LIGHTER_UV_INLINE Error os_tmpdir(char *buf, usize &size) noexcept {
    detail::check_assert(buf != nullptr, "uv::os_tmpdir buf is null");
    return status_to_error(::uv_os_tmpdir(buf, &size));
}

LIGHTER_UV_INLINE Error os_environ(uv_env_item_t *&items, i32 &count) noexcept { return status_to_error(::uv_os_environ(&items, &count)); }

LIGHTER_UV_INLINE void os_free_environ(uv_env_item_t *items, i32 count) noexcept { ::uv_os_free_environ(items, count); }

LIGHTER_UV_INLINE Error os_getpriority(uv_pid_t pid, i32 &priority) noexcept {
    return status_to_error(::uv_os_getpriority(pid, &priority));
}

LIGHTER_UV_INLINE Error os_setpriority(uv_pid_t pid, i32 priority) noexcept { return status_to_error(::uv_os_setpriority(pid, priority)); }

LIGHTER_UV_INLINE uv_pid_t os_getpid() noexcept { return ::uv_os_getpid(); }

LIGHTER_UV_INLINE u64 get_total_memory() noexcept { return ::uv_get_total_memory(); }

LIGHTER_UV_INLINE u64 get_free_memory() noexcept { return ::uv_get_free_memory(); }

LIGHTER_UV_INLINE u64 get_available_memory() noexcept { return ::uv_get_available_memory(); }

LIGHTER_UV_INLINE u64 get_constrained_memory() noexcept { return ::uv_get_constrained_memory(); }

LIGHTER_UV_INLINE u32 available_parallelism() noexcept { return ::uv_available_parallelism(); }

// --- Synchronous fs wrappers (no Event loop needed) ---

LIGHTER_UV_INLINE i32 fs_open_sync(uv_fs_t &req, const char *path, i32 flags, i32 mode) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_open_sync path is null");
    return ::uv_fs_open(nullptr, &req, path, flags, mode, nullptr);
}

LIGHTER_UV_INLINE i32 fs_read_sync(uv_fs_t &req, uv_file file, const uv_buf_t bufs[], u32 nbufs, i64 offset) noexcept {
    return ::uv_fs_read(nullptr, &req, file, bufs, nbufs, offset, nullptr);
}

LIGHTER_UV_INLINE i32 fs_write_sync(uv_fs_t &req, uv_file file, const uv_buf_t bufs[], u32 nbufs, i64 offset) noexcept {
    return ::uv_fs_write(nullptr, &req, file, bufs, nbufs, offset, nullptr);
}

LIGHTER_UV_INLINE i32 fs_close_sync(uv_fs_t &req, uv_file file) noexcept { return ::uv_fs_close(nullptr, &req, file, nullptr); }

LIGHTER_UV_INLINE i32 fs_unlink_sync(uv_fs_t &req, const char *path) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_unlink_sync path is null");
    return ::uv_fs_unlink(nullptr, &req, path, nullptr);
}

LIGHTER_UV_INLINE i32 fs_rmdir_sync(uv_fs_t &req, const char *path) noexcept {
    detail::check_assert(path != nullptr, "uv::fs_rmdir_sync path is null");
    return ::uv_fs_rmdir(nullptr, &req, path, nullptr);
}

LIGHTER_UV_INLINE i32 fs_closedir_sync(uv_fs_t &req, uv_dir_t &dir) noexcept { return ::uv_fs_closedir(nullptr, &req, &dir, nullptr); }

// ============================================================================
// Address resolution & handle lifecycle
// ============================================================================

struct ResolvedAddr {
    sockaddr_storage storage{};
    i32 family = k_af_unspec;
};

inline Result<ResolvedAddr> resolve_addr(loia::StrView host, i32 port) noexcept {
    loia::String host_storage(host);
    ResolvedAddr out{};

    auto &out6 = *reinterpret_cast<sockaddr_in6 *>(&out.storage);
    auto err6 = uv::ip6_addr(host_storage.c_str(), port, out6);
    if (!err6) {
        out.family = k_af_inet6;
        return out;
    }

    auto &out4 = *reinterpret_cast<sockaddr_in *>(&out.storage);
    auto err4 = uv::ip4_addr(host_storage.c_str(), port, out4);
    if (!err4) {
        out.family = k_af_inet;
        return out;
    }

    return outcome_error(Error::k_invalid_argument);
}

/// Tracks handles that were force-closed during EventLoop teardown.
///
/// Storage is thread-local (defined out-of-line in uv_internal.cpp) because
/// libuv handles are thread-affine and a single thread may create and tear
/// down multiple loops sequentially.
struct LoopCloseFallback {
    using deleter = void (*)(const uv_handle_t *handle) noexcept;

    /// Close callback of the teardown force-close. Frees a wrapper whose owner
    /// was already destroyed while the close was in flight; otherwise records
    /// the handle for a later take().
    static void mark(const uv_handle_t *handle) noexcept;

    static bool take(const uv_handle_t *handle) noexcept;

    /// Hands a wrapper whose handle is still closing to mark(), which frees it
    /// once libuv no longer uses the handle.
    static void adopt(const uv_handle_t *handle, deleter release) noexcept;
};

template <typename Derived, typename Handle>
struct UniqueHandleImpl {
protected:
    constexpr UniqueHandleImpl() noexcept = default;
    constexpr ~UniqueHandleImpl() noexcept = default;

public:
    using pointer = UniqueHandle<Derived>;

    [[nodiscard]] inline bool initialized() const noexcept {
        auto *self = static_cast<const Derived *>(this);
        auto *h = uv::as_handle(self->handle);
        return h->loop != nullptr && h->type != UV_UNKNOWN_HANDLE;
    }

    [[nodiscard]] static inline pointer make() {
        auto self = pointer(new Derived());
        auto *h = uv::as_handle(self->handle);
        *h = {};
        h->data = self.get();
        return self;
    }

    /// Closes the handle while the owner keeps the wrapper, e.g. to abort a
    /// write libuv cannot cancel. Every later libuv call on the handle fails;
    /// destroy() still runs as usual and frees the wrapper once the close has
    /// completed. Does nothing if the handle is already closing.
    inline void close_early() noexcept {
        auto *self = static_cast<Derived *>(this);
        auto &h = self->handle;
        if (!self->initialized() || uv::is_closing(h)) {
            return;
        }

        early_close = EarlyClose::CLOSING;
        h.data = self;
        uv::close(h, [](uv_handle_t *handle) {
            auto *self = static_cast<Derived *>(handle->data);
            if (self->early_close == EarlyClose::ORPHANED) {
                delete self;
                return;
            }
            self->early_close = EarlyClose::CLOSED;
        });
    }

    /// Releases the wrapper around a libuv handle.
    static inline void destroy(Derived *self) noexcept {
        if (!self) {
            return;
        }

        if (!self->initialized()) {
            delete self;
            return;
        }

        auto &h = self->handle;
        h.data = self;
        if (self->early_close != EarlyClose::NONE) {
            if (self->early_close == EarlyClose::CLOSED) {
                delete self;
            } else {
                self->early_close = EarlyClose::ORPHANED;
            }
            return;
        }

        if (uv::is_closing(h)) {
            if (uv::LoopCloseFallback::take(uv::as_handle(h))) {
                delete self;
                return;
            }

            uv::LoopCloseFallback::adopt(uv::as_handle(h),
                                         [](const uv_handle_t *handle) noexcept { delete static_cast<Derived *>(handle->data); });
            return;
        }

        if constexpr (requires(Derived &d) { d.abort_waiters(); }) {
            self->abort_waiters();
        }

        uv::close(h, [](uv_handle_t *handle) {
            auto *self = static_cast<Derived *>(handle->data);
            delete self;
        });
    }

private:
    enum class EarlyClose : u8 {
        NONE,
        CLOSING,
        CLOSED,
        ORPHANED,
    };

    EarlyClose early_close = EarlyClose::NONE;
};

template <typename Derived, typename Handle>
using handle = UniqueHandleImpl<Derived, Handle>;

}} // namespace lighter::uv

#undef LIGHTER_UV_INLINE
