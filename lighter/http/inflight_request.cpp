module lighter.http;

import :detail;
import lighter.internal.curl;
import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

namespace lighter::http {

namespace {

constexpr i32 tls_version_rank(http::TlsVersion value) noexcept {
    switch (value) {
        case http::TlsVersion::TLS1_0: return 10;
        case http::TlsVersion::TLS1_1: return 11;
        case http::TlsVersion::TLS1_2: return 12;
        case http::TlsVersion::TLS1_3: return 13;
    }

    return 0;
}

} // namespace

namespace detail {

namespace {

bool bind_easy(CURL *easy, const loia::Optional<loia::Arc<SharedResources>> &shared, bool enable_record_cookie) noexcept {
    if (!easy || !shared) {
        return false;
    }

    auto *share_handle = shared_resources_handle(**shared);
    if (!share_handle) {
        return false;
    }

    if (auto err = curl::setopt(easy, CURLOPT_SHARE, share_handle); !curl::ok(err)) {
        return false;
    }

    if (enable_record_cookie) {
        if (auto err = curl::setopt(easy, CURLOPT_COOKIEFILE, ""); !curl::ok(err)) {
            return false;
        }
    }

    return true;
}

constexpr long to_curl_ssl_min(http::TlsVersion value) noexcept {
    switch (value) {
        case http::TlsVersion::TLS1_0: return curl::k_sslversion_tls1_0;
        case http::TlsVersion::TLS1_1: return curl::k_sslversion_tls1_1;
        case http::TlsVersion::TLS1_2: return curl::k_sslversion_tls1_2;
        case http::TlsVersion::TLS1_3: return curl::k_sslversion_tls1_3;
    }

    return curl::k_sslversion_default;
}

constexpr long to_curl_ssl_max(http::TlsVersion value) noexcept {
    switch (value) {
        case http::TlsVersion::TLS1_0: return curl::k_sslversion_max_tls1_0;
        case http::TlsVersion::TLS1_1: return curl::k_sslversion_max_tls1_1;
        case http::TlsVersion::TLS1_2: return curl::k_sslversion_max_tls1_2;
        case http::TlsVersion::TLS1_3: return curl::k_sslversion_max_tls1_3;
    }

    return 0;
}

} // namespace

InflightRequest::InflightRequest(http::Request request) noexcept
    : RequestSettings(loia::move(request)), shared(loia::move(request.shared)), method_name(loia::move(request.method_name)),
      url_string(loia::move(request.url_string)), query_params(loia::move(request.query_params)), body_text(loia::move(request.body_text)) {
    easy = curl::EasyHandle::create();
    if (!easy) {
        fail(CURLE_FAILED_INIT);
        return;
    }

    if (!easy_setopt(*this, CURLOPT_WRITEFUNCTION, &InflightRequest::on_write) || !easy_setopt(*this, CURLOPT_WRITEDATA, this) ||
        !easy_setopt(*this, CURLOPT_HEADERFUNCTION, &InflightRequest::on_header) || !easy_setopt(*this, CURLOPT_HEADERDATA, this) ||
        !easy_setopt(*this, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L)) {
        return;
    }
}

void InflightRequest::enable_streaming() {
    if (!conduit) {
        auto &c = conduit.emplace();
        // High water + one curl burst headroom: keeps in-window appends from
        // reallocating so handed-out chunk views stay stable in practice.
        c->buffer.reserve(StreamConduit::k_high_water + 32 * 1024);
    }
}

usize InflightRequest::on_write(char *data, usize size, usize count, void *userdata) {
    auto *self = static_cast<InflightRequest *>(userdata);
    lighter::detail::check_assert(self != nullptr, "InflightRequest::on_write userdata is null");

    const auto bytes = size * count;

    if (self->conduit) {
        auto &conduit = **self->conduit;
        // body bytes mean the final headers are complete, whatever on_header
        // concluded (belt and braces for exotic servers)
        conduit.finalize_headers(self->out);
        if (conduit.buffered() >= StreamConduit::k_high_water) {
            // rejecting the chunk pauses the transfer; curl re-delivers it
            // after curl_easy_pause(CURLPAUSE_CONT)
            conduit.paused = true;
            return curl::k_writefunc_pause;
        }
        conduit.buffer.append(data, bytes);
        conduit.readable.set();
        return bytes;
    }

    auto *begin = reinterpret_cast<const u8 *>(data);
    self->out.body.append_range(loia::Span<const u8>(begin, bytes));
    return bytes;
}

usize InflightRequest::on_header(char *data, usize size, usize count, void *userdata) {
    auto *self = static_cast<InflightRequest *>(userdata);
    lighter::detail::check_assert(self != nullptr, "InflightRequest::on_header userdata is null");

    const auto bytes = size * count;
    loia::StrView line(data, bytes);
    while (line.ends_with('\n') || line.ends_with('\r')) {
        line.remove_suffix(1);
    }

    if (line.empty()) {
        // end of one header block; for streaming, decide whether it was final
        if (self->conduit) {
            auto &conduit = **self->conduit;
            const auto status = conduit.pending_status;
            // 1xx blocks and redirects curl will follow are not the final
            // response. curl follows only a 3xx that carries a Location (and
            // fails the transfer once max_redirects is reached). If it declines
            // after all, its body bytes (on_write) or the end of the transfer
            // (InflightRequestState::complete) finalize this block instead.
            const bool informational = status >= 100 && status < 200;
            const bool redirected = status >= 300 && status < 400 && conduit.has_location && self->redirect_policy().follow;
            if (!informational && !redirected) {
                conduit.finalize_headers(self->out);
            }
        }
        return bytes;
    }

    if (line.starts_with("HTTP/")) {
        self->out.headers.clear();
        if (self->conduit) {
            auto &conduit = **self->conduit;
            long status = 0;
            if (auto space = line.find(' '); space.has_value()) {
                auto rest = line.substr(*space + 1);
                for (usize i = 0; i < rest.size() && rest[i] >= '0' && rest[i] <= '9'; ++i) {
                    status = status * 10 + (rest[i] - '0');
                }
            }
            conduit.pending_status = status;
            conduit.has_location = false;
        }
        return bytes;
    }

    const auto colon = line.find(':');
    if (!colon.has_value()) {
        return bytes;
    }

    auto name = detail::trim_ascii(line.substr(0, *colon));
    auto value = detail::trim_ascii(line.substr(*colon + 1));
    if (self->conduit && !value.empty() && detail::iequals(name, "location")) {
        (*self->conduit)->has_location = true;
    }
    self->out.headers.push_back({loia::move(name), loia::move(value)});
    return bytes;
}

bool InflightRequest::fail(Error err) noexcept {
    result = loia::move(err);
    return false;
}

bool InflightRequest::fail(curl::EasyError code) noexcept { return fail(error_from_curl(code)); }

bool InflightRequest::apply_url() noexcept {
    if (url_string.empty()) {
        return fail(Error::invalid_request("request url must not be empty"));
    }

    final_url = url_string;
    if (!query_params.empty()) {
        final_url += final_url.contains('?') ? '&' : '?';
        final_url += detail::encode_pairs(query_params.as_span());
    }

    return easy_setopt(*this, CURLOPT_URL, final_url.c_str());
}

bool InflightRequest::apply_method() noexcept {
    if (method_name.empty()) {
        return fail(Error::invalid_request("request method must not be empty"));
    }

    if (detail::iequals(method_name, http::method::get)) {
        return true;
    }

    if (detail::iequals(method_name, http::method::post)) {
        return easy_setopt(*this, CURLOPT_POST, 1L);
    }

    if (detail::iequals(method_name, http::method::head)) {
        return easy_setopt(*this, CURLOPT_NOBODY, 1L) && easy_setopt(*this, CURLOPT_CUSTOMREQUEST, method_name.c_str());
    }

    return easy_setopt(*this, CURLOPT_CUSTOMREQUEST, method_name.c_str());
}

bool InflightRequest::apply_body() noexcept {
    if (body_text.empty()) {
        return true;
    }

    if (detail::iequals(method_name, http::method::get) || detail::iequals(method_name, http::method::head)) {
        return fail(Error::invalid_request("request body is not supported for GET or HEAD"));
    }

    // `body_text` is declared before `easy` in non-movable InflightRequest, so
    // the buffer stays at a stable address until `easy` is cleaned up.
    return easy_setopt(*this, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body_text.size())) &&
           easy_setopt(*this, CURLOPT_POSTFIELDS, body_text.data());
}

bool InflightRequest::apply_headers() noexcept {
    for (const auto &item : header_list) {
        loia::String line = item.name;
        line += ": ";
        line += item.value;
        if (!header_lines.append(line.c_str())) {
            return fail(CURLE_OUT_OF_MEMORY);
        }
    }

    if (!header_lines) {
        return true;
    }

    return easy_setopt(*this, CURLOPT_HTTPHEADER, header_lines.get());
}

bool InflightRequest::apply_cookies() noexcept {
    if (cookie_string.empty()) {
        return true;
    }

    return easy_setopt(*this, CURLOPT_COOKIE, cookie_string.c_str());
}

bool InflightRequest::apply_user_agent() noexcept {
    if (user_agent_value.empty()) {
        return true;
    }

    return easy_setopt(*this, CURLOPT_USERAGENT, user_agent_value.c_str());
}

bool InflightRequest::apply_redirect() noexcept {
    if (!redirect_policy_value.follow) {
        return easy_setopt(*this, CURLOPT_FOLLOWLOCATION, 0L);
    }

    return easy_setopt(*this, CURLOPT_FOLLOWLOCATION, 1L) &&
           easy_setopt(*this, CURLOPT_MAXREDIRS, static_cast<long>(redirect_policy_value.max_redirects)) &&
           easy_setopt(*this, CURLOPT_AUTOREFERER, redirect_policy_value.referer ? 1L : 0L);
}

bool InflightRequest::apply_tls() noexcept {
    if (tls_config.min_version && tls_config.max_version &&
        tls_version_rank(*tls_config.min_version) > tls_version_rank(*tls_config.max_version)) {
        return fail(Error::invalid_request("min tls version must not exceed max tls version"));
    }

    if (auto err = curl::set_allowed_protocols(easy.get(), tls_config.https_only); !curl::ok(err)) {
        return fail(err);
    }

    if (!easy_setopt(*this, CURLOPT_SSL_VERIFYPEER, tls_config.danger_accept_invalid_certs ? 0L : 1L) ||
        !easy_setopt(*this, CURLOPT_SSL_VERIFYHOST, tls_config.danger_accept_invalid_hostnames ? 0L : 2L)) {
        return false;
    }

    if (tls_config.ca_file && !easy_setopt(*this, CURLOPT_CAINFO, tls_config.ca_file->c_str())) {
        return false;
    }

    if (tls_config.ca_path && !easy_setopt(*this, CURLOPT_CAPATH, tls_config.ca_path->c_str())) {
        return false;
    }

    if (tls_config.min_version || tls_config.max_version) {
        long version = curl::k_sslversion_default;
        if (tls_config.min_version) {
            version = to_curl_ssl_min(*tls_config.min_version);
        }
        if (tls_config.max_version) {
            const auto upper = to_curl_ssl_max(*tls_config.max_version);
            if (upper == 0) {
                return fail(Error::invalid_request("libcurl does not support the requested max tls version"));
            }
            version |= upper;
        }
        if (!easy_setopt(*this, CURLOPT_SSLVERSION, version)) {
            return false;
        }
    }

    return true;
}

bool InflightRequest::apply_proxy() noexcept {
    if (disable_proxy) {
        return easy_setopt(*this, CURLOPT_PROXY, "");
    }

    if (!proxy_config) {
        return true;
    }

    const auto &proxy = *proxy_config;
    if (proxy.url.empty()) {
        return fail(Error::invalid_request("proxy url must not be empty"));
    }

    if (!easy_setopt(*this, CURLOPT_PROXY, proxy.url.c_str())) {
        return false;
    }

    if (!proxy.username.empty() && !easy_setopt(*this, CURLOPT_PROXYUSERNAME, proxy.username.c_str())) {
        return false;
    }

    if (!proxy.password.empty() && !easy_setopt(*this, CURLOPT_PROXYPASSWORD, proxy.password.c_str())) {
        return false;
    }

    return true;
}

bool InflightRequest::apply_timeout() noexcept {
    if (!timeout_value) {
        return true;
    }

    if (timeout_value->as_ns() < 0) {
        return fail(Error::invalid_request("timeout must be non-negative"));
    }

    const u64 timeout_ms = lighter::detail::duration_ceil_ms(*timeout_value);
    if (timeout_ms > static_cast<u64>(loia::max_value<long>())) {
        return fail(Error::invalid_request("timeout exceeds libcurl timeout range"));
    }

    return easy_setopt(*this, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
}

bool InflightRequest::apply_connect_timeout() noexcept {
    if (!connect_timeout_value) {
        return true;
    }

    if (connect_timeout_value->as_ns() < 0) {
        return fail(Error::invalid_request("connect timeout must be non-negative"));
    }

    const u64 timeout_ms = lighter::detail::duration_ceil_ms(*connect_timeout_value);
    if (timeout_ms > static_cast<u64>(loia::max_value<long>())) {
        return fail(Error::invalid_request("connect timeout exceeds libcurl timeout range"));
    }

    return easy_setopt(*this, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeout_ms));
}

bool InflightRequest::apply_max_response_bytes() noexcept {
    if (!max_response_bytes_value) {
        return true;
    }

    const auto limit = *max_response_bytes_value;
    if (limit > static_cast<usize>(loia::max_value<curl_off_t>())) {
        return fail(Error::invalid_request("max response bytes exceeds libcurl size range"));
    }

    return easy_setopt(*this, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(limit));
}

bool InflightRequest::apply_http_version() noexcept {
    if (!http_version_value) {
        return true;
    }

    long version = curl::k_http_version_none;
    switch (*http_version_value) {
        case http::HttpVersion::DEFAULT: version = curl::k_http_version_none; break;
        case http::HttpVersion::HTTP1_0: version = curl::k_http_version_1_0; break;
        case http::HttpVersion::HTTP1_1: version = curl::k_http_version_1_1; break;
        case http::HttpVersion::HTTP2: version = curl::k_http_version_2_0; break;
        case http::HttpVersion::HTTP2_TLS: version = curl::k_http_version_2tls; break;
        case http::HttpVersion::HTTP3:
            if (curl::k_http_version_3 == 0) {
                return fail(Error::invalid_request("libcurl does not support HTTP/3"));
            }
            version = curl::k_http_version_3;
            break;
    }

    return easy_setopt(*this, CURLOPT_HTTP_VERSION, version);
}

bool InflightRequest::prepare() noexcept {
    if (!easy || !is_curl_ok(result)) {
        return false;
    }

    if (!bind_easy(easy.get(), shared, record_cookie_enabled)) {
        return fail(Error::invalid_request("failed to bind curl easy to shared request resources"));
    }

    return apply_url() && apply_method() && apply_body() && apply_headers() && apply_cookies() && apply_user_agent() && apply_redirect() &&
           apply_tls() && apply_proxy() && apply_timeout() && apply_connect_timeout() && apply_max_response_bytes() && apply_http_version();
}

bool InflightRequest::bind_runtime(void *opaque) noexcept {
    if (!easy || !is_curl_ok(result)) {
        return false;
    }

    return easy_setopt(*this, CURLOPT_PRIVATE, opaque);
}

void InflightRequest::clear_runtime_binding() noexcept {
    if (!easy) {
        return;
    }

    [[maybe_unused]] auto err = curl::setopt(easy.get(), CURLOPT_PRIVATE, nullptr);
}

Outcome<Response, Error, Cancellation> InflightRequest::finish() noexcept {
    if (!is_curl_ok(result)) {
        return Outcome<Response, Error, Cancellation>(outcome_error(loia::move(result)));
    }

    long status = 0;
    if (auto err = curl::getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &status); !curl::ok(err)) {
        return Outcome<Response, Error, Cancellation>(outcome_error(error_from_curl(err)));
    }
    out.status = static_cast<i32>(status);

    char *effective = nullptr;
    if (auto err = curl::getinfo(easy.get(), CURLINFO_EFFECTIVE_URL, &effective); curl::ok(err) && effective != nullptr) {
        out.url = loia::String(effective);
    } else {
        out.url = final_url;
    }

    easy.reset();
    return Outcome<Response, Error, Cancellation>(loia::move(out));
}

} // namespace detail

} // namespace lighter::http
