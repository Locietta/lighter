#include <string>
#include <utility>

#include <lighter/async/io/fs.h>
#include <lighter/async/io/loop.h>
#include <lighter/async/runtime/task.h>
#include <lighter/utils/fs.h>
#include <lighter/utils/panic.h>

namespace {

using namespace lighter;

Task<void, Error> exercise_directory_handle(bool &moved_from_empty, bool &assigned_from_empty, bool &closed) {
    auto source = co_await fs::opendir(".").or_fail();
    fs::DirHandle destination(std::move(source));
    moved_from_empty = !source.valid() && destination.valid();

    auto entries = co_await fs::readdir(destination).or_fail();
    (void) entries;
    fs::DirHandle assigned;
    assigned = std::move(destination);
    assigned_from_empty = !destination.valid() && assigned.valid();
    co_await fs::closedir(assigned).or_fail();
    closed = !assigned.valid();
}

int run_all() {
    const auto executable = executable_path();
    lighter::check(!executable.empty() && std::filesystem::is_regular_file(executable),
                   "executable_path must resolve the running test binary");
    lighter::check(executable_directory() == executable.parent_path(), "executable_directory must contain the running test binary");

    EventLoop loop;
    bool moved_from_empty = false;
    bool assigned_from_empty = false;
    bool closed = false;
    auto task = exercise_directory_handle(moved_from_empty, assigned_from_empty, closed);
    loop.schedule(task);
    loop.run();

    auto outcome = task.result();
    lighter::check(outcome.has_value(), "directory handle lifecycle failed");
    lighter::check(moved_from_empty, "move construction must transfer exactly one native handle");
    lighter::check(assigned_from_empty, "move assignment must transfer into an empty destination");
    lighter::check(closed, "closedir must invalidate the native handle");
    return 0;
}

} // namespace

int main() { return run_all(); }
