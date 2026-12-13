import lighter.http;
import loia.core;
import loia.text;
import loia.containers.seq;

namespace {

lighter::Task<> serve_once(lighter::Tcp::Acceptor listener) {
    auto accepted = co_await listener.accept();
    lighter::check(static_cast<bool>(accepted), "failed to accept the HTTP test connection");
    listener = {};

    auto connection = loia::move(*accepted);
    loia::String request;
    while (!request.contains("\r\n\r\n")) {
        auto chunk = co_await connection.read();
        lighter::check(chunk && !chunk->empty(), "failed to read the HTTP test request");
        request.append(*chunk);
    }
    lighter::check(request.contains("authorization: Basic YWJjOmRl\r\n"), "HTTP Basic authentication header");
    lighter::check(request.contains("User-Agent: lighter-test\r\n"), "copied user_agent client option");
    lighter::check(request.starts_with("GET /resource?name=lighter HTTP/1.1\r\n"), "HTTP client sent an unexpected request target");

    constexpr loia::StrView response = "HTTP/1.1 200 OK\r\n"
                                       "Content-Type: text/plain\r\n"
                                       "X-Test-Server: lighter\r\n"
                                       "Content-Length: 12\r\n"
                                       "Connection: close\r\n"
                                       "\r\n"
                                       "hello, http!";
    auto written = co_await connection.write(loia::Span<const char>(response.data(), response.size()));
    lighter::check(static_cast<bool>(written), "failed to write the HTTP test response");
    connection = {};
}

lighter::Task<> make_request(lighter::i32 port) {
    lighter::http::Client original;
    loia::String agent("lighter-test");
    original.user_agent(agent);
    auto client = original;
    agent.clear();
    original = {};
    auto request = client.on().get(loia::format("http://127.0.0.1:{}/resource", port));
    request.query("name", "lighter");
    request.basic_auth("abc", "de");

    auto result = co_await loia::move(request).send();
    lighter::check(static_cast<bool>(result), result ? loia::String{} : result.error().message());

    const auto &response = *result;
    lighter::check(response.status == 200, "HTTP client returned an unexpected status");
    lighter::check(response.text() == "hello, http!", "HTTP client returned an unexpected body");
    lighter::check(response.header_value("x-test-server") == loia::StrView("lighter"),
                   "HTTP client did not parse response headers case-insensitively");
}

void check_loia_string_body_semantics(lighter::EventLoop &loop) {
    lighter::http::Client client;

    // Rvalue loia::String moves zero-copy into and across Request moves.
    {
        loia::StrBuf buf;
        buf.append(R"({"payload":")");
        buf.append_repeated('a', 1024);
        buf.append(R"("})");
        auto payload = buf.take();
        const char *original_ptr = payload.data();
        const auto original_size = payload.size();

        auto request = client.on(loop).post("http://127.0.0.1/json");
        request.json_text(loia::move(payload));
        lighter::check(request.body_view().data() == original_ptr && request.body_view().size() == original_size,
                       "json_text(loia::String &&) must move body storage without copying");
        auto moved = loia::move(request);
        lighter::check(moved.body_view().data() == original_ptr && moved.body_view().size() == original_size,
                       "moving Request must preserve body storage without copying");
    }

    {
        loia::String raw;
        raw.append_repeated('b', 1024);
        const char *original_ptr = raw.data();
        const auto original_size = raw.size();

        auto request = client.on(loop).post("http://127.0.0.1/raw");
        request.body(loia::move(raw));
        lighter::check(request.body_view().data() == original_ptr && request.body_view().size() == original_size,
                       "body(loia::String &&) must move body storage without copying");
        auto moved = loia::move(request);
        lighter::check(moved.body_view().data() == original_ptr && moved.body_view().size() == original_size,
                       "moving Request must preserve raw body storage without copying");
    }

    // Lvalue loia::String copies without mutating the caller's string.
    {
        loia::String kept("{\"keep\":\"0123456789abcdefghijklmnopqrstuvwxyz\"}");
        const char *kept_ptr = kept.data();
        auto request = client.on(loop).post("http://127.0.0.1/copy");
        request.json_text(kept);
        auto copied = request;
        lighter::check(kept.data() == kept_ptr && kept.size() == request.body_view().size(),
                       "json_text(const loia::String &) must not steal the caller's string");
        lighter::check(request.body_view().data() != kept_ptr && copied.body_view().data() != request.body_view().data(),
                       "copied Requests must own independent loia::String body buffers");
        lighter::check(request.body_view() == kept.view() && copied.body_view() == kept.view(), "copied Request body contents must match");
    }

    // Overloads: literal, loia::String lvalue/rvalue, loia::StrView, embedded NUL, empty init.
    {
        auto request = client.on(loop).post("http://127.0.0.1/compat");
        request.json_text(R"({"literal":1})");
        loia::String lvalue_str(R"({"lvalue":2})");
        request.json_text(lvalue_str);
        request.json_text(loia::String(R"({"rvalue":3})"));
        request.json_text(loia::StrView(R"({"lsv":4})"));
        request.body(loia::String("raw"));
        request.body(loia::StrView("a\0b", 3));
        request.body(loia::StrView("c\0d", 3));
        auto binary = request;
        lighter::check(binary.body_view().size() == 3 && binary.body_view()[0] == 'c' && binary.body_view()[1] == '\0' &&
                           binary.body_view()[2] == 'd',
                       "body(loia::StrView) must preserve embedded NUL bytes");
        request.body({});
        lighter::check(request.body_view().empty(), "body({}) must clear body storage");
    }
}

lighter::Task<> serve_post_once(lighter::Tcp::Acceptor listener, loia::String expected_target, loia::String expected_content_type,
                                loia::String expected_body) {
    auto accepted = co_await listener.accept();
    lighter::check(static_cast<bool>(accepted), "failed to accept the HTTP POST test connection");
    listener = {};

    auto connection = loia::move(*accepted);
    loia::String request;
    while (!request.contains("\r\n\r\n")) {
        auto chunk = co_await connection.read();
        lighter::check(chunk && !chunk->empty(), "failed to read the HTTP POST test headers");
        request.append(*chunk);
    }

    const auto header_end = request.find("\r\n\r\n");
    lighter::check(header_end.has_value(), "HTTP POST missing header terminator");
    const auto head_view = request.view().substr(0, *header_end + 2);
    if (head_view.contains("Expect: 100-continue\r\n") || head_view.contains("expect: 100-continue\r\n")) {
        constexpr loia::StrView cont = "HTTP/1.1 100 Continue\r\n\r\n";
        auto cont_written = co_await connection.write(loia::Span<const char>(cont.data(), cont.size()));
        lighter::check(static_cast<bool>(cont_written), "failed to write 100 Continue");
    }

    const auto total_needed = *header_end + 4 + expected_body.size();
    while (request.size() < total_needed) {
        auto chunk = co_await connection.read();
        lighter::check(chunk && !chunk->empty(), "failed to read the HTTP POST test body");
        request.append(*chunk);
    }

    const auto head = request.view().substr(0, *header_end + 2);
    const auto body = request.view().substr(*header_end + 4);
    lighter::check(head.starts_with(loia::format("POST {} HTTP/1.1\r\n", expected_target)), "HTTP POST sent an unexpected request target");
    if (!expected_content_type.empty()) {
        lighter::check(head.contains(loia::format("content-type: {}\r\n", expected_content_type)) ||
                           head.contains(loia::format("Content-Type: {}\r\n", expected_content_type)),
                       "HTTP POST missing expected Content-Type header");
    }
    lighter::check(body == expected_body.view(), "HTTP POST body did not match expected payload");

    constexpr loia::StrView response = "HTTP/1.1 200 OK\r\n"
                                       "Content-Length: 2\r\n"
                                       "Connection: close\r\n"
                                       "\r\n"
                                       "ok";
    auto written = co_await connection.write(loia::Span<const char>(response.data(), response.size()));
    lighter::check(static_cast<bool>(written), "failed to write the HTTP POST test response");
    connection = {};
}

lighter::Task<> send_loia_json_post(lighter::i32 port, loia::String payload) {
    lighter::http::Client client;
    auto request = client.on().post(loia::format("http://127.0.0.1:{}/submit", port));
    request.json_text(loia::move(payload));
    auto result = co_await loia::move(request).send();
    lighter::check(static_cast<bool>(result), result ? loia::String{} : result.error().message());
    lighter::check(result->status == 200 && result->text() == "ok", "HTTP JSON POST returned an unexpected response");
}

lighter::Task<> send_loia_binary_post(lighter::i32 port, loia::String payload) {
    lighter::http::Client client;
    auto request = client.on().post(loia::format("http://127.0.0.1:{}/binary", port));
    request.body(loia::move(payload));
    auto result = co_await loia::move(request).send();
    lighter::check(static_cast<bool>(result), result ? loia::String{} : result.error().message());
    lighter::check(result->status == 200 && result->text() == "ok", "HTTP binary POST returned an unexpected response");
}

lighter::Task<> serve_fixed_body(lighter::Tcp::Acceptor listener, loia::String body) {
    auto accepted = co_await listener.accept();
    lighter::check(static_cast<bool>(accepted), "failed to accept the max_response_bytes test connection");
    listener = {};

    auto connection = loia::move(*accepted);
    loia::String request;
    while (!request.contains("\r\n\r\n")) {
        auto chunk = co_await connection.read();
        lighter::check(chunk && !chunk->empty(), "failed to read the max_response_bytes test request");
        request.append(*chunk);
    }

    const loia::String response = loia::format("HTTP/1.1 200 OK\r\n"
                                               "Content-Type: text/plain\r\n"
                                               "Content-Length: {}\r\n"
                                               "Connection: close\r\n"
                                               "\r\n"
                                               "{}",
                                               body.size(), body);
    // The client may close early once Content-Length exceeds max_response_bytes.
    loia::ignore = co_await connection.write(loia::Span<const char>(response.data(), response.size()));
    connection = {};
}

lighter::Task<> check_max_response_bytes_request(lighter::i32 port, lighter::usize limit, bool expect_ok, loia::String expected_body) {
    lighter::http::Client client;
    auto request = client.on().get(loia::format("http://127.0.0.1:{}/sized", port));
    request.max_response_bytes(limit);
    auto result = co_await loia::move(request).send();
    if (expect_ok) {
        lighter::check(static_cast<bool>(result), result ? loia::String{} : result.error().message());
        lighter::check(result->status == 200 && result->text() == expected_body.view(),
                       "response within max_response_bytes must succeed with full body");
    } else {
        lighter::check(result.has_error(), "response exceeding max_response_bytes must fail");
        lighter::check(result.error().kind == lighter::http::ErrorKind::RESPONSE_TOO_LARGE && result.error().native_code != 0,
                       "max_response_bytes overflow must report RESPONSE_TOO_LARGE");
        lighter::check(!result.error().message().empty(), "max_response_bytes error message must not be empty");
    }
}

} // namespace

int main() {
    using lighter::http::detail::base64_encode;
    lighter::check(base64_encode("").empty() && base64_encode("a") == "YQ==" && base64_encode("ab") == "YWI=" &&
                       base64_encode("abc") == "YWJj" && base64_encode(loia::StrView("\0\xff", 2)) == "AP8=",
                   "base64 padding and binary bytes");
    lighter::EventLoop loop;
    auto listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
    lighter::check(static_cast<bool>(listener), "failed to create the HTTP test listener");

    auto port = lighter::Tcp::local_port(*listener);
    lighter::check(static_cast<bool>(port), "failed to query the HTTP test listener port");

    auto server = serve_once(loia::move(*listener));
    auto client = make_request(*port);
    loop.schedule(server);
    loop.schedule(client);
    loop.run();

    loia::ignore = server.value();
    loia::ignore = client.value();

    check_loia_string_body_semantics(loop);

    {
        loia::StrBuf buf;
        buf.append(R"({"data":")");
        buf.append_repeated('z', 64 * 1024);
        buf.append(R"("})");
        auto payload = buf.take();
        loia::String expected(payload);

        auto post_listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
        lighter::check(static_cast<bool>(post_listener), "failed to create the HTTP JSON POST listener");
        auto post_port = lighter::Tcp::local_port(*post_listener);
        lighter::check(static_cast<bool>(post_port), "failed to query the HTTP JSON POST listener port");

        auto post_server = serve_post_once(loia::move(*post_listener), "/submit", "application/json", loia::move(expected));
        auto post_client = send_loia_json_post(*post_port, loia::move(payload));
        loop.schedule(post_server);
        loop.schedule(post_client);
        loop.run();

        loia::ignore = post_server.value();
        loia::ignore = post_client.value();
    }

    {
        const char bytes[] = {'\x01', '\x00', 'b', 'i', 'n', '\x00', '\x7f', '\xff'};
        loia::String payload(bytes, sizeof(bytes));
        loia::String expected(bytes, sizeof(bytes));

        auto bin_listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
        lighter::check(static_cast<bool>(bin_listener), "failed to create the HTTP binary POST listener");
        auto bin_port = lighter::Tcp::local_port(*bin_listener);
        lighter::check(static_cast<bool>(bin_port), "failed to query the HTTP binary POST listener port");

        auto bin_server = serve_post_once(loia::move(*bin_listener), "/binary", "", loia::move(expected));
        auto bin_client = send_loia_binary_post(*bin_port, loia::move(payload));
        loop.schedule(bin_server);
        loop.schedule(bin_client);
        loop.run();

        loia::ignore = bin_server.value();
        loia::ignore = bin_client.value();
    }

    {
        auto ok_listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
        lighter::check(static_cast<bool>(ok_listener), "failed to create the max_response_bytes ok listener");
        auto ok_port = lighter::Tcp::local_port(*ok_listener);
        lighter::check(static_cast<bool>(ok_port), "failed to query the max_response_bytes ok listener port");

        auto ok_server = serve_fixed_body(loia::move(*ok_listener), "1234567890");
        auto ok_client = check_max_response_bytes_request(*ok_port, 10, true, "1234567890");
        loop.schedule(ok_server);
        loop.schedule(ok_client);
        loop.run();

        loia::ignore = ok_server.value();
        loia::ignore = ok_client.value();
    }

    {
        auto over_listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
        lighter::check(static_cast<bool>(over_listener), "failed to create the max_response_bytes overflow listener");
        auto over_port = lighter::Tcp::local_port(*over_listener);
        lighter::check(static_cast<bool>(over_port), "failed to query the max_response_bytes overflow listener port");

        auto over_server = serve_fixed_body(loia::move(*over_listener), "12345678901");
        auto over_client = check_max_response_bytes_request(*over_port, 10, false, {});
        loop.schedule(over_server);
        loop.schedule(over_client);
        loop.run();

        loia::ignore = over_server.value();
        loia::ignore = over_client.value();
    }

    return 0;
}
