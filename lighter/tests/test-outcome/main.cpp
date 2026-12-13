import lighter.async;
import loia.core;
import loia.mem;
import loia.text;

namespace {

using namespace lighter;

using TestOutcome = Outcome<loia::String, int, bool>;

static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &>().value()), loia::String &>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &>().value()), const loia::String &>);
static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &&>().value()), loia::String &&>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &&>().value()), const loia::String &&>);
static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &>().error()), int &>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &>().error()), const int &>);
static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &&>().error()), int &&>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &&>().error()), const int &&>);
static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &>().cancellation()), bool &>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &>().cancellation()), const bool &>);
static_assert(loia::SameAs<decltype(loia::declval<TestOutcome &&>().cancellation()), bool &&>);
static_assert(loia::SameAs<decltype(loia::declval<const TestOutcome &&>().cancellation()), const bool &&>);

// The value-only specialization (Task<T>'s result) keeps the same contract.
using ValueOutcome = Outcome<loia::String, void, void>;

static_assert(loia::SameAs<decltype(loia::declval<ValueOutcome &>().value()), loia::String &>);
static_assert(loia::SameAs<decltype(loia::declval<const ValueOutcome &>().value()), const loia::String &>);
static_assert(loia::SameAs<decltype(loia::declval<ValueOutcome &&>().value()), loia::String &&>);
static_assert(loia::SameAs<decltype(loia::declval<const ValueOutcome &&>().value()), const loia::String &&>);
static_assert(loia::SameAs<decltype(*loia::declval<ValueOutcome &>()), loia::String &>);
static_assert(loia::SameAs<decltype(*loia::declval<ValueOutcome &&>()), loia::String &&>);

void test_value() {
    Outcome<loia::String, int, bool> outcome("value");
    lighter::check(outcome.has_value(), "value outcome has the wrong state");
    lighter::check(outcome.value() == "value", "value accessor returned the wrong value");
    lighter::check(*outcome == "value", "dereference returned the wrong value");
    lighter::check(outcome->size() == 5, "arrow returned the wrong value");
}

void test_error() {
    Outcome<loia::String, int, bool> outcome(outcome_error(42));
    lighter::check(outcome.has_error(), "error outcome has the wrong state");
    lighter::check(outcome.error() == 42, "error accessor returned the wrong error");
}

void test_cancellation() {
    Outcome<loia::String, int, bool> outcome(outcome_cancel(true));
    lighter::check(outcome.is_cancelled(), "cancelled outcome has the wrong state");
    lighter::check(outcome.cancellation(), "cancellation accessor returned the wrong value");
}

void test_value_only_move_only() {
    Outcome<loia::Box<int>, void, void> outcome(loia::make_box<int>(7));
    lighter::check(*outcome.value() == 7, "lvalue access must not move the value out");
    lighter::check(outcome.value().get() != nullptr, "lvalue access left the value in place");
    lighter::check(*outcome->get() == 7, "arrow must reach the stored value");
    auto moved = loia::move(outcome).value();
    lighter::check(moved.get() && *moved == 7, "rvalue access must move the value out");
}

Task<loia::Box<int>> make_box(int value) { co_return loia::make_box<int>(value); }

Task<> await_box(int &seen) {
    auto box = co_await make_box(41);
    seen = *box + 1;
}

/// Awaiting a Task<T> with no error channel must move T, so move-only
/// results such as loia::Box (or lighter::Tcp) compile.
void test_task_move_only_result() {
    int seen = 0;
    auto task = await_box(seen);
    auto boxed = make_box(5);
    EventLoop loop;
    loop.schedule(task);
    loop.schedule(boxed);
    loop.run();
    lighter::check(seen == 42, "awaited move-only result has the wrong value");
    auto result = boxed.result();
    lighter::check(result.get() && *result == 5, "Task::result must move a move-only value out");
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 1 && loia::StrView(argv[1]) == "--violate") {
        TestOutcome outcome(outcome_error(42));
        (void) outcome.value();
        return 1;
    }

    test_value();
    test_error();
    test_cancellation();
    test_value_only_move_only();
    test_task_move_only_result();
    return 0;
}
