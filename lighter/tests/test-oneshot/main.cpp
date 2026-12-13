#include <stdio.h>

import lighter.async;
import loia.core;
import loia.text;
import loia.sys;

namespace {

using namespace lighter;

/// A worker thread sends; the waiter resumes on the loop with the value.
Task<> delivered_from_thread() {
    Oneshot<loia::String> result;
    loia::Thread worker([sender = result.sender()]() mutable { loia::move(sender).send("from the worker"); });
    auto value = co_await result.wait();
    worker.join();
    lighter::check(value.has_value() && *value == "from the worker", "the value did not arrive");
}

/// A value sent before anyone waits is kept.
Task<> sent_before_wait() {
    Oneshot<int> result;
    loia::Thread worker([sender = result.sender()]() mutable { loia::move(sender).send(42); });
    worker.join();
    auto value = co_await result.wait();
    lighter::check(value.has_value() && *value == 42, "an early value was lost");
}

/// A Sender dropped without sending reports a broken promise.
Task<> dropped_sender() {
    Oneshot<int> result;
    loia::Thread worker([sender = result.sender()]() mutable { (void) loia::move(sender); });
    worker.join();
    auto value = co_await result.wait();
    lighter::check(!value.has_value() && value.error() == Error::k_broken_pipe, "a dropped Sender was not reported");
}

template <typename Body>
void scenario(const char *name, Body body) {
    ::printf("scenario %s\n", name);
    EventLoop loop;
    auto task = body();
    loop.schedule(task);
    loop.run();
    (void) task.value();
}

} // namespace

int main() {
    scenario("delivered from a thread", delivered_from_thread);
    scenario("sent before wait", sent_before_wait);
    scenario("dropped sender", dropped_sender);

    scenario("cancelled waiter", []() -> Task<> {
        Oneshot<int>::Sender late;
        {
            Oneshot<int> result;
            late = result.sender();
            CancellationSource source;
            source.cancel();
            auto cancelled = co_await with_token(result.wait(), source.token()).catch_cancel();
            lighter::check(cancelled.is_cancelled(), "the waiter was not cancelled");
        }
        // The Oneshot and its waiter are gone; delivering now must be harmless.
        loia::Thread worker([sender = loia::move(late)]() mutable { loia::move(sender).send(7); });
        worker.join();
    });

    return 0;
}
