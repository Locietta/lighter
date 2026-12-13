module lighter.http;

import :detail;
import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

namespace lighter::http {

namespace {

Task<Response, Error> make_failed_response(Error err) { co_await fail(loia::move(err)); }

Task<StreamingResponse, Error> make_failed_stream(Error err) { co_await fail(loia::move(err)); }

} // namespace

Request::Request(loia::Optional<loia::Arc<detail::SharedResources>> shared, EventLoop *dispatch_loop) noexcept
    : shared(loia::move(shared)), dispatch_loop(dispatch_loop) {}

Request::Request(const detail::RequestSettings &settings, loia::Optional<loia::Arc<detail::SharedResources>> shared,
                 EventLoop *dispatch_loop)
    : detail::RequestSettings(settings), shared(loia::move(shared)), dispatch_loop(dispatch_loop) {}

Request::Request(const Request &) = default;

Request &Request::operator=(const Request &) = default;

Request::Request(Request &&) noexcept = default;

Request &Request::operator=(Request &&) noexcept = default;

Request::~Request() noexcept = default;

Request &Request::query(loia::StrView name, loia::StrView value) {
    query_params.push_back({loia::String(name), loia::String(value)});
    return *this;
}

Request &Request::method(loia::StrView value) {
    method_name = loia::String(value);
    return *this;
}

Request &Request::bearer_auth(loia::StrView token) { return header("authorization", loia::format("Bearer {}", token)); }

Request &Request::basic_auth(loia::StrView username, loia::StrView password) {
    return header("authorization", loia::format("Basic {}", detail::base64_encode(loia::format("{}:{}", username, password))));
}

Request &Request::json_text(loia::StrView body) { return set_json_text(loia::String(body)); }

Request &Request::set_json_text(loia::String body) {
    body_text = loia::move(body);
    header("content-type", "application/json");
    return *this;
}

Request &Request::form(loia::Span<const QueryParam> fields) {
    body_text = detail::encode_pairs(fields);
    header("content-type", "application/x-www-form-urlencoded");
    return *this;
}

Request &Request::body(loia::StrView body) { return set_body(loia::String(body)); }

Request &Request::set_body(loia::String body) {
    body_text = loia::move(body);
    return *this;
}

Task<Response, Error> Request::send() & {
    if (staged_error) {
        return failed(*staged_error);
    }

    if (!dispatch_loop) {
        return failed(Error::invalid_request("request::send requires a bound_client"));
    }

    return detail::execute_request(*this, *dispatch_loop);
}

Task<Response, Error> Request::send() && {
    if (staged_error) {
        return failed(loia::move(*staged_error));
    }

    if (!dispatch_loop) {
        return failed(Error::invalid_request("request::send requires a bound_client"));
    }

    return detail::execute_request(loia::move(*this), *dispatch_loop);
}

Task<StreamingResponse, Error> Request::stream() && {
    if (staged_error) {
        return make_failed_stream(loia::move(*staged_error));
    }

    if (!dispatch_loop) {
        return make_failed_stream(Error::invalid_request("request::stream requires a bound_client"));
    }

    return detail::execute_stream_request(loia::move(*this), *dispatch_loop);
}

Task<Response, Error> Request::failed(Error err) { return make_failed_response(loia::move(err)); }

void Request::remember_error(Error err) noexcept {
    if (!staged_error) {
        staged_error = loia::move(err);
    }
}

} // namespace lighter::http
