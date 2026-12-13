export module lighter.async:task;

export import loia.coroutine;
export import lighter.core;

import loia.core;
import loia.text;
import loia.containers.seq;
import loia.sys;

export namespace lighter {

template <typename Promise = void>
using CoroutineHandle = loia::CoroutineHandle<Promise>;

using loia::noop_coroutine;

struct SyncPrimitive;
struct TaskFrame;
struct InterruptSource;

template <typename T = void, typename E = void, typename C = void>
struct Task;

// ============================================================================
// AsyncNode hierarchy
// ============================================================================

/// Type-erased base for all coroutine-related nodes in the Task tree.
///
/// This hierarchy models awaitable runtime entities only.
/// Shared sync resources (Mutex/Event/Semaphore/CV) live outside it and are
/// referenced by WaitNode nodes while a Task is blocked on them.
struct AsyncNode {
    enum class NodeKind : u8 {
        TASK,

        /// Wait queue entries - WaitNode subclasses.
        /// Semaphore and CV reuse EventWaiter (identical cancel semantics).
        MUTEX_WAITER,
        EVENT_WAITER,

        /// Aggregate operations - WhenAll / WhenAny / TaskGroup.
        WHEN_ALL,
        WHEN_ANY,
        TASK_GROUP,

        /// Pending libuv I/O - timers, signals, fs, network, etc.
        SYSTEM_IO,
    };

    enum Policy : u8 {
        NONE = 0,
        /// Reserved for future use.
        EXPLICIT_CANCEL = 1 << 0,
        /// When set, Cancellation of this node does NOT fail upward.
        /// The parent resumes normally and can inspect the cancelled state.
        /// Used by catch_cancel() and with_token().
        INTERCEPT_CANCEL = 1 << 1,
    };

    enum State : u8 {
        PENDING,
        RUNNING,
        CANCELLED,
        FINISHED,
        FAILED,
    };

    const NodeKind kind;

    Policy policy = NONE;

    State state = PENDING;

    u32 line = 0;

    const char *file = nullptr;

    constexpr void set_location(SourceLocation loc) noexcept {
        file = loc.file_name();
        line = loc.line();
    }

    [[nodiscard]] constexpr SourceLocation source_location() const noexcept { return SourceLocation(file ? file : "", "", line, 0); }

    [[nodiscard]] constexpr bool is_task_frame() const noexcept { return kind == NodeKind::TASK; }

    [[nodiscard]] constexpr bool is_wait_node() const noexcept { return NodeKind::MUTEX_WAITER <= kind && kind <= NodeKind::EVENT_WAITER; }

    [[nodiscard]] constexpr bool is_aggregate_op() const noexcept { return NodeKind::WHEN_ALL <= kind && kind <= NodeKind::TASK_GROUP; }

    [[nodiscard]] constexpr bool is_finished() const noexcept { return state == FINISHED; }

    [[nodiscard]] constexpr bool is_cancelled() const noexcept { return state == CANCELLED; }

    [[nodiscard]] constexpr bool is_failed() const noexcept { return state == FAILED; }

    [[nodiscard]] constexpr bool is_terminal() const noexcept { return state == CANCELLED || state == FINISHED || state == FAILED; }

    // Keep this out-of-line. clang -O3 miscompiles direct promise policy writes in
    // coroutine return-object conversions, which can drop INTERCEPT_CANCEL. See also
    // https://github.com/llvm/llvm-project/issues/105595.
    void intercept_cancel() noexcept;

    void cancel();

    void resume();

    std::coroutine_handle<> attach(AsyncNode &parent, SourceLocation location);

    /// attach() plus the executing marker, for callers that resume the
    /// returned handle directly (Task::Awaiter, TaskGroup::spawn).
    std::coroutine_handle<> start(AsyncNode &parent, SourceLocation location);

    std::coroutine_handle<> finalize();

private:
    /// Cancellation-checkpoint path of attach(): the awaiting Task was
    /// cancelled while it was executing, so instead of starting new work
    /// under it, finalize it at this suspension point.
    std::coroutine_handle<> attach_cancelled(TaskFrame &parent);

public:
    std::coroutine_handle<> on_child_complete(AsyncNode &child);

    static void resume_and_drain(std::coroutine_handle<> handle);

protected:
    constexpr explicit AsyncNode(NodeKind k) noexcept : kind(k) {}
};

struct TaskFrame : AsyncNode {
protected:
    friend struct AsyncNode;

    constexpr explicit TaskFrame() noexcept : AsyncNode(NodeKind::TASK) {}

public:
    bool root = false;

    /// Optional hook invoked when a child Task fails, allowing the parent to
    /// intercept the Error before normal resumption. Used by OrFailTaskAwait
    /// to propagate errors directly without resuming the parent coroutine.
    using error_hook = std::coroutine_handle<> (*)(AsyncNode &child, AsyncNode &parent);

    [[nodiscard]] inline std::coroutine_handle<> handle() noexcept { return std::coroutine_handle<>::from_address(address); }

    [[nodiscard]] constexpr bool has_child() const noexcept { return child != nullptr; }

    constexpr void set_child(AsyncNode *node) noexcept { child = node; }

    /// A Task's child pointer distinguishes three situations:
    ///   - child == some node: suspended, awaiting that node;
    ///   - child == this (sentinel): the coroutine is executing on the stack
    ///     (or scheduled to); cancel() must not finalize it - the frame
    ///     observes `state == CANCELLED` at its next suspension point;
    ///   - child == nullptr: Idle - not executing and awaiting nothing.
    [[nodiscard]] constexpr bool is_executing() const noexcept { return child == this; }

    constexpr void mark_executing() noexcept { child = this; }

    constexpr void set_error_hook(error_hook fn) noexcept { error_hook_fn = fn; }

    [[nodiscard]] constexpr error_hook get_error_hook() const noexcept { return error_hook_fn; }

    constexpr void clear_error_hook() noexcept { error_hook_fn = nullptr; }

    [[nodiscard]] constexpr const AsyncNode *get_parent() const noexcept { return parent; }

    [[nodiscard]] constexpr const AsyncNode *get_child() const noexcept { return child; }

protected:
    void *address = nullptr;

private:
    AsyncNode *parent = nullptr;

    AsyncNode *child = nullptr;

    error_hook error_hook_fn = nullptr;
};

struct WaitNode : AsyncNode {
    friend struct AsyncNode;
    friend struct SyncPrimitive;

    constexpr explicit WaitNode(NodeKind k) noexcept : AsyncNode(k) {}

    [[nodiscard]] constexpr const AsyncNode *get_parent() const noexcept { return parent; }

    [[nodiscard]] constexpr const SyncPrimitive *get_resource() const noexcept { return resource; }

    [[nodiscard]] constexpr const WaitNode *get_next() const noexcept { return next; }

protected:
    using abandon_fn = void (*)(void *) noexcept;

    /// The SyncPrimitive this waiter is queued on (nullptr if not queued).
    SyncPrimitive *resource = nullptr;

    /// Intrusive doubly-linked list pointers for the SyncPrimitive's wait queue.
    WaitNode *prev = nullptr;
    WaitNode *next = nullptr;

    AsyncNode *parent = nullptr;

    void *abandon_context = nullptr;

    abandon_fn abandon = nullptr;
};

/// Base for WhenAll / WhenAny / TaskGroup.
struct AggregateOp : AsyncNode {
protected:
    friend struct AsyncNode;

    inline explicit AggregateOp(NodeKind k) noexcept : AsyncNode(k) {}

public:
    [[nodiscard]] constexpr const AsyncNode *get_parent() const noexcept { return parent; }

    [[nodiscard]] inline const loia::Vec<AsyncNode *> &get_children() const noexcept { return children; }

protected:
    enum class Decision : u8 {
        NONE,
        RESUME,
        CANCEL,
        FAILURE,
    };

    /// Sentinel value for WhenAny: no winner yet.
    static constexpr usize k_npos = loia::max_value<usize>();

    AsyncNode *parent = nullptr;

    loia::Vec<AsyncNode *> children;

    /// Unfinished children plus active stack pins. Zero means "safe to settle".
    usize pending = 0;

    /// Index of the first child to finish (WhenAny only).
    usize winner = k_npos;

    /// Index of the first child to finish with a structured Error.
    usize first_error_child = k_npos;

    /// Index of the first child to finish with Cancellation.
    usize first_cancel_child = k_npos;

    Decision decision = Decision::NONE;

    /// Set once the Outcome has been delivered to the parent.
    bool settled = false;

    /// Number of tombstoned (null) slots in `children` left behind by eager
    /// child-frame reclamation (TaskGroup only).
    usize reclaimed = 0;

    /// Keeps `pending` above zero while a loop over `children` is on the
    /// stack. The holder must call settle_if_idle() after the Pin dies.
    struct Pin {
        AggregateOp &op;

        inline explicit Pin(AggregateOp &op) noexcept : op(op) { op.pending += 1; }

        inline ~Pin() noexcept { op.pending -= 1; }
    };

    [[nodiscard]] constexpr bool decided() const noexcept { return decision != Decision::NONE || state == CANCELLED; }

    inline void decide(Decision d) {
        decision = d;
        cancel_children();
    }

    inline void cancel_children() {
        for (auto *child : children) {
            if (child) {
                child->cancel();
            }
        }
    }

    [[nodiscard]] inline usize find_child_index(const AsyncNode &child) const {
        auto idx = loia::find_index(children.as_span(), &child);
        lighter::check(idx.has_value(), "child not found in aggregate");
        return *idx;
    }

    std::coroutine_handle<> settle_if_idle() noexcept;

    std::coroutine_handle<> settle() noexcept;

    inline std::coroutine_handle<> arm_and_resume(AsyncNode &parent_node, SourceLocation loc) noexcept {
        detail::check_assert(parent_node.is_task_frame(), "AggregateOp parent must be a TaskFrame");

        this->set_location(loc);

        // Cancellation checkpoint: don't start any children under a parent
        // that is already cancelled.
        if (parent_node.state == CANCELLED) {
            auto *p = static_cast<TaskFrame *>(&parent_node);
            p->set_child(nullptr);
            return p->finalize();
        }

        static_cast<TaskFrame *>(&parent_node)->set_child(this);

        parent = &parent_node;
        pending = children.size();
        winner = k_npos;
        first_error_child = k_npos;
        first_cancel_child = k_npos;
        decision = Decision::NONE;
        settled = false;
        state = RUNNING;

        {
            Pin held(*this);

            for (auto *child : children) {
                detail::check_assert(child != nullptr, "AggregateOp child is null");
                child->attach(*this, loc);
            }

            for (auto *child : children) {
                if (decided()) {
                    break;
                }
                child->resume();
            }
        }

        return settle_if_idle();
    }
};

struct IoOp : AsyncNode {
protected:
    friend struct AsyncNode;

    using on_cancel = void (*)(IoOp *self);

    constexpr explicit IoOp(NodeKind k = NodeKind::SYSTEM_IO) noexcept : AsyncNode(k) {}

    /// Callback invoked when this operation is cancelled (e.g. to close a uv handle).
    on_cancel action = nullptr;

    AsyncNode *parent = nullptr;

public:
    void complete() noexcept;

    [[nodiscard]] constexpr const AsyncNode *get_parent() const noexcept { return parent; }
};

// ============================================================================
// Awaitable / Awaiter concepts
// ============================================================================

namespace detail {

template <typename T>
inline decltype(auto) get_awaiter(T &&value) {
    if constexpr (requires { loia::forward<T>(value).operator co_await(); }) {
        return loia::forward<T>(value).operator co_await();
    } else if constexpr (requires { operator co_await(loia::forward<T>(value)); }) {
        return operator co_await(loia::forward<T>(value));
    } else {
        return loia::forward<T>(value);
    }
}

template <typename T>
using awaiter_t = decltype(get_awaiter(loia::declval<T>()));

struct AwaitProbePromise : AsyncNode {
    constexpr AwaitProbePromise() noexcept : AsyncNode(NodeKind::TASK) {}
};

using await_probe_handle = std::coroutine_handle<AwaitProbePromise>;

template <typename T>
concept Awaiter = requires(T &&value, await_probe_handle handle) {
    { loia::forward<T>(value).await_ready() } -> loia::ConvertibleTo<bool>;
    loia::forward<T>(value).await_suspend(handle);
    loia::forward<T>(value).await_resume();
};

template <typename T>
concept awaitable = requires(T &&value) { get_awaiter(loia::forward<T>(value)); } && Awaiter<awaiter_t<T>>;

template <typename T>
using await_result_t = decltype(loia::declval<awaiter_t<T>>().await_resume());

} // namespace detail

// ============================================================================
// Relay & EventLoop
// ============================================================================

/// A thread-safe Relay for posting callbacks to an Event loop.
struct Relay {
    enum class KeepAlive { NO, YES };

    constexpr Relay() noexcept = default;

    Relay(const Relay &) = delete;
    Relay &operator=(const Relay &) = delete;

    Relay(Relay &&other) noexcept;
    Relay &operator=(Relay &&other) noexcept;

    ~Relay();

    void send(UniqueFn<void()> callback);

    void hold() noexcept;

    void release() noexcept;

    [[nodiscard]] constexpr bool holding_loop() const noexcept { return holds > 0; }

    /// Opaque implementation detail. Defined in loop.cpp.
    struct Self;

private:
    friend struct EventLoop;

    explicit Relay(Self *p, KeepAlive keep_alive) noexcept;

    void release_hold() noexcept;

    Self *self = nullptr;
    usize holds = 0;
};

/// Runs an Event loop backed by libuv.
struct EventLoop {
    EventLoop();

    EventLoop(const EventLoop &) = delete;
    EventLoop &operator=(const EventLoop &) = delete;
    EventLoop(EventLoop &&) = delete;
    EventLoop &operator=(EventLoop &&) = delete;

    ~EventLoop();

    /// Returns the Event loop running on the current thread.
    static EventLoop &current();

    /// Returns true if a loop is running on the current thread.
    static bool has_current() noexcept;

    /// Opaque implementation detail. Defined in loop.cpp.
    struct Self;

    /// Internal accessor for the implementation struct.
    [[nodiscard]] inline Self *operator->() noexcept { return self.get(); }

    friend struct AsyncNode;
    friend struct InterruptSource;

    /// Opaque pointer to the underlying native loop (uv_loop_t *).
    [[nodiscard]] void *native_handle() noexcept;

    [[nodiscard]] const void *native_handle() const noexcept;

    i32 run();

    void stop();

    Relay create_relay(Relay::KeepAlive keep_alive = Relay::KeepAlive::YES);

    void on_destroy(UniqueFn<void()> callback);

    template <typename TaskT>
    inline void schedule(TaskT &&task, SourceLocation location = SourceLocation::current()) {
        detail::check_assert(self != nullptr && static_cast<bool>(task.h) && task.h.promise().state == AsyncNode::PENDING,
                             "EventLoop::schedule requires a pending Task");
        auto &promise = task.h.promise();
        if constexpr (loia::is_rvalue_reference_v<TaskT &&>) {
            promise.root = true;
            task.release();
        }

        schedule(static_cast<AsyncNode &>(promise), location);
    }

    void defer_resume(AsyncNode &node);

    void drain_deferred();

private:
    /// Starts a lifetime-bound background Task immediately so its owner can
    /// cancel it before run().
    void start(AsyncNode &frame, SourceLocation location = SourceLocation::current());

    void schedule(AsyncNode &frame, SourceLocation location);

    UniqueHandle<Self> self;
};

/// Convenience: creates a loop, schedules all tasks, runs to completion,
/// and returns a tuple of their values (via task.value()).
template <typename... Tasks>
inline auto run(Tasks &&...tasks) {
    EventLoop loop;
    (loop.schedule(tasks), ...);
    loop.run();
    return loia::Tuple(loia::move(tasks.value())...);
}

// ============================================================================
// PromiseResult, PromiseException, TransitionAwait, cancel(), or_fail(), fail()
// ============================================================================

template <typename T, typename E, typename C>
struct PromiseResult {
    loia::Optional<Outcome<T, E, void>> value;

    [[nodiscard]] inline bool has_error_result() const noexcept {
        if constexpr (loia::is_void_v<E>) {
            return false;
        } else {
            return value.has_value() && value->has_error();
        }
    }

    template <typename U>
    inline void return_value(U &&val) noexcept {
        value.emplace(loia::forward<U>(val));
    }
};

template <typename E, typename C>
struct PromiseResult<void, E, C> {
    loia::Optional<Outcome<void, E, void>> value;

    [[nodiscard]] inline bool has_error_result() const noexcept {
        if constexpr (loia::is_void_v<E>) {
            return false;
        } else {
            return value.has_value() && value->has_error();
        }
    }

    inline void return_void() noexcept { value.emplace(); }
};

struct PromiseException {
    [[noreturn]] inline void unhandled_exception() noexcept { lighter::panic("unhandled exception in coroutine"); }
};

struct TransitionAwait {
    AsyncNode::State state = AsyncNode::PENDING;

    [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }

    template <typename Promise>
    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> handle) const noexcept {
        auto &promise = handle.promise();
        if (state == AsyncNode::FINISHED) {
            if (promise.state == AsyncNode::FAILED) {
                return promise.finalize();
            }
            detail::check_assert(promise.state == AsyncNode::RUNNING || promise.state == AsyncNode::CANCELLED,
                                 "TransitionAwait expects RUNNING or CANCELLED task");
            // Real errors outrank Cancellation (trio semantics): a Task that
            // fails after being cancelled still reports the Error.
            if (promise.has_error_result()) {
                promise.state = AsyncNode::FAILED;
            } else if (promise.state != AsyncNode::CANCELLED) {
                promise.state = state;
            }
        } else if (state == AsyncNode::CANCELLED) {
            promise.state = state;
        } else {
            lighter::panic("unexpected Task state");
        }
        return promise.finalize();
    }

    [[noreturn]] inline void await_resume() const noexcept { lighter::panic("TransitionAwait::await_resume is unreachable"); }
};

[[nodiscard]] constexpr TransitionAwait cancel() noexcept { return TransitionAwait{AsyncNode::CANCELLED}; }

template <typename OutcomeT>
struct OrFailAwait {
    OutcomeT result;
};

template <typename OutcomeT>
concept or_fail_result =
    is_outcome_v<loia::remove_cvref_t<OutcomeT>> && loia::is_void_v<typename loia::remove_cvref_t<OutcomeT>::cancel_type> &&
    (!loia::is_void_v<typename loia::remove_cvref_t<OutcomeT>::error_type>);

template <typename OutcomeT>
    requires or_fail_result<OutcomeT>
[[nodiscard]] inline auto or_fail(OutcomeT &&result) {
    return OrFailAwait<loia::remove_cvref_t<OutcomeT>>{loia::forward<OutcomeT>(result)};
}

template <typename... Args>
struct FailAwait {
    loia::Tuple<Args &&...> args;
};

template <typename... Args>
[[nodiscard]] inline auto fail(Args &&...args) noexcept {
    return FailAwait<Args...>{loia::forward_as_tuple(loia::forward<Args>(args)...)};
}

template <typename OutcomeT>
struct OrFailResumeAwait {
    OutcomeT result;
    bool finish = false;

    [[nodiscard]] constexpr bool await_ready() const noexcept { return !finish; }

    template <typename Promise>
    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> handle) const noexcept {
        return TransitionAwait{AsyncNode::FINISHED}.await_suspend(handle);
    }

    inline decltype(auto) await_resume() noexcept {
        if constexpr (!loia::is_void_v<typename OutcomeT::value_type>) {
            return loia::move(*result);
        }
    }
};

// ============================================================================
// Task<T, E, C>
// ============================================================================

namespace detail {

template <typename TaskT>
struct OrFailProxy {
    TaskT inner;
};

template <typename ParentPromise, typename ParentError, typename ChildTask>
inline std::coroutine_handle<> propagate_fail(AsyncNode &child_node, AsyncNode &parent_node) {
    auto *child = static_cast<typename ChildTask::promise_type *>(&child_node);
    auto *parent = static_cast<ParentPromise *>(&parent_node);
    auto *child_task = static_cast<TaskFrame *>(&child_node);
    auto *parent_task = static_cast<TaskFrame *>(&parent_node);

    child_task->clear_error_hook();

    detail::check_assert(child->value.has_value() && child->value->has_error(), "propagate_fail expects failed child");
    parent->value.emplace(outcome_error(ParentError(loia::move(*child->value).error())));
    parent_task->state = AsyncNode::FAILED;
    return parent_task->finalize();
}

template <typename ParentPromise, typename ParentError, typename ChildTask>
struct OrFailTaskAwait {
    typename ChildTask::Awaiter inner;

    [[nodiscard]] inline bool await_ready() noexcept { return inner.await_ready(); }

    inline auto await_suspend(std::coroutine_handle<ParentPromise> h, SourceLocation location = SourceLocation::current()) noexcept {
        inner.awaitee.h.promise().set_error_hook(&propagate_fail<ParentPromise, ParentError, ChildTask>);
        return inner.await_suspend(h, location);
    }

    inline auto await_resume() {
        inner.awaitee.h.promise().clear_error_hook();
        if constexpr (!loia::is_void_v<typename ChildTask::value_type>) {
            auto result = inner.await_resume();
            return typename ChildTask::value_type(loia::move(*result));
        } else {
            loia::ignore = inner.await_resume();
        }
    }
};

} // namespace detail

template <typename T, typename E>
struct TaskReturnObject;

template <typename T, typename E>
struct TaskPromiseObject : TaskFrame, PromiseResult<T, E, void>, PromiseException {
    using coroutine_handle = std::coroutine_handle<TaskPromiseObject>;

    using PromiseResult<T, E, void>::value;

    [[nodiscard]] inline auto handle() noexcept { return coroutine_handle::from_promise(*this); }

    [[nodiscard]] constexpr auto initial_suspend() const noexcept { return std::suspend_always{}; }

    [[nodiscard]] constexpr auto final_suspend() const noexcept { return TransitionAwait{AsyncNode::FINISHED}; }

    [[nodiscard]] inline auto get_return_object() noexcept { return TaskReturnObject<T, E>{handle()}; }

    template <typename... Args>
    inline auto await_transform(FailAwait<Args...> &&failed) noexcept
        requires(!loia::is_void_v<E>) && loia::is_destructible_v<E> && loia::is_constructible_v<E, Args...>
    {
        value.emplace(outcome_error(
            loia::apply([](auto &&...forwarded) { return E(loia::forward<decltype(forwarded)>(forwarded)...); }, loia::move(failed.args))));
        return TransitionAwait{AsyncNode::FINISHED};
    }

    template <typename OutcomeT>
    inline auto await_transform(OrFailAwait<OutcomeT> &&failed) noexcept
        requires(!loia::is_void_v<E>) &&
                or_fail_result<OutcomeT> && loia::is_destructible_v<E> && loia::is_constructible_v<E, typename OutcomeT::error_type>
    {
        if (failed.result.has_error()) {
            value.emplace(outcome_error(E(loia::move(failed.result).error())));
            return OrFailResumeAwait<OutcomeT>{loia::move(failed.result), true};
        }
        return OrFailResumeAwait<OutcomeT>{loia::move(failed.result), false};
    }

    template <typename ChildT, typename ChildE>
    inline auto await_transform(detail::OrFailProxy<Task<ChildT, ChildE, void>> &&wrapped) noexcept
        requires(!loia::is_void_v<E>) && loia::is_destructible_v<E> && loia::is_constructible_v<E, ChildE>
    {
        using child_task = Task<ChildT, ChildE, void>;
        return detail::OrFailTaskAwait<TaskPromiseObject, E, child_task>{loia::move(wrapped.inner).operator co_await()};
    }

    template <typename Awaitable>
    inline decltype(auto) await_transform(Awaitable &&awaitable) noexcept {
        return loia::forward<Awaitable>(awaitable);
    }

    inline TaskPromiseObject() noexcept { this->address = handle().address(); }
};

template <typename T, typename E>
struct TaskReturnObject {
    using promise_type = TaskPromiseObject<T, E>;
    using coroutine_handle = std::coroutine_handle<promise_type>;

    coroutine_handle handle;

    operator Task<T, E, void>() & noexcept;

    operator Task<T, E, void>() && noexcept;

    operator Task<T, E, Cancellation>() & noexcept;

    operator Task<T, E, Cancellation>() && noexcept;
};

template <typename T, typename E, typename C>
struct Task {
    friend struct EventLoop;
    template <typename, typename, typename>
    friend struct Task;
    template <typename, typename, typename>
    friend struct detail::OrFailTaskAwait;

    static_assert(loia::is_void_v<C> || loia::SameAs<C, Cancellation>, "Task only supports void or Cancellation cancel channels");

    using value_type = T;
    using error_type = E;
    using cancel_type = C;

    using promise_type = TaskPromiseObject<T, E>;

    using coroutine_handle = std::coroutine_handle<promise_type>;
    using result_type = loia::conditional_t<loia::is_void_v<E> && loia::is_void_v<C>,
                                            loia::conditional_t<loia::is_void_v<T>, loia::NullOptT, T>, Outcome<T, E, C>>;
    using value_result_type =
        loia::conditional_t<loia::is_void_v<E>, loia::conditional_t<loia::is_void_v<T>, loia::NullOptT, loia::Optional<T>>,
                            loia::Optional<Outcome<T, E, void>>>;

    struct Awaiter {
        Task awaitee;

        [[nodiscard]] constexpr bool await_ready() noexcept { return false; }

        template <typename Promise>
        inline auto await_suspend(std::coroutine_handle<Promise> h, SourceLocation location = SourceLocation::current()) noexcept {
            return awaitee.h.promise().start(h.promise(), location);
        }

        inline auto await_resume() {
            auto &promise = awaitee.h.promise();

            if constexpr (loia::is_void_v<E> && loia::is_void_v<C>) {
                if (promise.state != AsyncNode::FINISHED) {
                    lighter::panic("Task resumed in non-FINISHED state");
                }
                if constexpr (!loia::is_void_v<T>) {
                    detail::check_assert(promise.value.has_value(), "Task completed without storing a value");
                    return loia::move(**promise.value);
                }
            } else {
                using R = Outcome<T, E, C>;

                if (promise.state == AsyncNode::CANCELLED) {
                    if constexpr (!loia::is_void_v<C>) {
                        return R(outcome_cancel(C{}));
                    } else {
                        lighter::panic("uncaught Task cancellation");
                    }
                }

                if constexpr (loia::is_void_v<E>) {
                    detail::check_assert(promise.state == AsyncNode::FINISHED, "Task must be FINISHED");
                } else {
                    detail::check_assert(promise.state == AsyncNode::FINISHED || promise.state == AsyncNode::FAILED,
                                         "Task must be FINISHED or FAILED");
                }
                detail::check_assert(promise.value.has_value(), "Task completed without storing an outcome");

                if constexpr (!loia::is_void_v<E>) {
                    if (promise.value->has_error()) {
                        return R(outcome_error(loia::move(*promise.value).error()));
                    }
                }

                if constexpr (!loia::is_void_v<T>) {
                    return R(loia::move(**promise.value));
                } else {
                    return R();
                }
            }
        }
    };

    inline auto operator co_await() && noexcept { return Awaiter{loia::move(*this)}; }

    inline auto or_fail() && noexcept
        requires(!loia::is_void_v<E>) && loia::is_void_v<C>
    {
        return detail::OrFailProxy<Task>{loia::move(*this)};
    }

    constexpr Task() noexcept = default;

    inline explicit Task(coroutine_handle h) noexcept : h(h) {
        if constexpr (!loia::is_void_v<C>) {
            this->h.promise().intercept_cancel();
        }
    }

    Task(const Task &) = delete;

    inline Task(Task &&other) noexcept : h(other.h) { other.h = nullptr; }

    Task &operator=(const Task &) = delete;

    inline Task &operator=(Task &&other) noexcept {
        if (this != loia::addressof(other)) {
            if (static_cast<bool>(h)) {
                h.destroy();
            }
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }

    inline ~Task() noexcept {
        if (static_cast<bool>(h)) {
            h.destroy();
        }
    }

    [[nodiscard]] inline result_type result() {
        detail::check_assert(static_cast<bool>(h) && h.promise().is_terminal() && (!h.promise().is_cancelled() || !loia::is_void_v<C>),
                             "Task::result() called on non-terminal or uncaught-cancelled Task");
        auto &&promise = h.promise();
        if constexpr (loia::is_void_v<E> && loia::is_void_v<C>) {
            if constexpr (!loia::is_void_v<T>) {
                detail::check_assert(promise.value.has_value(), "Task completed without storing a value");
                return loia::move(**promise.value);
            } else {
                return loia::nullopt;
            }
        } else if constexpr (loia::is_void_v<C>) {
            detail::check_assert(promise.value.has_value(), "Task completed without storing an outcome");
            return loia::move(*promise.value);
        } else {
            return take_outcome(promise);
        }
    }

    [[nodiscard]] inline value_result_type value() {
        detail::check_assert(static_cast<bool>(h) && h.promise().is_terminal(), "Task::value() called on non-terminal Task");
        auto &&promise = h.promise();
        if constexpr (loia::is_void_v<E>) {
            if constexpr (!loia::is_void_v<T>) {
                if (promise.value.has_value()) {
                    return loia::Optional<T>(loia::move(**promise.value));
                }
                return loia::Optional<T>();
            } else {
                return loia::nullopt;
            }
        } else {
            return loia::move(promise.value);
        }
    }

    inline void release() noexcept { this->h = nullptr; }

    inline AsyncNode *operator->() noexcept {
        detail::check_assert(static_cast<bool>(h), "Task handle is null");
        return &h.promise();
    }

    /// Adds Cancellation interception. Idempotent if already intercepting.
    inline Task<T, E, Cancellation> catch_cancel() && noexcept {
        detail::check_assert(static_cast<bool>(h), "Task handle is null");
        if constexpr (loia::SameAs<C, Cancellation>) {
            return loia::move(*this);
        } else {
            h.promise().intercept_cancel();
            auto handle = h;
            h = nullptr;
            using target = Task<T, E, Cancellation>;
            using target_handle = typename target::coroutine_handle;
            return target(target_handle::from_address(handle.address()));
        }
    }

private:
    static inline auto take_outcome(promise_type &promise) {
        using R = Outcome<T, E, Cancellation>;

        if (promise.state == AsyncNode::CANCELLED) {
            return R(outcome_cancel(Cancellation{}));
        }

        if constexpr (loia::is_void_v<E>) {
            detail::check_assert(promise.state == AsyncNode::FINISHED, "Task must be FINISHED");
        } else {
            detail::check_assert(promise.state == AsyncNode::FINISHED || promise.state == AsyncNode::FAILED,
                                 "Task must be FINISHED or FAILED");
        }
        detail::check_assert(promise.value.has_value(), "Task completed without storing an outcome");

        if constexpr (!loia::is_void_v<E>) {
            if (promise.value->has_error()) {
                return R(outcome_error(loia::move(*promise.value).error()));
            }
        }

        if constexpr (!loia::is_void_v<T>) {
            return R(loia::move(**promise.value));
        } else {
            return R();
        }
    }

    coroutine_handle h;
};

template <typename T, typename E>
inline TaskReturnObject<T, E>::operator Task<T, E, void>() & noexcept {
    auto out = Task<T, E, void>(handle);
    handle = nullptr;
    return out;
}

template <typename T, typename E>
inline TaskReturnObject<T, E>::operator Task<T, E, void>() && noexcept {
    auto out = Task<T, E, void>(handle);
    handle = nullptr;
    return out;
}

template <typename T, typename E>
inline TaskReturnObject<T, E>::operator Task<T, E, Cancellation>() & noexcept {
    handle.promise().intercept_cancel();
    auto out = Task<T, E, Cancellation>(handle);
    handle = nullptr;
    return out;
}

template <typename T, typename E>
inline TaskReturnObject<T, E>::operator Task<T, E, Cancellation>() && noexcept {
    handle.promise().intercept_cancel();
    auto out = Task<T, E, Cancellation>(handle);
    handle = nullptr;
    return out;
}

// ============================================================================
// Debug Graphviz DOT dump & executable path helpers
// ============================================================================

[[nodiscard]] loia::String dump_dot(const AsyncNode &root);

template <typename T, typename E, typename C>
[[nodiscard]] inline loia::String dump_dot(Task<T, E, C> &t) {
    return dump_dot(*t.operator->());
}

/// Returns the path to the current executable, or empty string on failure.
[[nodiscard]] inline loia::String executable_path() noexcept {
    auto res = loia::env::exe_path();
    return res.has_value() ? loia::move(*res) : loia::String{};
}

/// Returns the directory containing the current executable, or empty string on failure.
[[nodiscard]] inline loia::String executable_directory() noexcept {
    const auto path = executable_path();
    if (path.empty()) {
        return {};
    }
    return loia::String(loia::path::parent(path.view()));
}

// ============================================================================
// I/O awaiter & delivery helpers (zero <uv.h> dependency)
// ============================================================================

namespace detail {

struct SingleWaiter {
    IoOp *waiter = nullptr;

    [[nodiscard]] constexpr bool has_waiter() const noexcept { return waiter != nullptr; }

    constexpr void arm(IoOp &op) noexcept { waiter = &op; }

    constexpr void disarm() noexcept { waiter = nullptr; }
};

template <typename ResultT>
struct WaiterBinding : SingleWaiter {
    ResultT *active = nullptr;

    constexpr void arm(IoOp &op, ResultT &slot) noexcept {
        this->waiter = &op;
        active = &slot;
    }

    constexpr void disarm() noexcept {
        SingleWaiter::disarm();
        active = nullptr;
    }

    inline bool try_deliver(ResultT &&value) {
        if (this->waiter == nullptr || active == nullptr) {
            return false;
        }

        *active = loia::move(value);
        auto *w = this->waiter;
        disarm();
        w->complete();
        return true;
    }
};

template <typename Derived, AsyncNode::NodeKind Kind = AsyncNode::NodeKind::SYSTEM_IO>
struct AwaitOp : IoOp {
    constexpr AwaitOp() noexcept : IoOp(Kind) { this->action = &Derived::on_cancel; }

    template <typename CleanupFn>
    static inline void complete_cancel(IoOp *op, CleanupFn &&cleanup) noexcept {
        detail::check_assert(op != nullptr, "AwaitOp::complete_cancel op is null");
        auto *aw = static_cast<Derived *>(op);
        cleanup(*aw);
        aw->complete();
    }

    template <typename StatusT>
    inline bool mark_cancelled_if(StatusT status) noexcept {
        if (!lighter::is_uv_canceled(static_cast<i64>(status))) {
            return false;
        }

        this->state = AsyncNode::CANCELLED;
        return true;
    }
};

template <typename ResultT>
struct QueuedDelivery : WaiterBinding<ResultT> {
    loia::Ring<ResultT> pending;

    [[nodiscard]] inline bool has_pending() const noexcept { return !pending.empty(); }

    [[nodiscard]] inline ResultT take_pending() {
        detail::check_assert(!pending.empty(), "QueuedDelivery::take_pending on empty queue");
        auto out = loia::move(pending.front());
        pending.pop_front();
        return out;
    }

    inline void deliver(ResultT &&value) {
        if (!this->try_deliver(loia::move(value))) {
            pending.push_back(loia::move(value));
        }
    }

    inline void deliver(Error err)
        requires(!loia::SameAs<ResultT, Error>)
    {
        deliver(ResultT(outcome_error(err)));
    }
};

template <typename ResultT>
struct LatchedDelivery : WaiterBinding<ResultT> {
    loia::Optional<ResultT> pending;

    [[nodiscard]] inline bool has_pending() const noexcept { return pending.has_value(); }

    [[nodiscard]] inline const ResultT &peek_pending() const noexcept {
        detail::check_assert(pending.has_value(), "LatchedDelivery::peek_pending on empty latch");
        return *pending;
    }

    inline void deliver(ResultT value) {
        pending = value;
        this->try_deliver(loia::move(value));
    }

    inline void deliver(Error err)
        requires(!loia::SameAs<ResultT, Error>)
    {
        deliver(ResultT(outcome_error(err)));
    }
};

template <typename ValueT>
struct LatestValueDelivery : WaiterBinding<Result<ValueT>> {
    loia::Optional<Result<ValueT>> pending;

    [[nodiscard]] inline bool has_pending() const noexcept { return pending.has_value(); }

    [[nodiscard]] inline Result<ValueT> take_pending() {
        detail::check_assert(pending.has_value(), "LatestValueDelivery::take_pending on empty slot");
        Result<ValueT> out(loia::move(*pending));
        pending.reset();
        return out;
    }

    inline void deliver(Result<ValueT> &&value) {
        if (this->waiter != nullptr && this->active != nullptr) {
            this->try_deliver(loia::move(value));
            return;
        }

        pending = loia::move(value);
    }

    inline void deliver(Error err)
        requires(!loia::SameAs<ValueT, void>)
    {
        deliver(Result<ValueT>(outcome_error(err)));
    }
};

} // namespace detail

} // namespace lighter
