module lighter.http:detail;

import :api;
import lighter.internal.curl;
import lighter.internal.uv;
import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;
import loia.containers.hash;
import loia.sys;

namespace lighter::http {

struct Manager;

namespace detail {

// ============================================================================
// Curl Error Translation
// ============================================================================

[[nodiscard]] inline Error error_from_curl(curl::EasyError code, loia::StrView detail = {}) noexcept {
    const i32 native = static_cast<i32>(code);
    switch (code) {
        case CURLE_OPERATION_TIMEDOUT: return Error::timeout(detail, native);
        case CURLE_FILESIZE_EXCEEDED:
        case CURLE_TOO_LARGE: return Error::response_too_large(detail, native);
        default: return Error::from_native_curl(native, detail);
    }
}

[[nodiscard]] inline Error error_from_curl(curl::MultiError code, loia::StrView detail = {}) noexcept {
    return error_from_curl(curl::to_easy_error(code), detail);
}

[[nodiscard]] inline Error error_from_curl(curl::ShareError code, loia::StrView detail = {}) noexcept {
    return error_from_curl(curl::to_easy_error(code), detail);
}

[[nodiscard]] inline bool is_curl_ok(const Error &err) noexcept {
    return err.kind == ErrorKind::CURL && curl::ok(static_cast<CURLcode>(err.native_code));
}

// ============================================================================
// Curl Global Runtime & Shared Resources (Cookies / DNS / TLS Sessions)
// ============================================================================

curl::EasyError ensure_curl_runtime() noexcept;

/// Explicit lock/unlock bridge over loia::Mutex<> for libcurl's
/// CURLSHOPT_LOCKFUNC / CURLSHOPT_UNLOCKFUNC callback pair.
///
/// Thread safety: `held` is mutated exclusively while `mutex` is locked.
/// On unlock(), the guard is moved onto the stack and `held.reset()` clears
/// the Optional BEFORE the stack guard destructs and releases `mutex`.
struct SharedLockSlot {
    loia::Mutex<> mutex;
    loia::Optional<loia::MutexGuard<>> held;

    inline void lock() noexcept {
        auto guard = mutex.lock();
        lighter::detail::check_assert(!held.has_value(), "curl share lock acquired recursively");
        held.emplace(loia::move(guard));
    }

    inline void unlock() noexcept {
        lighter::detail::check_assert(held.has_value(), "curl share lock released without ownership");
        auto guard = loia::move(*held);
        held.reset();
        // `guard` unlocks `mutex` here, after `held` is fully cleared.
    }
};

/// Cookies, DNS cache and TLS sessions shared by every copy of a Client. The
/// copies may run on different loops and threads, so the share handle locks
/// each kind of data through `locks`; declared first, they outlive `share`.
struct SharedResources {
    loia::Array<SharedLockSlot, curl::k_lock_data_last> locks;
    curl::ShareHandle share{};

    ~SharedResources() noexcept = default;
};

[[nodiscard]] loia::Optional<loia::Arc<SharedResources>> make_shared_resources();

[[nodiscard]] CURLSH *shared_resources_handle(const SharedResources &shared) noexcept;

// ============================================================================
// Streaming Conduit & Inflight Request State
// ============================================================================

/// Body plumbing for a streaming transfer. curl callbacks write into `buffer`
/// and signal the Events; Event::set() defers coroutine resumption to the
/// loop's check phase, so no consumer code ever runs inside a curl callback.
struct StreamConduit {
    /// on_write returns curl::k_writefunc_pause once this much is unconsumed
    static constexpr usize k_high_water = 256 * 1024;
    /// consume() unpauses once the backlog drops to this
    static constexpr usize k_low_water = 64 * 1024;

    Event readable;      // body bytes appended, or body finished
    Event headers_ready; // final headers complete, or transfer finished early
    loia::String buffer;
    usize read_offset = 0;
    long pending_status = 0;   // parsed from the most recent status line
    bool has_location = false; // the current header block carries a Location
    bool headers_done = false;
    bool paused = false;
    bool body_done = false;

    ~StreamConduit() noexcept = default;

    [[nodiscard]] constexpr usize buffered() const noexcept { return buffer.size() - read_offset; }

    inline void finalize_headers(Response &out) noexcept {
        if (headers_done) {
            return;
        }
        out.status = static_cast<i32>(pending_status);
        headers_done = true;
        headers_ready.set();
    }
};

struct InflightRequest : RequestSettings {
    explicit InflightRequest(http::Request request) noexcept;
    InflightRequest(const InflightRequest &) = delete;
    InflightRequest &operator=(const InflightRequest &) = delete;
    InflightRequest(InflightRequest &&) = delete;
    InflightRequest &operator=(InflightRequest &&) = delete;
    ~InflightRequest() noexcept = default;

    bool fail(Error err) noexcept;
    bool fail(curl::EasyError code) noexcept;

    [[nodiscard]] constexpr const http::RedirectPolicy &redirect_policy() const noexcept { return redirect_policy_value; }

    /// Switch body delivery from buffering into `out.body` to the conduit.
    /// Must be called before the transfer is registered with the multi handle.
    void enable_streaming();

    bool prepare() noexcept;
    bool bind_runtime(void *opaque) noexcept;
    void clear_runtime_binding() noexcept;
    Outcome<Response, Error, Cancellation> finish() noexcept;

    static usize on_write(char *data, usize size, usize count, void *userdata);
    static usize on_header(char *data, usize size, usize count, void *userdata);

    loia::Optional<loia::Arc<SharedResources>> shared;
    loia::String method_name;
    loia::String url_string;
    loia::Vec<QueryParam> query_params;
    body_storage_t body_text;
    curl::EasyHandle easy;
    curl::SList header_lines;
    Response out{};
    Error result{};
    loia::String final_url;
    /// Engaged only for streaming transfers; owned here so curl callbacks
    /// (userdata = this) and the StreamingResponse share one object.
    loia::Optional<loia::Box<StreamConduit>> conduit;

private:
    bool apply_url() noexcept;
    bool apply_method() noexcept;
    bool apply_body() noexcept;
    bool apply_headers() noexcept;
    bool apply_cookies() noexcept;
    bool apply_user_agent() noexcept;
    bool apply_redirect() noexcept;
    bool apply_tls() noexcept;
    bool apply_proxy() noexcept;
    bool apply_timeout() noexcept;
    bool apply_connect_timeout() noexcept;
    bool apply_max_response_bytes() noexcept;
    bool apply_http_version() noexcept;
};

template <typename T>
inline bool easy_setopt(InflightRequest &request, CURLoption option, T value) noexcept {
    if (auto err = curl::setopt(request.easy.get(), option, value); !curl::ok(err)) {
        return request.fail(err);
    }
    return true;
}

/// Shared ownership hub for one transfer. libcurl callbacks, the Manager's
/// completion drain, and the awaiting coroutine (or StreamingResponse) all
/// reach the transfer through this object; whoever tears down last wins.
struct InflightRequestState {
    inline explicit InflightRequestState(http::Request req) noexcept : request(loia::move(req)) {}

    InflightRequestState(const InflightRequestState &) = delete;
    InflightRequestState &operator=(const InflightRequestState &) = delete;
    InflightRequestState(InflightRequestState &&) = delete;
    InflightRequestState &operator=(InflightRequestState &&) = delete;
    ~InflightRequestState() noexcept = default;

    loia::Weak<InflightRequestState> self_weak;
    Manager *mgr = nullptr;
    InflightRequest request;
    IoOp *awaiter = nullptr;
    bool registered = false;
    bool completed = false;
    bool request_released = false;

    /// Bind the runtime opaque, hand the easy handle to the multi, and arm the
    /// timeout. On failure sets `completed` with the Error staged in `request`.
    void start_transfer() noexcept;

    void detach_from_multi() noexcept;
    void release_request() noexcept;

    void complete(Error err, bool resume) noexcept;

    inline void complete(curl::EasyError code, bool resume) noexcept { complete(error_from_curl(code), resume); }
};

[[nodiscard]] InflightRequestRef make_inflight_request_state(http::Request request) noexcept;

[[nodiscard]] void *inflight_request_opaque(const InflightRequestRef &request) noexcept;

[[nodiscard]] InflightRequestRef retain_inflight_request(void *opaque) noexcept;

void mark_inflight_request_removed(const InflightRequestRef &request) noexcept;

void complete_inflight_request(const InflightRequestRef &request, curl::EasyError result, bool resume_inline) noexcept;

} // namespace detail

// ============================================================================
// Per-EventLoop libcurl Multi Manager
// ============================================================================

struct Manager {
private:
    struct CreateTag {};

public:
    Manager(CreateTag, EventLoop &loop, curl::MultiHandle multi) noexcept;

    Manager(const Manager &) = delete;
    Manager &operator=(const Manager &) = delete;

    Manager(Manager &&) = delete;
    Manager &operator=(Manager &&) = delete;

    ~Manager() noexcept;

    [[nodiscard]] static loia::Expected<Manager &, Error> try_for_loop(EventLoop &loop);

    [[nodiscard]] static Manager &for_loop(EventLoop &loop);

    static void unregister_loop(EventLoop &loop);

    curl::MultiError add_request(CURL *easy) noexcept;

    curl::MultiError remove_request(CURL *easy) noexcept;

    void drive_timeout() noexcept;

    void drain_completed() noexcept;

    void drive_timeout_arming(void *arming_request) noexcept;

    void drain_completed_arming(void *arming_request) noexcept;

    [[nodiscard]] constexpr usize pending_requests() const noexcept { return active_requests; }

    [[nodiscard]] inline EventLoop &loop() const noexcept { return *bound_loop; }

    [[nodiscard]] inline CURLM *native_multi() const noexcept { return multi.get(); }

private:
    struct timer_context;
    struct socket_context;

    static i32 on_curl_socket(CURL *easy, curl_socket_t socket, i32 action, void *userp, void *socketp) noexcept;

    static i32 on_curl_timeout(CURLM *multi, long timeout_ms, void *userp) noexcept;

    static void on_uv_socket(uv_poll_t *handle, i32 status, i32 events) noexcept;

    static void on_uv_timeout(uv_timer_t *handle) noexcept;

    static void on_uv_socket_close(uv_handle_t *handle) noexcept;

    static void on_uv_timer_close(uv_handle_t *handle) noexcept;

    socket_context *ensure_socket(curl_socket_t socket) noexcept;

    void update_socket(CURL *easy, curl_socket_t socket, i32 action, void *socketp) noexcept;

    /// Queue `easy`'s transfer to fail at the next drain: its socket cannot be
    /// watched, so it would otherwise stall until its timeout, if it has one.
    void fail_unwatchable(CURL *easy) noexcept;

    void update_timeout(long timeout_ms) noexcept;

    void drive_socket(curl_socket_t socket, i32 flags) noexcept;

    void drain_completed_impl(void *arming_request) noexcept;

    void close_watchers() noexcept;

    [[nodiscard]] loia::Expected<void, Error> initialize();

    EventLoop *bound_loop = nullptr;
    curl::MultiHandle multi;
    timer_context *timer = nullptr;
    loia::HashMap<curl_socket_t, socket_context *> sockets;
    /// Filled from the socket callback, which must not touch the multi.
    loia::Vec<loia::Weak<detail::InflightRequestState>> unwatchable;
    usize active_requests = 0;
};

} // namespace lighter::http
