module lighter.http;

import loia.core;
import loia.text;
import loia.containers.seq;

namespace lighter::http::detail {

namespace {

constexpr char to_lower_ascii(char ch) noexcept { return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch; }

constexpr bool is_space_ascii(char ch) noexcept { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f'; }

} // namespace

bool iequals(loia::StrView lhs, loia::StrView rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }

    for (usize i = 0; i < lhs.size(); ++i) {
        if (to_lower_ascii(lhs[i]) != to_lower_ascii(rhs[i])) {
            return false;
        }
    }

    return true;
}

void upsert_header(loia::Vec<Header> &headers, loia::String name, loia::String value) {
    for (auto &item : headers) {
        if (iequals(item.name, name)) {
            item.name = loia::move(name);
            item.value = loia::move(value);
            return;
        }
    }

    headers.push_back({loia::move(name), loia::move(value)});
}

void insert_header(loia::Vec<Header> &headers, loia::String name, loia::String value) {
    for (const auto &item : headers) {
        if (iequals(item.name, name)) {
            return;
        }
    }

    headers.push_back({loia::move(name), loia::move(value)});
}

loia::String trim_ascii(loia::StrView text) {
    usize begin = 0;
    usize end = text.size();
    while (begin < end && is_space_ascii(text[begin])) {
        ++begin;
    }
    while (end > begin && is_space_ascii(text[end - 1])) {
        --end;
    }
    return loia::String(text.substr(begin, end - begin));
}

loia::String lower_ascii(loia::StrView text) {
    loia::String out(text);
    for (auto &ch : out) {
        ch = to_lower_ascii(ch);
    }
    return out;
}

loia::String percent_encode(loia::StrView text) {
    constexpr char hex[] = "0123456789ABCDEF";

    loia::String out;
    out.reserve(text.size() * 3);
    for (char raw : text) {
        const auto ch = static_cast<u8>(raw);
        const bool unreserved = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' ||
                                ch == '_' || ch == '.' || ch == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(ch));
            continue;
        }

        out.push_back('%');
        out.push_back(hex[(ch >> 4) & 0x0F]);
        out.push_back(hex[ch & 0x0F]);
    }

    return out;
}

loia::String encode_pairs(loia::Span<const QueryParam> pairs) {
    loia::String out;
    bool first = true;
    for (const auto &pair : pairs) {
        if (!first) {
            out.push_back('&');
        }
        first = false;
        out += percent_encode(pair.name);
        out.push_back('=');
        out += percent_encode(pair.value);
    }
    return out;
}

loia::String base64_encode(loia::StrView text) {
    constexpr loia::StrView alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    loia::String out;
    out.reserve((text.size() + 2) / 3 * 4);
    u32 pending = 0;
    u32 bits = 0;
    for (char raw : text) {
        const auto byte_val = static_cast<u8>(raw);
        pending = (pending << 8) | byte_val;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out.push_back(alphabet[(pending >> bits) & 63]);
        }
    }
    if (bits != 0) {
        out.push_back(alphabet[(pending << (6 - bits)) & 63]);
        out.append_repeated('=', 4 - out.size() % 4);
    }
    return out;
}

} // namespace lighter::http::detail
