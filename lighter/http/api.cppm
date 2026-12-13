export module lighter.http:api;

export import lighter.async;

import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

export namespace lighter::http {

// ============================================================================
// HTTP Methods, Headers, Status Reason
// ============================================================================

namespace method {

inline constexpr loia::StrView get = "GET";
inline constexpr loia::StrView post = "POST";
inline constexpr loia::StrView put = "PUT";
inline constexpr loia::StrView patch = "PATCH";
inline constexpr loia::StrView del = "DELETE";
inline constexpr loia::StrView head = "HEAD";
inline constexpr loia::StrView options = "OPTIONS";
inline constexpr loia::StrView trace = "TRACE";
inline constexpr loia::StrView connect = "CONNECT";

} // namespace method

struct Header {
    loia::String name;
    loia::String value;
};

/// The standard reason phrase of an HTTP status code, or "Unknown".
[[nodiscard]] loia::StrView status_reason(i32 status) noexcept;

// ============================================================================
// Errors & Request Configuration Types
// ============================================================================

enum struct ErrorKind : u8 {
    CURL,
    INVALID_REQUEST,
    TIMEOUT,
    CANCELLED,
    RESPONSE_TOO_LARGE,
    JSON_ENCODE,
    JSON_DECODE,
};

struct Error {
    ErrorKind kind = ErrorKind::CURL;
    i32 native_code = 0;
    loia::String detail;

    [[nodiscard]] static inline Error from_native_curl(i32 code, loia::StrView detail = {}) noexcept {
        return {.kind = ErrorKind::CURL, .native_code = code, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error invalid_request(loia::StrView detail) noexcept {
        return {.kind = ErrorKind::INVALID_REQUEST, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error timeout(loia::StrView detail = {}, i32 native_code = 0) noexcept {
        return {.kind = ErrorKind::TIMEOUT, .native_code = native_code, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error cancelled(loia::StrView detail = {}) noexcept {
        return {.kind = ErrorKind::CANCELLED, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error response_too_large(loia::StrView detail = {}, i32 native_code = 0) noexcept {
        return {.kind = ErrorKind::RESPONSE_TOO_LARGE, .native_code = native_code, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error json_encode(loia::StrView detail) noexcept {
        return {.kind = ErrorKind::JSON_ENCODE, .detail = loia::String(detail)};
    }

    [[nodiscard]] static inline Error json_decode(loia::StrView detail) noexcept {
        return {.kind = ErrorKind::JSON_DECODE, .detail = loia::String(detail)};
    }

    [[nodiscard]] loia::String message() const;
};

[[nodiscard]] loia::String message(const Error &err);

struct QueryParam {
    loia::String name;
    loia::String value;
};

struct Proxy {
    loia::String url;
    loia::String username = {};
    loia::String password = {};
};

struct RedirectPolicy {
    bool follow = true;
    usize max_redirects = 10;
    bool referer = true;

    [[nodiscard]] static constexpr RedirectPolicy none() noexcept { return {.follow = false, .max_redirects = 0, .referer = false}; }

    [[nodiscard]] static constexpr RedirectPolicy limited(usize max_redirects = 10) noexcept {
        return {.follow = true, .max_redirects = max_redirects, .referer = true};
    }
};

enum struct TlsVersion : u8 {
    TLS1_0,
    TLS1_1,
    TLS1_2,
    TLS1_3,
};

enum struct HttpVersion : u8 {
    DEFAULT,
    HTTP1_0,
    HTTP1_1,
    HTTP2,
    HTTP2_TLS,
    HTTP3,
};

struct TlsOptions {
    bool https_only = false;
    bool danger_accept_invalid_certs = false;
    bool danger_accept_invalid_hostnames = false;
    loia::Optional<loia::String> ca_file;
    loia::Optional<loia::String> ca_path;
    loia::Optional<TlsVersion> min_version;
    loia::Optional<TlsVersion> max_version;
};

// Forward declarations for cross-references
struct Response;
struct StreamingResponse;
struct Request;
struct Client;
struct BoundClient;

// ============================================================================
// Pure HTTP helpers & RequestSettings base
// ============================================================================

namespace detail {

struct SharedResources;
struct InflightRequest;
struct InflightRequestState;

using InflightRequestRef = loia::Optional<loia::Arc<InflightRequestState>>;
using body_storage_t = loia::String;

[[nodiscard]] bool iequals(loia::StrView lhs, loia::StrView rhs) noexcept;

void upsert_header(loia::Vec<Header> &headers, loia::String name, loia::String value);

void insert_header(loia::Vec<Header> &headers, loia::String name, loia::String value);

[[nodiscard]] loia::String trim_ascii(loia::StrView text);

[[nodiscard]] loia::String lower_ascii(loia::StrView text);

[[nodiscard]] loia::String percent_encode(loia::StrView text);

[[nodiscard]] loia::String encode_pairs(loia::Span<const QueryParam> pairs);

[[nodiscard]] loia::String base64_encode(loia::StrView text);

Task<Response, Error> execute_request(Request request, EventLoop &loop);

Task<StreamingResponse, Error> execute_stream_request(Request request, EventLoop &loop);

struct RequestSettings {
    inline RequestSettings() noexcept = default;
    inline RequestSettings(const RequestSettings &) = default;
    inline RequestSettings(RequestSettings &&) noexcept = default;
    inline RequestSettings &operator=(const RequestSettings &) = default;
    inline RequestSettings &operator=(RequestSettings &&) noexcept = default;
    inline ~RequestSettings() noexcept = default;

    inline decltype(auto) header(this auto &&self, loia::StrView name, loia::StrView value) {
        detail::upsert_header(self.header_list, loia::String(name), loia::String(value));
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) headers(this auto &&self, loia::Span<const http::Header> items) {
        for (const auto &item : items) {
            detail::upsert_header(self.header_list, item.name, item.value);
        }
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) default_header(this auto &&self, loia::StrView name, loia::StrView value) {
        detail::insert_header(self.header_list, loia::String(name), loia::String(value));
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) cookies(this auto &&self, loia::StrView value) {
        self.cookie_string = loia::String(value);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) user_agent(this auto &&self, loia::StrView value) {
        self.user_agent_value = loia::String(value);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) proxy(this auto &&self, http::Proxy value) {
        self.proxy_config = loia::move(value);
        self.disable_proxy = false;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) proxy(this auto &&self, loia::StrView url) {
        return loia::forward<decltype(self)>(self).proxy(http::Proxy{
            .url = loia::String(url),
            .username = {},
            .password = {},
        });
    }

    inline decltype(auto) no_proxy(this auto &&self) noexcept {
        self.proxy_config.reset();
        self.disable_proxy = true;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) timeout(this auto &&self, loia::Duration value) noexcept {
        self.timeout_value = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) connect_timeout(this auto &&self, loia::Duration value) noexcept {
        self.connect_timeout_value = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) max_response_bytes(this auto &&self, usize limit) noexcept {
        self.max_response_bytes_value = limit;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) redirect(this auto &&self, http::RedirectPolicy value) noexcept {
        self.redirect_policy_value = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) referer(this auto &&self, bool enabled) noexcept {
        self.redirect_policy_value.referer = enabled;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) tls(this auto &&self, http::TlsOptions value) {
        self.tls_config = loia::move(value);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) https_only(this auto &&self, bool enabled = true) noexcept {
        self.tls_config.https_only = enabled;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) verify_peer(this auto &&self, bool enabled) noexcept {
        self.tls_config.danger_accept_invalid_certs = !enabled;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) danger_accept_invalid_certs(this auto &&self, bool enabled = true) noexcept {
        self.tls_config.danger_accept_invalid_certs = enabled;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) danger_accept_invalid_hostnames(this auto &&self, bool enabled = true) noexcept {
        self.tls_config.danger_accept_invalid_hostnames = enabled;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) min_tls_version(this auto &&self, http::TlsVersion value) noexcept {
        self.tls_config.min_version = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) max_tls_version(this auto &&self, http::TlsVersion value) noexcept {
        self.tls_config.max_version = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) ca_file(this auto &&self, loia::StrView path) {
        self.tls_config.ca_file = loia::String(path);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) ca_bundle(this auto &&self, loia::StrView path) {
        self.tls_config.ca_file = loia::String(path);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) ca_path(this auto &&self, loia::StrView path) {
        self.tls_config.ca_path = loia::String(path);
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) http_version(this auto &&self, http::HttpVersion value) noexcept {
        self.http_version_value = value;
        return loia::forward<decltype(self)>(self);
    }

    inline decltype(auto) record_cookie(this auto &&self, bool enabled = true) noexcept {
        self.record_cookie_enabled = enabled;
        return loia::forward<decltype(self)>(self);
    }

protected:
    loia::Vec<http::Header> header_list{};
    loia::String cookie_string{};
    loia::String user_agent_value{};
    loia::Optional<http::Proxy> proxy_config{};
    http::RedirectPolicy redirect_policy_value = http::RedirectPolicy::limited();
    http::TlsOptions tls_config{};
    loia::Optional<loia::Duration> timeout_value{};
    loia::Optional<loia::Duration> connect_timeout_value{};
    loia::Optional<usize> max_response_bytes_value{};
    loia::Optional<http::HttpVersion> http_version_value{};
    bool record_cookie_enabled = true;
    bool disable_proxy = false;
};

} // namespace detail

// ============================================================================
// Response & StreamingResponse
// ============================================================================

struct Response {
    i32 status = 0;
    loia::String url;
    loia::Vec<Header> headers;
    loia::Vec<u8> body;

    [[nodiscard]] constexpr bool ok() const noexcept { return 200 <= status && status < 300; }

    [[nodiscard]] loia::Span<const u8> bytes() const noexcept;

    [[nodiscard]] loia::StrView text() const noexcept;

    [[nodiscard]] loia::String text_copy() const;

    [[nodiscard]] loia::Optional<loia::StrView> header_value(loia::StrView name) const noexcept;
};

/// A response whose body is still arriving. Produced by Request::stream(),
/// which resolves once the final response headers are complete - before the
/// body - so callers can branch on `status` without consuming anything.
///
/// Pull model: read_chunk() suspends until body bytes are available and
/// returns a view into the internal buffer; call consume() after processing.
/// Backpressure is automatic: the transfer pauses when the internal buffer
/// fills and resumes as the consumer drains it.
///
/// Cancellation-first lifecycle: there is no close() and no obligation to
/// drain. Dropping the object - including via cancellation unwinding a
/// coroutine that owns it - aborts the transfer immediately.
struct StreamingResponse {
    i32 status = 0;
    loia::String url;
    loia::Vec<Header> headers;

    StreamingResponse(StreamingResponse &&) noexcept;
    /// Aborts this object's own transfer, as destruction would, before taking
    /// over `other`'s.
    StreamingResponse &operator=(StreamingResponse &&other) noexcept;
    StreamingResponse(const StreamingResponse &) = delete;
    StreamingResponse &operator=(const StreamingResponse &) = delete;

    ~StreamingResponse() noexcept;

    [[nodiscard]] constexpr bool ok() const noexcept { return 200 <= status && status < 300; }

    [[nodiscard]] loia::Optional<loia::StrView> header_value(loia::StrView name) const noexcept;

    using Chunk = loia::Span<const char>;

    /// Wait for body bytes. An empty chunk means the body ended cleanly;
    /// transport failures surface on the Error channel. The view stays valid
    /// until the next consume() call. `this` must outlive the returned Task.
    Task<Chunk, Error> read_chunk();

    /// Release `n` bytes of the last chunk; may resume a paused transfer.
    void consume(usize n);

private:
    friend Task<StreamingResponse, Error> detail::execute_stream_request(http::Request request, EventLoop &loop);

    explicit StreamingResponse(detail::InflightRequestRef state) noexcept;

    /// Detaches and releases the transfer; a no-op once moved from.
    void abort_transfer() noexcept;

    detail::InflightRequestRef state;
};

// ============================================================================
// Request, Client, BoundClient
// ============================================================================

struct Request : detail::RequestSettings {
    Request() = delete;

    Request(loia::Optional<loia::Arc<detail::SharedResources>> shared, EventLoop *dispatch_loop) noexcept;
    Request(const detail::RequestSettings &settings, loia::Optional<loia::Arc<detail::SharedResources>> shared, EventLoop *dispatch_loop);

    Request(const Request &);
    Request &operator=(const Request &);
    Request(Request &&) noexcept;
    Request &operator=(Request &&) noexcept;
    ~Request() noexcept;

    Request &query(loia::StrView name, loia::StrView value);
    Request &method(loia::StrView value);
    Request &bearer_auth(loia::StrView token);
    Request &basic_auth(loia::StrView username, loia::StrView password);
    Request &json_text(loia::StrView body);

    template <loia::SameAs<loia::String> S>
    inline Request &json_text(S &&body) {
        return set_json_text(loia::move(body));
    }

    Request &form(loia::Span<const QueryParam> fields);

    Request &body(loia::StrView body);

    template <loia::SameAs<loia::String> S>
    inline Request &body(S &&body) {
        return set_body(loia::move(body));
    }

    [[nodiscard]] inline loia::StrView body_view() const noexcept { return body_text.view(); }

    Task<Response, Error> send() &;
    Task<Response, Error> send() &&;

    /// Start the transfer and resolve once the final response headers are in,
    /// leaving the body to be pulled from the StreamingResponse. Dropping the
    /// StreamingResponse (or cancelling) aborts the transfer.
    Task<StreamingResponse, Error> stream() &&;

private:
    friend struct BoundClient;
    friend struct detail::InflightRequest;
    void remember_error(Error err) noexcept;
    static Task<Response, Error> failed(Error err);
    Request &set_json_text(loia::String body);
    Request &set_body(loia::String body);

    loia::Optional<loia::Arc<detail::SharedResources>> shared;
    EventLoop *dispatch_loop = nullptr;
    loia::String method_name = loia::String(http::method::get);
    loia::String url_string;
    loia::Vec<QueryParam> query_params;
    detail::body_storage_t body_text;
    loia::Optional<Error> staged_error;
};

struct Client : detail::RequestSettings {
    Client();
    ~Client() noexcept;

    Client(const Client &);
    Client &operator=(const Client &);

    Client(Client &&) noexcept;
    Client &operator=(Client &&) noexcept;

    [[nodiscard]] BoundClient on(EventLoop &loop = EventLoop::current()) &;
    [[nodiscard]] BoundClient on(EventLoop &loop = EventLoop::current()) && noexcept;

private:
    friend struct BoundClient;
    loia::Optional<loia::Arc<detail::SharedResources>> shared;
};

struct BoundClient {
    BoundClient(Client owner, EventLoop &loop) noexcept;

    BoundClient(const BoundClient &) = default;
    BoundClient &operator=(const BoundClient &) = default;
    BoundClient(BoundClient &&) noexcept = default;
    BoundClient &operator=(BoundClient &&) noexcept = default;
    ~BoundClient() noexcept = default;

    [[nodiscard]] http::Request request(loia::StrView method, loia::StrView url) const;
    [[nodiscard]] http::Request get(loia::StrView url) const;
    [[nodiscard]] http::Request post(loia::StrView url) const;
    [[nodiscard]] http::Request put(loia::StrView url) const;
    [[nodiscard]] http::Request patch(loia::StrView url) const;
    [[nodiscard]] http::Request del(loia::StrView url) const;
    [[nodiscard]] http::Request head(loia::StrView url) const;

    [[nodiscard]] inline EventLoop &loop() const noexcept { return *dispatch_loop; }

private:
    Client owner;
    EventLoop *dispatch_loop = nullptr;
};

// ============================================================================
// Server-Sent Events (SSE) Parser & EventStream
// ============================================================================

/// Incremental Server-Sent Events parser (WHATWG HTML spec, "9.2 Server-sent
/// events"). Pure state machine: bytes in via feed(), events out via next().
/// No I/O, no allocation beyond the event queue; safe to feed arbitrary chunk
/// splits, including mid-line and between CR and LF.
namespace sse {

struct Event {
    /// event type; "message" when the stream did not specify one
    loia::String event;
    /// data lines joined with '\n'
    loia::String data;
    /// last seen event id at dispatch time (persists across events)
    loia::String id;
};

struct Parser {
    static constexpr usize k_default_max_event_bytes = 16 * 1024 * 1024;

    /// `max_event_bytes` bounds the event being assembled: its pending line
    /// plus its data so far. A stream that exceeds it overflows the parser.
    inline explicit Parser(usize max_event_bytes = k_default_max_event_bytes) noexcept : max_event_bytes(max_event_bytes) {}

    /// Consume a chunk of the stream. Complete events become available via
    /// next(). Ignored once overflowed(); events dispatched before stay queued.
    void feed(loia::StrView bytes);

    /// Pop the next dispatched event, or nullopt when all fed input is drained.
    [[nodiscard]] loia::Optional<Event> next();

    /// An event outgrew `max_event_bytes`; the parser has stopped consuming.
    [[nodiscard]] constexpr bool overflowed() const noexcept { return overflow; }

    [[nodiscard]] constexpr usize max_bytes() const noexcept { return max_event_bytes; }

    /// The last event ID as of the latest dispatch (blank line): per spec an
    /// `id:` field takes effect when its event is dispatched, and persists
    /// across later events. Ids of events still queued for next() count.
    [[nodiscard]] inline loia::StrView last_event_id() const noexcept { return last_id.view(); }

    /// Last valid `retry:` field value in milliseconds, if any was seen.
    [[nodiscard]] constexpr loia::Optional<u64> retry_ms() const noexcept { return retry; }

private:
    void process_line(loia::StrView line);
    void dispatch();

    loia::Ring<Event> ready;
    loia::String pending; // partial line straddling a feed() boundary
    loia::String event_type;
    loia::String data;
    bool has_data = false;
    loia::String id_buffer; // the spec's "last event ID buffer"
    loia::String last_id;   // the source's last event ID, set on dispatch
    loia::Optional<u64> retry;
    usize max_event_bytes;
    bool overflow = false;
    bool seen_first_byte = false; // for BOM stripping
    bool skip_next_lf = false;    // CRLF split across a feed() boundary
};

/// Async SSE event source over a StreamingResponse.
///
/// next() returns the next event, nullopt when the server closed the stream
/// cleanly, or an Error on transport failure. An event larger than
/// `max_event_bytes` fails next() with ErrorKind::RESPONSE_TOO_LARGE, and
/// every later call too. Cancellation propagates through next(); unwinding
/// destroys the owned StreamingResponse, which aborts the transfer - no
/// explicit shutdown call exists or is needed.
struct EventStream {
    inline explicit EventStream(StreamingResponse response, usize max_event_bytes = Parser::k_default_max_event_bytes) noexcept
        : response(loia::move(response)), parser(max_event_bytes) {}

    EventStream(EventStream &&) noexcept = default;
    EventStream &operator=(EventStream &&) noexcept = default;
    EventStream(const EventStream &) = delete;
    EventStream &operator=(const EventStream &) = delete;
    ~EventStream() noexcept = default;

    inline Task<loia::Optional<Event>, Error> next() {
        while (true) {
            if (auto event = parser.next()) {
                co_return event;
            }
            if (parser.overflowed()) {
                co_await fail(Error::response_too_large(loia::format("server-sent event exceeds {} bytes", parser.max_bytes())));
            }

            auto chunk = co_await response.read_chunk().or_fail();
            if (chunk.empty()) {
                // clean end of body; an event lacking its terminating blank
                // line is dropped per spec
                co_return loia::nullopt;
            }
            parser.feed(loia::StrView(chunk.data(), chunk.size()));
            response.consume(chunk.size());
        }
    }

    /// Last event ID as of the latest dispatch - reconnection metadata for the
    /// caller (see Parser::last_event_id()).
    [[nodiscard]] inline loia::StrView last_event_id() const noexcept { return parser.last_event_id(); }

    /// Last seen `retry:` value in milliseconds, if any.
    [[nodiscard]] constexpr loia::Optional<u64> retry_ms() const noexcept { return parser.retry_ms(); }

    [[nodiscard]] inline const StreamingResponse &http_response() const noexcept { return response; }

private:
    StreamingResponse response;
    Parser parser;
};

} // namespace sse

// ============================================================================
// UTF-8 Streaming Text View
// ============================================================================

/// UTF-8 text view over a StreamingResponse. read_chunk() hands out raw byte
/// windows that can end mid-character; next() re-chunks the body so every
/// returned piece contains only whole, well-formed sequences - a partial
/// sequence at a chunk boundary is carried until later bytes complete it, and
/// ill-formed bytes become U+FFFD (same policy as encoding::utf8::sanitize).
///
/// An empty view means the body ended cleanly; transport failures surface on
/// the Error channel. The view stays valid until the next next() call.
/// Dropping the object aborts the transfer, as with StreamingResponse.
struct TextStream {
    inline explicit TextStream(StreamingResponse response) noexcept : response(loia::move(response)) {}

    TextStream(TextStream &&) noexcept = default;
    TextStream &operator=(TextStream &&) noexcept = default;
    TextStream(const TextStream &) = delete;
    TextStream &operator=(const TextStream &) = delete;
    ~TextStream() noexcept = default;

    inline Task<loia::StrView, Error> next() {
        buffer.clear();
        while (true) {
            auto chunk = co_await response.read_chunk().or_fail();
            if (chunk.empty()) {
                // a carried partial sequence can no longer complete: one U+FFFD
                sanitizer.finish(buffer);
                co_return buffer.view();
            }
            sanitizer.feed(loia::StrView(chunk.data(), chunk.size()), buffer);
            response.consume(chunk.size());
            if (!buffer.empty()) {
                co_return buffer.view();
            }
            // the whole chunk was a partial sequence (1-3 bytes); keep reading
        }
    }

    [[nodiscard]] inline const StreamingResponse &http_response() const noexcept { return response; }

private:
    StreamingResponse response;
    encoding::utf8::Sanitizer sanitizer;
    loia::String buffer;
};

// ============================================================================
// Nothrow-move / destructible invariants for Task/Outcome/Variant storage
// ============================================================================

static_assert(loia::NothrowMoveOrImmovable<Header>);
static_assert(loia::NothrowMoveOrImmovable<Error>);
static_assert(loia::NothrowMoveOrImmovable<QueryParam>);
static_assert(loia::NothrowMoveOrImmovable<Proxy>);
static_assert(loia::NothrowMoveOrImmovable<RedirectPolicy>);
static_assert(loia::NothrowMoveOrImmovable<TlsOptions>);
static_assert(loia::NothrowMoveOrImmovable<Response>);
static_assert(loia::NothrowMoveOrImmovable<StreamingResponse>);
static_assert(loia::NothrowMoveOrImmovable<Request>);
static_assert(loia::NothrowMoveOrImmovable<Client>);
static_assert(loia::NothrowMoveOrImmovable<BoundClient>);
static_assert(loia::NothrowMoveOrImmovable<sse::Event>);
static_assert(loia::NothrowMoveOrImmovable<sse::Parser>);
static_assert(loia::NothrowMoveOrImmovable<sse::EventStream>);
static_assert(loia::NothrowMoveOrImmovable<TextStream>);

} // namespace lighter::http
