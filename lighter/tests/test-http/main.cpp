#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include <lighter/async/io/loop.h>
#include <lighter/async/io/stream.h>
#include <lighter/async/runtime/task.h>
#include <lighter/http/http.h>
#include <lighter/utils/panic.h>

namespace {

lighter::Task<> serve_once(lighter::Tcp::Acceptor listener) {
    auto accepted = co_await listener.accept();
    lighter::check(static_cast<bool>(accepted), "failed to accept the HTTP test connection");
    listener = {};

    auto connection = std::move(*accepted);
    std::string request;
    while (!request.contains("\r\n\r\n")) {
        auto chunk = co_await connection.read();
        lighter::check(chunk && !chunk->empty(), "failed to read the HTTP test request");
        request.append(*chunk);
    }
    lighter::check(request.contains("authorization: Basic YWJjOmRl\r\n"), "HTTP Basic authentication header");
    lighter::check(request.contains("User-Agent: lighter-test\r\n"), "copied native curl option");
    lighter::check(request.starts_with("GET /resource?name=lighter HTTP/1.1\r\n"), "HTTP client sent an unexpected request target");

    constexpr std::string_view response = "HTTP/1.1 200 OK\r\n"
                                          "Content-Type: text/plain\r\n"
                                          "X-Test-Server: lighter\r\n"
                                          "Content-Length: 12\r\n"
                                          "Connection: close\r\n"
                                          "\r\n"
                                          "hello, http!";
    auto written = co_await connection.write(std::span(response.data(), response.size()));
    lighter::check(static_cast<bool>(written), "failed to write the HTTP test response");
    connection = {};
}

lighter::Task<> make_request(lighter::i32 port) {
    lighter::http::Client original;
    std::string agent = "lighter-test";
    original.curl_option(CURLOPT_USERAGENT, std::string_view(agent));
    auto client = original;
    agent.clear();
    original = {};
    auto request = client.on().get("http://127.0.0.1:" + std::to_string(port) + "/resource");
    request.query("name", "lighter");
    request.basic_auth("abc", "de");

    auto result = co_await std::move(request).send();
    lighter::check(static_cast<bool>(result), result ? std::string() : result.error().message());

    const auto &response = *result;
    lighter::check(response.status == 200, "HTTP client returned an unexpected status");
    lighter::check(response.text() == "hello, http!", "HTTP client returned an unexpected body");
    lighter::check(response.header_value("x-test-server") == std::string_view("lighter"),
                   "HTTP client did not parse response headers case-insensitively");
}

} // namespace

int main() {
    using lighter::http::detail::base64_encode;
    lighter::check(base64_encode("").empty() && base64_encode("a") == "YQ==" && base64_encode("ab") == "YWI=" &&
                       base64_encode("abc") == "YWJj" && base64_encode(std::string_view("\0\xff", 2)) == "AP8=",
                   "base64 padding and binary bytes");
    lighter::EventLoop loop;
    auto listener = lighter::Tcp::listen("127.0.0.1", 0, {}, loop);
    lighter::check(static_cast<bool>(listener), "failed to create the HTTP test listener");

    auto port = lighter::Tcp::local_port(*listener);
    lighter::check(static_cast<bool>(port), "failed to query the HTTP test listener port");

    auto server = serve_once(std::move(*listener));
    auto client = make_request(*port);
    loop.schedule(server);
    loop.schedule(client);
    loop.run();

    std::ignore = server.value();
    std::ignore = client.value();
    return 0;
}
