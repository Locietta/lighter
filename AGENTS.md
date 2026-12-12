This is "lighter", a C++ infrastructure library (coroutine runtime on libuv, libcurl HTTP, codecs, utilities). It was extracted from liminal and is consumed by liminal and lilia as an xmake package (recipe in `Locietta/xmake-repo`, `packages/l/lighter`).

The full library builds with C++26 and xmake. The runtime and HTTP client also build with C++23, xclang and Loia under Bazel, with exceptions and RTTI disabled. Check `docs/dev/code-style-guide.md` and `docs/dev/compiler-workarounds.md`.

Compiler toolchain, C dependencies and python tools are managed by pixi:

- `pixi run bazelisk test :all` (and `--config=asan`): C++23 runtime and client tests. See the README for Linux loader setup.
- `pixi run configure`: development configure
- `pixi run build`: build the project
- `pixi run format <paths...>`: format given files
- `pixi run test-all`: run all tests
- `pixi run test-remote-linux --host cachy` (and `-sanitize`): Linux and ASan/UBSan lanes on the remote host

Manage C++ dependencies in the build system for each supported target. Headers and module interfaces must remain platform-neutral; include Windows SDK and POSIX headers only from implementation units.

Versions follow semver (0.x for now: breaking changes bump the minor). Consumers pin a released version. To release: bump `version` in `pixi.toml`, tag `vX.Y.Z`, update the recipe's `add_versions` in `Locietta/xmake-repo`, and bump the consumers. Consumers can build against a local checkout with `LIGHTER_SOURCE_DIR`.

Commit headlines follow `<type>(<scope>): <subject>`.

Working documents (reviews, audits, investigation logs, plans) are read-once reports, not project history: keep them under `docs/working/`, which ignores itself via a local `.gitignore`, and never commit them. Move anything with lasting value into code, tests or the real docs instead.
