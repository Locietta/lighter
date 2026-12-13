module lighter.async;

import :native;
import lighter.internal.uv;
import loia.core;
import loia.containers.seq;
import loia.sys;

namespace lighter {

struct Relay::Self {
    uv_async_t async = {};
    loia::Mutex<> mutex;
    loia::Vec<UniqueFn<void()>> queue;
    loia::Atomic<i32> count{0};
};

struct EventLoop::Self : Relay::Self {
    static inline void destroy(Self *p) noexcept { delete p; }

    uv_loop_t loop = {};
    uv_idle_t idle = {};
    uv_check_t check = {};
    bool idle_running = false;
    bool check_running = false;
    loia::Ring<AsyncNode *> tasks;
    loia::Ring<AsyncNode *> deferred;
    /// Ops suspended via yield(). New ops land in `yields_staged`; each()
    /// promotes the staged batch to `yields_ready` and completes the batch
    /// promoted by the previous each(). The two-step promotion guarantees an
    /// op never resumes in the iteration that enqueued it, no matter which
    /// callback phase (Timer, Idle, poll, Check) it was enqueued from.
    loia::Ring<IoOp *> yields_staged;
    loia::Ring<IoOp *> yields_ready;
    loia::Vec<UniqueFn<void()>> destroy_callbacks;
};

static void on_relay(uv_async_t *handle) {
    auto *self = static_cast<EventLoop::Self *>(handle->data);
    loia::Vec<UniqueFn<void()>> batch;
    {
        auto lock = self->mutex.lock();
        batch = loia::move(self->queue);
    }
    for (auto &cb : batch) {
        cb();
    }

    // Release the loop hold only when no Relay is alive AND the queue is
    // still empty. A producer may send() and destroy its Relay while the
    // batch above is draining; the re-armed async wakeup alone would not
    // keep uv_run alive once the handle is unreffed, and the refilled queue
    // would be dropped. count == 0 (acquire) pairs with the release
    // decrement in ~Relay: it guarantees every send() on the destroyed
    // relays is already visible in the queue, so checking both under the
    // Mutex is race-free.
    auto lock = self->mutex.lock();
    if (self->count.load(loia::MemoryOrder::Acquire) == 0 && self->queue.empty()) {
        uv::unref(*handle);
    }
}

Relay::Relay(Relay::Self *p, KeepAlive keep_alive) noexcept : self(p) {
    if (keep_alive == KeepAlive::YES) {
        hold();
    }
}

Relay::Relay(Relay &&other) noexcept : self(loia::exchange(other.self, nullptr)), holds(loia::exchange(other.holds, 0)) {}

Relay &Relay::operator=(Relay &&other) noexcept {
    if (this != &other) {
        release_hold();
        self = loia::exchange(other.self, nullptr);
        holds = loia::exchange(other.holds, 0);
    }
    return *this;
}

Relay::~Relay() { release_hold(); }

/// Drops this Relay's count and wakes the loop as one step under the Mutex.
/// Once on_relay observes count == 0 it may unref the handle, uv_run may
/// return and the EventLoop (and `self`) may be destroyed, so nothing may
/// touch `self` after the decrement except releasing the Mutex, which
/// ~EventLoop acquires before tearing down. Holding it also keeps on_relay's
/// check from slipping between the two steps: it either sees the old count
/// and is woken again, or sees zero after the wakeup was already queued.
static void wake_and_drop_hold(Relay::Self *self) noexcept {
    auto lock = self->mutex.lock();
    self->count.fetch_sub(1, loia::MemoryOrder::Release);
    uv::async_send(self->async);
}

void Relay::release_hold() noexcept {
    if (self && holds > 0) {
        holds = 0;
        wake_and_drop_hold(self);
    }
    self = nullptr;
}

void Relay::send(UniqueFn<void()> callback) {
    if (!self) {
        return;
    }
    auto lock = self->mutex.lock();
    self->queue.push_back(loia::move(callback));
    uv::async_send(self->async);
}

void Relay::hold() noexcept {
    if (!self || holds++ > 0) {
        return;
    }
    if (self->count.fetch_add(1, loia::MemoryOrder::Relaxed) == 0) {
        uv::ref(self->async);
    }
}

void Relay::release() noexcept {
    detail::check_assert(!self || holds > 0, "!self || holds > 0");
    if (!self || holds == 0) {
        return;
    }
    if (--holds > 0) {
        return;
    }
    wake_and_drop_hold(self);
}

Relay EventLoop::create_relay(Relay::KeepAlive keep_alive) { return Relay(self.get(), keep_alive); }

static thread_local EventLoop *current_loop = nullptr;

EventLoop &EventLoop::current() {
    detail::check_assert(has_current(), "has_current()");
    return *current_loop;
}

bool EventLoop::has_current() noexcept { return current_loop != nullptr; }

void each(uv_idle_t *idle) {
    auto self = static_cast<EventLoop::Self *>(idle->data);

    if (self->idle_running && self->tasks.empty() && self->yields_staged.empty() && self->yields_ready.empty()) {
        self->idle_running = false;
        uv::idle_stop(*idle);
        return;
    }

    // Promote the staged yields and snapshot the Task batch up front:
    // anything produced by the resumes below belongs to a later iteration.
    auto yielded = loia::move(self->yields_ready);
    self->yields_ready = loia::move(self->yields_staged);
    auto all = loia::move(self->tasks);

    for (auto &task : all) {
        task->resume();
    }

    // Complete the previously promoted yields after this iteration's
    // scheduled tasks - yield() resumes only once everything queued before
    // it has run. A cancelled yield op is never dequeued early; its
    // completion here reports the CANCELLED state, so no entry in this
    // batch can dangle.
    for (auto *op : yielded) {
        op->complete();
    }
}

void EventLoop::schedule(AsyncNode &frame, SourceLocation loc) {
    detail::check_assert(self != nullptr && frame.state == AsyncNode::PENDING, "self != nullptr && frame.state == AsyncNode::PENDING");
    frame.state = AsyncNode::RUNNING;
    frame.set_location(loc);
    auto &loop = *this;
    if (!loop->idle_running && loop->tasks.empty()) {
        loop->idle_running = true;
        uv::idle_start(loop->idle, each);
    }
    loop->tasks.push_back(&frame);
}

void EventLoop::start(AsyncNode &frame, SourceLocation loc) {
    detail::check_assert(self != nullptr && frame.state == AsyncNode::PENDING, "self != nullptr && frame.state == AsyncNode::PENDING");
    frame.state = AsyncNode::RUNNING;
    frame.set_location(loc);

    auto *previous = current_loop;
    current_loop = this;
    frame.resume();
    current_loop = previous;
}

static void drain_deferred_queue(EventLoop::Self *self) {
    while (!self->deferred.empty()) {
        auto batch = loia::move(self->deferred);
        for (auto *node : batch) {
            node->resume();
        }
    }
}

static void on_check(uv_check_t *handle) {
    auto *self = static_cast<EventLoop::Self *>(handle->data);
    drain_deferred_queue(self);
    if (self->check_running) {
        self->check_running = false;
        uv::check_stop(*handle);
        uv::unref(*handle);
    }
}

void EventLoop::defer_resume(AsyncNode &node) {
    self->deferred.push_back(&node);
    if (!self->check_running) {
        self->check_running = true;
        uv::ref(self->check);
        uv::check_start(self->check, on_check);
    }
}

void EventLoop::drain_deferred() { drain_deferred_queue(self.get()); }

void EventLoop::on_destroy(UniqueFn<void()> callback) { self->destroy_callbacks.push_back(loia::move(callback)); }

YieldAwaiter::YieldAwaiter(EventLoop &loop) noexcept : loop(&loop) {
    // Cancellation needs no action: the op is intentionally left queued, and
    // the queued completion in each() delivers the CANCELLED Outcome on the
    // next iteration (structured completion). Never dequeuing on cancel is
    // also what keeps the each() batch free of dangling pointers.
    action = +[](IoOp *) {};
}

CoroutineHandle<> YieldAwaiter::suspend(AsyncNode &parent_node, SourceLocation loc) noexcept {
    auto *self = loop->operator->();

    // Enqueue before attach: when the parent is already cancelled, attach's
    // Cancellation checkpoint cancels this op in place, and the queued
    // completion still resolves it in a later iteration.
    self->yields_staged.push_back(this);
    if (!self->idle_running) {
        self->idle_running = true;
        uv::idle_start(self->idle, each);
    }

    return attach(parent_node, loc);
}

EventLoop::EventLoop() : self(new Self()) {
    auto &loop = self->loop;
    if (uv::loop_init(loop)) {
        lighter::panic("uv_loop_init failed");
    }

    auto &idle = self->idle;
    uv::idle_init(loop, idle);
    idle.data = self.get();

    auto &check = self->check;
    uv::check_init(loop, check);
    check.data = self.get();
    uv::unref(check);

    auto &async = self->async;
    uv::async_init(loop, async, on_relay);
    async.data = self.get();
    uv::unref(async);
}

EventLoop::~EventLoop() {
    constexpr static auto cleanup = +[](uv_handle_t *h, void *arg) {
        auto *self = static_cast<EventLoop::Self *>(arg);
        if (!uv::is_closing(*h)) {
            auto *idle = uv::as_handle(self->idle);
            auto *check = uv::as_handle(self->check);
            auto *async = uv::as_handle(self->async);
            if (h == idle || h == check || h == async) {
                uv::close(*h, nullptr);
                return;
            }

            uv::close(*h, [](uv_handle_t *handle) { uv::LoopCloseFallback::mark(handle); });
        }
    };

    detail::check_assert(self->count.load(loia::MemoryOrder::Acquire) == 0, "self->count.load(loia::MemoryOrder::Acquire) == 0");

    {
        // Also waits out a Relay still inside wake_and_drop_hold() on another
        // thread; after this no Relay touches `self` again.
        auto lock = self->mutex.lock();
        self->queue.clear();
    }

    auto callbacks = loia::move(self->destroy_callbacks);
    for (auto &callback : callbacks) {
        callback();
    }

    auto &loop = self->loop;
    auto close_err = uv::loop_close(loop);
    if (close_err.value() == UV_EBUSY) {
        uv::walk(loop, cleanup, self.get());

        // Run Event loop to trigger all close callbacks.
        while ((close_err = uv::loop_close(loop)).value() == UV_EBUSY) {
            uv::run(loop, UV_RUN_ONCE);
        }
    }
}

void *EventLoop::native_handle() noexcept { return &self->loop; }

const void *EventLoop::native_handle() const noexcept { return &self->loop; }

i32 EventLoop::run() {
    auto previous = current_loop;
    current_loop = this;
    const i32 result = uv::run(self->loop, UV_RUN_DEFAULT);
    current_loop = previous;
    return result;
}

void EventLoop::stop() { uv::stop(self->loop); }

} // namespace lighter
