module;

// Thin C++23 module bridge for compiler-magic coroutine support types.
//
// On libc++ (pinned xclang toolchain), pulls only `<__coroutine/*>` instead of
// the full `<coroutine>` header while preserving exact ABI and ODR coexistence
// with translation units that still `#include <coroutine>`.

#if defined(__clang__) && defined(__has_include)
#if __has_include(<__coroutine/coroutine_handle.h>) && __has_include(<__coroutine/coroutine_traits.h>) && \
    __has_include(<__coroutine/noop_coroutine_handle.h>) && __has_include(<__coroutine/trivial_awaitables.h>)
#include <__coroutine/coroutine_handle.h>
#include <__coroutine/coroutine_traits.h>
#include <__coroutine/noop_coroutine_handle.h>
#include <__coroutine/trivial_awaitables.h>
#else
#include <coroutine>
#endif
#else
#include <coroutine>
#endif

export module lighter.coroutine;

export namespace std {

using std::coroutine_handle;
using std::coroutine_traits;
using std::noop_coroutine;
using std::noop_coroutine_handle;
using std::noop_coroutine_promise;
using std::operator==;
using std::operator<=>;
using std::suspend_always;
using std::suspend_never;

} // namespace std

export namespace lighter {

template <typename Promise = void>
using CoroutineHandle = std::coroutine_handle<Promise>;

using std::noop_coroutine;

} // namespace lighter
