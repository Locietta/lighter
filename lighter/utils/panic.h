#pragma once

#include <string_view>

#include <lighter/utils/source_location.h>

namespace lighter {

[[noreturn]] void panic(std::string_view message, SourceLocation location = SourceLocation::current()) noexcept;

using PanicHook = void (*)() noexcept;

/// Installs a process-wide hook that runs once, before the diagnostic is
/// printed, when the process panics or terminates. It exists for last-chance
/// cleanup that must precede the abort, such as restoring a raw-mode terminal
/// so the diagnostic is readable. A null hook removes the current one. Returns
/// the previous hook.
PanicHook set_panic_hook(PanicHook hook) noexcept;

inline void check(bool condition, std::string_view message, SourceLocation location = SourceLocation::current()) noexcept {
    if (!condition) [[unlikely]] {
        lighter::panic(message, location);
    }
}

} // namespace lighter

// Check programmer obligations without evaluating their predicates in optimized builds.
#ifndef LIGHTER_ENABLE_ASSERTIONS
#ifdef NDEBUG
#define LIGHTER_ENABLE_ASSERTIONS 0
#else
#define LIGHTER_ENABLE_ASSERTIONS 1
#endif
#endif

#if LIGHTER_ENABLE_ASSERTIONS
#define LIGHTER_ASSERT(...) (static_cast<bool>(__VA_ARGS__) ? static_cast<void>(0) : ::lighter::panic(#__VA_ARGS__))
#else
#define LIGHTER_ASSERT(...) static_cast<void>(0)
#endif
