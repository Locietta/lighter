#include <concepts>
#include <expected>
#include <optional>
#include <source_location>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <lighter/async/async.h>
#include <lighter/async/runtime/task_group.h>
#include <lighter/types.hpp>
#include <lighter/utils/panic.h>
#include <lighter/utils/source_location.h>
#include <lighter/utils/type_match.h>
#include <lighter/utils/vector.h>

import lighter.coroutine;

namespace lighter::detail {

static_assert(std::same_as<lighter::CoroutineHandle<>, std::coroutine_handle<>>);
static_assert(std::is_trivially_copyable_v<lighter::SourceLocation>);

static_assert(!is_specialization_of<std::optional, int>);
static_assert(!is_specialization_of<std::optional, void>);
static_assert(is_specialization_of<std::optional, std::optional<int>>);
static_assert(!is_specialization_of<std::optional, const std::optional<int>>);
static_assert(!is_specialization_of<std::optional, std::optional<int> &>);
static_assert(!is_specialization_of<std::optional, std::expected<int, int>>);
static_assert(is_specialization_of<std::expected, std::expected<int, int>>);

// pin the aggregation semantics the async result types depend on
static_assert(is_task_v<Task<>>);
static_assert(is_task_v<Task<int, float, Cancellation>>);
static_assert(is_task_v<const Task<int> &>);
static_assert(!is_task_v<int>);
static_assert(!is_task_v<void>);
static_assert(std::is_void_v<aggregated_channel_t<>>);
static_assert(std::is_void_v<aggregated_channel_t<void>>);
static_assert(std::is_void_v<aggregated_channel_t<void, void>>);
static_assert(std::is_void_v<aggregated_channel_t<const void, volatile void>>);
static_assert(std::same_as<aggregated_channel_t<int>, int>);
static_assert(std::same_as<aggregated_channel_t<void, int, void>, int>);
static_assert(std::same_as<aggregated_channel_t<int, int>, int>);
static_assert(std::same_as<aggregated_channel_t<std::type_identity_t<int>, int>, int>);
static_assert(std::same_as<aggregated_channel_t<int, void, float, int>, std::variant<int, float>>);
static_assert(std::same_as<aggregated_channel_t<void, double, int, void, double, float, int>, std::variant<double, int, float>>);
static_assert(std::same_as<aggregated_channel_t<std::variant<int, float>, void, std::variant<int, float>>, std::variant<int, float>>);
static_assert(std::same_as<aggregated_channel_t<const int, int>, std::variant<const int, int>>);
static_assert(std::is_void_v<aggregated_cancel_t<>>);
static_assert(std::is_void_v<aggregated_cancel_t<void, void>>);
static_assert(std::same_as<aggregated_cancel_t<Cancellation, void>, Cancellation>);
static_assert(std::same_as<aggregated_cancel_t<void, int>, std::variant<Cancellation, int>>);
static_assert(std::same_as<aggregated_cancel_t<int, void>, std::variant<int, Cancellation>>);
static_assert(std::same_as<aggregated_cancel_t<int, void, int>, std::variant<int, Cancellation>>);
static_assert(std::is_void_v<task_group_error_type_t<>>);
static_assert(std::same_as<task_group_error_type_t<int, int>, int>);
static_assert(std::same_as<task_group_error_type_t<int, float, int>, std::variant<int, float>>);

static_assert(async_range<vector<Task<int>>>);
static_assert(sized_range<vector<Task<int>>>);
static_assert(async_range<std::vector<Task<int>>>);
static_assert(sized_range<std::vector<Task<int>>>);
static_assert(async_range<std::span<Task<int>>>);
static_assert(sized_range<std::span<Task<int>>>);
static_assert(async_range<Task<int> (&)[2]>);
static_assert(sized_range<Task<int> (&)[2]>);
static_assert(!async_range<int>);
static_assert(!async_range<void>);
static_assert(!async_range<Task<int>>);
static_assert(!async_range<std::vector<int>>);

} // namespace lighter::detail

namespace adl_range_test {

struct AdlTaskRange {
    lighter::Task<int> *first = nullptr;
    lighter::Task<int> *last = nullptr;
};

inline lighter::Task<int> *begin(AdlTaskRange &range) noexcept { return range.first; }

inline lighter::Task<int> *end(AdlTaskRange &range) noexcept { return range.last; }

struct NonSizedIter {
    lighter::Task<int> *ptr = nullptr;

    lighter::Task<int> &operator*() const noexcept { return *ptr; }

    NonSizedIter &operator++() noexcept {
        ++ptr;
        return *this;
    }

    bool operator!=(const NonSizedIter &other) const noexcept { return ptr != other.ptr; }
};

struct NonSizedTaskRange {
    lighter::Task<int> *first = nullptr;
    lighter::Task<int> *last = nullptr;

    NonSizedIter begin() noexcept { return {first}; }

    NonSizedIter end() noexcept { return {last}; }
};

static_assert(lighter::detail::async_range<AdlTaskRange>);
static_assert(lighter::detail::sized_range<AdlTaskRange>);
static_assert(lighter::detail::async_range<NonSizedTaskRange>);
static_assert(!lighter::detail::sized_range<NonSizedTaskRange>);

} // namespace adl_range_test

namespace {

using namespace lighter;

/// Cancels its own group before its first suspension. The frame is live on
/// the stack while the cancel cascade reaches it, so the cascade must defer
/// to the next suspension point rather than finalize (and destroy) it here.
Task<> cancel_group_from_first_segment(TaskGroup<> &group, bool &resumed_after_cancel) {
    group.cancel();
    co_await yield();
    resumed_after_cancel = true;
}

/// Same, but one level down: the spawned child is suspended on this Task,
/// which is what makes the child look idle to the cascade.
Task<> cancel_group_from_awaited_first_segment(TaskGroup<> &group, bool &resumed_after_cancel) {
    group.cancel();
    co_await yield();
    resumed_after_cancel = true;
}

Task<> await_then_finish(TaskGroup<> &group, bool &resumed_after_cancel, bool &parent_finished) {
    co_await cancel_group_from_awaited_first_segment(group, resumed_after_cancel);
    parent_finished = true;
}

/// A spawned child that cancels the group in its first synchronous segment
/// must be cancelled at its next suspension, and join() must still settle.
Task<> spawned_child_cancels_group(bool &ok) {
    bool resumed_after_cancel = false;
    TaskGroup group(EventLoop::current());
    lighter::check(group.spawn(cancel_group_from_first_segment(group, resumed_after_cancel)), "spawn must accept the child");
    co_await group.join();
    ok = !resumed_after_cancel;
}

/// A Task awaited by a spawned child cancels the group in its first segment.
/// The cascade reaches it through the child's link and must not finalize it
/// while it is executing.
Task<> awaited_task_cancels_group(bool &ok) {
    bool resumed_after_cancel = false;
    bool parent_finished = false;
    TaskGroup group(EventLoop::current());
    lighter::check(group.spawn(await_then_finish(group, resumed_after_cancel, parent_finished)), "spawn must accept the child");
    co_await group.join();
    ok = !resumed_after_cancel && !parent_finished;
}

/// A group whose children all finish normally joins with every child complete.
Task<> children_complete(bool &ok) {
    i32 finished = 0;
    auto child = [&finished]() -> Task<> {
        co_await yield();
        ++finished;
    };
    TaskGroup group(EventLoop::current());
    lighter::check(group.spawn(child()) && group.spawn(child()) && group.spawn(child()), "spawn must accept the children");
    co_await group.join();
    ok = finished == 3;
}

Task<int> immediate(int value) { co_return value; }

Task<int> delayed(int value) {
    co_await yield();
    co_return value;
}

Task<> range_combinators(bool &ok) {
    auto empty = co_await when_all(vector<Task<int>>{});
    check(empty.empty(), "when_all of an empty range must complete immediately");

    vector<Task<int>> tasks;
    tasks.push_back(delayed(1));
    tasks.push_back(immediate(2));
    auto results = co_await when_all(std::move(tasks));
    check(results.size() == 2 && results[0] == 1 && results[1] == 2, "when_all must preserve input order");

    vector<Task<int>> race;
    race.push_back(delayed(3));
    race.push_back(immediate(4));
    auto [index, value] = co_await when_any(std::move(race));

    std::vector<Task<int>> std_tasks;
    std_tasks.push_back(immediate(10));
    std_tasks.push_back(delayed(20));
    auto std_results = co_await when_all(std::move(std_tasks));
    check(std_results.size() == 2 && std_results[0] == 10 && std_results[1] == 20, "when_all must support std::vector");

    Task<int> span_storage[2] = {delayed(30), immediate(40)};
    auto span_results = co_await when_all(std::span<Task<int>>(span_storage));
    check(span_results.size() == 2 && span_results[0] == 30 && span_results[1] == 40, "when_all must support std::span");

    Task<int> adl_storage[2] = {immediate(50), delayed(60)};
    auto adl_results = co_await when_all(adl_range_test::AdlTaskRange{adl_storage, adl_storage + 2});
    check(adl_results.size() == 2 && adl_results[0] == 50 && adl_results[1] == 60, "when_all must support ADL begin/end ranges");

    Task<int> unsized_storage[2] = {delayed(70), immediate(80)};
    auto unsized_results = co_await when_all(adl_range_test::NonSizedTaskRange{unsized_storage, unsized_storage + 2});
    check(unsized_results.size() == 2 && unsized_results[0] == 70 && unsized_results[1] == 80, "when_all must support non-sized ranges");

    ok = index == 1 && value == 4;
}

i32 run_all() {
    const auto here = SourceLocation::current();
    lighter::check(here.line > 0 && !std::string_view(here.file).empty(), "SourceLocation::current() must capture call site");
    const auto std_here = std::source_location::current();
    lighter::check(SourceLocation(std_here).line == std_here.line(), "SourceLocation must convert from std::source_location", std_here);
    const lighter::CoroutineHandle<> empty_handle{};
    const lighter::CoroutineHandle<> noop_handle = lighter::noop_coroutine();
    lighter::check(empty_handle == nullptr && noop_handle != nullptr && empty_handle != noop_handle,
                   "lighter.coroutine bridge must export coroutine handles, comparisons, and noop_coroutine");

    EventLoop loop;

    bool range_ok = false;
    bool complete_ok = false;
    bool spawned_ok = false;
    bool awaited_ok = false;

    loop.schedule(range_combinators(range_ok));
    loop.schedule(children_complete(complete_ok));
    loop.schedule(spawned_child_cancels_group(spawned_ok));
    loop.schedule(awaited_task_cancels_group(awaited_ok));
    loop.run();

    lighter::check(range_ok, "when_any must report the winning index and value");
    lighter::check(complete_ok, "every spawned child must run to completion before join() settles");
    lighter::check(spawned_ok, "a child cancelling its group in its first segment must be cancelled at its next suspension");
    lighter::check(awaited_ok, "a Task awaited by a child must survive a cancel cascade issued from its first segment");
    return 0;
}

} // namespace

i32 main() { return run_all(); }
