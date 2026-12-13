module lighter.async;

import :native;
import lighter.internal.uv;
import loia.core;

namespace lighter {

namespace {

struct WorkOp : detail::AwaitOp<WorkOp> {
    using promise_t = Task<void, Error>::promise_type;

    // libuv request object; req.data points back to this Awaiter.
    uv_work_t req{};
    // User-supplied callback executed on libuv's worker thread.
    UniqueFn<void()> fn;
    // Invoked on the loop thread when the awaiting Task is cancelled, so an
    // already-running fn can observe Cancellation and return early. Always
    // set; the hook-less overload passes a no-op.
    UniqueFn<void()> cancel_hook;
    // Completion status consumed by await_resume().
    Error result;

    WorkOp(UniqueFn<void()> fn, UniqueFn<void()> cancel_hook) : fn(loia::move(fn)), cancel_hook(loia::move(cancel_hook)) {}

    static void on_cancel(IoOp *op) {
        auto *self = static_cast<WorkOp *>(op);
        // Dequeue first so the hook cannot indirectly free a pool thread that
        // would pick this work up before uv_cancel runs. If dequeuing fails
        // the work is running (or just finished); the hook tells it to return
        // early.
        if (uv::cancel(self->req)) {
            self->cancel_hook();
        }
    }

    inline bool await_ready() const noexcept { return false; }

    CoroutineHandle<> await_suspend(CoroutineHandle<promise_t> waiting, SourceLocation loc = SourceLocation::current()) noexcept {
        return this->attach(waiting.promise(), loc);
    }

    inline Error await_resume() noexcept { return result; }
};

} // namespace

Task<void, Error> queue(UniqueFn<void()> fn, UniqueFn<void()> on_cancel, EventLoop &loop) {
    WorkOp op(loia::move(fn), loia::move(on_cancel));

    auto work_cb = [](uv_work_t *req) {
        auto *holder = static_cast<WorkOp *>(req->data);
        detail::check_assert(holder != nullptr, "holder != nullptr");
        holder->fn();
    };

    auto after_cb = [](uv_work_t *req, i32 status) {
        auto *holder = static_cast<WorkOp *>(req->data);
        detail::check_assert(holder != nullptr, "holder != nullptr");

        holder->mark_cancelled_if(status);
        holder->result = uv::status_to_error(status);
        holder->complete();
    };

    op.result.clear();
    op.req.data = &op;

    if (auto err = uv::queue_work(uv::from_native_loop(loop.native_handle()), op.req, work_cb, after_cb)) {
        co_await fail(err);
    }

    if (auto err = co_await op) {
        co_await fail(loia::move(err));
    }
}

Task<void, Error> queue(UniqueFn<void()> fn, EventLoop &loop) {
    return queue(loia::move(fn), UniqueFn<void()>([] {}), loop);
}

} // namespace lighter
