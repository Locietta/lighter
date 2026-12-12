"""Import the C ABI libraries supplied by the active Pixi environment."""

def _native_deps(ctx):
    prefix = ctx.getenv("LIGHTER_C_PREFIX") or ctx.getenv("CONDA_PREFIX")
    if not prefix:
        fail("Run Bazel in the Pixi environment or set LIGHTER_C_PREFIX to a target prefix containing include/ and lib/.")
    root = ctx.path(prefix)
    if root.get_child("Library/include/uv.h").exists:
        root = root.get_child("Library")
    for path in ["include/uv.h", "include/uv", "include/curl"]:
        ctx.symlink(root.get_child(path), path)
    windows = root.get_child("lib/uv.lib").exists
    for lib in (["uv.lib", "libcurl.lib"] if windows else ["libuv.so", "libcurl.so"]):
        ctx.symlink(root.get_child("lib/" + lib), "lib/" + lib)
    ctx.symlink(ctx.attr.build_file, "BUILD.bazel")

native_deps = repository_rule(
    implementation = _native_deps,
    attrs = {"build_file": attr.label(default = "//bazel:native.BUILD.bazel")},
    local = True,
)
