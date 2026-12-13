module lighter.http;

import :detail;
import lighter.internal.curl;
import loia.core;
import loia.mem;

namespace lighter::http {

namespace detail {

CURLSH *shared_resources_handle(const SharedResources &shared) noexcept { return shared.share.get(); }

} // namespace detail

namespace {

loia::Arc<detail::SharedResources> require_shared_resources() {
    auto resources = detail::make_shared_resources();
    if (!resources) {
        lighter::panic("failed to initialize curl shared resources");
    }
    return loia::move(*resources);
}

detail::SharedLockSlot &share_lock(curl_lock_data data, void *userptr) noexcept {
    auto *resources = static_cast<detail::SharedResources *>(userptr);
    lighter::detail::check_assert(resources != nullptr, "curl share lock userdata is null");
    const auto index = static_cast<usize>(data);
    lighter::detail::check_assert(index < resources->locks.size(), "curl share lock index out of range");
    return resources->locks[index];
}

void lock_share(CURL *, curl_lock_data data, curl_lock_access, void *userptr) noexcept { share_lock(data, userptr).lock(); }

void unlock_share(CURL *, curl_lock_data data, void *userptr) noexcept { share_lock(data, userptr).unlock(); }

} // namespace

loia::Optional<loia::Arc<detail::SharedResources>> detail::make_shared_resources() {
    if (auto code = detail::ensure_curl_runtime(); !curl::ok(code)) {
        return loia::nullopt;
    }

    auto resources = loia::make_arc<detail::SharedResources>();
    resources->share = curl::ShareHandle::create();
    if (!resources->share) {
        return loia::nullopt;
    }

    // One Client's copies may drive transfers from several threads at once.
    if (!curl::ok(curl::share_setopt(resources->share.get(), CURLSHOPT_LOCKFUNC, &lock_share)) ||
        !curl::ok(curl::share_setopt(resources->share.get(), CURLSHOPT_UNLOCKFUNC, &unlock_share)) ||
        !curl::ok(curl::share_setopt(resources->share.get(), CURLSHOPT_USERDATA, static_cast<void *>(resources.get())))) {
        return loia::nullopt;
    }

    if (auto err = curl::share_setopt(resources->share.get(), CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE); !curl::ok(err)) {
        return loia::nullopt;
    }

    if (auto err = curl::share_setopt(resources->share.get(), CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS); !curl::ok(err)) {
        return loia::nullopt;
    }

    // SSL session sharing is best-effort: skip if curl was built without SSL.
    [[maybe_unused]] auto ssl_err = curl::share_setopt(resources->share.get(), CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);

    return resources;
}

Client::Client() : shared(require_shared_resources()) {}

Client::~Client() noexcept = default;

Client::Client(const Client &) = default;

Client &Client::operator=(const Client &) = default;

Client::Client(Client &&) noexcept = default;

Client &Client::operator=(Client &&) noexcept = default;

BoundClient Client::on(EventLoop &loop) & { return BoundClient(*this, loop); }

BoundClient Client::on(EventLoop &loop) && noexcept { return BoundClient(loia::move(*this), loop); }

} // namespace lighter::http
