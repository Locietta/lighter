import lighter.http;
import loia.core;
import loia.text;
import loia.containers.seq;

namespace {

using namespace lighter;
using http::sse::Event;
using http::sse::Parser;

loia::Vec<Event> drain(Parser &parser) {
    loia::Vec<Event> events;
    while (auto event = parser.next()) {
        events.push_back(loia::move(*event));
    }
    return events;
}

/// Feed the whole stream in one chunk, then in chunks of every size from 1 up,
/// requiring identical output. This is the core robustness property: servers
/// and TCP fragment streams at arbitrary byte boundaries.
loia::Vec<Event> parse_any_split(loia::StrView stream) {
    Parser whole;
    whole.feed(stream);
    auto expected = drain(whole);

    for (usize chunk = 1; chunk <= stream.size(); ++chunk) {
        Parser parser;
        for (usize off = 0; off < stream.size(); off += chunk) {
            const usize remaining = stream.size() - off;
            const usize len = remaining < chunk ? remaining : chunk;
            parser.feed(stream.substr(off, len));
        }
        auto got = drain(parser);
        lighter::check(got.size() == expected.size(), loia::format("chunk size {}: event count mismatch", chunk));
        for (usize i = 0; i < got.size(); ++i) {
            lighter::check(got[i].event == expected[i].event && got[i].data == expected[i].data && got[i].id == expected[i].id,
                           loia::format("chunk size {}: event {} mismatch", chunk, i));
        }
    }
    return expected;
}

// -- typical agentic CLI payloads ------------------------------------------

void test_openai_style_stream() {
    // data-only events, keep-alive comment, [DONE] sentinel — the wire format
    // of OpenAI-compatible endpoints (which most local gateways mimic)
    constexpr loia::StrView stream = ": ping\n"
                                     "\n"
                                     "data: {\"id\":\"c1\",\"choices\":[{\"delta\":{\"role\":\"assistant\"},\"index\":0}]}\n"
                                     "\n"
                                     "data: {\"id\":\"c1\",\"choices\":[{\"delta\":{\"content\":\"Hel\"},\"index\":0}]}\n"
                                     "\n"
                                     "data: {\"id\":\"c1\",\"choices\":[{\"delta\":{\"content\":\"lo\"},\"index\":0}]}\n"
                                     "\n"
                                     "data: {\"id\":\"c1\",\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\",\"index\":0}]}\n"
                                     "\n"
                                     "data: [DONE]\n"
                                     "\n";
    auto events = parse_any_split(stream);
    lighter::check(events.size() == 5, "openai stream event count mismatch");

    // payloads must arrive byte-for-byte; decoding them is the application's job
    lighter::check(events[1].data == R"({"id":"c1","choices":[{"delta":{"content":"Hel"},"index":0}]})",
                   "data payload must pass through verbatim");
    // the [DONE] sentinel is application-level: parser must pass it through untouched
    lighter::check(events.back().data == "[DONE]", "sentinel event must pass through verbatim");
    for (const auto &event : events) {
        lighter::check(event.event == "message", "data-only events default to type 'message'");
    }
}

void test_anthropic_style_stream() {
    // named event types with per-event JSON — the Anthropic Messages API shape
    constexpr loia::StrView stream = "event: message_start\n"
                                     "data: {\"type\":\"message_start\"}\n"
                                     "\n"
                                     "event: content_block_delta\n"
                                     "data: {\"type\":\"content_block_delta\",\"delta\":{\"text\":\"Hi\"}}\n"
                                     "\n"
                                     "event: content_block_delta\n"
                                     "data: {\"type\":\"content_block_delta\",\"delta\":{\"text\":\"!\"}}\n"
                                     "\n"
                                     "event: message_stop\n"
                                     "data: {\"type\":\"message_stop\"}\n"
                                     "\n";
    auto events = parse_any_split(stream);
    lighter::check(events.size() == 4, "anthropic stream event count mismatch");
    lighter::check(events[0].event == "message_start", "event type mismatch");
    lighter::check(events[1].event == "content_block_delta" && events[2].event == "content_block_delta", "delta event types mismatch");
    lighter::check(events[3].event == "message_stop", "terminal event type mismatch");
    lighter::check(events[2].data == R"({"type":"content_block_delta","delta":{"text":"!"}})",
                   "named events must keep their data verbatim");
}

void test_multiline_data() {
    // multi-line data joins with '\n' — used by tools that stream diffs/code blocks
    constexpr loia::StrView stream = "data: line one\n"
                                     "data: line two\n"
                                     "data:\n"
                                     "data: after blank\n"
                                     "\n";
    auto events = parse_any_split(stream);
    lighter::check(events.size() == 1, "multiline event count mismatch");
    lighter::check(events[0].data == "line one\nline two\n\nafter blank", "multiline data join mismatch");
}

void test_line_endings_and_bom() {
    // CRLF and lone CR are valid line terminators; leading BOM must be stripped
    constexpr loia::StrView stream = "\xEF\xBB\xBF"
                                     "data: crlf\r\n"
                                     "\r\n"
                                     "data: lone-cr\r"
                                     "\r"
                                     "data: lf\n"
                                     "\n";
    auto events = parse_any_split(stream);
    lighter::check(events.size() == 3, "line ending event count mismatch");
    lighter::check(events[0].data == "crlf" && events[1].data == "lone-cr" && events[2].data == "lf", "line ending data mismatch");
}

void test_id_retry_and_edge_fields() {
    // Explicit length via char array: embedded NUL below must survive, a const char* would truncate.
    static constexpr char raw_stream[] = "retry: 3000\n"
                                         "id: 41\n"
                                         "data: first\n"
                                         "\n"
                                         "data: second\n" // id persists across events
                                         "\n"
                                         "id: bad\0id\n" // NUL in id: ignored, keeps previous
                                         "data: third\n"
                                         "\n"
                                         "retry: notanumber\n" // ignored
                                         "event: only-type-no-data\n"
                                         "\n"     // no data accumulated: nothing dispatched
                                         "data\n" // field with no colon: empty value
                                         "data: x\n"
                                         "\n";
    const loia::StrView stream(raw_stream, sizeof(raw_stream) - 1);
    Parser parser;
    parser.feed(stream);
    auto events = drain(parser);

    lighter::check(events.size() == 4, loia::format("edge field event count mismatch, got {}", events.size()));
    lighter::check(events[0].id == "41" && events[1].id == "41" && events[2].id == "41", "last_event_id persistence mismatch");
    lighter::check(parser.last_event_id() == "41", "parser last_event_id mismatch");
    lighter::check(parser.retry_ms() == loia::Optional<u64>(3000), "retry value mismatch");
    lighter::check(events[3].data == "\nx", "colon-less data field should contribute an empty line");
    lighter::check(events[3].event == "message", "event type must reset after the empty dispatch");
}

void test_incomplete_tail_not_dispatched() {
    // an unterminated event at end-of-stream must NOT be dispatched (spec);
    // matters when a connection drops mid-generation
    Parser parser;
    parser.feed("data: complete\n\ndata: trunca");
    auto events = drain(parser);
    lighter::check(events.size() == 1, "incomplete tail must not dispatch");
    lighter::check(events[0].data == "complete", "complete event data mismatch");

    // if the rest arrives after all (e.g. was just fragmentation), it dispatches
    parser.feed("ted\n\n");
    auto rest = drain(parser);
    lighter::check(rest.size() == 1 && rest[0].data == "truncated", "resumed tail dispatch mismatch");
}

void test_interleaved_keepalives() {
    // long tool executions make servers emit periodic comments; they must not
    // break data accumulation within an event
    constexpr loia::StrView stream = "data: part1\n"
                                     ": keep-alive 1\n"
                                     "data: part2\n"
                                     ": keep-alive 2\n"
                                     "\n";
    auto events = parse_any_split(stream);
    lighter::check(events.size() == 1, "keepalive event count mismatch");
    lighter::check(events[0].data == "part1\npart2", "comments must not interrupt data accumulation");
}

} // namespace

int main() {
    test_openai_style_stream();
    test_anthropic_style_stream();
    test_multiline_data();
    test_line_endings_and_bom();
    test_id_retry_and_edge_fields();
    test_incomplete_tail_not_dispatched();
    test_interleaved_keepalives();
    return 0;
}
