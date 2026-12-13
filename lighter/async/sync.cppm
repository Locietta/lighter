export module lighter.async:sync;

export import :task;

import loia.core;
import loia.mem;
import loia.containers.seq;
import loia.containers.tree;

#if defined(_MSC_VER) && !defined(__MINGW32__)
#define LIGHTER_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define LIGHTER_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif

export namespace lighter {

// ============================================================================
// Synchronization primitives
// ============================================================================

/// Shared base for synchronization resources. These are not awaitable runtime
/// nodes; WaitNode sub-objects bridge tasks into the wait queue.
struct SyncPrimitive {
    enum class Kind : u8 {
        MUTEX,
        EVENT,
        SEMAPHORE,
        CONDITION_VARIABLE,
    };

    friend struct AsyncNode;

    constexpr explicit SyncPrimitive(Kind k) noexcept : kind(k) {}

    const Kind kind;

    u32 line = 0;

    const char *file = nullptr;

    constexpr void set_location(SourceLocation loc) noexcept {
        file = loc.file_name();
        line = loc.line();
    }

    [[nodiscard]] constexpr SourceLocation source_location() const noexcept { return SourceLocation(file ? file : "", "", line, 0); }

    /// Appends a waiter to the end of the wait queue.
    void insert(WaitNode *link);

    /// Removes a waiter from the wait queue.
    void remove(WaitNode *link);

    [[nodiscard]] constexpr const WaitNode *get_head() const noexcept { return head; }

protected:
    [[nodiscard]] constexpr bool has_waiters() const noexcept { return head != nullptr; }

    inline WaitNode *pop_waiter() noexcept {
        auto *link = head;
        if (link) {
            remove(link);
        }
        return link;
    }

    bool resume_waiter(WaitNode &link) noexcept;

    bool cancel_waiter(WaitNode &link) noexcept;

    template <typename Fn>
    inline void drain_waiters(Fn &&fn) {
        while (auto *waiter = pop_waiter()) {
            fn(*waiter);
        }
    }

private:
    /// Head and tail of the intrusive doubly-linked waiter queue.
    WaitNode *head = nullptr;
    WaitNode *tail = nullptr;
};

struct Mutex : SyncPrimitive {
    constexpr Mutex(SourceLocation location = SourceLocation::current()) noexcept : SyncPrimitive(SyncPrimitive::Kind::MUTEX) {
        this->set_location(location);
    }

    Mutex(const Mutex &) = delete;
    Mutex &operator=(const Mutex &) = delete;

    struct LockAwaiter : WaitNode {
        constexpr explicit LockAwaiter(Mutex &owner) noexcept : WaitNode(AsyncNode::NodeKind::MUTEX_WAITER), owner(&owner) {
            abandon_context = &owner;
            abandon = &abandon_grant;
        }

        [[nodiscard]] inline bool await_ready() noexcept { return owner->try_lock(); }

        template <typename Promise>
        inline auto await_suspend(std::coroutine_handle<Promise> h, SourceLocation location = SourceLocation::current()) noexcept {
            owner->insert(this);
            return attach(h.promise(), location);
        }

        constexpr void await_resume() noexcept {
            abandon_context = nullptr;
            abandon = nullptr;
        }

    private:
        static inline void abandon_grant(void *context) noexcept {
            if (auto *owner = static_cast<Mutex *>(context)) {
                owner->unlock();
            }
        }

        Mutex *owner = nullptr;
    };

    [[nodiscard]] constexpr LockAwaiter lock() noexcept { return LockAwaiter(*this); }

    [[nodiscard]] inline bool try_lock() noexcept {
        if (locked) {
            return false;
        }
        locked = true;
        return true;
    }

    inline void unlock() noexcept {
        detail::check_assert(locked, "Mutex::unlock called when not locked");
        while (auto *waiter = pop_waiter()) {
            if (resume_waiter(*waiter)) {
                return;
            }
        }
        locked = false;
    }

private:
    bool locked = false;
};

struct Semaphore : SyncPrimitive {
    inline explicit Semaphore(isize initial = 0, SourceLocation location = SourceLocation::current()) noexcept
        : SyncPrimitive(SyncPrimitive::Kind::SEMAPHORE) {
        detail::check_assert(initial >= 0, "Semaphore initial count must be non-negative");
        this->set_location(location);
        count = initial;
    }

    Semaphore(const Semaphore &) = delete;
    Semaphore &operator=(const Semaphore &) = delete;

    struct AcquireAwaiter : WaitNode {
        constexpr explicit AcquireAwaiter(Semaphore &owner) noexcept : WaitNode(AsyncNode::NodeKind::EVENT_WAITER), owner(&owner) {
            abandon_context = &owner;
            abandon = &abandon_grant;
        }

        [[nodiscard]] inline bool await_ready() noexcept { return owner->try_acquire(); }

        template <typename Promise>
        inline auto await_suspend(std::coroutine_handle<Promise> h, SourceLocation location = SourceLocation::current()) noexcept {
            owner->insert(this);
            return attach(h.promise(), location);
        }

        constexpr void await_resume() noexcept {
            abandon_context = nullptr;
            abandon = nullptr;
        }

    private:
        static inline void abandon_grant(void *context) noexcept {
            if (auto *owner = static_cast<Semaphore *>(context)) {
                owner->release();
            }
        }

        Semaphore *owner = nullptr;
    };

    [[nodiscard]] constexpr AcquireAwaiter acquire() noexcept { return AcquireAwaiter(*this); }

    [[nodiscard]] inline bool try_acquire() noexcept {
        if (count <= 0) {
            return false;
        }
        count -= 1;
        return true;
    }

    inline void release(isize n = 1) {
        detail::check_assert(n >= 0, "Semaphore::release count must be non-negative");
        for (isize i = 0; i < n; ++i) {
            bool transferred = false;
            if (has_waiters()) {
                while (auto *waiter = pop_waiter()) {
                    if (resume_waiter(*waiter)) {
                        transferred = true;
                        break;
                    }
                }
            }

            if (!transferred) {
                count += 1;
            }
        }
    }

private:
    isize count = 0;
};

struct Event : SyncPrimitive {
    constexpr explicit Event(bool signaled = false, SourceLocation location = SourceLocation::current()) noexcept
        : SyncPrimitive(SyncPrimitive::Kind::EVENT), signaled(signaled) {
        this->set_location(location);
    }

    Event(const Event &) = delete;
    Event &operator=(const Event &) = delete;

    struct WaitAwaiter : WaitNode {
        constexpr explicit WaitAwaiter(Event &owner) noexcept : WaitNode(AsyncNode::NodeKind::EVENT_WAITER), owner(&owner) {}

        [[nodiscard]] inline bool await_ready() noexcept { return owner->is_set(); }

        template <typename Promise>
        inline auto await_suspend(std::coroutine_handle<Promise> h, SourceLocation location = SourceLocation::current()) noexcept {
            owner->insert(this);
            return attach(h.promise(), location);
        }

        [[nodiscard]] inline Outcome<void, void, Cancellation> await_resume() noexcept {
            if (this->state == AsyncNode::CANCELLED) {
                return outcome_cancel(Cancellation{});
            }

            return {};
        }

    private:
        Event *owner = nullptr;
    };

    /// Waits until the Event is set. If the current wait queue is interrupted,
    /// Cancellation is propagated through the returned Task.
    inline Task<> wait() {
        auto result = co_await WaitAwaiter(*this);
        if (result.is_cancelled()) {
            co_await cancel();
        }
    }

    inline void set() noexcept {
        signaled = true;
        drain_waiters([this](WaitNode &waiter) { resume_waiter(waiter); });
    }

    constexpr void reset() noexcept { signaled = false; }

    /// Interrupts the current wait queue without changing the signaled state.
    inline void interrupt() noexcept {
        drain_waiters([this](WaitNode &waiter) { cancel_waiter(waiter); });
    }

    [[nodiscard]] constexpr bool is_set() const noexcept { return signaled; }

private:
    bool signaled = false;
};

struct ConditionVariable : SyncPrimitive {
    constexpr ConditionVariable(SourceLocation location = SourceLocation::current()) noexcept
        : SyncPrimitive(SyncPrimitive::Kind::CONDITION_VARIABLE) {
        this->set_location(location);
    }

    ConditionVariable(const ConditionVariable &) = delete;
    ConditionVariable &operator=(const ConditionVariable &) = delete;

    struct WaitAwaiter : WaitNode {
        constexpr explicit WaitAwaiter(ConditionVariable &owner) noexcept : WaitNode(AsyncNode::NodeKind::EVENT_WAITER), owner(&owner) {}

        [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }

        template <typename Promise>
        inline auto await_suspend(std::coroutine_handle<Promise> h, SourceLocation location = SourceLocation::current()) noexcept {
            owner->insert(this);
            return attach(h.promise(), location);
        }

        constexpr void await_resume() noexcept {}

    private:
        ConditionVariable *owner = nullptr;
    };

    inline Task<> wait(Mutex &m) {
        m.unlock();
        co_await WaitAwaiter(*this);
        co_await m.lock();
    }

    inline void notify_one() {
        while (auto *waiter = pop_waiter()) {
            if (resume_waiter(*waiter)) {
                break;
            }
        }
    }

    inline void notify_all() {
        drain_waiters([this](WaitNode &waiter) { resume_waiter(waiter); });
    }
};

// ============================================================================
// Graph traversal helpers (walk.h)
// ============================================================================

[[nodiscard]] inline const AsyncNode *get_parent(const AsyncNode &node) noexcept {
    using NK = AsyncNode::NodeKind;
    switch (node.kind) {
        case NK::TASK: return static_cast<const TaskFrame &>(node).get_parent();
        case NK::MUTEX_WAITER:
        case NK::EVENT_WAITER: return static_cast<const WaitNode &>(node).get_parent();
        case NK::WHEN_ALL:
        case NK::WHEN_ANY:
        case NK::TASK_GROUP: return static_cast<const AggregateOp &>(node).get_parent();
        case NK::SYSTEM_IO: return static_cast<const IoOp &>(node).get_parent();
    }
    return nullptr;
}

[[nodiscard]] inline const SyncPrimitive *get_resource(const AsyncNode &node) noexcept {
    using NK = AsyncNode::NodeKind;
    switch (node.kind) {
        case NK::MUTEX_WAITER:
        case NK::EVENT_WAITER: return static_cast<const WaitNode &>(node).get_resource();
        default: return nullptr;
    }
}

template <typename Derived>
struct AsyncVisitor {
    inline void walk_node(const AsyncNode &node) {
        if (!visited_.insert(&node).second) {
            return;
        }

        using NK = AsyncNode::NodeKind;
        switch (node.kind) {
            case NK::TASK: {
                auto &task = static_cast<const TaskFrame &>(node);
                if (!derived().visit_task(task)) {
                    return;
                }
                if (auto *child = task.get_child()) {
                    derived().visit_edge(&task, child);
                    walk_node(*child);
                }
                break;
            }

            case NK::MUTEX_WAITER:
            case NK::EVENT_WAITER: {
                auto &wn = static_cast<const WaitNode &>(node);
                if (!derived().visit_wait_node(wn)) {
                    return;
                }
                if (auto *res = wn.get_resource()) {
                    derived().visit_edge(&wn, res);
                    walk_sync(*res);
                }
                break;
            }

            case NK::WHEN_ALL:
            case NK::WHEN_ANY:
            case NK::TASK_GROUP: {
                auto &agg = static_cast<const AggregateOp &>(node);
                if (!derived().visit_aggregate(agg)) {
                    return;
                }
                for (auto *child : agg.get_children()) {
                    if (child) {
                        derived().visit_edge(&agg, child);
                        walk_node(*child);
                    }
                }
                break;
            }

            case NK::SYSTEM_IO: {
                derived().visit_io(static_cast<const IoOp &>(node));
                break;
            }
        }
    }

    inline void walk_sync(const SyncPrimitive &resource) {
        if (!visited_.insert(&resource).second) {
            return;
        }

        if (!derived().visit_sync(resource)) {
            return;
        }
        for (auto *w = resource.get_head(); w; w = w->get_next()) {
            derived().visit_edge(&resource, w);
            walk_node(*w);
        }
    }

    inline void reset() noexcept { visited_.clear(); }

protected:
    constexpr bool visit_task(const TaskFrame &) noexcept { return true; }

    constexpr bool visit_wait_node(const WaitNode &) noexcept { return true; }

    constexpr bool visit_aggregate(const AggregateOp &) noexcept { return true; }

    constexpr bool visit_io(const IoOp &) noexcept { return true; }

    constexpr bool visit_sync(const SyncPrimitive &) noexcept { return true; }

    constexpr void visit_edge(const void *, const void *) noexcept {}

private:
    [[nodiscard]] constexpr Derived &derived() noexcept { return static_cast<Derived &>(*this); }

    loia::BTreeSet<const void *> visited_;
};

// ============================================================================
// Combinator & range traits
// ============================================================================

namespace detail {

template <typename T>
inline constexpr bool is_task_v = is_specialization_of<Task, loia::remove_cvref_t<T>>;

template <typename T>
using normalized_await_result_t = await_result_t<loia::remove_cvref_t<T> &&>;

template <typename T, typename = void>
struct NormalizedTask;

template <typename T>
struct NormalizedTask<T, loia::enable_if_t<is_task_v<T>>> {
    using type = loia::remove_cvref_t<T>;
};

template <typename T>
struct NormalizedTask<T, loia::enable_if_t<!is_task_v<T> && awaitable<loia::remove_cvref_t<T> &&>>> {
    using type = Task<normalized_await_result_t<T>>;
};

template <typename T>
using normalized_task_t = typename NormalizedTask<T>::type;

template <typename T, typename E, typename C>
inline Task<T, E, C> normalize_task(Task<T, E, C> &&t) noexcept {
    return loia::move(t);
}

template <typename Awaitable>
    requires(!is_task_v<Awaitable>) && (!loia::is_reference_v<Awaitable>) && loia::is_destructible_v<loia::remove_cvref_t<Awaitable>> &&
            loia::is_constructible_v<loia::remove_cvref_t<Awaitable>, Awaitable &&> && awaitable<loia::remove_cvref_t<Awaitable> &&>
inline auto normalize_task_impl(loia::remove_cvref_t<Awaitable> value) -> Task<normalized_await_result_t<Awaitable>> {
    if constexpr (!loia::is_void_v<normalized_await_result_t<Awaitable>>) {
        co_return co_await loia::move(value);
    } else {
        co_await loia::move(value);
    }
}

template <typename Awaitable>
    requires(!is_task_v<Awaitable>) && (!loia::is_reference_v<Awaitable>) && loia::is_destructible_v<loia::remove_cvref_t<Awaitable>> &&
            loia::is_constructible_v<loia::remove_cvref_t<Awaitable>, Awaitable &&> && awaitable<loia::remove_cvref_t<Awaitable> &&>
inline auto normalize_task(Awaitable &&input) -> Task<normalized_await_result_t<Awaitable>> {
    return normalize_task_impl<Awaitable>(loia::remove_cvref_t<Awaitable>(loia::forward<Awaitable>(input)));
}

template <typename T, typename E, typename C>
inline AsyncNode *node_from(Task<T, E, C> &t) noexcept {
    return t.operator->();
}

template <typename TaskT>
using task_error_type_t = typename TaskT::error_type;

template <typename TaskT>
using task_cancel_type_t = typename TaskT::cancel_type;

template <typename... Ts>
struct TypeList {};

template <typename KeptList, typename... Remaining>
struct AggregateChannelStep;

template <>
struct AggregateChannelStep<TypeList<>> {
    using type = void;
};

template <typename T>
struct AggregateChannelStep<TypeList<T>> {
    using type = T;
};

template <typename T0, typename T1, typename... Rest>
struct AggregateChannelStep<TypeList<T0, T1, Rest...>> {
    using type = loia::Variant<T0, T1, Rest...>;
};

template <typename... Kept, typename Next, typename... Rest>
struct AggregateChannelStep<TypeList<Kept...>, Next, Rest...>
    : AggregateChannelStep<
          loia::conditional_t<loia::is_void_v<Next> || is_one_of<Next, Kept...>, TypeList<Kept...>, TypeList<Kept..., Next>>, Rest...
      > {};

/// Aggregate per-task channel types into one: drop voids, deduplicate
/// (keeping first-seen order), then void / T / loia::Variant<Ts...> for
/// zero / one / many distinct survivors.
template <typename... Ts>
using aggregated_channel_t = typename AggregateChannelStep<TypeList<>, Ts...>::type;

template <typename T>
using promote_void_cancel_t = loia::conditional_t<loia::is_void_v<T>, Cancellation, T>;

template <typename... Ts>
inline constexpr bool any_non_void_v = (!loia::is_void_v<Ts> || ...);

template <typename... Ts>
using aggregated_cancel_t = loia::conditional_t<any_non_void_v<Ts...>, aggregated_channel_t<promote_void_cancel_t<Ts>...>, void>;

template <typename... Ts>
using task_group_error_type_t = aggregated_channel_t<Ts...>;

template <typename TaskT>
using task_result_t = decltype(loia::declval<TaskT &>().result());

template <typename Success, typename E, typename C>
using aggregate_result_t = loia::conditional_t<loia::is_void_v<E> && loia::is_void_v<C>, Success, Outcome<Success, E, C>>;

template <bool CaptureCancel, typename ResultT>
inline auto strip_channels_from_result(ResultT &&result) {
    return loia::forward<ResultT>(result);
}

template <bool CaptureCancel, typename T, typename E, typename C>
inline auto strip_channels_from_result(Outcome<T, E, C> &&result) {
    using type = loia::conditional_t<loia::is_void_v<C> || CaptureCancel, loia::conditional_t<loia::is_void_v<T>, loia::NullOptT, T>,
                                     Outcome<T, void, C>>;

    if constexpr (!loia::is_void_v<E>) {
        detail::check_assert(!result.has_error(), "strip_channels_from_result received error outcome");
    }

    if constexpr (!loia::is_void_v<C>) {
        if constexpr (!CaptureCancel) {
            if (result.is_cancelled()) {
                return type(outcome_cancel(loia::move(result).cancellation()));
            }
        } else {
            detail::check_assert(!result.is_cancelled(), "strip_channels_from_result received cancelled outcome");
        }
    }

    if constexpr (loia::is_void_v<T>) {
        if constexpr (loia::is_void_v<C> || CaptureCancel) {
            return loia::nullopt;
        } else {
            return type();
        }
    } else {
        if constexpr (loia::is_void_v<C> || CaptureCancel) {
            return loia::move(*result);
        } else {
            return type(loia::move(*result));
        }
    }
}

template <typename TaskT, bool CaptureCancel>
using task_success_t = decltype(strip_channels_from_result<CaptureCancel>(loia::declval<task_result_t<TaskT>>()));

template <typename TaskT>
inline auto take_result(TaskT &task) {
    return task.result();
}

template <bool CaptureCancel, typename TaskT>
inline auto take_success_result(TaskT &task) {
    return strip_channels_from_result<CaptureCancel>(take_result(task));
}

template <typename TaskT>
struct RangeTasks {
    using task_type = TaskT;
};

namespace range_detail {

void begin() = delete;
void end() = delete;
void size() = delete;

template <typename T>
concept range_size_type = loia::Integral<loia::remove_cvref_t<T>> && !loia::SameAs<loia::remove_cvref_t<T>, bool>;

template <typename T, usize N>
constexpr auto begin_of(T (&array)[N]) noexcept -> T * {
    return array;
}

template <typename T, usize N>
constexpr auto end_of(T (&array)[N]) noexcept -> T * {
    return array + N;
}

template <typename T, usize N>
constexpr auto size_of(T (&)[N]) noexcept -> usize {
    return N;
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && requires(Range &range) {
        range.begin();
        range.end();
    }
constexpr auto begin_of(Range &range) noexcept(noexcept(range.begin())) -> decltype(range.begin()) {
    return range.begin();
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && requires(Range &range) {
        range.begin();
        range.end();
    }
constexpr auto end_of(Range &range) noexcept(noexcept(range.end())) -> decltype(range.end()) {
    return range.end();
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && (!requires(Range &range) {
                range.begin();
                range.end();
            }) && requires(Range &range) {
        begin(range);
        end(range);
    }
constexpr auto begin_of(Range &range) noexcept(noexcept(begin(range))) -> decltype(begin(range)) {
    return begin(range);
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && (!requires(Range &range) {
                range.begin();
                range.end();
            }) && requires(Range &range) {
        begin(range);
        end(range);
    }
constexpr auto end_of(Range &range) noexcept(noexcept(end(range))) -> decltype(end(range)) {
    return end(range);
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && requires(Range &range) {
        { range.size() } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(range.size())) -> usize {
    return static_cast<usize>(range.size());
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && (!requires(Range &range) {
                { range.size() } -> range_size_type;
            }) && requires(Range &range) {
        { size(range) } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(size(range))) -> usize {
    return static_cast<usize>(size(range));
}

template <typename Range>
    requires(!loia::is_array_v<Range>) && (!requires(Range &range) {
                { range.size() } -> range_size_type;
            }) && (!requires(Range &range) {
                { size(range) } -> range_size_type;
            }) && requires(Range &range) {
        { end_of(range) - begin_of(range) } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(end_of(range) - begin_of(range))) -> usize {
    return static_cast<usize>(end_of(range) - begin_of(range));
}

} // namespace range_detail

template <typename Iter, typename Sent>
concept range_iterator_pair = !loia::is_void_v<Iter> && !loia::is_void_v<Sent> && requires(Iter &it, Sent &sent) {
    { it != sent } -> loia::ConvertibleTo<bool>;
    ++it;
    *it;
    requires !loia::is_void_v<decltype(*it)>;
};

template <typename Range>
concept input_range = !loia::is_void_v<Range> &&
                      requires(Range &range) {
                          range_detail::begin_of(range);
                          range_detail::end_of(range);
                      } &&
                      range_iterator_pair<decltype(range_detail::begin_of(loia::declval<Range &>())),
                                          decltype(range_detail::end_of(loia::declval<Range &>()))>;

template <typename Range>
concept sized_range = input_range<Range> && requires(Range &range) {
    { range_detail::size_of(range) } -> loia::SameAs<usize>;
};

template <sized_range Range>
constexpr usize range_size(Range &range) noexcept(noexcept(range_detail::size_of(range))) {
    return range_detail::size_of(range);
}

template <typename Range>
using range_async_value_t = loia::remove_cvref_t<decltype(*range_detail::begin_of(loia::declval<Range &>()))>;

template <typename Range>
using normalized_range_task_t = normalized_task_t<range_async_value_t<Range>>;

template <typename Range>
concept async_range = input_range<Range> && awaitable<range_async_value_t<Range>>;

template <typename Return, usize I = 0, typename TupleT, typename F>
inline Return tuple_visit_at_return(usize index, TupleT &tuple, F &&f) {
    if constexpr (I < loia::tuple_size_v<loia::remove_reference_t<TupleT>>) {
        if (index == I) {
            return f(loia::integral_constant<usize, I>{}, loia::get<I>(tuple));
        }
        return tuple_visit_at_return<Return, I + 1>(index, tuple, loia::forward<F>(f));
    } else {
        lighter::panic("tuple_visit_at_return index out of bounds");
    }
}

[[noreturn]] void fail_empty_when_any_range();

} // namespace detail

// ============================================================================
// WhenOp, WhenAll, WhenAny, when_all, when_any
// ============================================================================

template <bool All, typename... Tasks>
struct WhenOp : AggregateOp {
private:
    static constexpr bool capture_cancel = !loia::is_void_v<detail::aggregated_cancel_t<detail::task_cancel_type_t<Tasks>...>>;

public:
    using error_type = detail::aggregated_channel_t<detail::task_error_type_t<Tasks>...>;
    using cancel_type = detail::aggregated_cancel_t<detail::task_cancel_type_t<Tasks>...>;

    using success_type = loia::conditional_t<All, loia::Tuple<detail::task_success_t<Tasks, capture_cancel>...>,
                                             loia::Variant<detail::task_success_t<Tasks, capture_cancel>...>>;

    using result_type = detail::aggregate_result_t<success_type, error_type, cancel_type>;

    template <detail::awaitable... U>
    inline explicit WhenOp(U... asyncs)
        : AggregateOp(All ? AsyncNode::NodeKind::WHEN_ALL : AsyncNode::NodeKind::WHEN_ANY),
          tasks(detail::normalize_task(loia::move(asyncs))...) {
        static_assert(All || sizeof...(Tasks) > 0, "WhenAny requires at least one Task");
        if constexpr (!loia::is_void_v<cancel_type>) {
            this->intercept_cancel();
        }
    }

    inline ~WhenOp() noexcept = default;

    [[nodiscard]] constexpr bool await_ready() const noexcept {
        if constexpr (All) {
            return sizeof...(Tasks) == 0;
        } else {
            return false;
        }
    }

    template <typename Promise>
    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> parent_handle,
                                                 SourceLocation location = SourceLocation::current()) noexcept {
        children.clear();
        children.reserve(sizeof...(Tasks));
        loia::apply([&](auto &...ts) { (children.push_back(detail::node_from(ts)), ...); }, tasks);
        return arm_and_resume(parent_handle.promise(), location);
    }

    inline auto await_resume() -> result_type {
        if constexpr (!loia::is_void_v<error_type>) {
            if (first_error_child != AggregateOp::k_npos) {
                auto error = detail::tuple_visit_at_return<error_type>(first_error_child, tasks, [&](auto, auto &task) -> error_type {
                    using task_t = loia::remove_reference_t<decltype(task)>;
                    if constexpr (!loia::is_void_v<detail::task_error_type_t<task_t>>) {
                        auto result = detail::take_result(task);
                        detail::check_assert(result.has_error(), "WhenOp error child must hold an error");
                        return error_type(loia::move(result).error());
                    } else {
                        lighter::panic("Error child must expose an Error channel");
                    }
                });
                return result_type(outcome_error(loia::move(error)));
            }
        }

        if constexpr (!loia::is_void_v<cancel_type>) {
            if (this->state == AsyncNode::CANCELLED) {
                detail::check_assert(first_cancel_child != AggregateOp::k_npos, "WhenOp cancelled without attribution");
                auto cancel_val =
                    detail::tuple_visit_at_return<cancel_type>(first_cancel_child, tasks, [&](auto, auto &task) -> cancel_type {
                        using task_t = loia::remove_reference_t<decltype(task)>;
                        if constexpr (loia::is_void_v<detail::task_cancel_type_t<task_t>>) {
                            return cancel_type(Cancellation{});
                        } else {
                            auto result = detail::take_result(task);
                            detail::check_assert(result.is_cancelled(), "WhenOp cancelled child must hold cancellation");
                            return cancel_type(loia::move(result).cancellation());
                        }
                    });
                return result_type(outcome_cancel(loia::move(cancel_val)));
            }
        }

        return result_type(collect_success());
    }

private:
    inline auto collect_success() -> success_type {
        if constexpr (All) {
            return [this]<usize... I>(loia::IndexSeq<I...>) {
                return success_type(detail::take_success_result<capture_cancel>(loia::get<I>(tasks))...);
            }(loia::MakeIndexSeq<sizeof...(Tasks)>{});
        } else {
            detail::check_assert(winner != AggregateOp::k_npos, "WhenAny settled without a winner");
            return detail::tuple_visit_at_return<success_type>(winner, tasks, [&](auto I, auto &task) -> success_type {
                return success_type(loia::in_place_index<I.value>, detail::take_success_result<capture_cancel>(task));
            });
        }
    }

    loia::Tuple<Tasks...> tasks;
};

template <bool All, typename TaskT>
struct WhenOp<All, detail::RangeTasks<TaskT>> : AggregateOp {
private:
    static constexpr bool capture_cancel = !loia::is_void_v<detail::task_cancel_type_t<TaskT>>;

public:
    using error_type = detail::task_error_type_t<TaskT>;
    using cancel_type = detail::task_cancel_type_t<TaskT>;

    using success_type = loia::conditional_t<All, loia::Vec<detail::task_success_t<TaskT, capture_cancel>>,
                                             loia::Pair<usize, detail::task_success_t<TaskT, capture_cancel>>>;

    using result_type = detail::aggregate_result_t<success_type, error_type, cancel_type>;

    template <detail::async_range Range>
        requires loia::SameAs<detail::normalized_range_task_t<Range>, TaskT>
    inline explicit WhenOp(Range range) : AggregateOp(All ? AsyncNode::NodeKind::WHEN_ALL : AsyncNode::NodeKind::WHEN_ANY) {
        if constexpr (detail::sized_range<Range>) {
            tasks.reserve(detail::range_size(range));
        }
        for (auto &&async : range) {
            tasks.emplace_back(detail::normalize_task(loia::move(async)));
        }
        if constexpr (!All) {
            if (tasks.empty()) {
                detail::fail_empty_when_any_range();
            }
        }
        if constexpr (!loia::is_void_v<cancel_type>) {
            this->intercept_cancel();
        }
    }

    inline ~WhenOp() noexcept = default;

    [[nodiscard]] inline bool await_ready() const noexcept {
        if constexpr (All) {
            return tasks.empty();
        } else {
            return false;
        }
    }

    template <typename Promise>
    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> parent_handle,
                                                 SourceLocation location = SourceLocation::current()) noexcept {
        children.clear();
        children.reserve(tasks.size());
        for (auto &task : tasks) {
            children.push_back(detail::node_from(task));
        }
        return arm_and_resume(parent_handle.promise(), location);
    }

    inline auto await_resume() -> result_type {
        if constexpr (!loia::is_void_v<error_type>) {
            if (first_error_child != AggregateOp::k_npos) {
                auto result = detail::take_result(tasks[first_error_child]);
                detail::check_assert(result.has_error(), "WhenOp range error child must hold an error");
                return result_type(outcome_error(error_type(loia::move(result).error())));
            }
        }

        if constexpr (!loia::is_void_v<cancel_type>) {
            if (this->state == AsyncNode::CANCELLED) {
                detail::check_assert(first_cancel_child != AggregateOp::k_npos, "WhenOp range cancelled without attribution");
                auto result = detail::take_result(tasks[first_cancel_child]);
                detail::check_assert(result.is_cancelled(), "WhenOp range cancelled child must hold cancellation");
                return result_type(outcome_cancel(loia::move(result).cancellation()));
            }
        }

        return result_type(collect_success());
    }

private:
    inline auto collect_success() -> success_type {
        if constexpr (All) {
            success_type results;
            results.reserve(tasks.size());
            for (auto &task : tasks) {
                results.emplace_back(detail::take_success_result<capture_cancel>(task));
            }
            return results;
        } else {
            detail::check_assert(winner != AggregateOp::k_npos, "WhenAny range settled without a winner");
            return success_type{winner, detail::take_success_result<capture_cancel>(tasks[winner])};
        }
    }

    loia::Vec<TaskT> tasks;
};

template <typename... Tasks>
struct WhenAll : private WhenOp<true, Tasks...> {
private:
    using WhenOp<true, Tasks...>::WhenOp;

public:
    using WhenOp<true, Tasks...>::await_ready;
    using WhenOp<true, Tasks...>::await_suspend;
    using WhenOp<true, Tasks...>::await_resume;
};

template <typename... Tasks>
struct WhenAny : private WhenOp<false, Tasks...> {
private:
    using WhenOp<false, Tasks...>::WhenOp;

public:
    using WhenOp<false, Tasks...>::await_ready;
    using WhenOp<false, Tasks...>::await_suspend;
    using WhenOp<false, Tasks...>::await_resume;
};

template <>
struct WhenAny<> {
    WhenAny() = delete;
};

template <detail::awaitable... Tasks>
WhenAll(Tasks...) -> WhenAll<detail::normalized_task_t<Tasks>...>;

template <detail::async_range Range>
WhenAll(Range) -> WhenAll<detail::RangeTasks<detail::normalized_range_task_t<Range>>>;

template <detail::awaitable... Tasks>
    requires(sizeof...(Tasks) > 0)
WhenAny(Tasks...) -> WhenAny<detail::normalized_task_t<Tasks>...>;

template <detail::async_range Range>
WhenAny(Range) -> WhenAny<detail::RangeTasks<detail::normalized_range_task_t<Range>>>;

template <detail::awaitable... Tasks>
[[nodiscard]] inline auto when_all(Tasks &&...tasks) {
    return WhenAll(loia::forward<Tasks>(tasks)...);
}

template <detail::async_range Range>
[[nodiscard]] inline auto when_all(Range &&range) {
    return WhenAll(loia::forward<Range>(range));
}

template <detail::awaitable... Tasks>
    requires(sizeof...(Tasks) > 0)
[[nodiscard]] inline auto when_any(Tasks &&...tasks) {
    return WhenAny(loia::forward<Tasks>(tasks)...);
}

template <detail::async_range Range>
[[nodiscard]] inline auto when_any(Range &&range) {
    return WhenAny(loia::forward<Range>(range));
}

// ============================================================================
// TaskGroup<Errors...>
// ============================================================================

template <typename... Errors>
struct TaskGroup : AggregateOp {
    using error_type = detail::task_group_error_type_t<Errors...>;
    using result_type = loia::conditional_t<loia::is_void_v<error_type>, void, Outcome<void, loia::Vec<error_type>, void>>;

    inline explicit TaskGroup([[maybe_unused]] EventLoop &loop) noexcept : AggregateOp(NodeKind::TASK_GROUP) {}

    TaskGroup(const TaskGroup &) = delete;
    TaskGroup &operator=(const TaskGroup &) = delete;
    TaskGroup(TaskGroup &&) = delete;
    TaskGroup &operator=(TaskGroup &&) = delete;

    inline ~TaskGroup() noexcept {
        for (auto *child : children) {
            // Null slots are tombstones of eagerly reclaimed children.
            if (!child) {
                continue;
            }
            detail::check_assert(child->kind == AsyncNode::NodeKind::TASK, "TaskGroup child must be a TASK");
            detail::check_assert(child->is_terminal(), "TaskGroup destroyed with non-terminal child");
            static_cast<TaskFrame *>(child)->handle().destroy();
        }
    }

    template <typename T, typename E, typename C>
        requires loia::is_void_v<E> || is_one_of<E, Errors...>
    inline bool spawn(Task<T, E, C> &&t) {
        if (decided() || settled) {
            return false;
        }

        if (reclaimed * 2 > children.size()) {
            compact_children();
        }

        auto *node = detail::node_from(t);
        node->intercept_cancel();

        children.reserve(children.size() + 1);
        error_handlers.reserve(error_handlers.size() + 1);

        t.release();
        ++pending;
        children.push_back(node);
        error_handlers.push_back(&extract_error<T, E>);

        auto handle = node->start(*this, SourceLocation::current());
        AsyncNode::resume_and_drain(handle);
        return true;
    }

    inline void cancel() {
        if (decided() || settled) {
            return;
        }
        {
            Pin held(*this);
            decide(Decision::RESUME);
            cancel_children();
        }
        AsyncNode::resume_and_drain(settle_if_idle());
    }

    [[nodiscard]] inline auto join() noexcept { return JoinAwaiter{*this}; }

private:
    using error_handler_fn = void (*)(AsyncNode &child, TaskGroup &group);

    struct JoinAwaiter {
        TaskGroup &group;

        [[nodiscard]] inline bool await_ready() noexcept {
            detail::check_assert(!group.joined, "TaskGroup::join() already called");
            if (group.pending == 0) {
                group.settled = true;
                group.state = FINISHED;
                return true;
            }
            return false;
        }

        template <typename Promise>
        inline std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> h,
                                                     SourceLocation location = SourceLocation::current()) noexcept {
            detail::check_assert(!group.settled, "TaskGroup already settled");
            detail::check_assert(group.pending > 0, "TaskGroup::join() expects pending children");
            group.set_location(location);
            auto *parent_node = static_cast<AsyncNode *>(&h.promise());
            detail::check_assert(parent_node->is_task_frame(), "TaskGroup parent must be a TaskFrame");
            static_cast<TaskFrame *>(parent_node)->set_child(&group);
            group.parent = parent_node;
            group.state = RUNNING;

            if (parent_node->state == CANCELLED) {
                group.state = CANCELLED;
                {
                    Pin held(group);
                    group.cancel_children();
                }
                return group.settle_if_idle();
            }

            return std::noop_coroutine();
        }

        inline result_type await_resume() {
            group.joined = true;
            group.collect_errors();

            if constexpr (!loia::is_void_v<error_type>) {
                if (!group.errors.empty()) {
                    return result_type(outcome_error(loia::move(group.errors)));
                }
                return result_type();
            }
        }
    };

    inline void collect_errors() {
        detail::check_assert(children.size() == error_handlers.size(), "TaskGroup children/handlers mismatch");
        for (usize i = 0; i < children.size(); ++i) {
            if (children[i] && children[i]->state == AsyncNode::FAILED) {
                error_handlers[i](*children[i], *this);
            }
        }
    }

    inline void compact_children() noexcept {
        usize live = 0;
        for (usize i = 0; i < children.size(); ++i) {
            if (children[i]) {
                children[live] = children[i];
                error_handlers[live] = error_handlers[i];
                live += 1;
            }
        }
        children.resize(live);
        error_handlers.resize(live);
        reclaimed = 0;
    }

    template <typename T, typename E>
    static inline void extract_error(AsyncNode &child, TaskGroup &g) {
        if constexpr (!loia::is_void_v<E>) {
            auto *promise = static_cast<TaskPromiseObject<T, E> *>(static_cast<TaskFrame *>(&child));
            if (promise->value.has_value() && promise->value->has_error()) {
                if constexpr (loia::SameAs<E, error_type>) {
                    g.errors.push_back(loia::move(*promise->value).error());
                } else {
                    g.errors.push_back(error_type(loia::move(*promise->value).error()));
                }
            }
        }
    }

    bool joined = false;

    loia::Vec<error_handler_fn> error_handlers;

    LIGHTER_NO_UNIQUE_ADDRESS
    loia::conditional_t<loia::is_void_v<error_type>, detail::EmptySlot, loia::Vec<error_type>> errors;
};

TaskGroup(EventLoop &) -> TaskGroup<>;

// ============================================================================
// Oneshot<T>
// ============================================================================

/// Hands one value from any thread to one coroutine on an Event loop.
template <typename T>
struct Oneshot {
    struct State {
        loia::Optional<T> value;
        Event ready;
    };

    struct Sender {
        constexpr Sender() noexcept = default;

        Sender(const Sender &) = delete;
        Sender &operator=(const Sender &) = delete;

        inline Sender(Sender &&other) noexcept = default;

        inline Sender &operator=(Sender &&other) noexcept {
            if (this != loia::addressof(other)) {
                abandon();
                state = loia::move(other.state);
                relay = loia::move(other.relay);
            }
            return *this;
        }

        inline ~Sender() noexcept { abandon(); }

        /// Delivers the value on the loop thread. Thread-safe; consumes the Sender.
        inline void send(T value) && {
            detail::check_assert(state.has_value(), "Oneshot::Sender::send called on empty sender");
            auto shared = loia::move(*state);
            state.reset();
            relay.send([shared = loia::move(shared), value = loia::move(value)]() mutable {
                shared->value.emplace(loia::move(value));
                shared->ready.set();
            });
            relay = {};
        }

    private:
        friend struct Oneshot;

        inline Sender(loia::Arc<State> s, Relay r) noexcept : state(loia::move(s)), relay(loia::move(r)) {}

        /// Wakes the waiter without a value, so wait() reports the broken promise.
        inline void abandon() noexcept {
            if (state.has_value()) {
                auto shared = loia::move(*state);
                state.reset();
                relay.send([shared = loia::move(shared)] { shared->ready.set(); });
                relay = {};
            }
        }

        loia::Optional<loia::Arc<State>> state;
        Relay relay;
    };

    inline explicit Oneshot(EventLoop &loop = EventLoop::current()) : state(loia::make_arc<State>()), loop(&loop) {}

    /// The producing end. Loop thread only; call it at most once.
    [[nodiscard]] inline Sender sender() {
        detail::check_assert(!handed_out, "Oneshot::sender() already called");
        handed_out = true;
        return Sender(state, loop->create_relay());
    }

    /// Completes with the sent value, or Error::k_broken_pipe if the Sender was
    /// dropped without sending. Loop thread only.
    inline Task<T, Error> wait() {
        auto shared = state;
        co_await shared->ready.wait();
        if (!shared->value.has_value()) {
            co_await fail(Error::k_broken_pipe);
        }
        co_return loia::move(*shared->value);
    }

private:
    loia::Arc<State> state;
    EventLoop *loop;
    bool handed_out = false;
};

// ============================================================================
// CancellationToken, CancellationSource, with_token
// ============================================================================

struct CancellationToken {
    struct State {
        [[nodiscard]] inline bool is_cancelled() const noexcept { return cancelled.load(loia::MemoryOrder::Acquire); }

        /// Waking the Event resumes waiters through EventLoop::current(), so
        /// with waiters present this must run on their loop thread.
        inline void cancel() noexcept {
            bool expected = false;
            if (!cancelled.compare_exchange_strong(expected, true, loia::MemoryOrder::AcqRel, loia::MemoryOrder::Acquire)) {
                return;
            }
            event.set();
        }

        static inline Task<> wait(loia::Arc<State> self) {
            if (self->cancelled.load(loia::MemoryOrder::Acquire)) {
                co_await lighter::cancel();
            }

            co_await self->event.wait();

            co_await lighter::cancel();
        }

    private:
        Event event;
        loia::Atomic<bool> cancelled{false};
    };

    CancellationToken() noexcept = delete;
    inline CancellationToken(const CancellationToken &) noexcept = default;
    inline CancellationToken &operator=(const CancellationToken &) noexcept = default;
    inline CancellationToken(CancellationToken &&) noexcept = default;
    inline CancellationToken &operator=(CancellationToken &&) noexcept = default;

    [[nodiscard]] inline bool cancelled() const noexcept { return state->is_cancelled(); }

    [[nodiscard]] inline Task<> wait() const { return State::wait(state); }

private:
    friend struct CancellationSource;

    inline explicit CancellationToken(loia::Arc<State> state) noexcept : state(loia::move(state)) {}

    loia::Arc<State> state;
};

/// Fires the CancellationTokens it hands out.
struct CancellationSource {
    inline CancellationSource() : state(loia::make_arc<CancellationToken::State>()) {}

    CancellationSource(const CancellationSource &) = delete;
    CancellationSource &operator=(const CancellationSource &) = delete;

    inline ~CancellationSource() noexcept { cancel(); }

    inline void cancel() noexcept { state->cancel(); }

    [[nodiscard]] inline bool cancelled() const noexcept { return state->is_cancelled(); }

    [[nodiscard]] inline CancellationToken token() const noexcept { return CancellationToken(state); }

private:
    loia::Arc<CancellationToken::State> state;
};

/// with_token: cancel a Task when any of the given tokens fire.
template <typename T, typename E, typename C, loia::SameAs<CancellationToken>... Tokens>
    requires(sizeof...(Tokens) > 0)
inline Task<T, E, Cancellation> with_token(Task<T, E, C> inner_task, Tokens... tokens) {
    if ((tokens.cancelled() || ...)) {
        co_await cancel();
    }

    auto race_result = co_await WhenAny(loia::move(inner_task).catch_cancel(), tokens.wait()...);

    if constexpr (!loia::is_void_v<E>) {
        if (race_result.has_error()) {
            co_await fail(loia::move(race_result).error());
        }
    }

    if constexpr (!loia::is_void_v<T>) {
        if (race_result.has_value()) {
            co_return loia::move(loia::get<0>(*race_result));
        }
    } else {
        if (race_result.has_value()) {
            co_return;
        }
    }

    co_await cancel();
}

} // namespace lighter

#undef LIGHTER_NO_UNIQUE_ADDRESS
