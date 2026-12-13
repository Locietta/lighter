#pragma once

#include <concepts>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include <lighter/types.hpp>
#include <lighter/utils/config.h>
#include <lighter/utils/panic.h>
#include <lighter/utils/type_match.h>
#include <lighter/async/runtime/node.h>
#include <lighter/async/runtime/task.h>
#include <lighter/async/vocab/awaitable.h>
#include <lighter/async/vocab/outcome.h>

namespace lighter::detail {

template <typename T>
constexpr inline bool is_task_v = is_specialization_of<Task, std::remove_cvref_t<T>>;

template <typename T>
using normalized_await_result_t = await_result_t<std::remove_cvref_t<T> &&>;

template <typename T, typename = void>
struct NormalizedTask;

template <typename T>
struct NormalizedTask<T, std::enable_if_t<is_task_v<T>>> {
    using type = std::remove_cvref_t<T>;
};

template <typename T>
struct NormalizedTask<T, std::enable_if_t<!is_task_v<T> && awaitable<std::remove_cvref_t<T> &&>>> {
    using type = Task<normalized_await_result_t<T>>;
};

template <typename T>
using normalized_task_t = typename NormalizedTask<T>::type;

template <typename T, typename E, typename C>
Task<T, E, C> normalize_task(Task<T, E, C> &&t) {
    return std::move(t);
}

template <typename Awaitable>
    requires(!is_task_v<Awaitable>) && (!std::is_reference_v<Awaitable>) &&
            std::constructible_from<std::remove_cvref_t<Awaitable>, Awaitable &&> && awaitable<std::remove_cvref_t<Awaitable> &&>
auto normalize_task_impl(std::remove_cvref_t<Awaitable> value) -> Task<normalized_await_result_t<Awaitable>> {
    if constexpr (!std::is_void_v<normalized_await_result_t<Awaitable>>) {
        co_return co_await std::move(value);
    } else {
        co_await std::move(value);
    }
}

template <typename Awaitable>
    requires(!is_task_v<Awaitable>) && (!std::is_reference_v<Awaitable>) &&
            std::constructible_from<std::remove_cvref_t<Awaitable>, Awaitable &&> && awaitable<std::remove_cvref_t<Awaitable> &&>
auto normalize_task(Awaitable &&input) -> Task<normalized_await_result_t<Awaitable>> {
    return normalize_task_impl<Awaitable>(std::remove_cvref_t<Awaitable>(std::forward<Awaitable>(input)));
}

template <typename T, typename E, typename C>
AsyncNode *node_from(Task<T, E, C> &t) {
    return t.operator->();
}

template <typename TaskT>
using task_error_type_t = typename TaskT::error_type;

template <typename TaskT>
using task_cancel_type_t = typename TaskT::cancel_type;

template <typename... Ts>
struct TypeList {};

template <typename KeptList, typename... Remaining>
struct AggregateChannelStep;

template <>
struct AggregateChannelStep<TypeList<>> {
    using type = void;
};

template <typename T>
struct AggregateChannelStep<TypeList<T>> {
    using type = T;
};

template <typename T0, typename T1, typename... Rest>
struct AggregateChannelStep<TypeList<T0, T1, Rest...>> {
    using type = std::variant<T0, T1, Rest...>;
};

template <typename... Kept, typename Next, typename... Rest>
struct AggregateChannelStep<TypeList<Kept...>, Next, Rest...>
    : AggregateChannelStep<std::conditional_t<std::is_void_v<Next> || is_one_of<Next, Kept...>, TypeList<Kept...>, TypeList<Kept..., Next>>,
                           Rest...> {};

/// Aggregate per-task channel types into one: drop voids, deduplicate
/// (keeping first-seen order), then void / T / std::variant<Ts...> for
/// zero / one / many distinct survivors.
template <typename... Ts>
using aggregated_channel_t = typename AggregateChannelStep<TypeList<>, Ts...>::type;

template <typename T>
using promote_void_cancel_t = std::conditional_t<std::is_void_v<T>, Cancellation, T>;

template <typename... Ts>
constexpr inline bool any_non_void_v = (!std::is_void_v<Ts> || ...);

template <typename... Ts>
using aggregated_cancel_t = std::conditional_t<any_non_void_v<Ts...>, aggregated_channel_t<promote_void_cancel_t<Ts>...>, void>;

// voids already dropped by the caller (task groups have homogeneous channels)
template <typename... Ts>
using task_group_error_type_t = aggregated_channel_t<Ts...>;

template <typename Task>
using task_result_t = decltype(std::declval<Task &>().result());

template <typename Success, typename E, typename C>
using aggregate_result_t = std::conditional_t<std::is_void_v<E> && std::is_void_v<C>, Success, Outcome<Success, E, C>>;

template <bool CaptureCancel, typename Result>
auto strip_channels_from_result(Result &&result) {
    return std::forward<Result>(result);
}

template <bool CaptureCancel, typename T, typename E, typename C>
auto strip_channels_from_result(Outcome<T, E, C> &&result) {
    using type = std::conditional_t<std::is_void_v<C> || CaptureCancel, std::conditional_t<std::is_void_v<T>, std::nullopt_t, T>,
                                    Outcome<T, void, C>>;

    if constexpr (!std::is_void_v<E>) {
        LIGHTER_ASSERT(!result.has_error());
    }

    if constexpr (!std::is_void_v<C>) {
        if constexpr (!CaptureCancel) {
            if (result.is_cancelled()) {
                return type(outcome_cancel(std::move(result).cancellation()));
            }
        } else {
            LIGHTER_ASSERT(!result.is_cancelled());
        }
    }

    if constexpr (std::is_void_v<T>) {
        if constexpr (std::is_void_v<C> || CaptureCancel) {
            return std::nullopt;
        } else {
            return type();
        }
    } else {
        if constexpr (std::is_void_v<C> || CaptureCancel) {
            return std::move(*result);
        } else {
            return type(std::move(*result));
        }
    }
}

template <typename TaskT, bool CaptureCancel>
using task_success_t = decltype(strip_channels_from_result<CaptureCancel>(std::declval<task_result_t<TaskT>>()));

template <typename TaskT>
auto take_result(TaskT &task) {
    return task.result();
}

template <bool CaptureCancel, typename TaskT>
auto take_success_result(TaskT &task) {
    return strip_channels_from_result<CaptureCancel>(take_result(task));
}

template <typename TaskT>
struct RangeTasks {
    using task_type = TaskT;
};

namespace range_detail {

void begin() = delete;
void end() = delete;
void size() = delete;

template <typename T>
concept range_size_type = std::integral<std::remove_cvref_t<T>> && !std::same_as<std::remove_cvref_t<T>, bool>;

template <typename T, usize N>
constexpr auto begin_of(T (&array)[N]) noexcept -> T * {
    return array;
}

template <typename T, usize N>
constexpr auto end_of(T (&array)[N]) noexcept -> T * {
    return array + N;
}

template <typename T, usize N>
constexpr auto size_of(T (&)[N]) noexcept -> usize {
    return N;
}

template <typename Range>
    requires(!std::is_array_v<Range>) && requires(Range &range) {
        range.begin();
        range.end();
    }
constexpr auto begin_of(Range &range) noexcept(noexcept(range.begin())) -> decltype(range.begin()) {
    return range.begin();
}

template <typename Range>
    requires(!std::is_array_v<Range>) && requires(Range &range) {
        range.begin();
        range.end();
    }
constexpr auto end_of(Range &range) noexcept(noexcept(range.end())) -> decltype(range.end()) {
    return range.end();
}

template <typename Range>
    requires(!std::is_array_v<Range>) && (!requires(Range &range) {
                range.begin();
                range.end();
            }) && requires(Range &range) {
        begin(range);
        end(range);
    }
constexpr auto begin_of(Range &range) noexcept(noexcept(begin(range))) -> decltype(begin(range)) {
    return begin(range);
}

template <typename Range>
    requires(!std::is_array_v<Range>) && (!requires(Range &range) {
                range.begin();
                range.end();
            }) && requires(Range &range) {
        begin(range);
        end(range);
    }
constexpr auto end_of(Range &range) noexcept(noexcept(end(range))) -> decltype(end(range)) {
    return end(range);
}

template <typename Range>
    requires(!std::is_array_v<Range>) && requires(Range &range) {
        { range.size() } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(range.size())) -> usize {
    return static_cast<usize>(range.size());
}

template <typename Range>
    requires(!std::is_array_v<Range>) && (!requires(Range &range) {
                { range.size() } -> range_size_type;
            }) && requires(Range &range) {
        { size(range) } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(size(range))) -> usize {
    return static_cast<usize>(size(range));
}

template <typename Range>
    requires(!std::is_array_v<Range>) && (!requires(Range &range) {
                { range.size() } -> range_size_type;
            }) && (!requires(Range &range) {
                { size(range) } -> range_size_type;
            }) && requires(Range &range) {
        { end_of(range) - begin_of(range) } -> range_size_type;
    }
constexpr auto size_of(Range &range) noexcept(noexcept(end_of(range) - begin_of(range))) -> usize {
    return static_cast<usize>(end_of(range) - begin_of(range));
}

} // namespace range_detail

template <typename Iter, typename Sent>
concept range_iterator_pair = !std::is_void_v<Iter> && !std::is_void_v<Sent> && requires(Iter &it, Sent &sent) {
    { it != sent } -> std::convertible_to<bool>;
    ++it;
    *it;
    requires !std::is_void_v<decltype(*it)>;
};

template <typename Range>
concept input_range =
    !std::is_void_v<Range> &&
    requires(Range &range) {
        range_detail::begin_of(range);
        range_detail::end_of(range);
    } &&
    range_iterator_pair<decltype(range_detail::begin_of(std::declval<Range &>())), decltype(range_detail::end_of(std::declval<Range &>()))>;

template <typename Range>
concept sized_range = input_range<Range> && requires(Range &range) {
    { range_detail::size_of(range) } -> std::same_as<usize>;
};

template <sized_range Range>
constexpr usize range_size(Range &range) noexcept(noexcept(range_detail::size_of(range))) {
    return range_detail::size_of(range);
}

template <typename Range>
using range_async_value_t = std::remove_cvref_t<decltype(*range_detail::begin_of(std::declval<Range &>()))>;

template <typename Range>
using normalized_range_task_t = normalized_task_t<range_async_value_t<Range>>;

template <typename Range>
concept async_range = input_range<Range> && awaitable<range_async_value_t<Range>>;

template <typename Return, usize I = 0, typename Tuple, typename F>
Return tuple_visit_at_return(usize index, Tuple &tuple, F &&f) {
    if constexpr (I < std::tuple_size_v<std::remove_reference_t<Tuple>>) {
        if (index == I) {
            return f(std::integral_constant<usize, I>{}, std::get<I>(tuple));
        }
        return tuple_visit_at_return<Return, I + 1>(index, tuple, std::forward<F>(f));
    } else {
        lighter::panic("tuple_visit_at_return index out of bounds");
    }
}

[[noreturn]] void fail_empty_when_any_range();

} // namespace lighter::detail
