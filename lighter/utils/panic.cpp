#include "panic.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace lighter::detail { namespace {

std::atomic<PanicHook> g_panic_hook{nullptr};
std::terminate_handler g_previous_terminate = nullptr;

/// Runs the installed hook at most once. Clearing it first keeps a hook that
/// itself panics from recursing.
void run_panic_hook() noexcept {
    if (auto hook = g_panic_hook.exchange(nullptr, std::memory_order_acq_rel)) {
        hook();
    }
}

[[noreturn]] void terminate_with_hook() noexcept {
    run_panic_hook();
    if (g_previous_terminate) {
        g_previous_terminate();
    }
    std::abort();
}

}} // namespace lighter::detail

namespace lighter {

PanicHook set_panic_hook(PanicHook hook) noexcept {
    static std::atomic<bool> terminate_installed{false};
    if (!terminate_installed.exchange(true, std::memory_order_acq_rel)) {
        detail::g_previous_terminate = std::set_terminate(&detail::terminate_with_hook);
    }
    return detail::g_panic_hook.exchange(hook, std::memory_order_acq_rel);
}

[[noreturn]] void panic(std::string_view message, SourceLocation location) noexcept {
    detail::run_panic_hook();
    std::fprintf(stderr, "PANIC: %.*s\n  at %s:%u in %s\n", static_cast<int>(message.size()), message.empty() ? "" : message.data(),
                 location.file, static_cast<unsigned>(location.line), location.function);
    std::fflush(stderr);
    std::abort();
}

} // namespace lighter
