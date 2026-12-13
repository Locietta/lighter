module lighter.http;

import :detail;
import lighter.internal.curl;
import loia.core;
import loia.mem;
import loia.coroutine;

namespace lighter::http::detail {

void InflightRequestState::detach_from_multi() noexcept {
    if (!registered || !mgr || request_released || !request.easy) {
        registered = false;
        return;
    }

    request.clear_runtime_binding();
    [[maybe_unused]] auto err = mgr->remove_request(request.easy.get());
    registered = false;
}

void InflightRequestState::release_request() noexcept {
    if (!request_released) {
        request.clear_runtime_binding();
        request.easy.reset();
        request_released = true;
    }
}

void InflightRequestState::start_transfer() noexcept {
    if (completed || request_released || !request.easy) {
        return;
    }

    if (!request.bind_runtime(static_cast<void *>(this))) {
        if (is_curl_ok(request.result)) {
            request.result = Error::invalid_request("request runtime binding failed");
        }
        completed = true;
        return;
    }

    if (auto err = mgr->add_request(request.easy.get()); !curl::ok(err)) {
        request.fail(error_from_curl(err));
        completed = true;
        return;
    }

    registered = true;
    mgr->drive_timeout_arming(static_cast<void *>(this));
}

struct RequestAwaiter : lighter::detail::AwaitOp<RequestAwaiter> {
    using promise_t = Task<Response, Error>::promise_type;
    using result_type = Outcome<Response, Error, Cancellation>;

    InflightRequestRef state;

    inline RequestAwaiter(Manager &manager, InflightRequestRef request_state) noexcept : state(loia::move(request_state)) {
        (*state)->mgr = &manager;
    }

    inline ~RequestAwaiter() noexcept {
        if (!state) {
            return;
        }

        (*state)->detach_from_multi();
        (*state)->release_request();
        (*state)->awaiter = nullptr;
        (*state)->mgr = nullptr;
    }

    static inline void on_cancel(IoOp *op) {
        lighter::detail::AwaitOp<RequestAwaiter>::complete_cancel(op, [](RequestAwaiter &self) {
            (*self.state)->detach_from_multi();
            (*self.state)->release_request();
            (*self.state)->completed = true;
        });
    }

    inline void start() noexcept { (*state)->start_transfer(); }

    [[nodiscard]] inline bool await_ready() const noexcept { return (*state)->completed; }

    inline std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_t> waiting,
                                                 SourceLocation loc = SourceLocation::current()) noexcept {
        // Published only now: before attach() the op has no parent to resume,
        // yet start() drains completions and resumes other coroutines inline,
        // and those can finish this transfer too (complete() then only records
        // it, for await_ready()). attach() may cancel and destroy this awaiter
        // on the spot, so it is published first and nothing follows attach().
        (*state)->awaiter = this;
        return this->attach(waiting.promise(), loc);
    }

    inline result_type await_resume() noexcept {
        (*state)->detach_from_multi();

        if (static_cast<AsyncNode &>(*this).state == AsyncNode::CANCELLED) {
            return result_type(outcome_cancel(Cancellation("http request cancelled")));
        }

        if ((*state)->request_released) {
            return result_type(outcome_error(Error::invalid_request("request state already released")));
        }

        return (*state)->request.finish();
    }
};

void InflightRequestState::complete(Error err, bool resume) noexcept {
    if (completed) {
        return;
    }

    completed = true;
    registered = false;
    if (!request_released) {
        request.result = loia::move(err);
    }

    // Streaming consumers wait on the conduit Events rather than an IoOp;
    // Event::set defers resumption to the loop's check phase, so signaling
    // here is safe from any curl/uv callback context.
    if (!request_released && request.conduit) {
        auto &conduit = **request.conduit;
        // A clean end means the last header block was final, even one that
        // on_header held back as a redirect curl then did not follow.
        if (is_curl_ok(request.result) && conduit.pending_status >= 200) {
            conduit.finalize_headers(request.out);
        }
        conduit.body_done = true;
        conduit.headers_ready.set();
        conduit.readable.set();
    }

    auto *waiting = awaiter;
    if (resume && waiting) {
        waiting->complete();
    }
}

InflightRequestRef make_inflight_request_state(http::Request request) noexcept {
    auto state = loia::make_arc<InflightRequestState>(loia::move(request));
    state->self_weak = state.downgrade();
    return state;
}

void *inflight_request_opaque(const InflightRequestRef &request) noexcept { return request ? (*request).get() : nullptr; }

InflightRequestRef retain_inflight_request(void *opaque) noexcept {
    auto *request = static_cast<InflightRequestState *>(opaque);
    if (!request) {
        return loia::nullopt;
    }

    return request->self_weak.upgrade();
}

void mark_inflight_request_removed(const InflightRequestRef &request) noexcept {
    if (request) {
        (*request)->registered = false;
    }
}

void complete_inflight_request(const InflightRequestRef &request, curl::EasyError result, bool resume_inline) noexcept {
    if (!request) {
        return;
    }

    (*request)->complete(result, !resume_inline);
}

Task<Response, Error> execute_request(http::Request request, EventLoop &loop) {
    // libcurl callbacks keep `userdata = this`, so the prepared request must stay at a stable
    // address for the rest of its lifetime.
    auto state = make_inflight_request_state(loia::move(request));
    if (!(*state)->request.prepare()) {
        co_await fail(loia::move((*state)->request.result));
    }

    auto manager = Manager::try_for_loop(loop);
    if (!manager) {
        co_await fail(loia::move(manager.error()));
    }

    RequestAwaiter awaiter(*manager, loia::move(state));
    awaiter.start();
    auto result = co_await awaiter;

    if (result.is_cancelled()) {
        co_await cancel();
    }

    if (result.has_error()) {
        co_await fail(loia::move(result).error());
    }

    co_return loia::move(*result);
}

} // namespace lighter::http::detail
