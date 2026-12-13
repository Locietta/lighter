export module lighter.async:io;

export import :task;
export import :sync;
export import :time;

import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

export namespace lighter {

// ============================================================================
// Streams and listeners
// ============================================================================

template <typename Stream>
struct Acceptor;

/// Base Stream wrapper for pipe and TCP handles.
///
/// Destroying a Stream completes a pending read with k_operation_aborted; a
/// pending write completes when libuv retires it during the close, normally
/// with UV_ECANCELED.
struct Stream {
    Stream() noexcept;

    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;

    Stream(Stream &&other) noexcept;
    Stream &operator=(Stream &&other) noexcept;

    ~Stream();

    struct Self;
    Self *operator->() noexcept;

    /// Raw libuv handle pointer, or nullptr if invalid.
    void *handle() noexcept;

    /// Raw libuv handle pointer, or nullptr if invalid.
    const void *handle() const noexcept;

    /// Read available data into a loia::String; waits for at least one read if empty.
    ///
    /// The read operations share a single reader: while one of them waits, any
    /// other read fails with k_connection_already_in_progress. EOF and read
    /// errors are sticky: once seen, every read reports them after the
    /// buffered data is drained, even if no read was waiting at the time.
    Task<loia::String, Error> read();

    /// Read up to dst.size() bytes into dst; returns bytes read, 0 on EOF, or an Error.
    Task<usize, Error> read_some(loia::Span<char> dst);

    using Chunk = loia::Span<const char>;

    /// Read a chunk view into the internal buffer; call consume() after processing.
    Task<Chunk, Error> read_chunk();

    /// Consume bytes from the internal buffer.
    void consume(usize n);

    /// Stop active reads and abort any pending read waiter.
    void stop();

    /// Write data to the Stream; only one writer at a time.
    ///
    /// libuv cannot cancel a queued write, so cancelling a write whose data
    /// the kernel has not fully accepted closes the Stream to keep the
    /// cancellation bounded. Some of the data may have been sent; a pending
    /// read completes with k_operation_aborted, and later reads and writes
    /// fail with k_bad_file_descriptor. The Stream must still be destroyed.
    Task<void, Error> write(loia::Span<const char> data);

    /// Try a non-blocking write; returns bytes written or Error.
    Result<usize> try_write(loia::Span<const char> data);

    /// Check whether the Stream is readable.
    bool readable() const noexcept;

    /// Check whether the Stream is writable.
    bool writable() const noexcept;

    /// Enable or disable blocking I/O on the Stream.
    Error set_blocking(bool enabled);

protected:
    explicit Stream(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

template <typename Stream>
struct Acceptor {
    Acceptor() noexcept;

    Acceptor(const Acceptor &) = delete;
    Acceptor &operator=(const Acceptor &) = delete;

    Acceptor(Acceptor &&other) noexcept;
    Acceptor &operator=(Acceptor &&other) noexcept;

    ~Acceptor();

    struct Self;
    /// Internal access; null when invalid.
    Self *operator->() noexcept;

    /// Accept one connection; only one pending accept is allowed at a time.
    /// Destroying the Acceptor completes it with k_operation_aborted.
    Task<Stream, Error> accept();

    /// Stop pending accept which will complete with Error::k_operation_aborted. If no accept is
    /// pending, the next accept() will complete with Error instead.
    Error stop();

private:
    friend struct Pipe;
    friend struct Tcp;

    explicit Acceptor(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

/// Pipe/socket wrapper (named Pipe on Windows, Unix domain socket on Unix).
struct Pipe : Stream {
    inline Pipe() noexcept = default;

    using Acceptor = lighter::Acceptor<Pipe>;

    struct Options {
        /// Enable IPC handle passing.
        bool ipc = false;

        /// Do not truncate long Pipe names (UV_PIPE_NO_TRUNCATE when supported).
        bool no_truncate = false;

        /// Listen backlog size.
        i32 backlog = 128;

        constexpr Options(bool ipc = false, bool no_truncate = false, i32 backlog = 128)
            : ipc(ipc), no_truncate(no_truncate), backlog(backlog) {}
    };

    /// Wrap an existing file descriptor.
    static Result<Pipe> open(i32 fd, Options opts = Options(), EventLoop &loop = EventLoop::current());

    /// Connect to a named Pipe.
    static Task<Pipe, Error> connect(loia::StrView name, Options opts = Options(), EventLoop &loop = EventLoop::current());

    /// Listen on a named Pipe.
    static Result<Acceptor> listen(loia::StrView name, Options opts = Options(), EventLoop &loop = EventLoop::current());

    explicit Pipe(UniqueHandle<Self> self) noexcept;

private:
    friend struct Process;

    static Result<Pipe> create(Options opts = Options(), EventLoop &loop = EventLoop::current());
};

/// TCP socket wrapper.
struct Tcp : Stream {
    inline Tcp() noexcept = default;

    explicit Tcp(UniqueHandle<Self> self) noexcept;

    using Acceptor = lighter::Acceptor<Tcp>;

    struct Options {
        /// Restrict socket to IPv6 only (ignore IPv4-mapped addresses).
        bool ipv6_only = false;

        /// Enable SO_REUSEPORT when supported.
        bool reuse_port = false;

        /// Listen backlog size.
        i32 backlog = 128;

        constexpr Options(bool ipv6_only = false, bool reuse_port = false, i32 backlog = 128)
            : ipv6_only(ipv6_only), reuse_port(reuse_port), backlog(backlog) {}
    };

    /// Wrap an existing socket descriptor.
    static Result<Tcp> open(i32 fd, EventLoop &loop = EventLoop::current());

    /// Connect to a TCP host/port.
    static Task<Tcp, Error> connect(loia::StrView host, i32 port, EventLoop &loop = EventLoop::current());

    /// Listen on a TCP host/port.
    static Result<Acceptor> listen(loia::StrView host, i32 port, Options opts = Options(), EventLoop &loop = EventLoop::current());

    /// Query the local address/port of a listening Acceptor.
    static Result<i32> local_port(Acceptor &acc);

    /// Enable or disable Nagle's algorithm (TCP_NODELAY) on a connected socket.
    Error set_nodelay(bool enabled);
};

// ============================================================================
// Child processes
// ============================================================================

struct Process {
    Process() noexcept;

    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;

    Process(Process &&other) noexcept;
    Process &operator=(Process &&other) noexcept;

    ~Process();

    struct Self;
    Self *operator->() noexcept;

    struct ExitStatus {
        /// Exit code reported by the child.
        i64 status;

        /// Terminating Signal number if signalled, 0 otherwise.
        i32 term_signal;
    };

    struct Stdio {
        enum class Kind {
            INHERIT_STREAM,  // inherit parent's Stdio
            IGNORE_STREAM,   // discard this Stream
            FD_STREAM,       // inherit a specific file descriptor
            PIPE_STREAM_KIND // create a Pipe
        };

        /// How this Stream should be configured for the child.
        Kind type = Kind::INHERIT_STREAM;

        /// Descriptor to inherit when type == fd.
        i32 descriptor = -1;

        /// Child-readable flag when type == Pipe.
        bool readable = false; // from the child's perspective

        /// Child-writable flag when type == Pipe.
        bool writable = false; // from the child's perspective

        /// Inherit parent's descriptor (default).
        static Stdio inherit();

        /// Discard this Stream for the child.
        static Stdio ignore();

        /// Duplicate the given descriptor into the child.
        static Stdio from_fd(i32 fd);

        /// Create a Pipe; flags are from the child's perspective.
        static Stdio pipe(bool readable, bool writable);
    };

    struct CreationOptions {
        /// Detach the child from the parent Process group/session.
        bool detached = false;

        /// Make the child the root of its own process tree: a new session on
        /// POSIX, a dedicated job object on Windows. kill_tree() then reaches
        /// every process it started, and on Windows the tree dies with the
        /// Process object.
        bool process_group = false;

        /// Hide the Console window (Windows).
        bool windows_hide = false;

        /// Hide the Console window specifically (Windows).
        bool windows_hide_console = false;

        /// Hide GUI window (Windows).
        bool windows_hide_gui = false;

        /// Disable argument quoting/escaping (Windows).
        bool windows_verbatim_arguments = false;

        /// Use exact file path for image name (Windows).
        bool windows_file_path_exact_name = false;
    };

    struct Options {
        /// Executable path.
        loia::String file;

        /// argv (including argv[0]). If empty, defaults to `file`.
        loia::Vec<loia::String> args;

        /// Environment variables in `KEY=VALUE` form; empty means inherit.
        loia::Vec<loia::String> env;

        /// Working directory; empty means inherit.
        loia::String cwd;

        /// Process creation Options (platform-specific Options may be ignored).
        CreationOptions creation;

        /// Stdio config for stdin/stdout/stderr.
        loia::Array<Stdio, 3> streams = {Stdio::inherit(), Stdio::inherit(), Stdio::inherit()};
    };

    using WaitResult = Result<ExitStatus>;

    /// Launch the Process; creates pipes as requested in Options.
    struct SpawnResult;

    /// Spawn a child Process within the given loop.
    static Result<SpawnResult> spawn(const Options &opts, EventLoop &loop = EventLoop::current());

    /// Await Process termination and fetch exit status. Destroying the
    /// Process completes a pending wait with k_operation_aborted.
    Task<WaitResult> wait();

    /// Retrieve OS pid for the Process; -1 if not started.
    i32 pid() const noexcept;

    /// Send a Signal to the Process.
    Error kill(i32 signum);

    /// Send a Signal to the Process and, when it was spawned with
    /// `process_group`, to every process it started. Otherwise same as kill().
    Error kill_tree(i32 signum);

private:
    explicit Process(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

struct Process::SpawnResult {
    Process proc;

    Pipe stdin_pipe;

    Pipe stdout_pipe;

    Pipe stderr_pipe;
};

// ============================================================================
// Filesystem
// ============================================================================

namespace fs {

using FileTime = loia::SystemTime;

struct FileStats {
    /// Device ID containing the file.
    u64 dev = 0;

    /// File type and mode (permissions).
    u64 mode = 0;

    /// Number of hard links.
    u64 nlink = 0;

    /// User ID of owner.
    u64 uid = 0;

    /// Group ID of owner.
    u64 gid = 0;

    /// Device ID (if special file).
    u64 rdev = 0;

    /// Inode number.
    u64 ino = 0;

    /// Total size in bytes.
    u64 size = 0;

    /// Preferred I/O block size.
    u64 blksize = 0;

    /// Number of 512-byte blocks allocated.
    u64 blocks = 0;

    /// File flags (BSD-specific).
    u64 flags = 0;

    /// File generation number (BSD-specific).
    u64 gen = 0;

    /// Last access time.
    FileTime atime;

    /// Last modification time.
    FileTime mtime;

    /// Last status change time.
    FileTime ctime;

    /// Creation (birth) time.
    FileTime birthtime;
};

struct MkstempResult {
    i32 fd = -1;
    loia::String path;
};

struct Dirent {
    enum class Type {
        UNKNOWN,     // type not known
        FILE,        // regular file
        DIR,         // directory
        LINK,        // symlink
        FIFO,        // FIFO/Pipe
        SOCKET,      // socket
        CHAR_DEVICE, // character device
        BLOCK_DEVICE // block device
    };
    loia::String name;
    Type kind = Type::UNKNOWN;
};

struct CopyfileOptions {
    /// Fail if destination exists.
    bool excl = false;

    /// Try to clone via copy-on-write if supported.
    bool clone = false;

    /// Force clone (may fall back to copy on failure).
    bool clone_force = false;
};

struct DirHandle {
    inline DirHandle() = default;
    DirHandle(DirHandle &&other) noexcept;
    /// Transfer into an empty destination. Overwriting an open directory is a
    /// fatal ownership error because closing the native handle is asynchronous.
    DirHandle &operator=(DirHandle &&other) noexcept;

    DirHandle(const DirHandle &) = delete;
    DirHandle &operator=(const DirHandle &) = delete;

    /// Closes a still-open directory synchronously; prefer closedir() to
    /// close it without blocking the loop.
    ~DirHandle();

    bool valid() const noexcept;
    void *native_handle() const noexcept;
    void reset() noexcept;

    static DirHandle from_native(void *ptr);

private:
    friend Task<loia::Vec<Dirent>, Error> readdir(DirHandle &dir, EventLoop &loop);
    friend Task<void, Error> closedir(DirHandle &dir, EventLoop &loop);

    explicit DirHandle(void *ptr);

    void *dir = nullptr;
    /// A readdir() is in flight; it owns the native entry buffer until done.
    bool reading = false;
};

/// Remove a file.
Task<void, Error> unlink(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Create a directory with the given permissions.
Task<void, Error> mkdir(loia::StrView path, i32 mode, EventLoop &loop = EventLoop::current());

/// Get file status (metadata) by path.
Task<FileStats, Error> stat(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Copy a file from path to new_path.
Task<void, Error> copyfile(loia::StrView path, loia::StrView new_path, CopyfileOptions options = CopyfileOptions{},
                           EventLoop &loop = EventLoop::current());

/// Create a unique temporary directory from a template (must end with "XXXXXX").
Task<loia::String, Error> mkdtemp(loia::StrView tpl, EventLoop &loop = EventLoop::current());

/// Create a unique temporary file from a template (must end with "XXXXXX").
Task<MkstempResult, Error> mkstemp(loia::StrView tpl, EventLoop &loop = EventLoop::current());

/// Remove an empty directory.
Task<void, Error> rmdir(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Scan a directory, returning all entries at once.
Task<loia::Vec<Dirent>, Error> scandir(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Open a directory for iterative reading.
Task<DirHandle, Error> opendir(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Read a batch of entries from an opened directory. One read at a time per
/// handle: a concurrent readdir() or closedir() fails with
/// k_connection_already_in_progress.
Task<loia::Vec<Dirent>, Error> readdir(DirHandle &dir, EventLoop &loop = EventLoop::current());

/// Close an opened directory handle.
Task<void, Error> closedir(DirHandle &dir, EventLoop &loop = EventLoop::current());

/// Get file status by file descriptor.
Task<FileStats, Error> fstat(i32 fd, EventLoop &loop = EventLoop::current());

/// Get file status by path, without following symlinks.
Task<FileStats, Error> lstat(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Rename (move) a file or directory.
Task<void, Error> rename(loia::StrView path, loia::StrView new_path, EventLoop &loop = EventLoop::current());

/// Flush file data and metadata to disk.
Task<void, Error> fsync(i32 fd, EventLoop &loop = EventLoop::current());

/// Flush file data to disk (metadata may not be flushed).
Task<void, Error> fdatasync(i32 fd, EventLoop &loop = EventLoop::current());

/// Truncate a file to the specified length.
Task<void, Error> ftruncate(i32 fd, i64 offset, EventLoop &loop = EventLoop::current());

/// Zero-copy transfer data between file descriptors.
Task<i64, Error> sendfile(i32 out_fd, i32 in_fd, i64 in_offset, usize length, EventLoop &loop = EventLoop::current());

/// Check user permissions for a file (mode: F_OK, R_OK, W_OK, X_OK).
Task<void, Error> access(loia::StrView path, i32 mode, EventLoop &loop = EventLoop::current());

/// Change file permissions by path.
Task<void, Error> chmod(loia::StrView path, i32 mode, EventLoop &loop = EventLoop::current());

/// Change file access and modification times by path.
Task<void, Error> utime(loia::StrView path, f64 atime, f64 mtime, EventLoop &loop = EventLoop::current());

/// Change file access and modification times by file descriptor.
Task<void, Error> futime(i32 fd, f64 atime, f64 mtime, EventLoop &loop = EventLoop::current());

/// Change file access and modification times by path, without following symlinks.
Task<void, Error> lutime(loia::StrView path, f64 atime, f64 mtime, EventLoop &loop = EventLoop::current());

/// Create a hard link.
Task<void, Error> link(loia::StrView path, loia::StrView new_path, EventLoop &loop = EventLoop::current());

/// Create a symbolic link.
Task<void, Error> symlink(loia::StrView path, loia::StrView new_path, i32 flags = 0, EventLoop &loop = EventLoop::current());

/// Read the target of a symbolic link.
Task<loia::String, Error> readlink(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Resolve a path to its canonical absolute pathname.
Task<loia::String, Error> realpath(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Change file permissions by file descriptor.
Task<void, Error> fchmod(i32 fd, i32 mode, EventLoop &loop = EventLoop::current());

/// Change file owner and group by path.
Task<void, Error> chown(loia::StrView path, u32 uid, u32 gid, EventLoop &loop = EventLoop::current());

/// Change file owner and group by file descriptor.
Task<void, Error> fchown(i32 fd, u32 uid, u32 gid, EventLoop &loop = EventLoop::current());

/// Change file owner and group by path, without following symlinks.
Task<void, Error> lchown(loia::StrView path, u32 uid, u32 gid, EventLoop &loop = EventLoop::current());

struct FsStats {
    /// Filesystem type identifier.
    u64 type = 0;

    /// Fundamental block size in bytes.
    u64 bsize = 0;

    /// Total number of blocks on the filesystem.
    u64 blocks = 0;

    /// Number of free blocks.
    u64 bfree = 0;

    /// Number of free blocks available to unprivileged users.
    u64 bavail = 0;

    /// Total number of file nodes (inodes).
    u64 files = 0;

    /// Number of free file nodes.
    u64 ffree = 0;

    /// Fragment size in bytes.
    u64 frsize = 0;
};

/// Get filesystem statistics (total/free space, inode counts, etc.).
Task<FsStats, Error> statfs(loia::StrView path, EventLoop &loop = EventLoop::current());

/// Open a file asynchronously. Returns the file descriptor on success.
Task<i32, Error> open(loia::StrView path, i32 flags, i32 mode = 0, EventLoop &loop = EventLoop::current());

/// Read from a file descriptor into a buffer. offset = -1 uses current position.
Task<usize, Error> read(i32 fd, loia::Span<char> buf, i64 offset = -1, EventLoop &loop = EventLoop::current());

/// Write a buffer to a file descriptor. offset = -1 uses current position.
Task<usize, Error> write(i32 fd, loia::Span<const char> buf, i64 offset = -1, EventLoop &loop = EventLoop::current());

/// Close a file descriptor asynchronously.
Task<void, Error> close(i32 fd, EventLoop &loop = EventLoop::current());

namespace sync {

/// Open a file. Returns the fd on success.
/// flags: UV_FS_O_RDONLY, UV_FS_O_WRONLY, UV_FS_O_RDWR, etc.
Result<i32> open(loia::StrView path, i32 flags, i32 mode = 0);

/// Read up to buf.size() bytes from fd at offset (-1 = current position).
Result<usize> read(i32 fd, loia::Span<char> buf, i64 offset = -1);

/// Write buf to fd at offset (-1 = current position).
Result<usize> write(i32 fd, loia::Span<const char> buf, i64 offset = -1);

/// Close a file descriptor.
Error close(i32 fd);

/// Convenience: read entire file into a string.
Result<loia::String> read_to_string(loia::StrView path);

/// Read at most max_bytes from a file into a string.
Result<loia::String> read_to_string(loia::StrView path, usize max_bytes);

} // namespace sync

} // namespace fs

// ============================================================================
// Datagram sockets
// ============================================================================

struct Udp {
    Udp() noexcept;

    Udp(const Udp &) = delete;
    Udp &operator=(const Udp &) = delete;

    Udp(Udp &&other) noexcept;

    Udp &operator=(Udp &&other) noexcept;

    ~Udp();

    struct Self;
    Self *operator->() noexcept;

    struct RecvFlags {
        /// Packet is partial (truncated).
        bool partial;

        /// Packet came from a recvmmsg batch (Linux).
        bool mmsg_chunk;

        constexpr RecvFlags(bool partial = false, bool mmsg_chunk = false) : partial(partial), mmsg_chunk(mmsg_chunk) {}
    };

    struct RecvResult {
        loia::String data;
        loia::String addr;
        i32 port = 0;
        RecvFlags flags;
    };

    struct Endpoint {
        loia::String addr;
        i32 port = 0;
    };

    /// Multicast Membership operation.
    enum class Membership {
        JOIN, // join multicast group
        LEAVE // LEAVE multicast group
    };

    struct CreateOptions {
        /// Restrict socket to IPv6 only (ignore IPv4-mapped addresses).
        bool ipv6_only;

        /// Enable recvmmsg batching when supported.
        bool recvmmsg;

        constexpr CreateOptions(bool ipv6_only = false, bool recvmmsg = false) : ipv6_only(ipv6_only), recvmmsg(recvmmsg) {}
    };

    struct BindOptions {
        /// Restrict socket to IPv6 only (ignore IPv4-mapped addresses).
        bool ipv6_only;

        /// Enable SO_REUSEADDR if supported.
        bool reuse_addr;

        /// Enable SO_REUSEPORT if supported.
        bool reuse_port;

        constexpr BindOptions(bool ipv6_only = false, bool reuse_addr = false, bool reuse_port = false)
            : ipv6_only(ipv6_only), reuse_addr(reuse_addr), reuse_port(reuse_port) {}
    };

    static Result<Udp> create(EventLoop &loop = EventLoop::current());

    /// `options` has no default so that create() picks the overload above.
    static Result<Udp> create(CreateOptions options, EventLoop &loop = EventLoop::current());

    static Result<Udp> open(i32 fd, EventLoop &loop = EventLoop::current());

    Error bind(loia::StrView host, i32 port, BindOptions options = BindOptions{});

    Error connect(loia::StrView host, i32 port);

    Error disconnect();

    Task<void, Error> send(loia::Span<const char> data, loia::StrView host, i32 port);

    Task<void, Error> send(loia::Span<const char> data);

    Error try_send(loia::Span<const char> data, loia::StrView host, i32 port);

    Error try_send(loia::Span<const char> data);

    Result<Endpoint> getsockname() const;

    Result<Endpoint> getpeername() const;

    Error set_membership(loia::StrView multicast_addr, loia::StrView interface_addr, Membership m);

    Error set_source_membership(loia::StrView multicast_addr, loia::StrView interface_addr, loia::StrView source_addr, Membership m);

    Error set_multicast_loop(bool on);

    Error set_multicast_ttl(i32 ttl);

    Error set_multicast_interface(loia::StrView interface_addr);

    Error set_broadcast(bool on);

    Error set_ttl(i32 ttl);

    bool using_recvmmsg() const;

    usize send_queue_size() const;

    usize send_queue_count() const;

    /// Stop receiving; a pending recv() completes with k_operation_aborted.
    /// The next recv() starts receiving again.
    Error stop_recv();

    /// Destroying the Udp completes a pending recv() with
    /// k_operation_aborted; a pending send() completes when libuv retires it
    /// during the close, normally with UV_ECANCELED.
    Task<RecvResult, Error> recv();

private:
    explicit Udp(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

// ============================================================================
// System information
// ============================================================================

namespace sys {

/// System memory information (all values in bytes).
struct MemoryInfo {
    /// Total physical memory installed on the system.
    u64 total = 0;

    /// Physical memory not currently in use.
    u64 free = 0;

    /// Memory available to the Process, accounting for cgroup/container
    /// limits.  Falls back to free memory when no limit is set.
    u64 available = 0;

    /// Memory limit imposed by the OS (cgroups on Linux).  Zero means
    /// unknown/no constraint; UINT64_MAX means a constraint mechanism exists
    /// but no limit is set.
    u64 constrained = 0;
};

/// Per-CPU core timing snapshot.
struct CpuTimes {
    /// Time spent running user-space processes.
    loia::Duration user{};

    /// Time spent running niced user-space processes.
    loia::Duration nice{};

    /// Time spent running kernel-space code.
    loia::Duration sys{};

    /// Time spent idle.
    loia::Duration idle{};

    /// Time spent servicing hardware interrupts.
    loia::Duration irq{};
};

/// Information about a single logical CPU core.
struct CpuCore {
    /// CPU model name (e.g. "Intel(R) Core(TM) i7-10700K").
    loia::String model;

    /// Clock speed in MHz.  May be zero on some virtualized environments.
    i32 speed_mhz = 0;

    /// Cumulative timing breakdown for this core.
    CpuTimes times;
};

/// Snapshot of a Process's resource usage.
struct ProcessStat {
    /// Process ID.
    i32 pid = -1;

    /// Resident set size in bytes (physical memory).
    usize rss = 0;

    /// Virtual memory size in bytes.
    usize vsize = 0;

    /// User-mode CPU time.
    loia::Duration user_time{};

    /// Kernel-mode CPU time.
    loia::Duration system_time{};

    /// Peak resident set size in bytes.
    usize max_rss = 0;

    /// Page faults serviced without I/O (minor faults).
    u64 minor_faults = 0;

    /// Page faults requiring disk I/O (major faults).
    u64 major_faults = 0;

    /// Context switches initiated by the Process yielding the CPU.
    u64 voluntary_context_switches = 0;

    /// Context switches forced by the scheduler.
    u64 involuntary_context_switches = 0;
};

/// Operating system identification.
struct UnameInfo {
    /// OS name (e.g. "Linux", "Darwin", "Windows_NT").
    loia::String sysname;

    /// OS release version string.
    loia::String release;

    /// Detailed version/build string.
    loia::String version;

    /// Hardware architecture (e.g. "x86_64", "aarch64").
    loia::String machine;
};

/// Retrieve the OS pid of the calling Process.
i32 pid() noexcept;

/// Query system memory information.
MemoryInfo memory();

/// Query the resident set size of the current Process (in bytes).
Result<usize> resident_memory();

/// Query resource usage for a Process by pid (0 = current Process).
Result<ProcessStat> process(i32 pid = 0);

/// Query per-core CPU information.
Result<loia::Vec<CpuCore>> cpu_cores();

/// Return the number of CPUs available to the Process.
u32 parallelism();

/// Query OS identification strings.
Result<UnameInfo> uname();

/// Query the system hostname.
Result<loia::String> hostname();

/// Query the system uptime.
Result<loia::Duration> uptime();

/// Query the current user's home directory.
Result<loia::String> home_directory();

/// Query the system temporary directory.
Result<loia::String> temp_directory();

/// Get the scheduling priority of a Process.
/// Returns a nice value (-20..19) on Unix, or a UV_PRIORITY_* constant on
/// Windows.  The returned value may not exactly match a prior set_priority()
/// call on Windows due to priority class mapping.
/// @param pid  Process ID (0 = current Process).
Result<i32> priority(i32 pid = 0);

/// Set the scheduling priority of a Process.
/// @param value  Nice value on Unix (-20..19); on Windows the value is mapped
///               to the nearest priority class.
/// @param pid    Process ID (0 = current Process).
Error set_priority(i32 value, i32 pid = 0);

/// Read all environment variables of the current process as (name, value) pairs.
Result<loia::Vec<loia::Pair<loia::String, loia::String>>> os_environ();

} // namespace sys

using sys::os_environ;

// ============================================================================
// Terminal sessions
// ============================================================================

struct TerminalSize {
    i32 columns = 0;
    i32 rows = 0;

    friend constexpr bool operator==(const TerminalSize &, const TerminalSize &) = default;
};

enum class TerminalModifiers : u8 {
    NONE = 0,
    SHIFT = 1 << 0,
    ALT = 1 << 1,
    CONTROL = 1 << 2,
    SUPER = 1 << 3,
};

constexpr TerminalModifiers operator|(TerminalModifiers lhs, TerminalModifiers rhs) noexcept {
    return static_cast<TerminalModifiers>(static_cast<u8>(lhs) | static_cast<u8>(rhs));
}

constexpr bool has_modifier(TerminalModifiers value, TerminalModifiers modifier) noexcept {
    return (static_cast<u8>(value) & static_cast<u8>(modifier)) != 0;
}

enum class TerminalKey : u8 {
    UNKNOWN,
    CHARACTER,
    ENTER,
    BACKSPACE,
    TAB,
    ESCAPE,
    INSERT,
    DELETE_KEY,
    HOME,
    END,
    PAGE_UP,
    PAGE_DOWN,
    ARROW_UP,
    ARROW_DOWN,
    ARROW_LEFT,
    ARROW_RIGHT,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
};

enum class TerminalEventKind : u8 {
    KEY,
    TEXT,
    PASTE,
    RESIZE,
    FOCUS,
    MOUSE,
    CLOSED,
};

/// One normalized terminal event. Fields not relevant to `kind` are zeroed.
struct TerminalEvent {
    TerminalEventKind kind = TerminalEventKind::CLOSED;
    TerminalKey key = TerminalKey::UNKNOWN;
    TerminalModifiers modifiers = TerminalModifiers::NONE;
    loia::String text;
    TerminalSize size;
    i32 repeat = 1;
    i32 x = 0;
    i32 y = 0;
    i32 mouse_buttons = 0;
    i32 wheel_delta = 0;
    bool pressed = true;
    bool focused = false;
};

/// Exclusive owner of an interactive terminal session.
///
/// The backend uses termios/poll on POSIX, native Console input on Windows,
/// and VT input when attached through ConPTY.
/// libuv participates only through EventLoop's thread-safe Relay wake bridge.
struct TerminalSession {
    struct Options {
        bool focus_events = false;
        bool mouse_events = false;

        constexpr Options(bool focus_events = false, bool mouse_events = false) : focus_events(focus_events), mouse_events(mouse_events) {}
    };

    TerminalSession() noexcept;

    TerminalSession(const TerminalSession &) = delete;
    TerminalSession &operator=(const TerminalSession &) = delete;

    TerminalSession(TerminalSession &&other) noexcept;
    TerminalSession &operator=(TerminalSession &&other) noexcept;

    ~TerminalSession();

    struct Self;
    Self *operator->() noexcept;

    /// Opens and activates the process's interactive alternate-screen
    /// session. Only one active session is allowed per process. File
    /// descriptors default to stdin/stdout.
    static Result<TerminalSession> open(i32 input_fd = 0, i32 output_fd = 1, Options options = Options(),
                                        EventLoop &loop = EventLoop::current());

    /// Native terminal detection.
    static bool attached(i32 fd) noexcept;

    Task<TerminalEvent, Error> next_event();

    Result<TerminalSize> size() const;

    /// Writes UTF-8 text and VT control sequences to the terminal.
    Error write(loia::StrView bytes);

    /// Leaves the alternate screen, restores captured terminal modes, and
    /// pauses input delivery.
    Error suspend();

    /// Re-enters the alternate screen, reapplies requested modes, and resumes
    /// input delivery.
    Error resume();

    /// Restores the captured terminal modes and pauses input delivery while
    /// keeping the current alternate-screen contents visible for a child
    /// process such as an external editor.
    Error handoff();

    /// Reapplies requested modes and resumes input delivery without entering
    /// a new alternate screen. Must follow handoff().
    Error reclaim();

    bool active() const noexcept;

private:
    explicit TerminalSession(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

namespace detail {

/// Stateful decoder for POSIX VT input bytes. Input may be fed at arbitrary
/// chunk boundaries; emitted events never contain partial UTF-8 sequences.
struct TerminalInputDecoder {
    void feed(loia::StrView bytes, FnRef<void(TerminalEvent)> emit);

    /// Resolves an incomplete escape prefix after the terminal's escape-key
    /// disambiguation timeout expires.
    void flush_escape(FnRef<void(TerminalEvent)> emit);

    bool escape_pending() const noexcept;

private:
    void parse(bool flush_escape, FnRef<void(TerminalEvent)> emit);

    loia::String input;
    loia::String paste;
    bool pasting = false;
};

} // namespace detail

// ============================================================================
// Worker pool
// ============================================================================

/// Run work on libuv's worker pool and complete when finished or with an Error.
Task<void, Error> queue(UniqueFn<void()> fn, EventLoop &loop = EventLoop::current());

/// Run work on libuv's worker pool, with a hook for chaining Cancellation.
///
/// If the awaiting Task is cancelled while the work is still queued, the work
/// is dequeued, `fn` never runs, and the hook is not invoked. If `fn` is
/// already running on a pool thread it cannot be interrupted; `on_cancel` is
/// how it learns it should return early - the Task settles as cancelled once
/// `fn` returns.
///
/// `on_cancel` runs on the loop thread, at most once, and can still fire
/// after `fn` has already finished. Keep it cheap and idempotent, and only
/// touch state that is safe to share with the concurrently running `fn` -
/// the typical shape is setting an atomic flag that `fn` polls.
Task<void, Error> queue(UniqueFn<void()> fn, UniqueFn<void()> on_cancel, EventLoop &loop = EventLoop::current());

/// Run work on libuv's worker pool and return either its value or an Error.
template <typename Fn, typename R = loia::invoke_result_t<Fn &>>
    requires loia::is_invocable_v<Fn &> && (!loia::is_void_v<R>)
inline Task<R, Error> queue(Fn fn, EventLoop &loop = EventLoop::current()) {
    loia::Optional<R> ret;
    co_await queue(UniqueFn<void()>([&] { ret.emplace(fn()); }), loop).or_fail();
    co_return loia::move(*ret);
}

/// Value-returning variant of the Cancellation-hook overload.
template <typename Fn, typename R = loia::invoke_result_t<Fn &>>
    requires loia::is_invocable_v<Fn &> && (!loia::is_void_v<R>)
inline Task<R, Error> queue(Fn fn, UniqueFn<void()> on_cancel, EventLoop &loop = EventLoop::current()) {
    loia::Optional<R> ret;
    co_await queue(UniqueFn<void()>([&] { ret.emplace(fn()); }), loia::move(on_cancel), loop).or_fail();
    co_return loia::move(*ret);
}

} // namespace lighter
