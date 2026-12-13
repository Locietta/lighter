import lighter.http;
import loia.core;
import loia.text;
import loia.containers.seq;
import loia.sys;

namespace {

using namespace lighter;

Task<> write_all(Tcp &connection, loia::StrView text) {
    auto written = co_await connection.write(loia::Span<const char>(text.data(), text.size()));
    lighter::check(static_cast<bool>(written), "test server failed to write");
}

/// Accept a connection into `out` and swallow the client's request bytes.
/// Closes the listener: the coroutine frame outlives loop.run(), so a live
/// acceptor would keep the loop from ever returning.
Task<> accept_one(Tcp::Acceptor &listener, Tcp &out) {
    auto accepted = co_await listener.accept();
    lighter::check(static_cast<bool>(accepted), "test server failed to accept");
    listener = {};
    out = loia::move(*accepted);
    auto request = co_await out.read();
    lighter::check(static_cast<bool>(request), "test server failed to read the request");
}

/// EOF or a read error after the peer vanished both count as "disconnected".
Task<bool> peer_disconnected(Tcp &connection) {
    auto data = co_await connection.read();
    co_return !data || data->empty();
}

// --- scenario 1: end-to-end SSE stream, headers early, clean close ----------

Task<> serve_sse_stream(Tcp::Acceptor listener) {
    Tcp connection;
    co_await accept_one(listener, connection);

    co_await write_all(connection, "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: text/event-stream\r\n"
                                   "Cache-Control: no-cache\r\n"
                                   "Connection: close\r\n"
                                   "\r\n");

    // deliberately awkward chunk boundaries: mid-line, mid-event
    co_await write_all(connection, ": warm-up\n\nevent: delta\ndata: {\"tex");
    co_await yield();
    co_await write_all(connection, "t\":\"Hel\"}\n\nevent: delta\ndata");
    co_await yield();
    co_await write_all(connection, ": {\"text\":\"lo\"}\n\nevent: done\ndata: {}\n\n");
    connection = {};
}

Task<> consume_sse_stream(i32 port) {
    http::Client client;
    auto stream_result = co_await client.on().get(loia::format("http://127.0.0.1:{}/v1/stream", port)).stream();
    lighter::check(static_cast<bool>(stream_result), stream_result ? loia::String{} : stream_result.error().message());
    auto streamed = loia::move(*stream_result);

    // headers resolved before any body was consumed
    lighter::check(streamed.ok() && streamed.status == 200, "stream() must resolve with the status");
    lighter::check(streamed.header_value("content-type") == loia::StrView("text/event-stream"), "stream() must expose response headers");

    http::sse::EventStream events(loia::move(streamed));
    loia::Vec<loia::String> kinds;
    loia::Vec<loia::String> payloads;
    while (true) {
        auto next_result = co_await events.next();
        lighter::check(static_cast<bool>(next_result), next_result ? loia::String{} : next_result.error().message());
        auto event = loia::move(*next_result);
        if (!event) {
            break;
        }
        kinds.push_back(loia::move(event->event));
        payloads.push_back(loia::move(event->data));
    }

    lighter::check(kinds == loia::Vec<loia::String>::of("delta", "delta", "done"), "unexpected event sequence");
    lighter::check(payloads == loia::Vec<loia::String>::of(R"({"text":"Hel"})", R"({"text":"lo"})", "{}"),
                   "event payloads split across chunks did not reassemble");
}

// --- scenario 2: non-2xx branch - check status, drop, transfer aborts -------

Task<> serve_rate_limited(Tcp::Acceptor listener, bool *observed_disconnect) {
    Tcp connection;
    co_await accept_one(listener, connection);

    // Content-Length promises more than is sent, so the transfer is
    // mid-flight when the client drops it.
    co_await write_all(connection, "HTTP/1.1 429 Too Many Requests\r\n"
                                   "Content-Type: application/json\r\n"
                                   "Retry-After: 7\r\n"
                                   "Content-Length: 4096\r\n"
                                   "\r\n"
                                   "{\"error\":");

    *observed_disconnect = co_await peer_disconnected(connection);
    connection = {};
}

Task<> consume_rate_limited(i32 port) {
    http::Client client;
    auto stream_result = co_await client.on().get(loia::format("http://127.0.0.1:{}/v1/stream", port)).stream();
    lighter::check(static_cast<bool>(stream_result), stream_result ? loia::String{} : stream_result.error().message());
    auto streamed = loia::move(*stream_result);

    lighter::check(streamed.status == 429, "expected the 429 status at header time");
    lighter::check(streamed.header_value("retry-after") == loia::StrView("7"), "retry-after header missing");
    // just drop it - no drain, no close(); destruction aborts the transfer
}

// --- scenario 3: user interrupt - cancellation token mid-stream -------------

Task<> serve_stalling_stream(Tcp::Acceptor listener, bool *observed_disconnect) {
    Tcp connection;
    co_await accept_one(listener, connection);

    co_await write_all(connection, "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: text/event-stream\r\n"
                                   "\r\n"
                                   "event: delta\ndata: {\"text\":\"thinking...\"}\n\n");

    // then stall, as if generation hung; the client interrupt must not wait us out
    *observed_disconnect = co_await peer_disconnected(connection);
    connection = {};
}

Task<usize, http::Error> consume_until_cancelled(http::sse::EventStream events, usize *events_seen, Event &first_event) {
    while (true) {
        auto next_result = co_await events.next();
        lighter::check(static_cast<bool>(next_result), next_result ? loia::String{} : next_result.error().message());
        auto event = loia::move(*next_result);
        if (!event) {
            break;
        }
        *events_seen += 1;
        if (*events_seen == 1) first_event.set();
    }
    co_return *events_seen;
}

Task<> consume_with_interrupt(i32 port, CancellationToken token, usize *events_seen, Event &first_event) {
    http::Client client;
    auto stream_result = co_await client.on().get(loia::format("http://127.0.0.1:{}/v1/stream", port)).stream();
    lighter::check(static_cast<bool>(stream_result), stream_result ? loia::String{} : stream_result.error().message());
    auto streamed = loia::move(*stream_result);
    lighter::check(streamed.status == 200, "stalling stream must resolve headers");

    http::sse::EventStream events(loia::move(streamed));
    auto outcome = co_await with_token(consume_until_cancelled(loia::move(events), events_seen, first_event), token);

    lighter::check(outcome.is_cancelled(), "interrupt must surface as cancellation, not error/value");
    // unwinding consume_until_cancelled destroyed the EventStream -> transfer aborted
}

Task<> fire_interrupt(CancellationSource &source, Event &first_event) {
    co_await first_event.wait();
    source.cancel();
}

// --- scenario 4: per-event idle timeout via WhenAny race --------------------

Task<> serve_one_then_stall(Tcp::Acceptor listener, bool *observed_disconnect) {
    Tcp connection;
    co_await accept_one(listener, connection);
    co_await write_all(connection, "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: text/event-stream\r\n"
                                   "\r\n"
                                   "data: {\"n\":1}\n\n");
    *observed_disconnect = co_await peer_disconnected(connection);
    connection = {};
}

Task<> consume_with_idle_timeout(i32 port) {
    http::Client client;
    auto stream_result = co_await client.on().get(loia::format("http://127.0.0.1:{}/v1/stream", port)).stream();
    lighter::check(static_cast<bool>(stream_result), stream_result ? loia::String{} : stream_result.error().message());
    auto streamed = loia::move(*stream_result);
    http::sse::EventStream events(loia::move(streamed));

    auto first = co_await events.next();
    lighter::check(first.has_value() && *first, "first event missing before the stream stalled");

    // then the stream stalls; the timeout must win the race
    {
        auto raced = co_await WhenAny(events.next(), sleep(loia::Duration::ms(50)));
        lighter::check(raced.has_value() && raced->index() == 1, "idle timeout must win against a stalled stream");
    }
    // dropping `events` aborts the stalled transfer
}

// --- scenario 5: backpressure on a large non-SSE body -----------------------

Task<> serve_large_body(Tcp::Acceptor listener, loia::StrView payload) {
    Tcp connection;
    co_await accept_one(listener, connection);
    co_await write_all(connection, loia::format("HTTP/1.1 200 OK\r\n"
                                                "Content-Type: application/octet-stream\r\n"
                                                "Content-Length: {}\r\n"
                                                "\r\n",
                                                payload.size()));
    // burst everything; the consumer stalls below, forcing the pause path
    for (usize off = 0; off < payload.size(); off += 64 * 1024) {
        const usize remaining = payload.size() - off;
        const usize len = remaining < 64 * 1024 ? remaining : 64 * 1024;
        co_await write_all(connection, payload.substr(off, len));
    }
    connection = {};
}

Task<> consume_large_body(i32 port, loia::StrView payload) {
    http::Client client;
    auto stream_result = co_await client.on().get(loia::format("http://127.0.0.1:{}/big", port)).stream();
    lighter::check(static_cast<bool>(stream_result), stream_result ? loia::String{} : stream_result.error().message());
    auto streamed = loia::move(*stream_result);
    lighter::check(streamed.status == 200, "large body status mismatch");

    // Give curl enough iterations to fill the internal buffer up to the
    // 256 KiB high-water mark and pause before we start draining.
    co_await sleep(loia::Duration::ms(20));

    loia::String received;
    received.reserve(payload.size());
    bool tested_partial_consume = false;
    while (true) {
        auto chunk_result = co_await streamed.read_chunk();
        lighter::check(static_cast<bool>(chunk_result), chunk_result ? loia::String{} : chunk_result.error().message());
        auto chunk = *chunk_result;
        if (chunk.empty()) {
            break;
        }
        // Backpressure pauses at 256 KiB + at most one curl write burst,
        // so the internal buffer must stay bounded well below the 1 MiB body.
        lighter::check(chunk.size() <= 512 * 1024, "streaming backpressure must keep buffered chunk bounded");
        const usize take = (!tested_partial_consume && chunk.size() > 1) ? (chunk.size() / 2) : chunk.size();
        tested_partial_consume = true;
        received.append(chunk.data(), take);
        streamed.consume(take);
    }

    lighter::check(received.size() == payload.size(), loia::format("large body size mismatch: got {}", received.size()));
    lighter::check(received == payload, "large body content mismatch");
}

// --- scenario 6: proxy CONNECT headers are not origin response headers -----

Task<> serve_connect_only_proxy(Tcp::Acceptor listener) {
    Tcp connection;
    co_await accept_one(listener, connection);
    co_await write_all(connection, "HTTP/1.1 200 Connection established\r\n"
                                   "Proxy-Agent: test\r\n"
                                   "\r\n");
    connection = {};
}

Task<> reject_connect_headers_as_response(i32 port) {
    http::Client client;
    auto stream_result =
        co_await client.on().get("https://example.invalid/stream").proxy(loia::format("http://127.0.0.1:{}", port)).stream();
    lighter::check(!stream_result, "proxy CONNECT headers must not resolve a streaming origin response");
}

// --- harness ----------------------------------------------------------------

i32 listen_port(Tcp::Acceptor &listener) {
    auto port = Tcp::local_port(listener);
    lighter::check(static_cast<bool>(port), "failed to query listener port");
    return *port;
}

Tcp::Acceptor make_listener(EventLoop &loop) {
    auto listener = Tcp::listen("127.0.0.1", 0, {}, loop);
    lighter::check(static_cast<bool>(listener), "failed to create test listener");
    return loia::move(*listener);
}

} // namespace

int main() {
    EventLoop loop;

    // scenario 1
    loia::println("scenario 1");
    {
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        auto server = serve_sse_stream(loia::move(listener));
        auto client = consume_sse_stream(port);
        loop.schedule(server);
        loop.schedule(client);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
    }

    // scenario 2
    loia::println("scenario 2");
    {
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        bool disconnected = false;
        auto server = serve_rate_limited(loia::move(listener), &disconnected);
        auto client = consume_rate_limited(port);
        loop.schedule(server);
        loop.schedule(client);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
        lighter::check(disconnected, "dropping the 429 stream must abort the transfer");
    }

    // scenario 3
    loia::println("scenario 3");
    {
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        bool disconnected = false;
        usize events_seen = 0;
        CancellationSource interrupt;
        Event first_event;
        auto server = serve_stalling_stream(loia::move(listener), &disconnected);
        auto client = consume_with_interrupt(port, interrupt.token(), &events_seen, first_event);
        auto trigger = fire_interrupt(interrupt, first_event);
        loop.schedule(server);
        loop.schedule(client);
        loop.schedule(trigger);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
        loia::ignore = trigger.value();
        lighter::check(events_seen == 1, "one event should arrive before the interrupt");
        lighter::check(disconnected, "cancelling the consumer must abort the transfer");
    }

    // scenario 4
    loia::println("scenario 4");
    {
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        bool disconnected = false;
        auto server = serve_one_then_stall(loia::move(listener), &disconnected);
        auto client = consume_with_idle_timeout(port);
        loop.schedule(server);
        loop.schedule(client);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
        lighter::check(disconnected, "dropping after the timeout must abort the transfer");
    }

    // scenario 5
    loia::println("scenario 5");
    {
        loia::String payload;
        payload.reserve(1024 * 1024);
        for (usize i = 0; payload.size() < 1024 * 1024; ++i) {
            payload += loia::format("chunk-{}-abcdefghijklmnopqrstuvwxyz-", i);
        }
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        auto server = serve_large_body(loia::move(listener), payload.view());
        auto client = consume_large_body(port, payload.view());
        loop.schedule(server);
        loop.schedule(client);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
    }

    // scenario 6
    loia::println("scenario 6");
    {
        auto listener = make_listener(loop);
        auto port = listen_port(listener);
        auto server = serve_connect_only_proxy(loia::move(listener));
        auto client = reject_connect_headers_as_response(port);
        loop.schedule(server);
        loop.schedule(client);
        loop.run();
        loia::ignore = server.value();
        loia::ignore = client.value();
    }

    loia::println("all scenarios passed");
    return 0;
}
