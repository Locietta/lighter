module lighter.http;

import :detail;
import lighter.internal.curl;
import loia.core;
import loia.text;

namespace lighter::http {

loia::String Error::message() const { return http::message(*this); }

loia::String message(const Error &err) {
    switch (err.kind) {
        case ErrorKind::CURL:
            if (!err.detail.empty()) {
                return err.detail;
            }
            return loia::String(curl::message(static_cast<CURLcode>(err.native_code)));
        case ErrorKind::INVALID_REQUEST: return err.detail.empty() ? loia::String("invalid http request") : err.detail;
        case ErrorKind::TIMEOUT:
            if (!err.detail.empty()) {
                return err.detail;
            }
            if (err.native_code != 0) {
                return loia::String(curl::message(static_cast<CURLcode>(err.native_code)));
            }
            return loia::String("http request timed out");
        case ErrorKind::CANCELLED: return err.detail.empty() ? loia::String("http request cancelled") : err.detail;
        case ErrorKind::RESPONSE_TOO_LARGE:
            if (!err.detail.empty()) {
                return err.detail;
            }
            if (err.native_code != 0) {
                return loia::String(curl::message(static_cast<CURLcode>(err.native_code)));
            }
            return loia::String("http response too large");
        case ErrorKind::JSON_ENCODE: return err.detail.empty() ? loia::String("json encode failed") : err.detail;
        case ErrorKind::JSON_DECODE: return err.detail.empty() ? loia::String("json decode failed") : err.detail;
    }
    return loia::String("unknown http error");
}

loia::Span<const u8> Response::bytes() const noexcept { return body.as_span(); }

loia::StrView Response::text() const noexcept {
    if (body.empty()) {
        return {};
    }
    auto *ptr = reinterpret_cast<const char *>(body.data());
    return loia::StrView(ptr, body.size());
}

loia::String Response::text_copy() const {
    auto view = text();
    return loia::String(view.data(), view.size());
}

loia::Optional<loia::StrView> Response::header_value(loia::StrView name) const noexcept {
    for (const auto &item : headers) {
        if (detail::iequals(item.name, name)) {
            return item.value.view();
        }
    }
    return loia::nullopt;
}

} // namespace lighter::http
