This is "lighter", a C++23 async infrastructure library (coroutine runtime on libuv, libcurl HTTP/SSE, UTF-8, panic) built as pure C++23 modules on [Loia](https://github.com/engrave-music/loia), Bazel 9.3.2, and `xclang 23.1.7.1` with `-fno-exceptions -fno-rtti`. It is published as a Bzlmod module in `Locietta/bazel-registry` and consumed by `lilia` and other projects.

Check `docs/dev/code-style-guide.md` and `docs/dev/compiler-workarounds.md`.

Pixi (`pixi.toml`) manages dev tools only (`bazelisk`, `python`, formatters); all C/C++ build and runtime dependencies (`loia`, `libuv`, `curl`, `nghttp2`, `zlib`, `mbedtls`) are hermetic Bzlmod modules:

- `pixi run build`: build all targets (`//:core`, `//:async`, `//:http`, tests)
- `pixi run test-all`: run all C++23 module tests
- `pixi run test-release`: run tests in release mode (`--config=release`)
- `pixi run test-sanitize`: run tests under ASan+UBSan (`--config=asan`)
- `pixi run format <paths...>`: format given files (`pixi run format-check` to verify)

Architecture rules:

- Zero `.h`/`.hpp` files and zero STL headers across library and tests. Public module interfaces (`lighter.core`, `lighter.async`, `lighter.http` and their exported partitions) compile strictly with `-nostdinc -nostdinc++`.
- Platform headers (`uv.h`, `curl/curl.h`, Windows SDK, POSIX headers) live exclusively in private C-interop modules (`lighter.internal.uv`, `lighter.internal.curl`) and `.cpp` implementation units (`-nostdinc++`).
- Versions follow semver (`0.x`: breaking changes bump the minor). To release: bump `version` in `MODULE.bazel` and `pixi.toml`, tag `vX.Y.Z`, publish the new version in `Locietta/bazel-registry`, and bump consumers.

Commit headlines follow `<type>(<scope>): <subject>`.

Working documents (reviews, audits, investigation logs, plans) are read-once reports, not project history: keep them under `docs/working/`, which ignores itself via a local `.gitignore`, and never commit them. Move anything with lasting value into code, tests or the real docs instead.
