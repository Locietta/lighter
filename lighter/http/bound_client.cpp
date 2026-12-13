module lighter.http;

import :detail;
import loia.core;
import loia.text;

namespace lighter::http {

BoundClient::BoundClient(Client owner, EventLoop &loop) noexcept : owner(loia::move(owner)), dispatch_loop(&loop) {}

http::Request BoundClient::request(loia::StrView method, loia::StrView url) const {
    auto req = http::Request(owner, owner.shared, dispatch_loop);
    req.method(method);
    req.url_string = loia::String(url);
    return req;
}

http::Request BoundClient::get(loia::StrView url) const { return request(http::method::get, url); }

http::Request BoundClient::post(loia::StrView url) const { return request(http::method::post, url); }

http::Request BoundClient::put(loia::StrView url) const { return request(http::method::put, url); }

http::Request BoundClient::patch(loia::StrView url) const { return request(http::method::patch, url); }

http::Request BoundClient::del(loia::StrView url) const { return request(http::method::del, url); }

http::Request BoundClient::head(loia::StrView url) const { return request(http::method::head, url); }

} // namespace lighter::http
