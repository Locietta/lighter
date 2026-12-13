#include <stdio.h>

import lighter.async;
import loia.core;
import loia.mem;
import loia.text;
import loia.sys;

namespace {

using namespace lighter;

constexpr usize k_output_size = 4 * 64 * 1024 + 17;

Task<> exercise_full_pipe() {
    Process::Options opts;
    opts.file = executable_path();
    opts.args.push_back(opts.file);
    opts.args.push_back("--large-output");
    opts.creation.windows_hide = true;
    opts.streams = {Process::Stdio::ignore(), Process::Stdio::pipe(false, true), Process::Stdio::ignore()};
    auto child = Process::spawn(opts);
    check(child.has_value(), "spawn large writer");

    // Hold the first borrowed chunk across an event-loop turn so the reader
    // can fill its ring while the producer still has more bytes ready.
    auto &output = child->stdout_pipe;
    const auto first = co_await output.read_chunk();
    check(first && !first->empty(), "first pipe chunk");
    co_await yield();
    loia::String bytes(first->data(), first->size());
    output.consume(first->size());
    for (;;) {
        auto part = co_await output.read();
        if (!part) {
            check(part.error() == Error::k_end_of_file, "pipe must end with EOF");
            break;
        }
        check(!part->empty(), "a live read must make progress");
        bytes += *part;
    }
    auto status = co_await child->proc.wait();
    check(status && status->status == 0 && status->term_signal == 0, "large writer exited");
    check(bytes == loia::String::repeated('x', k_output_size), "resume after a full ring without dropping input");
}

Task<> cancel_after_ready(Pipe &output, CancellationSource &source) {
    auto ready = co_await output.read();
    check(ready && *ready == "!", "child must be waiting for input");
    source.cancel();
}

Task<bool> exercise_process() {
    co_await exercise_full_pipe();
    Process::Options opts;
    opts.file = executable_path();
    opts.args.push_back(opts.file);
    opts.args.push_back("--child");
    opts.creation.windows_hide = true;
    opts.streams = {Process::Stdio::pipe(true, false), Process::Stdio::pipe(false, true), Process::Stdio::ignore()};
    auto child = Process::spawn(opts);
    check(child.has_value(), "spawn test child");

    // The pipe stays open until the wait is cancelled. Only the cancellation
    // path can make the child exit before the second wait.
    CancellationSource source;
    auto result = co_await when_all(with_token(child->proc.wait(), source.token()), cancel_after_ready(child->stdout_pipe, source));
    check(result.is_cancelled(), "process wait must propagate cancellation");
    auto status = co_await child->proc.wait();
    check(status && (status->term_signal != 0 || status->status != 0), "cancel must reap the child and retain its exit status");
    co_return true;
}

Task<bool> exercise_queue() {
    auto result = co_await queue([value = loia::make_box<int>(42)] { return *value; });
    check(result && *result == 42, "worker must retain its move-only capture");

    CancellationSource source;
    loia::Mutex<bool> stopped{false};
    loia::CondVar stop;
    bool joined = false;
    auto work = queue(
        [relay = EventLoop::current().create_relay(), &source, &stop, &stopped, &joined]() mutable {
            relay.send([&source] { source.cancel(); });
            auto guard = stopped.lock();
            stop.wait(guard, [](bool done) { return done; });
            joined = true;
        },
        [&stop, &stopped] {
            auto guard = stopped.lock();
            *guard = true;
            stop.notify_one();
        });
    auto cancelled = co_await with_token(loia::move(work), source.token());
    check(cancelled.is_cancelled() && joined, "running work must finish before cancellation is reported");
    co_return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && loia::StrView(argv[1]) == "--large-output") {
        const auto output = loia::String::repeated('x', k_output_size);
        return ::fwrite(output.data(), 1, output.size(), stdout) == output.size() ? 0 : 1;
    }
    if (argc == 2 && loia::StrView(argv[1]) == "--child") {
        ::putchar('!');
        ::fflush(stdout);
        (void) ::getchar();
        return 0;
    }
    auto env = lighter::os_environ();
    check(env.has_value() && !env->empty(), "os_environ() must return the current process environment");
    for (const auto &entry : *env) {
        check(!entry.first.empty(), "environment variable names must be non-empty");
    }

    EventLoop loop;
    auto process = exercise_process();
    auto worker = exercise_queue();
    loop.schedule(process);
    loop.schedule(worker);
    loop.run();
    check(process.result() && worker.result(), "both scenarios must finish");
}
