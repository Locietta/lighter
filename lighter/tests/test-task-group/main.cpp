#include <concepts>
#include <expected>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include <lighter/async/async.h>
#include <lighter/async/runtime/task_group.h>
#include <lighter/types.hpp>
#include <lighter/utils/panic.h>
#include <lighter/utils/type_traits.h>
#include <lighter/utils/vector.h>

namespace lighter::detail {

static_assert(!is_specialization_of<std::optional, int>);
static_assert(!is_specialization_of<std::optional, void>);
static_assert(is_specialization_of<std::optional, std::optional<int>>);
static_assert(!is_specialization_of<std::optional, const std::optional<int>>);
static_assert(!is_specialization_of<std::optional, std::optional<int> &>);
static_assert(!is_specialization_of<std::optional, std::expected<int, int>>);
static_assert(is_specialization_of<std::expected, std::expected<int, int>>);
static_assert(is_optional_v<std::optional<int>>);
static_assert(is_optional_v<const std::optional<int> &>);
static_assert(!is_optional_v<int>);
static_assert(is_expected_v<std::expected<void, int>>);
static_assert(is_expected_v<const std::expected<int, int> &&>);
static_assert(!is_expected_v<std::optional<int>>);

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

} // namespace lighter::detail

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
    ok = index == 1 && value == 4;
}

i32 run_all() {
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
