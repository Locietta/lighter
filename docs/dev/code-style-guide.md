This is a concise code style guide for the lighter library. Contributors or agents should follow these guidelines unless there is a compelling reason to deviate.

If not specified here, just follow the code style of the existing code around the code you are writing.

## Formatting

Run `pixi run format <paths...>` to format specific files or directories. Pass `--language <cpp|python|markdown|json|toml>` to override language detection for every input.

## Identifier Naming

See [.clang-tidy](../.clang-tidy).

## Header Inclusion

The headers should be grouped with the following order:

```c++
/// interface header of the current .cpp file
#include "interface.h"

// std headers
#include <cstdlib>
#include <vector>

// other 3rd party headers
#include <fmt/format.h>

// other headers from this project
#include <lighter/http/client.h>
#include <lighter/async/async.h>
```

## Structs, Custom Types

Always use `struct`, do not use `class` for custom types. This way, we don't need to write `public:` for every struct, and when we need to inherit, we don't need to write `public` in the inheritance list.

## Polymorphism

We generally avoid virtual functions in this project. If you need polymorphism, use `ngcpp-proxy`. It provides a dynamic dispatch mechanism based on fat pointers, much closer to Rust's trait objects. It also supports static dispatch with `PRO_DEF_MEM_DISPATCH` and `PRO_DEF_FREE_DISPATCH`. An example:

```c++
struct RenderContext {};

PRO_DEF_MEM_DISPATCH(DrawDispatch, draw); // generate a templated dispatch funtion draw at global scope

inline constexpr DrawDispatch draw{};

struct DrawableFacade
    : pro::facade_builder
        ::add_convention<
            DrawDispatch,
            void(RenderContext&) const>
        ::build
{};

struct Mesh {
    void draw(RenderContext&) const
    {
        // ...
    }
};

template<class T>
concept Drawable = requires(
    const T& value,
    RenderContext& ctx)
{
    { draw(value, ctx) } -> std::same_as<void>;
};

void render_static(
    const Drawable auto& value,
    RenderContext& ctx)
{
    draw(value, ctx);        // statically dispatched
}

void render_dynamic(
    const pro::proxy<DrawableFacade>& value,
    RenderContext& ctx)
{
    draw(*value, ctx);       // dynamically dispatched by Proxy
}
```

This way we can keep the main structs in our codebase as plain non virtual structs, with better memory layout and data locality, and still have polymorphism when needed.

## Callable Wrappers

In shared code, include `lighter/utils/function.h`. Use `FnRef` for
synchronous calls where the caller retains ownership and `UniqueFn` to store
or transfer a callback. The Bazel build uses Loia's implementations and the
GCC build uses the corresponding standard types. Copyable callbacks need
explicit copy semantics. For example, copying an HTTP request must preserve
its native option values after the original is destroyed.

## Basic Types

Use the short convenience types defined in `lighter/types.hpp`; for example, the project spelling for an unsigned size is `usize`.

These types are directly available inside the `lighter` namespace. In another namespace, `using namespace lighter::types;` is generally recommended.

## Assertions and Panic

Use `LIGHTER_ASSERT(predicate)` for programmer obligations and internal
invariants, including preconditions at the beginning of a function. Keep
predicates free of side effects. Release builds may skip them entirely.

Use `lighter::check(condition, message)` for checks that must run in production
and `lighter::panic(message)` for unconditional fatal paths.

## Error Handling

Shared runtime and client code must build with exceptions and RTTI disabled.
Return recoverable failures through the task's typed error channel or an
`Outcome`. Keep cancellation separate from an error. Propagate failures to
the caller that can act on them, including across coroutine boundaries with
`.or_fail()`. Synchronous operations without cancellation can use
`std::expected`. Reserve panic for unrecoverable failures.

The GCC build also supports propagation of exceptions thrown by consumers.
Guard exception-specific code and tests with `LIGHTER_ENABLE_EXCEPTIONS`.

## Synchronization in Tests

We have a couple of mock tests for concurrent code in our codebase. These tests must be deterministic and not rely on timing assumptions. You should coordinate concurrency through observable state transitions (events, barriers, callbacks, process state waits, or mock handshakes), never through an arbitrary sleep or an assumption that enough wall-clock time has passed.

## Commit Messages

The headline of a commit should follow the format: `<type>(<scope>): <subject>`, type or scope can be omitted if not applicable.

If the commit is big enough and you cannot describe all important changes in the headline, you can add a body to the commit message. The body should be separated from the headline by a blank line, and preferably be a list of bullet points.

An example:

```
refactor(tui): centralize slash command parsing

- Lexes REPL input once into either a user prompt or an exact command name and argument string.
- Resolves commands and aliases centrally and keeps command recognition out of individual handlers.
- Reports unknown slash commands as command errors.
- Supports a leading double slash as an escaped slash-prefixed user prompt.
```
