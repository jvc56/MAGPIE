#!/bin/sh
# Cross-builds the desktop app for Windows (D9) with llvm-mingw, whose bin/
# must be on PATH:
#
#   gui/scripts/build_windows.sh x86_64|aarch64
#
# Rust's gnullvm target, the engine compiled by the same clang (magpie-sys
# runs the Makefile with CC and AR from the variables below), and dx for the
# assets/ folder beside the exe, with windows/magpie-dioxus.rc's manifest,
# icon and version linked in, and WebView2Loader.dll, which the exe loads on
# gnu targets. Prints that folder, ready for windows/magpie-dioxus.iss.
set -eu
arch=${1:?usage: build_windows.sh x86_64|aarch64}
case "$arch" in
  x86_64|aarch64) ;;
  *) echo "build_windows.sh: x86_64 or aarch64, not $arch" >&2; exit 2 ;;
esac
target="$arch-pc-windows-gnullvm"
underscored=$(echo "$target" | tr - _)
upper=$(echo "$underscored" | tr a-z A-Z)
compiler="$arch-w64-mingw32-clang"
sysroot=$(cd "$(dirname "$(command -v "$compiler")")/../$arch-w64-mingw32" && pwd)

repo=$(cd "$(dirname "$0")/../.." && pwd)
version=$(sed -n 's/^#define MAGPIE_VERSION "\(.*\)"/\1/p' "$repo/src/impl/config.c")

rustup target add "$target" >/dev/null
export "CC_$underscored=$compiler" "AR_$underscored=llvm-ar"
target_dir=${CARGO_TARGET_DIR:-$repo/gui/target}
# A fixed folder: the linker's path is part of what cargo rebuilds for.
work="$target_dir/windows-link-$arch"
mkdir -p "$work"
"$arch-w64-mingw32-windres" -I "$repo/windows" -DMAGPIE_VERSION_TEXT="$version" \
  -DMAGPIE_VERSION_COMMAS="$(echo "$version" | tr . ,),0" \
  "$repo/windows/magpie-dioxus.rc" -o "$work/resources.o"
# The linker links the resources in. dx passes MSVC's link.exe flags for a
# release's GUI subsystem; the linker is clang, which takes the MinGW
# spelling (and finds the entry itself).
cat > "$work/link" <<LINK
#!/bin/sh
for arg do
  shift
  case "\$arg" in
    /SUBSYSTEM:*) set -- "\$@" "-Wl,--subsystem,\$(echo "\${arg#/SUBSYSTEM:}" | tr A-Z a-z)" ;;
    /ENTRY:*) ;;
    *) set -- "\$@" "\$arg" ;;
  esac
done
exec $compiler "\$@" "$work/resources.o"
LINK
chmod +x "$work/link"
export "CARGO_TARGET_${upper}_LINKER=$work/link"
# bindgen reads the engine's headers as the Windows target sees them.
export "BINDGEN_EXTRA_CLANG_ARGS_$underscored=--sysroot=$sysroot"

cd "$repo/gui"
dx build --release --platform windows --target "$target" >&2
app="$target_dir/dx/magpie-dioxus/release/windows/app"
# webview2-com-sys's build script copies Microsoft's loaders into its output.
loader_arch=x64
if [ "$arch" = aarch64 ]; then loader_arch=arm64; fi
loader=$(ls -t "$target_dir/$target"/*/build/webview2-com-sys-*/out/$loader_arch/WebView2Loader.dll | head -n 1)
cp "$loader" "$app/WebView2Loader.dll"
echo "$app"
