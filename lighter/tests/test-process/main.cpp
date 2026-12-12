#include <cstdio>
#include <memory>
#include <semaphore>
#include <string_view>
#include <tuple>
#include <utility>

#include <lighter/async/async.h>
#include <lighter/utils/fs.h>
#include <lighter/utils/panic.h>

namespace {

using namespace lighter;

Task<> cancel_after_ready(Pipe &output, CancellationSource &source) {
    auto ready = co_await output.read();
    check(ready && *ready == "!", "child must be waiting for input");
    source.cancel();
}

Task<bool> exercise_process() {
    Process::Options opts;
    opts.file = executable_path().string();
    opts.args = {opts.file, "--child"};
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
    auto result = co_await queue([value = std::make_unique<int>(42)] { return *value; });
    check(result && *result == 42, "worker must retain its move-only capture");

    CancellationSource source;
    std::binary_semaphore stop{0};
    bool joined = false;
    auto work = queue(
        [relay = EventLoop::current().create_relay(), &source, &stop, &joined]() mutable {
            relay.send([&source] { source.cancel(); });
            stop.acquire();
            joined = true;
        },
        [&stop] { stop.release(); });
    auto cancelled = co_await with_token(std::move(work), source.token());
    check(cancelled.is_cancelled() && joined, "running work must finish before cancellation is reported");
    co_return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--child") {
        std::putchar('!');
        std::fflush(stdout);
        std::ignore = std::getchar();
        return 0;
    }
    EventLoop loop;
    auto process = exercise_process();
    auto worker = exercise_queue();
    loop.schedule(process);
    loop.schedule(worker);
    loop.run();
    check(process.result() && worker.result(), "both scenarios must finish");
}
