module lighter.http;

import :detail;
import lighter.internal.curl;
import lighter.internal.uv;
import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;
import loia.containers.hash;
import loia.sys;

namespace lighter::http {

namespace {

using manager_map = loia::HashMap<EventLoop *, loia::Box<Manager>>;

loia::Mutex<manager_map> &manager_table() {
    static loia::Mutex<manager_map> table;
    return table;
}

} // namespace

struct Manager::timer_context {
    uv_timer_t handle{};
    Manager *owner = nullptr;
};

struct Manager::socket_context {
    uv_poll_t handle{};
    curl_socket_t socket = 0;
    Manager *owner = nullptr;
};

Manager::Manager(CreateTag, EventLoop &loop, curl::MultiHandle handle) noexcept : bound_loop(&loop), multi(loia::move(handle)) {
    timer = new timer_context();
    timer->owner = this;
    uv::timer_init(uv::from_native_loop(loop.native_handle()), timer->handle);
    timer->handle.data = timer;
}

loia::Expected<void, Error> Manager::initialize() {
    if (auto err = curl::multi_setopt(multi.get(), CURLMOPT_SOCKETFUNCTION, &Manager::on_curl_socket); !curl::ok(err)) {
        return loia::Unexpected(
            detail::error_from_curl(err, loia::format("failed to register curl socket callback: {}", curl::message(err))));
    }

    if (auto err = curl::multi_setopt(multi.get(), CURLMOPT_SOCKETDATA, static_cast<void *>(this)); !curl::ok(err)) {
        return loia::Unexpected(
            detail::error_from_curl(err, loia::format("failed to register curl socket callback data: {}", curl::message(err))));
    }

    if (auto err = curl::multi_setopt(multi.get(), CURLMOPT_TIMERFUNCTION, &Manager::on_curl_timeout); !curl::ok(err)) {
        return loia::Unexpected(
            detail::error_from_curl(err, loia::format("failed to register curl timer callback: {}", curl::message(err))));
    }

    if (auto err = curl::multi_setopt(multi.get(), CURLMOPT_TIMERDATA, static_cast<void *>(this)); !curl::ok(err)) {
        return loia::Unexpected(
            detail::error_from_curl(err, loia::format("failed to register curl timer callback data: {}", curl::message(err))));
    }

    return {};
}

Manager::~Manager() noexcept {
    close_watchers();
    if (multi) {
        [[maybe_unused]] auto socket_cb = curl::multi_setopt(multi.get(), CURLMOPT_SOCKETFUNCTION, nullptr);
        [[maybe_unused]] auto socket_data = curl::multi_setopt(multi.get(), CURLMOPT_SOCKETDATA, nullptr);
        [[maybe_unused]] auto timer_cb = curl::multi_setopt(multi.get(), CURLMOPT_TIMERFUNCTION, nullptr);
        [[maybe_unused]] auto timer_data = curl::multi_setopt(multi.get(), CURLMOPT_TIMERDATA, nullptr);
        multi.reset();
    }
}

loia::Expected<Manager &, Error> Manager::try_for_loop(EventLoop &loop) {
    if (auto code = detail::ensure_curl_runtime(); !curl::ok(code)) {
        return loia::Unexpected(detail::error_from_curl(code));
    }

    auto table = manager_table().lock();

    if (auto it = table->find(&loop); it != table->end()) {
        return *it->second;
    }

    auto multi = curl::MultiHandle::create();
    if (!multi) {
        return loia::Unexpected(detail::error_from_curl(CURLE_FAILED_INIT, "failed to create curl multi handle"));
    }

    auto created = loia::make_box<Manager>(CreateTag{}, loop, loia::move(multi));
    if (auto init = created->initialize(); !init) {
        return loia::Unexpected(loia::move(init.error()));
    }

    auto &out = *created;
    table->emplace(&loop, loia::move(created));
    loop.on_destroy([loop_ptr = &loop] { Manager::unregister_loop(*loop_ptr); });
    return out;
}

Manager &Manager::for_loop(EventLoop &loop) {
    auto out = try_for_loop(loop);
    if (!out) {
        lighter::panic(out.error().message().view());
    }
    return *out;
}

void Manager::unregister_loop(EventLoop &loop) {
    loia::Optional<loia::Box<Manager>> removed;
    {
        auto table = manager_table().lock();
        if (auto it = table->find(&loop); it != table->end()) {
            removed.emplace(loia::move(it->second));
            table->erase(&loop);
        }
    }
}

curl::MultiError Manager::add_request(CURL *easy) noexcept {
    auto err = curl::multi_add_handle(multi.get(), easy);
    if (curl::ok(err)) {
        active_requests += 1;
    }
    return err;
}

curl::MultiError Manager::remove_request(CURL *easy) noexcept {
    auto err = curl::multi_remove_handle(multi.get(), easy);
    if (curl::ok(err) && active_requests > 0) {
        active_requests -= 1;
    }
    return err;
}

void Manager::drive_timeout() noexcept {
    i32 running = 0;
    [[maybe_unused]] auto err = curl::multi_socket_action(multi.get(), curl::k_socket_timeout, 0, &running);
    drain_completed();
}

void Manager::drive_timeout_arming(void *arming_request) noexcept {
    i32 running = 0;
    [[maybe_unused]] auto err = curl::multi_socket_action(multi.get(), curl::k_socket_timeout, 0, &running);
    drain_completed_arming(arming_request);
}

void Manager::drive_socket(curl_socket_t socket, i32 flags) noexcept {
    i32 running = 0;
    [[maybe_unused]] auto err = curl::multi_socket_action(multi.get(), socket, flags, &running);
    drain_completed();
}

void Manager::drain_completed() noexcept { drain_completed_impl(nullptr); }

void Manager::drain_completed_arming(void *arming_request) noexcept { drain_completed_impl(arming_request); }

void Manager::drain_completed_impl(void *arming_request) noexcept {
    loia::Vec<loia::Pair<detail::InflightRequestRef, Error>> deferred;
    i32 pending = 0;
    while (auto *msg = curl::multi_info_read(multi.get(), &pending)) {
        if (msg->msg != CURLMSG_DONE) {
            continue;
        }

        auto *easy = msg->easy_handle;
        void *opaque = nullptr;
        if (auto err = curl::getinfo(easy, CURLINFO_PRIVATE, &opaque); !curl::ok(err) || !opaque) {
            continue;
        }

        auto request = detail::retain_inflight_request(opaque);
        if (!request) {
            continue;
        }

        // The CURLMsg does not survive curl_multi_remove_handle, so copy the
        // transfer result before detaching the easy handle.
        const auto result = msg->data.result;
        [[maybe_unused]] auto removed = remove_request(easy);
        if (arming_request != nullptr && opaque == arming_request) {
            detail::mark_inflight_request_removed(request);
            detail::complete_inflight_request(request, result, true);
            continue;
        }

        detail::mark_inflight_request_removed(request);
        deferred.emplace_back(loia::move(request), detail::error_from_curl(result));
    }

    // Before anything is resumed below, while every queued transfer that is
    // still registered is known to own its easy handle.
    for (auto &weak : loia::exchange(unwatchable, {})) {
        auto request = weak.upgrade();
        if (!request || !(*request)->registered || (*request)->completed || (*request)->request_released || !(*request)->request.easy) {
            continue;
        }

        [[maybe_unused]] auto removed = remove_request((*request)->request.easy.get());
        detail::mark_inflight_request_removed(request);
        auto err = detail::error_from_curl(CURLE_FAILED_INIT, "failed to watch the transfer's socket on the event loop");
        if (arming_request != nullptr && detail::inflight_request_opaque(request) == arming_request) {
            (*request)->complete(loia::move(err), false);
            continue;
        }
        deferred.emplace_back(loia::move(request), loia::move(err));
    }

    if (deferred.empty()) {
        return;
    }

    for (auto &[request, err] : deferred) {
        (*request)->complete(loia::move(err), true);
    }
}

Manager::socket_context *Manager::ensure_socket(curl_socket_t socket) noexcept {
    if (auto it = sockets.find(socket); it != sockets.end()) {
        return it->second;
    }

    auto *context = new socket_context();
    context->socket = socket;
    context->owner = this;

    if (auto err = uv::poll_init_socket(uv::from_native_loop(loop().native_handle()), context->handle, static_cast<uv_os_sock_t>(socket));
        err) {
        delete context;
        return nullptr;
    }

    context->handle.data = context;
    sockets.emplace(socket, context);
    return context;
}

void Manager::fail_unwatchable(CURL *easy) noexcept {
    void *opaque = nullptr;
    if (auto err = curl::getinfo(easy, CURLINFO_PRIVATE, &opaque); !curl::ok(err) || !opaque) {
        return;
    }
    if (auto request = detail::retain_inflight_request(opaque)) {
        unwatchable.push_back((*request).downgrade());
    }
}

void Manager::update_socket(CURL *easy, curl_socket_t socket, i32 action, void *socketp) noexcept {
    switch (action) {
        case curl::k_poll_in:
        case curl::k_poll_out:
        case curl::k_poll_inout: {
            auto *context = socketp ? static_cast<socket_context *>(socketp) : ensure_socket(socket);
            if (!context) {
                fail_unwatchable(easy);
                return;
            }

            [[maybe_unused]] auto assign = curl::multi_assign(multi.get(), socket, static_cast<void *>(context));

            i32 events = 0;
            if (action != curl::k_poll_in) {
                events |= UV_WRITABLE;
            }
            if (action != curl::k_poll_out) {
                events |= UV_READABLE;
            }

            if (auto err = uv::poll_start(context->handle, events, &Manager::on_uv_socket)) {
                fail_unwatchable(easy);
            }
            return;
        }

        case curl::k_poll_remove: {
            auto *context = socketp ? static_cast<socket_context *>(socketp) : nullptr;
            if (!context) {
                if (auto it = sockets.find(socket); it != sockets.end()) {
                    context = it->second;
                }
            }
            if (!context) {
                return;
            }

            sockets.erase(context->socket);
            context->owner = nullptr;
            [[maybe_unused]] auto err = uv::poll_stop(context->handle);
            [[maybe_unused]] auto assign = curl::multi_assign(multi.get(), socket, nullptr);
            if (!uv::is_closing(context->handle)) {
                uv::close(context->handle, &Manager::on_uv_socket_close);
            }
            return;
        }

        default: return;
    }
}

void Manager::update_timeout(long timeout_ms) noexcept {
    if (!timer) {
        return;
    }

    if (timeout_ms < 0) {
        uv::timer_stop(timer->handle);
        return;
    }

    if (timeout_ms == 0) {
        timeout_ms = 1;
    }

    uv::timer_start(timer->handle, &Manager::on_uv_timeout, static_cast<u64>(timeout_ms), 0);
}

void Manager::close_watchers() noexcept {
    for ([[maybe_unused]] auto &[socket, context] : sockets) {
        if (!context) {
            continue;
        }
        context->owner = nullptr;
        [[maybe_unused]] auto stop = uv::poll_stop(context->handle);
        [[maybe_unused]] auto assign = curl::multi_assign(multi.get(), context->socket, nullptr);
        if (!uv::is_closing(context->handle)) {
            uv::close(context->handle, &Manager::on_uv_socket_close);
        }
    }
    sockets.clear();

    if (timer) {
        timer->owner = nullptr;
        uv::timer_stop(timer->handle);
        if (!uv::is_closing(timer->handle)) {
            uv::close(timer->handle, &Manager::on_uv_timer_close);
        }
        timer = nullptr;
    }
}

i32 Manager::on_curl_socket(CURL *easy, curl_socket_t socket, i32 action, void *userp, void *socketp) noexcept {
    auto *self = static_cast<Manager *>(userp);
    if (!self) {
        return 0;
    }

    self->update_socket(easy, socket, action, socketp);
    return 0;
}

i32 Manager::on_curl_timeout(CURLM *, long timeout_ms, void *userp) noexcept {
    auto *self = static_cast<Manager *>(userp);
    if (!self) {
        return 0;
    }

    self->update_timeout(timeout_ms);
    return 0;
}

void Manager::on_uv_socket(uv_poll_t *handle, i32 status, i32 events) noexcept {
    auto *context = static_cast<socket_context *>(handle->data);
    if (!context || !context->owner) {
        return;
    }

    i32 flags = 0;
    if (status < 0) {
        flags |= curl::k_cselect_err;
    }
    if (events & UV_READABLE) {
        flags |= curl::k_cselect_in;
    }
    if (events & UV_WRITABLE) {
        flags |= curl::k_cselect_out;
    }

    context->owner->drive_socket(context->socket, flags);
}

void Manager::on_uv_timeout(uv_timer_t *handle) noexcept {
    auto *context = static_cast<timer_context *>(handle->data);
    if (!context || !context->owner) {
        return;
    }

    context->owner->drive_timeout();
}

void Manager::on_uv_socket_close(uv_handle_t *handle) noexcept {
    auto *context = static_cast<socket_context *>(handle->data);
    delete context;
}

void Manager::on_uv_timer_close(uv_handle_t *handle) noexcept {
    auto *context = static_cast<timer_context *>(handle->data);
    delete context;
}

} // namespace lighter::http
