This is a concise code style guide for the lighter library. Contributors or agents should follow these guidelines unless there is a compelling reason to deviate.

If not specified here, follow the style of the surrounding code.

## Formatting

Run `pixi run format <paths...>` to format specific files or directories. Pass `--language <cpp|python|markdown|json|toml>` to override language detection for every input.

## Identifier Naming

See [.clang-tidy](../../.clang-tidy).

## Modules and C Headers

- Public module interfaces (`.cppm` for `lighter.core`, `lighter.async`, `lighter.http`, and exported partitions) compile with `-nostdinc -nostdinc++`. They must contain no `#include` directives and no global module fragment.
- Implementation units (`.cpp`) and private C-interop modules (`lighter.internal.uv`, `lighter.internal.curl`) compile with `-nostdinc++`. Keep C headers (`uv.h`, `curl/curl.h`, POSIX/Win32 headers) inside the global module fragment of those private units only.
- Order `import` declarations cleanly after the `module` declaration.

## Structs and Vocabulary Types

- Prefer `struct` over `class` for custom types.
- Use Loia's short integer and vocabulary types (`i32`, `u64`, `usize`, `String`, `StrView`, `Vec`, `Span`, `Optional`, `Variant`, `Box`, `Arc`, `Duration`, `SourceLocation`, `FnRef`, `UniqueFn`). These integer types are re-exported into `namespace lighter` via `using namespace loia::types;`.
- Avoid virtual functions; use `loia::Dyn` or value-based type erasure (`FnRef` / `UniqueFn`) when dynamic dispatch is needed.

## Assertions and Panic

- Use `LIGHTER_ASSERT(predicate)` / `loia::check` for internal invariants; keep predicates side-effect-free.
- Use `lighter::check(condition, message)` for checks that must run in production and `lighter::panic(message)` for unconditional fatal paths.

## Error Handling

- Everything builds with `-fno-exceptions -fno-rtti`.
- Return recoverable failures through the task's typed error channel or `Outcome<T, E, C>`. Keep cancellation separate from errors, and propagate failures across coroutine boundaries with `.or_fail()`.
- Reserve `panic` for unrecoverable invariant violations.

## Synchronization in Tests

Mock and concurrency tests must be deterministic and must not rely on wall-clock timing assumptions. Coordinate concurrency through observable state transitions (events, barriers, callbacks, process waits, or mock handshakes) rather than arbitrary sleeps.

## Commit Messages

Commit headlines follow `<type>(<scope>): <subject>` (scope may be omitted when not applicable). For larger changes, add a bullet-list body separated by a blank line.
