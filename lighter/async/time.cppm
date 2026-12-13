export module lighter.async:time;

export import :task;
export import :sync;

import loia.core;

export namespace lighter {

// ============================================================================
// Timers & loop watchers (watcher.h)
// ============================================================================

struct Timer {
    Timer() noexcept;

    Timer(const Timer &) = delete;
    Timer &operator=(const Timer &) = delete;

    Timer(Timer &&other) noexcept;
    Timer &operator=(Timer &&other) noexcept;

    ~Timer();

    struct Self;
    Self *operator->() noexcept;

    [[nodiscard]] static Timer create(EventLoop &loop = EventLoop::current());

    void start(loia::Duration timeout, loia::Duration repeat = loia::Duration::zero());

    void stop();

    /// Waits for the next tick, consuming one already counted if the Timer
    /// fired while nobody was waiting.
    ///
    /// Single-consumer: a second concurrent wait fails with
    /// k_connection_already_in_progress. Destroying the watcher completes a
    /// pending wait with k_operation_aborted.
    Task<void, Error> wait();

private:
    explicit Timer(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

struct Idle {
    Idle() noexcept;

    Idle(const Idle &) = delete;
    Idle &operator=(const Idle &) = delete;

    Idle(Idle &&other) noexcept;
    Idle &operator=(Idle &&other) noexcept;

    ~Idle();

    struct Self;
    Self *operator->() noexcept;

    [[nodiscard]] static Idle create(EventLoop &loop = EventLoop::current());

    void start();

    void stop();

    Task<void, Error> wait();

private:
    explicit Idle(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

struct Prepare {
    Prepare() noexcept;

    Prepare(const Prepare &) = delete;
    Prepare &operator=(const Prepare &) = delete;

    Prepare(Prepare &&other) noexcept;
    Prepare &operator=(Prepare &&other) noexcept;

    ~Prepare();

    struct Self;
    Self *operator->() noexcept;

    [[nodiscard]] static Prepare create(EventLoop &loop = EventLoop::current());

    void start();

    void stop();

    Task<void, Error> wait();

private:
    explicit Prepare(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

struct Check {
    Check() noexcept;

    Check(const Check &) = delete;
    Check &operator=(const Check &) = delete;

    Check(Check &&other) noexcept;
    Check &operator=(Check &&other) noexcept;

    ~Check();

    struct Self;
    Self *operator->() noexcept;

    [[nodiscard]] static Check create(EventLoop &loop = EventLoop::current());

    void start();

    void stop();

    Task<void, Error> wait();

private:
    explicit Check(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

Task<> sleep(loia::Duration timeout, EventLoop &loop = EventLoop::current());

inline Task<> sleep(i32 ms, EventLoop &loop = EventLoop::current()) {
    detail::check_assert(ms >= 0, "sleep duration must be non-negative");
    return sleep(loia::Duration::ms(ms), loop);
}

/// Awaitable returned by yield(): suspends and resumes no earlier than the
/// next Event-loop iteration, strictly after every callback, deferred resume
/// and scheduled Task that existed when it was enqueued.
struct YieldAwaiter : IoOp {
    explicit YieldAwaiter(EventLoop &loop) noexcept;

    [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }

    template <typename Promise>
    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> h,
                                                 SourceLocation location = SourceLocation::current()) noexcept {
        return suspend(h.promise(), location);
    }

    constexpr void await_resume() const noexcept {}

private:
    /// Enqueues on the loop's yield queue, then attaches. Defined in loop.cpp.
    std::coroutine_handle<> suspend(AsyncNode &parent_node, SourceLocation loc) noexcept;

    EventLoop *loop = nullptr;
};

/// Suspends until the next Event-loop iteration.
[[nodiscard]] inline YieldAwaiter yield(EventLoop &loop = EventLoop::current()) noexcept { return YieldAwaiter(loop); }

// ============================================================================
// with_timeout (timeout.h)
// ============================================================================

namespace detail {

/// Index of the Timer inside the WhenAny used by with_timeout().
inline constexpr usize k_timeout_timer_index = 1;

/// Converts a loia::Duration to millisecond resolution for libuv timers.
/// Negative or zero durations clamp to 0 ms; positive sub-millisecond
/// durations round UP (ceil) so a timeout never expires earlier than requested.
[[nodiscard]] constexpr u64 duration_ceil_ms(loia::Duration budget) noexcept {
    const i64 ns = budget.as_ns();
    if (ns <= 0) {
        return 0;
    }
    const u64 uns = static_cast<u64>(ns);
    return (uns + 999'999ULL) / 1'000'000ULL;
}

} // namespace detail

/// Runs `task` with an upper bound on how long it may take.
///
/// Races the Task against a Timer. Whichever settles first cancels the other:
///   1. the Task finishes in time - its value (or Error) is forwarded;
///   2. the budget expires - the Task is cancelled and the returned Task fails
///      with Error::k_connection_timed_out;
///   3. the Task cancels itself, or an outer token cancels the race - the
///      returned Task cancels, and the Timer is torn down.
template <typename T, typename E, typename C>
    requires(loia::is_void_v<E> || (loia::is_destructible_v<Error> && loia::is_constructible_v<Error, E>) )
inline Task<T, Error, Cancellation> with_timeout(Task<T, E, C> task, loia::Duration budget, EventLoop &loop = EventLoop::current()) {
    const auto timeout = loia::Duration::ms(static_cast<i64>(detail::duration_ceil_ms(budget)));

    auto race = co_await WhenAny(loia::move(task).catch_cancel(), sleep(timeout, loop));

    if constexpr (!loia::is_void_v<E>) {
        if (race.has_error()) {
            co_await fail(Error(loia::move(race).error()));
        }
    }

    if (race.has_value()) {
        auto &&winner = *race;
        if (winner.index() != detail::k_timeout_timer_index) {
            if constexpr (!loia::is_void_v<T>) {
                co_return loia::move(loia::get<0>(winner));
            } else {
                co_return;
            }
        }

        co_await fail(Error::k_connection_timed_out);
    }

    co_await cancel();
}

// ============================================================================
// Process-control events & InterruptSource (control.h, interrupt.h)
// ============================================================================

/// Semantic process-control events.
enum class ControlEventKind : u8 {
    INTERRUPT,
    TERMINATE,
    HANGUP,
    QUIT,
    BREAK,
    LOGOFF,
    SHUTDOWN,
    SUSPEND,
};

/// True when the current platform can deliver this control event.
[[nodiscard]] bool control_event_supported(ControlEventKind kind) noexcept;

/// Native process-control event source integrated with EventLoop.
struct ControlEventSource {
    ControlEventSource() noexcept;

    ControlEventSource(const ControlEventSource &) = delete;
    ControlEventSource &operator=(const ControlEventSource &) = delete;

    ControlEventSource(ControlEventSource &&other) noexcept;
    ControlEventSource &operator=(ControlEventSource &&other) noexcept;

    ~ControlEventSource();

    struct Self;
    Self *operator->() noexcept;

    /// Creates a source for the exact supported set. Empty sets, unsupported
    /// events, and duplicate process-wide registrations are rejected.
    static Result<ControlEventSource> create(loia::Span<const ControlEventKind> kinds, EventLoop &loop = EventLoop::current());

    /// Waits for one event and keeps the loop alive while suspended.
    Task<ControlEventKind, Error> next();

    /// Waits without keeping the loop alive.
    Task<ControlEventKind, Error> next_background();

    void hold_loop() noexcept;
    void release_loop() noexcept;
    [[nodiscard]] bool holding_loop() const noexcept;

private:
    explicit ControlEventSource(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

/// Turns "the user wants us to stop" into Cancellation.
struct InterruptSource {
    InterruptSource() noexcept;

    InterruptSource(const InterruptSource &) = delete;
    InterruptSource &operator=(const InterruptSource &) = delete;

    InterruptSource(InterruptSource &&other) noexcept;
    InterruptSource &operator=(InterruptSource &&other) noexcept;

    ~InterruptSource();

    struct Self;
    Self *operator->() noexcept;

    /// Watches the default fatal set - INT, TERM, HUP and BREAK - skipping any
    /// this platform cannot deliver.
    static Result<InterruptSource> create(EventLoop &loop = EventLoop::current());

    /// Watches `fatal` plus `observed`. Fatal controls cancel the token;
    /// observed controls only surface through next().
    static Result<InterruptSource> create(loia::Span<const ControlEventKind> fatal, loia::Span<const ControlEventKind> observed,
                                          EventLoop &loop = EventLoop::current());

    [[nodiscard]] CancellationToken token() const noexcept;

    Task<ControlEventKind, Error> next();

    [[nodiscard]] i32 interrupt_count() const noexcept;

    [[nodiscard]] bool interrupted() const noexcept;

private:
    explicit InterruptSource(UniqueHandle<Self> self) noexcept;

    UniqueHandle<Self> self;
};

} // namespace lighter
