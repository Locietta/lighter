#pragma once

#include <concepts>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <lighter/http/request_settings.h>
#include <lighter/http/response.h>
#include <lighter/async/io/loop.h>
#include <lighter/async/runtime/task.h>
#include <lighter/async/vocab/error.h>

#if defined(LIGHTER_USE_LOIA)
import loia.core;
import loia.text;
#endif

namespace lighter::http::detail {

struct SharedResources;

std::shared_ptr<SharedResources> make_shared_resources();
CURLSH *shared_resources_handle(const SharedResources &shared) noexcept;

#if defined(LIGHTER_USE_LOIA)
using body_storage_t = loia::String;
#else
using body_storage_t = std::string;
#endif

} // namespace lighter::http::detail

namespace lighter::http {

struct Request;
struct BoundClient;
struct StreamingResponse;

} // namespace lighter::http

namespace lighter::http::detail {

struct InflightRequest;
struct InflightRequestState;
Task<Response, Error> execute_request(Request request, EventLoop &loop);
Task<StreamingResponse, Error> execute_stream_request(Request request, EventLoop &loop);

} // namespace lighter::http::detail

namespace lighter::http {

struct Request : detail::RequestSettings {

    Request() = delete;

    Request(std::shared_ptr<detail::SharedResources> shared, EventLoop *dispatch_loop) noexcept;
    Request(const detail::RequestSettings &settings, std::shared_ptr<detail::SharedResources> shared, EventLoop *dispatch_loop) noexcept;

    Request(const Request &) noexcept = default;
    Request &operator=(const Request &) noexcept = default;
    Request(Request &&) noexcept = default;
    Request &operator=(Request &&) noexcept = default;
    ~Request() = default;

    Request &query(std::string name, std::string value);
    Request &method(std::string value);
    Request &bearer_auth(std::string token);
    Request &basic_auth(std::string username, std::string password);
#if defined(LIGHTER_USE_LOIA)
    Request &json_text(loia::StrView body);

    template <std::same_as<loia::String> S>
    Request &json_text(S &&body) {
        return set_json_text(std::move(body));
    }

    Request &form(std::vector<QueryParam> fields);

    Request &body(loia::StrView body);

    template <std::same_as<loia::String> S>
    Request &body(S &&body) {
        return set_body(std::move(body));
    }
#else
    Request &json_text(std::string body);
    Request &form(std::vector<QueryParam> fields);
    Request &body(std::string body);
#endif

    /// Encode `value` as the JSON request body. Defined in <lighter/http/json.h>.
    template <typename T>
    Request &json(const T &value);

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
#if defined(LIGHTER_USE_LOIA)
    Request &set_json_text(loia::String body);
    Request &set_body(loia::String body);
#endif

    std::shared_ptr<detail::SharedResources> shared;
    EventLoop *dispatch_loop = nullptr;
    std::string method_name = std::string(http::method::get);
    std::string url_string;
    std::vector<QueryParam> query_params;
    detail::body_storage_t body_text;
    std::optional<Error> staged_error;
};

} // namespace lighter::http
