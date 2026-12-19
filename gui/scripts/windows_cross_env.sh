# The environment for cross-building Rust that links the engine for Windows
# (D9) with llvm-mingw, whose bin/ must be on PATH. Sourced, after setting
# arch to x86_64 or aarch64, by build_windows.sh (the app) and by
# test-gui.yml (the contract tests):
#
#   arch=x86_64 . gui/scripts/windows_cross_env.sh
#
# Sets target (the Rust target), compiler, and, for cargo: the engine's C
# compiler and archiver (magpie-sys runs the Makefile with them), the linker,
# libunwind and the C runtime linked in (as the CLI links statically, so only
# WebView2Loader.dll ships beside the app), and the Windows headers for the
# bindings.
case "${arch:-}" in
  x86_64|aarch64) ;;
  *) echo "windows_cross_env.sh: set arch to x86_64 or aarch64, not '${arch:-}'" >&2; return 2 ;;
esac
target="$arch-pc-windows-gnullvm"
compiler="$arch-w64-mingw32-clang"
target_underscored=$(echo "$target" | tr - _)
target_upper=$(echo "$target_underscored" | tr a-z A-Z)
export "CC_$target_underscored=$compiler" "AR_$target_underscored=llvm-ar"
export "CARGO_TARGET_${target_upper}_LINKER=$compiler"
export "CARGO_TARGET_${target_upper}_RUSTFLAGS=-C target-feature=+crt-static"
export "BINDGEN_EXTRA_CLANG_ARGS_$target_underscored=--sysroot=$(cd "$(dirname "$(command -v "$compiler")")/../$arch-w64-mingw32" && pwd)"
