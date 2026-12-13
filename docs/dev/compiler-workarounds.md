# Compiler workarounds

## Coroutines and `loia.coroutine`

- `lighter.async` uses `@loia//:coroutine` (`loia.coroutine`) for C++20/23 coroutine handles and traits without pulling `<coroutine>` into strict `-nostdinc -nostdinc++` interfaces.
- Error and cancellation channels are aggregated using partial specialization. Preserve first-seen ordering because the resulting `loia::Variant` indices are observable (`test-task-group` covers aliases, void channels, repeated types, and range combinators).

## Nested template workarounds in Clang 23

- In `lighter/async/native.cppm`, `Acceptor` state specializations are instantiated concretely rather than as nested class templates to avoid an xclang 23 nested-template ICE across module partitions.

## Module-private `thread_local` and C interop

- `lighter.internal.uv` defines its `thread_local` `LoopCloseFallback` out-of-line in `uv_internal.cpp` to keep the module interface clean and avoid cross-TU TLS linkage mismatches on MinGW/Windows.
- Platform and C library headers (`uv.h`, `curl/curl.h`, Win32/POSIX) stay strictly inside private C-interop modules (`lighter.internal.uv`, `lighter.internal.curl`) and `.cpp` global module fragments compiled with `-nostdinc++`.
