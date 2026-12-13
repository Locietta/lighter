#ifndef _WIN32
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>
#endif

import lighter.async;
import loia.core;
import loia.containers.seq;
import loia.sys;

namespace {

using namespace lighter;

void check_support_table() {
    lighter::check(control_event_supported(ControlEventKind::INTERRUPT), "Ctrl+C must be supported");
#ifdef _WIN32
    lighter::check(!control_event_supported(ControlEventKind::TERMINATE), "Windows has no SIGTERM control");
    lighter::check(!control_event_supported(ControlEventKind::QUIT), "Windows has no SIGQUIT control");
    lighter::check(control_event_supported(ControlEventKind::BREAK), "Windows must support Ctrl+Break");
    lighter::check(!control_event_supported(ControlEventKind::LOGOFF), "interactive Windows apps do not receive logoff controls");
    lighter::check(!control_event_supported(ControlEventKind::SHUTDOWN), "interactive Windows apps do not receive shutdown controls");
    lighter::check(!control_event_supported(ControlEventKind::SUSPEND), "Windows has no POSIX terminal suspension control");
#else
    lighter::check(control_event_supported(ControlEventKind::TERMINATE), "POSIX must support SIGTERM");
    lighter::check(control_event_supported(ControlEventKind::QUIT), "POSIX must support SIGQUIT");
    lighter::check(!control_event_supported(ControlEventKind::BREAK), "Ctrl+Break is Windows-only");
    lighter::check(!control_event_supported(ControlEventKind::LOGOFF), "logoff is Windows-only");
    lighter::check(!control_event_supported(ControlEventKind::SHUTDOWN), "shutdown is Windows-only");
    lighter::check(control_event_supported(ControlEventKind::SUSPEND), "POSIX must support terminal suspension control");
#endif
}

void check_invalid_sets() {
    EventLoop loop;
    lighter::check(!ControlEventSource::create({}, loop), "an empty control set must be rejected");
    lighter::check(
        !ControlEventSource::create(loia::Array<ControlEventKind, 2>{ControlEventKind::INTERRUPT, ControlEventKind::INTERRUPT}, loop),
        "duplicate controls must be rejected");

#ifdef _WIN32
    lighter::check(!ControlEventSource::create(loia::Array<ControlEventKind, 1>{ControlEventKind::TERMINATE}, loop),
                   "unsupported Windows controls must be rejected");
#else
    lighter::check(!ControlEventSource::create(loia::Array<ControlEventKind, 1>{ControlEventKind::BREAK}, loop),
                   "unsupported POSIX controls must be rejected");
#endif
}

void check_loop_holds_nest() {
    EventLoop loop;
    Relay inert;
    inert.release();

    auto source = ControlEventSource::create(loia::Array<ControlEventKind, 1>{ControlEventKind::INTERRUPT}, loop);
    lighter::check(source.has_value(), "ControlEventSource::create failed");
    lighter::check(!source->holding_loop(), "a fresh control source must not hold the loop");

    source->hold_loop();
    source->hold_loop();
    source->release_loop();
    lighter::check(source->holding_loop(), "an outer hold must survive an inner release");
    source->release_loop();
    lighter::check(!source->holding_loop(), "the final release must drop the loop hold");
}

void check_source_does_not_block_shutdown() {
    EventLoop loop;
    auto interrupts = InterruptSource::create(loop);
    lighter::check(interrupts.has_value(), "InterruptSource::create failed");

    bool ran = false;
    auto work = [](bool &ran) -> Task<void, Error> {
        co_await yield();
        ran = true;
    };
    loop.schedule(work(ran));
    loop.run();
    lighter::check(ran, "scheduled work must run");
}

void check_source_can_die_before_run() {
    EventLoop loop;
    {
        auto interrupts = InterruptSource::create(loop);
        lighter::check(interrupts.has_value(), "InterruptSource::create failed");
    }

    bool ran = false;
    auto work = [](bool &ran) -> Task<void, Error> {
        ran = true;
        co_return;
    };
    loop.schedule(work(ran));
    loop.run();
    lighter::check(ran, "the loop must remain usable after source destruction");
}

#ifndef _WIN32

template <typename Fn>
void run_isolated(Fn &&make_task) {
    EventLoop loop;
    loop.schedule(make_task());
    loop.run();
}

Task<void, Error> reports_control(ControlEventKind &received) {
    auto source = ControlEventSource::create(loia::Array<ControlEventKind, 2>{ControlEventKind::INTERRUPT, ControlEventKind::TERMINATE},
                                             EventLoop::current());
    lighter::check(source.has_value(), "ControlEventSource::create failed");

    Event waiting;
    auto waiter = [&source, &waiting]() -> Task<ControlEventKind, Error> {
        waiting.set();
        co_return co_await source->next().or_fail();
    };
    auto raiser = [&waiting]() -> Task<void, Error> {
        co_await waiting.wait();
        ::raise(SIGTERM);
    };
    auto result = co_await WhenAll(waiter(), raiser());
    received = loia::get<0>(*result);
}

Task<void, Error> queues_controls(loia::Vec<ControlEventKind> &received) {
    auto source = ControlEventSource::create(loia::Array<ControlEventKind, 2>{ControlEventKind::INTERRUPT, ControlEventKind::TERMINATE},
                                             EventLoop::current());
    lighter::check(source.has_value(), "ControlEventSource::create failed");

    ::raise(SIGINT);
    ::raise(SIGTERM);
    received.push_back(co_await source->next().or_fail());
    received.push_back(co_await source->next().or_fail());
}

Task<void, Error> interrupt_cancels_work(bool &cancelled, i32 &count) {
    auto interrupts = InterruptSource::create(EventLoop::current());
    lighter::check(interrupts.has_value(), "InterruptSource::create failed");

    Event started;
    Event parked;
    auto workload = [&started, &parked]() -> Task<void, Error> {
        started.set();
        co_await parked.wait();
    };
    auto raiser = [&started, &interrupts]() -> Task<void, Error> {
        co_await started.wait();
        ::raise(SIGINT);
        auto received = co_await interrupts->next().or_fail();
        lighter::check(received == ControlEventKind::INTERRUPT, "InterruptSource must observe the raised control");
    };
    auto result = co_await WhenAll(with_token(workload(), interrupts->token()), raiser());
    cancelled = result.is_cancelled();
    count = interrupts->interrupt_count();
}

Task<void, Error> wait_keeps_loop_alive(bool &resumed) {
    auto source = ControlEventSource::create(loia::Array<ControlEventKind, 1>{ControlEventKind::INTERRUPT}, EventLoop::current());
    lighter::check(source.has_value(), "ControlEventSource::create failed");

    loia::Mutex<bool> started{false};
    loia::CondVar start_signal;
    loia::Thread signal_thread([&start_signal, &started] {
        auto guard = started.lock();
        start_signal.wait(guard, [](bool ready) { return ready; });
        ::kill(::getpid(), SIGINT);
    });

    {
        auto guard = started.lock();
        *guard = true;
        start_signal.notify_one();
    }
    auto event = co_await source->next().catch_cancel();
    signal_thread.join();
    resumed = event.has_value() && *event == ControlEventKind::INTERRUPT;
}

#endif

i32 run_all() {
    check_support_table();
    check_invalid_sets();
    check_loop_holds_nest();
    check_source_does_not_block_shutdown();
    check_source_can_die_before_run();

#ifndef _WIN32
    auto received = ControlEventKind::QUIT;
    loia::Vec<ControlEventKind> queued;
    bool cancelled = false;
    i32 interrupt_count = 0;
    bool kept_alive = false;

    run_isolated([&] { return reports_control(received); });
    run_isolated([&] { return queues_controls(queued); });
    run_isolated([&] { return interrupt_cancels_work(cancelled, interrupt_count); });
    run_isolated([&] { return wait_keeps_loop_alive(kept_alive); });

    lighter::check(received == ControlEventKind::TERMINATE, "SIGTERM must map to TERMINATE");
    lighter::check(queued.size() == 2 && queued[0] == ControlEventKind::INTERRUPT && queued[1] == ControlEventKind::TERMINATE,
                   "controls must retain delivery order");
    lighter::check(cancelled, "a fatal control must cancel guarded work");
    lighter::check(interrupt_count == 1, "one fatal control must increment once");
    lighter::check(kept_alive, "a pending control wait must keep the loop alive");
#endif
    return 0;
}

} // namespace

i32 main() { return run_all(); }
