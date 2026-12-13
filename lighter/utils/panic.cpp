module;

#include <stdio.h>
#include <stdlib.h>

module lighter.core;

import loia.core;

namespace lighter::detail { namespace {

loia::Atomic<PanicHook> g_panic_hook{nullptr};

/// Runs the installed hook at most once. Clearing it first keeps a hook that
/// itself panics from recursing.
void run_panic_hook() noexcept {
    if (auto hook = g_panic_hook.exchange(nullptr, loia::MemoryOrder::AcqRel)) {
        hook();
    }
}

}} // namespace lighter::detail

namespace lighter {

PanicHook set_panic_hook(PanicHook hook) noexcept { return detail::g_panic_hook.exchange(hook, loia::MemoryOrder::AcqRel); }

[[noreturn]] void panic(loia::StrView message, SourceLocation location) noexcept {
    detail::run_panic_hook();
    ::fprintf(stderr, "PANIC: %.*s\n  at %s:%u in %s\n", static_cast<int>(message.size()), message.empty() ? "" : message.data(),
              location.file_name(), static_cast<unsigned>(location.line()), location.function_name());
    ::fflush(stderr);
    ::abort();
}

} // namespace lighter
