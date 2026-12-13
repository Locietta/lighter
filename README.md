# lighter

lighter is a small C++23 async infrastructure library built on [Loia](https://github.com/engrave-music/loia), Bazel, and xclang with `-fno-exceptions -fno-rtti`.

## What it provides

Most of it is an async runtime: C++20/23 coroutines driven by a single libuv loop,
with structured concurrency (`Task`, `TaskGroup`, `WhenAny`, `with_timeout`,
cancellation tokens) and the usual I/O on top: TCP, UDP, pipes, child
processes, files, timers, signals and terminals. There is also an async HTTP client built
with libcurl (including streaming and SSE) that shares the same async API shape,
along with UTF-8, filesystem and `check` / `panic` helpers.

The syntax-highlighting lexers that used to live here (until 0.3.x) are now a
separate library, [lilac](https://github.com/Locietta/lilac).

## Using it from another project

The public C++23 module targets are `@lighter//:core` (`lighter.core` — error,
outcome, cancellation, ring buffer, UTF-8, panic), `@lighter//:async`
(`lighter.async` — coroutine runtime, structured concurrency, libuv I/O), and
`@lighter//:http` (`lighter.http` — libcurl async HTTP client, streaming, SSE).
All public module interfaces compile strictly with `-nostdinc -nostdinc++` on
top of Loia (`loia.coroutine` and `loia::SourceLocation`).

Add the registries to your root `.bazelrc`:

```text
common --registry=https://raw.githubusercontent.com/Locietta/bazel-registry/main
common --registry=https://raw.githubusercontent.com/engrave-music/bazel-registry/main
common --registry=https://bcr.bazel.build/
```

Then declare the dependencies in your root `MODULE.bazel`:

```starlark
bazel_dep(name = "xclang", version = "23.1.7.1", dev_dependency = True)
bazel_dep(name = "loia", version = "0.23.0")
bazel_dep(name = "lighter", version = "0.6.0")
```

To test against an unreleased local checkout, add `local_path_override(module_name = "lighter", path = "../lighter")`.

Use the toolchain selection and C++ flags from [.bazelrc](.bazelrc)
in the **root** project. Build consumers with `cc_module_binary`,
`cc_module_library` or `cc_module_test` from `@loia//bazel:cc_modules.bzl`.
Compile the whole dependency graph with `-std=c++23 -fno-exceptions -fno-rtti`.

Bazel imports the C libraries from the active Pixi environment. Set
`LIGHTER_C_PREFIX` to override `CONDA_PREFIX`, for example when cross-compiling.
Supply the target's libuv and libcurl headers under `include/` and their
import or shared libraries under `lib/`. Windows also accepts a Pixi prefix
with a `Library/` subdirectory. Keep the matching DLLs on `PATH` or shared
libraries on the Linux loader path when running the binaries.

## Working on lighter itself

[.bazelversion](.bazelversion) selects Bazel 9.3.2, and Pixi provides `bazelisk`
alongside `libuv` and `libcurl`.

```powershell
pixi run build
pixi run test-all
pixi run test-release
pixi run test-sanitize
```

On Linux, run `pixi shell`, then `export LD_LIBRARY_PATH="$CONDA_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"`
and use the same Bazel tasks. The sanitizer configuration enables
ASan and UBSan. To cross-build from Windows, use `bazelisk build
--platforms=@xclang//platforms:x86_64-unknown-linux-gnu //:all` with a Linux
`LIGHTER_C_PREFIX` and run the resulting tests on Linux.

Code style is described in [docs/dev/code-style-guide.md](docs/dev/code-style-guide.md).

## License

MIT.
