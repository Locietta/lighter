# lighter

lighter is a small C++ infra library that I use for my personal projects.

## What it provides

Most of it is an async runtime: C++20 coroutines driven by a single libuv loop,
with structured concurrency (`Task`, `TaskGroup`, `WhenAny`, `with_timeout`,
cancellation tokens) and the usual I/O on top: TCP, UDP, pipes, child
processes, files, timers, signals and terminals. There is also a small HTTP client built
with libcurl which also shares the same async api shape.

Besides the async runtime, lighter also provides other utilities that can be useful for various purposes:

- serialization for JSON, JSONL with [glaze](https://github.com/stephenberry/glaze)
- UTF-8 and iconv utilities
- small containers and helpers (`small_vector`, `flat_map`, `check` / `panic`)

The syntax-highlighting lexers that used to live here (until 0.3.x) are now a
separate library, [lilac](https://github.com/Locietta/lilac).

## Using it from another project

### Bazel and xclang (C++23)

The public `@lighter//:async` target contains the coroutine runtime, libuv I/O,
UTF-8 and filesystem helpers. `@lighter//:http` adds the libcurl client,
streaming and SSE. The server, Glaze JSON helpers, iconv codecs and standalone
reflection utilities still require the full xmake build.

To try a local checkout, add these dependencies to the consuming project's
`MODULE.bazel` and adjust the relative path.

```starlark
bazel_dep(name = "xclang", version = "23.1.6.1", dev_dependency = True)
bazel_dep(name = "loia", version = "0.21.0")
bazel_dep(name = "lighter")
local_path_override(module_name = "lighter", path = "../lighter")
```

Use the registries, toolchain selection and C++ flags in [.bazelrc](.bazelrc)
in the **root** project. Build consumers with `cc_module_binary`,
`cc_module_library` or `cc_module_test` from `@loia//bazel:cc_modules.bzl`.
Lighter still exposes headers. They import Loia modules for borrowed and
move-only callbacks and the vectors used by range combinators. Compile the
whole dependency graph with `-std=c++23 -fno-exceptions -fno-rtti`. Exception
support changes the layout of coroutine nodes.

Bazel imports the C libraries from the active Pixi environment. Set
`LIGHTER_C_PREFIX` to override `CONDA_PREFIX`, for example when cross-compiling.
Supply the target's libuv and libcurl headers under `include/` and their
import or shared libraries under `lib/`. Windows also accepts a Pixi prefix
with a `Library/` subdirectory. Keep the matching DLLs on `PATH` or shared
libraries on the Linux loader path when running the binaries.

### xmake (C++26)

An xmake package for lighter is available in my xmake package repo ([Locietta/xmake-repo](https://github.com/Locietta/xmake-repo)).
Use the package just like any other xmake package after adding the custom repository:

```lua
-- add a custom xmake package repo
add_repositories("Locietta git@github.com:Locietta/xmake-repo.git")
-- (Or add the xmake repo as git submodule and then add it from the local path as what we do in this repo.)

add_requires("lighter 0.4.0")

target("app")
    add_packages("lighter")
```

The full library uses GCC 16 with `-freflection -fcontracts`, including
MinGW GCC on Windows.

## Working on lighter itself

Install Bazelisk separately. [.bazelversion](.bazelversion) selects Bazel
9.3.2. For the C++23 targets on Windows, run the following from this checkout.

```powershell
pixi run bazelisk test :all
pixi run bazelisk test --config=release :all
pixi run bazelisk test --config=asan :all
```

On Linux, run `pixi shell`, then `export LD_LIBRARY_PATH="$CONDA_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"`
and use the same `bazelisk test` commands. The sanitizer configuration enables
ASan and UBSan. To cross-build from Windows, use `bazelisk build
--platforms=@xclang//platforms:x86_64-unknown-linux-gnu :all` with a Linux
`LIGHTER_C_PREFIX` and run the resulting tests on Linux.

For the full GCC suite, run the following.

```powershell
pixi run configure     # releasedbg, which is what we develop and test with
pixi run build
pixi run test-all
```

To run the same tests on a Linux machine you can reach over SSH, use
`pixi run test-remote-linux --host <host>`. Add `-sanitize` to the task name
(`test-remote-linux-sanitize`) for an ASan/UBSan build.

Code style is described in [docs/dev/code-style-guide.md](docs/dev/code-style-guide.md).
Toolchain differences are documented in
[docs/dev/compiler-workarounds.md](docs/dev/compiler-workarounds.md).

If you are changing lighter and a consumer at the same time, you don't need
to publish a release to try it out. Point the package at your local checkout
and rebuild it:

```powershell
$env:LIGHTER_SOURCE_DIR = "D:\.Project\lighter"
pixi run xmake require -f -y lighter
pixi run build
```

Unset the variable when you're done.

## License

MIT.
