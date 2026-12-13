module;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif
#include <uv.h>

module lighter.async;

import :native;
import lighter.internal.uv;
import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

namespace lighter {

// ============================================================================
// Filesystem operations
// ============================================================================

namespace {

template <typename Populate, typename FsResult>
concept fs_result_populator = loia::is_move_constructible_v<Populate> && requires(Populate &populate, uv_fs_t &req) {
    { populate(req) } -> loia::ConvertibleTo<Result<FsResult>>;
};

/// Release hook for operations whose success acquires nothing.
struct NoRelease {
    void operator()(uv_fs_t &) const noexcept {}
};

template <typename FsResult, fs_result_populator<FsResult> Populate, typename Release = NoRelease>
struct FsOp : detail::AwaitOp<FsOp<FsResult, Populate, Release>> {
    using promise_t = Task<FsResult, Error>::promise_type;

    uv_fs_t req = {};
    Populate populate;
    // Undoes what a successful request acquired (fd, temp file, uv_dir_t)
    // when nobody is left to receive the result.
    Release release;
    Result<FsResult> out = outcome_error(Error());

    FsOp(Populate &&populate, Release &&release) : populate(loia::move(populate)), release(loia::move(release)) {}

    static void on_cancel(IoOp *op) {
        auto *self = static_cast<FsOp *>(op);
        uv::cancel(self->req);
    }

    inline bool await_ready() const noexcept { return false; }

    CoroutineHandle<> await_suspend(CoroutineHandle<promise_t> waiting, SourceLocation loc = SourceLocation::current()) noexcept {
        return this->attach(waiting.promise(), loc);
    }

    Result<FsResult> await_resume() noexcept { return loia::move(out); }
};

static fs::Dirent::Type map_dirent(uv_dirent_type_t t) {
    switch (t) {
        case UV_DIRENT_FILE: return fs::Dirent::Type::FILE;
        case UV_DIRENT_DIR: return fs::Dirent::Type::DIR;
        case UV_DIRENT_LINK: return fs::Dirent::Type::LINK;
        case UV_DIRENT_FIFO: return fs::Dirent::Type::FIFO;
        case UV_DIRENT_SOCKET: return fs::Dirent::Type::SOCKET;
        case UV_DIRENT_CHAR: return fs::Dirent::Type::CHAR_DEVICE;
        case UV_DIRENT_BLOCK: return fs::Dirent::Type::BLOCK_DEVICE;
        default: return fs::Dirent::Type::UNKNOWN;
    }
}

static i32 to_uv_copyfile_flags(const fs::CopyfileOptions &options) {
    i32 flags = 0;
    if (options.excl) flags |= uv::k_fs_copyfile_excl;
    if (options.clone) flags |= uv::k_fs_copyfile_ficlone;
    if (options.clone_force) flags |= uv::k_fs_copyfile_ficlone_force;
    return flags;
}

template <typename Result, typename Submit, fs_result_populator<Result> Populate, typename Release = NoRelease>
static Task<Result, Error> run_fs(Submit submit, Populate populate, EventLoop &loop, Release release = {}) {
    using Op = FsOp<Result, Populate, Release>;
    Op op{loia::move(populate), loia::move(release)};

    auto after_cb = [](uv_fs_t *req) {
        auto *h = static_cast<Op *>(req->data);
        detail::check_assert(h != nullptr, "h != nullptr");

        h->mark_cancelled_if(req->result);

        if (req->result < 0) {
            h->out = outcome_error(uv::status_to_error(req->result));
        } else if (h->is_cancelled()) {
            // uv_cancel() lost the race: the request already ran to
            // completion, but the op is CANCELLED and its result will be
            // dropped. Release what it acquired instead of leaking it.
            h->release(*req);
        } else {
            h->out = h->populate(*req);
        }

        uv::fs_req_cleanup(*req);

        h->complete();
    };

    op.req.data = &op;

    if (auto err = submit(uv::from_native_loop(loop.native_handle()), op.req, after_cb)) {
        // Callback won't fire on submit failure; clean up manually.
        uv::fs_req_cleanup(op.req);
        co_await fail(err);
    }

    co_return co_await op;
}

// Synchronous cleanup for results nobody will receive. These run on the loop
// thread, only on the rare cancel-lost-the-race path, and errors are ignored
// because there is no one left to report them to.

void discard_fd(uv_file fd) noexcept {
    uv_fs_t req{};
    uv::fs_close_sync(req, fd);
    uv::fs_req_cleanup(req);
}

void discard_file(const char *path) noexcept {
    if (path == nullptr) {
        return;
    }
    uv_fs_t req{};
    uv::fs_unlink_sync(req, path);
    uv::fs_req_cleanup(req);
}

void discard_directory(const char *path) noexcept {
    if (path == nullptr) {
        return;
    }
    uv_fs_t req{};
    uv::fs_rmdir_sync(req, path);
    uv::fs_req_cleanup(req);
}

void discard_dir_handle(uv_dir_t *dir) noexcept {
    if (dir == nullptr) {
        return;
    }
    uv_fs_t req{};
    uv::fs_closedir_sync(req, *dir);
    uv::fs_req_cleanup(req);
}

template <typename Submit>
static Task<void, Error> run_void_fs(Submit submit, EventLoop &loop) {
    if (auto res = co_await run_fs<i32>(loia::move(submit), [](uv_fs_t &) { return 0; }, loop); !res) {
        co_await fail(res.error());
    }
}

static fs::FileTime to_file_time(const uv_timespec_t &ts) {
    return fs::FileTime::from_unix_epoch(loia::Duration::s(ts.tv_sec) + loia::Duration::ns(ts.tv_nsec));
}

static fs::FileStats to_file_stats(const uv_stat_t &s) {
    return {
        .dev = s.st_dev,
        .mode = s.st_mode,
        .nlink = s.st_nlink,
        .uid = s.st_uid,
        .gid = s.st_gid,
        .rdev = s.st_rdev,
        .ino = s.st_ino,
        .size = s.st_size,
        .blksize = s.st_blksize,
        .blocks = s.st_blocks,
        .flags = s.st_flags,
        .gen = s.st_gen,
        .atime = to_file_time(s.st_atim),
        .mtime = to_file_time(s.st_mtim),
        .ctime = to_file_time(s.st_ctim),
        .birthtime = to_file_time(s.st_birthtim),
    };
}

} // namespace

// ============================================================================
// DirHandle
// ============================================================================

fs::DirHandle::DirHandle(DirHandle &&other) noexcept : dir(other.dir) {
    detail::check_assert(!other.reading, "!other.reading");
    other.dir = nullptr;
}

fs::DirHandle &fs::DirHandle::operator=(DirHandle &&other) noexcept {
    if (this == &other) return *this;
    lighter::check(!valid(), "cannot overwrite an open directory handle");
    detail::check_assert(!other.reading, "!other.reading");
    dir = loia::exchange(other.dir, nullptr);
    return *this;
}

fs::DirHandle::~DirHandle() {
    // An in-flight readdir() borrows this handle; destroying it first is a
    // lifetime bug in the caller.
    detail::check_assert(!reading, "!reading");
    discard_dir_handle(static_cast<uv_dir_t *>(dir));
}

fs::DirHandle::DirHandle(void *ptr) : dir(ptr) {}

bool fs::DirHandle::valid() const noexcept { return dir != nullptr; }

void *fs::DirHandle::native_handle() const noexcept { return dir; }

void fs::DirHandle::reset() noexcept { dir = nullptr; }

fs::DirHandle fs::DirHandle::from_native(void *ptr) { return DirHandle(ptr); }

// ============================================================================
// Success/failure operations
// ============================================================================

Task<void, Error> fs::unlink(loia::StrView path, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_unlink(native, req, p.c_str(), cb); }, loop);
}

Task<void, Error> fs::mkdir(loia::StrView path, i32 mode, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), mode](uv_loop_t &native, uv_fs_t &req,
                                                      uv_fs_cb cb) { return uv::fs_mkdir(native, req, p.c_str(), mode, cb); },
                       loop);
}

Task<void, Error> fs::rmdir(loia::StrView path, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_rmdir(native, req, p.c_str(), cb); }, loop);
}

Task<void, Error> fs::fsync(i32 fd, EventLoop &loop) {
    return run_void_fs([fd](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_fsync(native, req, fd, cb); }, loop);
}

Task<void, Error> fs::fdatasync(i32 fd, EventLoop &loop) {
    return run_void_fs([fd](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_fdatasync(native, req, fd, cb); }, loop);
}

Task<void, Error> fs::ftruncate(i32 fd, i64 offset, EventLoop &loop) {
    return run_void_fs([fd, offset](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_ftruncate(native, req, fd, offset, cb); },
                       loop);
}

Task<void, Error> fs::access(loia::StrView path, i32 mode, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), mode](uv_loop_t &native, uv_fs_t &req,
                                                      uv_fs_cb cb) { return uv::fs_access(native, req, p.c_str(), mode, cb); },
                       loop);
}

Task<void, Error> fs::chmod(loia::StrView path, i32 mode, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), mode](uv_loop_t &native, uv_fs_t &req,
                                                      uv_fs_cb cb) { return uv::fs_chmod(native, req, p.c_str(), mode, cb); },
                       loop);
}

Task<void, Error> fs::utime(loia::StrView path, f64 atime, f64 mtime, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), atime, mtime](
                           uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_utime(native, req, p.c_str(), atime, mtime, cb); },
                       loop);
}

Task<void, Error> fs::futime(i32 fd, f64 atime, f64 mtime, EventLoop &loop) {
    return run_void_fs(
        [fd, atime, mtime](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_futime(native, req, fd, atime, mtime, cb); },
        loop);
}

Task<void, Error> fs::lutime(loia::StrView path, f64 atime, f64 mtime, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path), atime, mtime](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_lutime(native, req, p.c_str(), atime, mtime, cb);
        },
        loop);
}

Task<void, Error> fs::copyfile(loia::StrView path, loia::StrView new_path, fs::CopyfileOptions options, EventLoop &loop) {
    const auto uv_flags = to_uv_copyfile_flags(options);

    return run_void_fs(
        [p = loia::String(path), np = loia::String(new_path), uv_flags](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_copyfile(native, req, p.c_str(), np.c_str(), uv_flags, cb);
        },
        loop);
}

Task<void, Error> fs::rename(loia::StrView path, loia::StrView new_path, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), np = loia::String(new_path)](
                           uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_rename(native, req, p.c_str(), np.c_str(), cb); },
                       loop);
}

Task<void, Error> fs::link(loia::StrView path, loia::StrView new_path, EventLoop &loop) {
    return run_void_fs([p = loia::String(path), np = loia::String(new_path)](
                           uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_link(native, req, p.c_str(), np.c_str(), cb); },
                       loop);
}

Task<void, Error> fs::symlink(loia::StrView path, loia::StrView new_path, i32 flags, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path), np = loia::String(new_path), flags](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_symlink(native, req, p.c_str(), np.c_str(), flags, cb);
        },
        loop);
}

Task<void, Error> fs::fchmod(i32 fd, i32 mode, EventLoop &loop) {
    return run_void_fs([fd, mode](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_fchmod(native, req, fd, mode, cb); }, loop);
}

Task<void, Error> fs::chown(loia::StrView path, u32 uid, u32 gid, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path), uid, gid](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_chown(native, req, p.c_str(), static_cast<uv_uid_t>(uid), static_cast<uv_gid_t>(gid), cb);
        },
        loop);
}

Task<void, Error> fs::fchown(i32 fd, u32 uid, u32 gid, EventLoop &loop) {
    return run_void_fs(
        [fd, uid, gid](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_fchown(native, req, fd, static_cast<uv_uid_t>(uid), static_cast<uv_gid_t>(gid), cb);
        },
        loop);
}

Task<void, Error> fs::lchown(loia::StrView path, u32 uid, u32 gid, EventLoop &loop) {
    return run_void_fs(
        [p = loia::String(path), uid, gid](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_lchown(native, req, p.c_str(), static_cast<uv_uid_t>(uid), static_cast<uv_gid_t>(gid), cb);
        },
        loop);
}

Task<void, Error> fs::close(i32 fd, EventLoop &loop) {
    return run_void_fs([fd](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_close(native, req, fd, cb); }, loop);
}

Task<void, Error> fs::closedir(fs::DirHandle &dir, EventLoop &loop) {
    if (!dir.valid()) {
        co_await fail(Error::k_invalid_argument);
    }

    if (dir.reading) {
        co_await fail(Error::k_connection_already_in_progress);
    }

    co_await run_fs<i32>([&dir](uv_loop_t &native, uv_fs_t &req,
                                uv_fs_cb cb) { return uv::fs_closedir(native, req, *static_cast<uv_dir_t *>(dir.native_handle()), cb); },
                         [](uv_fs_t &) { return 0; }, loop,
                         // A cancel that lost the race still freed the native handle; forget it
                         // so it is never closed twice.
                         [&dir](uv_fs_t &) noexcept { dir.reset(); })
        .or_fail();
    dir.reset();
}

// ============================================================================
// Stat operations
// ============================================================================

Task<fs::FileStats, Error> fs::stat(loia::StrView path, EventLoop &loop) {
    return run_fs<fs::FileStats>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_stat(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) { return to_file_stats(req.statbuf); }, loop);
}

Task<fs::FileStats, Error> fs::fstat(i32 fd, EventLoop &loop) {
    return run_fs<fs::FileStats>([fd](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_fstat(native, req, fd, cb); },
                                 [](uv_fs_t &req) { return to_file_stats(req.statbuf); }, loop);
}

Task<fs::FileStats, Error> fs::lstat(loia::StrView path, EventLoop &loop) {
    return run_fs<fs::FileStats>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_lstat(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) { return to_file_stats(req.statbuf); }, loop);
}

// ============================================================================
// Operations with typed results
// ============================================================================

Task<loia::String, Error> fs::mkdtemp(loia::StrView tpl, EventLoop &loop) {
    return run_fs<loia::String>(
        [t = loia::String(tpl)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_mkdtemp(native, req, t.c_str(), cb); },
        [](uv_fs_t &req) -> loia::String { return req.path ? req.path : ""; }, loop,
        [](uv_fs_t &req) noexcept { discard_directory(req.path); });
}

Task<fs::MkstempResult, Error> fs::mkstemp(loia::StrView tpl, EventLoop &loop) {
    return run_fs<fs::MkstempResult>(
        [t = loia::String(tpl)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_mkstemp(native, req, t.c_str(), cb); },
        [](uv_fs_t &req) -> fs::MkstempResult { return {static_cast<i32>(req.result), req.path ? req.path : ""}; }, loop,
        [](uv_fs_t &req) noexcept {
            discard_fd(static_cast<uv_file>(req.result));
            discard_file(req.path);
        });
}

Task<i64, Error> fs::sendfile(i32 out_fd, i32 in_fd, i64 in_offset, usize length, EventLoop &loop) {
    return run_fs<i64>(
        [out_fd, in_fd, in_offset, length](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_sendfile(native, req, out_fd, in_fd, in_offset, length, cb);
        },
        [](uv_fs_t &req) -> i64 { return req.result; }, loop);
}

Task<loia::String, Error> fs::readlink(loia::StrView path, EventLoop &loop) {
    return run_fs<loia::String>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_readlink(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) -> Result<loia::String> {
            if (!req.ptr) {
                return outcome_error(Error::k_io_error);
            }
            return loia::String(static_cast<const char *>(req.ptr));
        },
        loop);
}

Task<loia::String, Error> fs::realpath(loia::StrView path, EventLoop &loop) {
    return run_fs<loia::String>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_realpath(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) -> Result<loia::String> {
            if (!req.ptr) {
                return outcome_error(Error::k_io_error);
            }
            return loia::String(static_cast<const char *>(req.ptr));
        },
        loop);
}

Task<fs::FsStats, Error> fs::statfs(loia::StrView path, EventLoop &loop) {
    return run_fs<fs::FsStats>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_statfs(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) -> Result<fs::FsStats> {
            auto *s = static_cast<uv_statfs_t *>(req.ptr);
            if (!s) {
                return outcome_error(Error::k_io_error);
            }
            return fs::FsStats{
                .type = s->f_type,
                .bsize = s->f_bsize,
                .blocks = s->f_blocks,
                .bfree = s->f_bfree,
                .bavail = s->f_bavail,
                .files = s->f_files,
                .ffree = s->f_ffree,
        // f_frsize was added in libuv 1.52. Fall back to f_bsize on older
        // versions (conda-forge's macOS toolchain still ships 1.51).
#if UV_VERSION_HEX >= ((1 << 16) | (52 << 8))
                .frsize = s->f_frsize,
#else
                .frsize = s->f_bsize,
#endif
            };
        },
        loop);
}

Task<i32, Error> fs::open(loia::StrView path, i32 flags, i32 mode, EventLoop &loop) {
    return run_fs<i32>([p = loia::String(path), flags, mode](uv_loop_t &native, uv_fs_t &req,
                                                             uv_fs_cb cb) { return uv::fs_open(native, req, p.c_str(), flags, mode, cb); },
                       [](uv_fs_t &req) -> i32 { return static_cast<i32>(req.result); }, loop,
                       [](uv_fs_t &req) noexcept { discard_fd(static_cast<uv_file>(req.result)); });
}

Task<usize, Error> fs::read(i32 fd, loia::Span<char> buf, i64 offset, EventLoop &loop) {
    auto storage = loia::make_arc<uv_buf_t>(uv_buf_init(buf.data(), static_cast<u32>(buf.size())));

    return run_fs<usize>([fd, storage, offset](uv_loop_t &native, uv_fs_t &req,
                                               uv_fs_cb cb) { return uv::fs_read(native, req, fd, storage.get(), 1, offset, cb); },
                         [](uv_fs_t &req) -> usize { return static_cast<usize>(req.result); }, loop);
}

Task<usize, Error> fs::write(i32 fd, loia::Span<const char> buf, i64 offset, EventLoop &loop) {
    auto storage = loia::make_arc<uv_buf_t>(uv_buf_init(const_cast<char *>(buf.data()), static_cast<u32>(buf.size())));

    return run_fs<usize>([fd, storage, offset](uv_loop_t &native, uv_fs_t &req,
                                               uv_fs_cb cb) { return uv::fs_write(native, req, fd, storage.get(), 1, offset, cb); },
                         [](uv_fs_t &req) -> usize { return static_cast<usize>(req.result); }, loop);
}

// ============================================================================
// Directory enumeration
// ============================================================================

Task<loia::Vec<fs::Dirent>, Error> fs::scandir(loia::StrView path, EventLoop &loop) {
    return run_fs<loia::Vec<fs::Dirent>>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_scandir(native, req, p.c_str(), 0, cb); },
        [](uv_fs_t &req) -> Result<loia::Vec<fs::Dirent>> {
            loia::Vec<fs::Dirent> out;
            uv_dirent_t ent;
            while (true) {
                auto err = uv::fs_scandir_next(req, ent);
                if (err == Error::k_end_of_file) {
                    break;
                }
                if (err) {
                    return Result<loia::Vec<fs::Dirent>>(outcome_error(err));
                }

                fs::Dirent d;
                if (ent.name) {
                    d.name = ent.name;
                }
                d.kind = map_dirent(ent.type);
                out.push_back(loia::move(d));
            }
            return out;
        },
        loop);
}

Task<fs::DirHandle, Error> fs::opendir(loia::StrView path, EventLoop &loop) {
    return run_fs<fs::DirHandle>(
        [p = loia::String(path)](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) { return uv::fs_opendir(native, req, p.c_str(), cb); },
        [](uv_fs_t &req) { return fs::DirHandle::from_native(req.ptr); }, loop,
        [](uv_fs_t &req) noexcept { discard_dir_handle(static_cast<uv_dir_t *>(req.ptr)); });
}

Task<loia::Vec<fs::Dirent>, Error> fs::readdir(fs::DirHandle &dir, EventLoop &loop) {
    if (!dir.valid()) {
        co_await fail(Error::k_invalid_argument);
    }

    auto dir_ptr = static_cast<uv_dir_t *>(dir.native_handle());
    if (dir_ptr == nullptr) {
        co_await fail(Error::k_invalid_argument);
    }

    // The entry buffer lives in the shared uv_dir_t, so a second read would
    // overwrite it while the first is still in flight.
    if (dir.reading) {
        co_await fail(Error::k_connection_already_in_progress);
    }

    // Cleared on every exit, including cancellation (frame destruction).
    struct ReadingGuard {
        bool &reading;

        explicit ReadingGuard(bool &flag) noexcept : reading(flag) { reading = true; }

        ~ReadingGuard() { reading = false; }
    } guard{dir.reading};

    constexpr usize entry_count = 64;
    auto entries_storage = loia::make_arc<loia::Vec<uv_dirent_t>>(entry_count);
    dir_ptr->dirents = entries_storage->data();
    dir_ptr->nentries = entries_storage->size();

    co_return co_await run_fs<loia::Vec<fs::Dirent>>(
        [&dir](uv_loop_t &native, uv_fs_t &req, uv_fs_cb cb) {
            return uv::fs_readdir(native, req, *static_cast<uv_dir_t *>(dir.native_handle()), cb);
        },
        [entries_storage](uv_fs_t &req) {
            loia::Vec<fs::Dirent> out;
            auto *d = static_cast<uv_dir_t *>(req.ptr);
            if (d == nullptr) {
                return out;
            }

            for (u32 i = 0; i < req.result; ++i) {
                auto &ent = d->dirents[i];
                fs::Dirent de;
                if (ent.name) {
                    de.name = ent.name;
                }
                de.kind = map_dirent(ent.type);
                out.push_back(loia::move(de));
            }
            return out;
        },
        loop);
}

template <typename Fn, typename Map>
static auto run_sync_fs(Fn &&fn, Map &&map) {
    uv_fs_t req{};
    i32 r = fn(req);
    uv::fs_req_cleanup(req);
    return map(r);
}

template <typename Fn>
static Error run_sync_fs(Fn &&fn) {
    return run_sync_fs(loia::forward<Fn>(fn), [](i32 r) -> Error {
        if (r < 0) {
            return uv::status_to_error(r);
        }
        return {};
    });
}

Result<i32> fs::sync::open(loia::StrView path, i32 flags, i32 mode) {
    loia::String p(path);
    return run_sync_fs([&](uv_fs_t &req) { return uv::fs_open_sync(req, p.c_str(), flags, mode); },
                       [](i32 r) -> Result<i32> {
                           if (r < 0) {
                               return outcome_error(uv::status_to_error(r));
                           }
                           return r;
                       });
}

Result<usize> fs::sync::read(i32 fd, loia::Span<char> buf, i64 offset) {
    uv_buf_t uv_buf = uv_buf_init(buf.data(), static_cast<u32>(buf.size()));
    return run_sync_fs([&](uv_fs_t &req) { return uv::fs_read_sync(req, fd, &uv_buf, 1, offset); },
                       [](i32 r) -> Result<usize> {
                           if (r < 0) {
                               return outcome_error(uv::status_to_error(r));
                           }
                           return static_cast<usize>(r);
                       });
}

Result<usize> fs::sync::write(i32 fd, loia::Span<const char> buf, i64 offset) {
    uv_buf_t uv_buf = uv_buf_init(const_cast<char *>(buf.data()), static_cast<u32>(buf.size()));
    return run_sync_fs([&](uv_fs_t &req) { return uv::fs_write_sync(req, fd, &uv_buf, 1, offset); },
                       [](i32 r) -> Result<usize> {
                           if (r < 0) {
                               return outcome_error(uv::status_to_error(r));
                           }
                           return static_cast<usize>(r);
                       });
}

Error fs::sync::close(i32 fd) {
    return run_sync_fs([&](uv_fs_t &req) { return uv::fs_close_sync(req, fd); });
}

Result<loia::String> fs::sync::read_to_string(loia::StrView path) {
    auto fd = open(path, uv::k_fs_o_rdonly);
    if (!fd) {
        return outcome_error(fd.error());
    }

    loia::String content;
    char buf[4096];
    while (true) {
        auto n = read(*fd, loia::Span<char>(buf, sizeof(buf)));
        if (!n) {
            close(*fd);
            return outcome_error(n.error());
        }
        if (*n == 0) {
            break;
        }
        content.append(buf, *n);
    }

    close(*fd);
    return content;
}

Result<loia::String> fs::sync::read_to_string(loia::StrView path, usize max_bytes) {
    auto fd = open(path, uv::k_fs_o_rdonly);
    if (!fd) {
        return outcome_error(fd.error());
    }

    loia::String content;
    content.reserve(loia::min<usize>(max_bytes, 4096));
    char buf[4096];
    while (content.size() < max_bytes) {
        const auto remaining = max_bytes - content.size();
        auto n = read(*fd, loia::Span<char>(buf, loia::min<usize>(sizeof(buf), remaining)));
        if (!n) {
            close(*fd);
            return outcome_error(n.error());
        }
        if (*n == 0) {
            break;
        }
        content.append(buf, *n);
    }

    if (auto error = close(*fd)) {
        return outcome_error(error);
    }
    return content;
}

} // namespace lighter
