# Compiler workarounds

## Runtime headers

The xclang build uses C++23 with libc++. Keep the Loia module imports in
the shared vocabulary headers so the GCC build can use its own equivalents.
The libcurl option hook uses `std::function` when the standard library lacks
`std::copyable_function`. Its targets must be const-invocable and own any
string data needed after copying a request.

The C++23 runtime aggregates error and cancellation types using partial
specialization. Preserve first-seen ordering because the resulting variant
indices are observable. The task-group tests cover aliases, void channels,
repeated types and range combinators.

## Assertions and diagnostics

The shared headers use `LIGHTER_ASSERT`. The xmake development profile
explicitly enables these checks because it defines `NDEBUG`. On GCC the
panic handler also handles contract violations in consumer code. Guard the
handler with `__cpp_contracts` and stack trace support with the standard
library feature macro. Terminal restoration must still run when the
standard library has no stack trace support.

## Relocation

GCC uses the annotated reflection-based relocation trait. The Loia build
uses `loia::TriviallyRelocatable`. For pointer copies between distinct
complete types, use the standard-layout derived-to-base check in
`lighter/utils/memory.h` because xclang's libc++ lacks
`std::is_pointer_interconvertible_base_of_v`.
