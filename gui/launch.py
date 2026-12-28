#!/usr/bin/env python3
"""Launches MAGPIE's desktop app, building it first when it needs building.

    python3 gui/launch.py                 # build if needed, then launch
    python3 gui/launch.py --debug         # a debug build of the app
    python3 gui/launch.py --rebuild       # build even if nothing changed
    python3 gui/launch.py --build-only    # build if needed, don't launch
    python3 gui/launch.py -- ARGS...      # ARGS go to the app

The app is built natively with dx (`dx build --platform linux|macos|windows`),
which builds the C engine through api/magpie-sys (`make core_lib
BUILD=gui_core`). After a successful build, a stamp beside the app records a
hash of everything the build reads: the engine's sources and Makefile, the
API crates, the app's sources, assets and manifests, and the pinned
toolchain versions. When the stamp matches and the app is there, the script
launches it without running dx or cargo at all.

What is missing is fetched or built first:
  - data/ (the board layout, the English distribution, CSW24 and NWL23):
    ./download_data.sh
  - the Rust toolchain gui/docker/Dockerfile pins (RUST_VERSION), with rustup
  - the dx CLI at the version the Dockerfile pins (DX_VERSION), with
    `cargo install dioxus-cli`
System libraries (WebKitGTK 4.1 on Linux) can't be installed without root,
so for those the script says what to install and stops.

Builds run 4 jobs at a time (cargo, make and LTO); --jobs changes that.
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

GUI = Path(__file__).resolve().parent
ROOT = GUI.parent
DOCKERFILE = GUI / "docker" / "Dockerfile"
APP_NAME = "magpiedx"
STAMP_NAME = ".launch-stamp"
STAMP_FORMAT = "1"

# What the build reads, relative to the repository. Folders are hashed
# recursively, without any target/ inside them.
INPUT_FILES = [
    "Makefile",
    "api/Cargo.toml",
    "gui/Cargo.toml",
    "gui/Cargo.lock",
    "gui/Dioxus.toml",
    "gui/build.rs",
    "gui/data-manifest.json",
    # Help ▸ Using MAGPIEdx, built into the app (components/guide.rs).
    "gui/USING_MAGPIEDX.md",
]
INPUT_DIRS = [
    "src",
    "api/magpie-client",
    "api/magpie-sys",
    "api/magpie-types",
    "gui/src",
    "gui/assets",
]
SKIPPED_DIR_NAMES = {"target", ".git", "__pycache__"}

# Data the app needs from data/ to play offline; download_data.sh brings all
# of it.
REQUIRED_DATA = [
    "layouts/standard15.txt",
    "letterdistributions/english.csv",
    "strategy/winpct_english.csv",
    "lexica/CSW24.kwg",
    "lexica/CSW24.klv2",
    # The rack value tables of their leaves, for the exact pool shift the
    # GUI plays with by default; without one a lexicon gets the linear shift.
    "lexica/CSW24.rvt",
    "lexica/NWL23.kwg",
    "lexica/NWL23.klv2",
    "lexica/NWL23.rvt",
]

DX_PLATFORMS = {"linux": "linux", "darwin": "macos", "win32": "windows"}


def say(message):
    print(f"[launch] {message}", flush=True)


def fail(message):
    print(f"[launch] {message}", file=sys.stderr, flush=True)
    sys.exit(1)


def dx_platform():
    for prefix, platform in DX_PLATFORMS.items():
        if sys.platform.startswith(prefix):
            return platform
    fail(f"No desktop build for this platform ({sys.platform}).")


def pinned_version(name):
    """An ARG the toolchain image pins, e.g. RUST_VERSION or DX_VERSION."""
    match = re.search(rf"^ARG {name}=(\S+)", DOCKERFILE.read_text(), re.MULTILINE)
    if not match:
        fail(f"{DOCKERFILE} pins no {name}.")
    return match.group(1)


def input_hash(mode, rust_version, dx_version):
    """A hash of every file the build reads, with the build's settings."""
    digest = hashlib.sha256()
    for setting in (STAMP_FORMAT, mode, dx_platform(), rust_version, dx_version):
        digest.update(setting.encode() + b"\0")
    paths = [ROOT / name for name in INPUT_FILES]
    for name in INPUT_DIRS:
        for folder, subfolders, files in os.walk(ROOT / name):
            subfolders[:] = sorted(sub for sub in subfolders if sub not in SKIPPED_DIR_NAMES)
            paths.extend(Path(folder) / file for file in files)
    for path in sorted(paths):
        digest.update(path.relative_to(ROOT).as_posix().encode() + b"\0")
        if path.is_file():
            digest.update(hashlib.sha256(path.read_bytes()).digest())
        else:
            digest.update(b"missing")
    return digest.hexdigest()


def output_dir(mode):
    return GUI / "target" / "dx" / APP_NAME / mode / dx_platform()


def find_app(mode):
    """The executable dx built, or None."""
    folder = output_dir(mode)
    if dx_platform() == "macos":
        candidates = folder.glob("*.app/Contents/MacOS/*")
    else:
        candidates = folder.glob(f"app/{APP_NAME}*")
    executables = [
        path
        for path in candidates
        if path.is_file()
        and path.suffix in ("", ".exe")
        and (os.access(path, os.X_OK) or path.suffix == ".exe")
    ]
    return max(executables, key=lambda path: path.stat().st_mtime, default=None)


def run(command, cwd=ROOT, env=None):
    say("$ " + " ".join(str(part) for part in command))
    result = subprocess.run(command, cwd=cwd, env=env)
    if result.returncode != 0:
        fail(f"Failed (exit {result.returncode}): {' '.join(str(part) for part in command)}")


def capture(command, env=None):
    try:
        result = subprocess.run(command, capture_output=True, text=True, env=env)
    except OSError:
        return None
    return result.stdout.strip() if result.returncode == 0 else None


def ensure_data():
    missing = [name for name in REQUIRED_DATA if not (ROOT / "data" / name).is_file()]
    if not missing:
        return
    say(f"data/ lacks {', '.join(missing)}; downloading it.")
    if sys.platform.startswith("win"):
        fail("Run ./download_data.sh (in Git Bash or WSL), then this script again.")
    run(["bash", str(ROOT / "download_data.sh")])
    still_missing = [name for name in REQUIRED_DATA if not (ROOT / "data" / name).is_file()]
    if still_missing:
        fail(f"download_data.sh didn't bring {', '.join(still_missing)}.")


def find_tool(name):
    """A tool on PATH or in Cargo's bin folder."""
    found = shutil.which(name)
    if found:
        return found
    cargo_home = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo"))
    for candidate in (cargo_home / "bin" / name, cargo_home / "bin" / f"{name}.exe"):
        if candidate.is_file():
            return str(candidate)
    return None


def build_env(jobs, rust_version):
    env = dict(os.environ)
    cargo_bin = Path(env.get("CARGO_HOME", Path.home() / ".cargo")) / "bin"
    env["PATH"] = str(cargo_bin) + os.pathsep + env.get("PATH", "")
    env["CARGO_BUILD_JOBS"] = str(jobs)
    # The engine's Makefile otherwise runs one job per core.
    env["MAKEFLAGS"] = f"-j{jobs}"
    if rust_version:
        env["RUSTUP_TOOLCHAIN"] = rust_version
    return env


def ensure_rust(rust_version):
    """The pinned toolchain's version, or None to use whatever cargo is."""
    rustup = find_tool("rustup")
    if not rustup:
        if not find_tool("cargo"):
            fail("No Rust toolchain. Install rustup (https://rustup.rs), then run this again.")
        say(f"No rustup; building with the default cargo, not the pinned Rust {rust_version}.")
        return None
    installed = capture([rustup, "toolchain", "list"]) or ""
    if not any(line.startswith(rust_version) for line in installed.splitlines()):
        say(f"Installing Rust {rust_version}, the version the GUI's toolchain image pins.")
        run([rustup, "toolchain", "install", rust_version, "--profile", "minimal"])
    return rust_version


def ensure_dx(dx_version, env, jobs):
    dx = find_tool("dx")
    current = capture([dx, "--version"], env=env) if dx else None
    if current and current.split()[1:2] == [dx_version]:
        return dx
    if current:
        say(f"dx is {current}; installing dioxus-cli {dx_version}, which the app's Dioxus needs.")
    else:
        say(f"No dx; installing dioxus-cli {dx_version} (several minutes, once).")
    cargo = find_tool("cargo")
    run(
        [cargo, "install", "dioxus-cli", "--version", dx_version, "--locked", "--jobs", str(jobs)],
        env=env,
    )
    dx = find_tool("dx")
    if not dx:
        fail("cargo installed dioxus-cli, but dx isn't on PATH or in Cargo's bin folder.")
    return dx


def check_system_libraries():
    if dx_platform() != "linux":
        return
    if not shutil.which("pkg-config"):
        fail("No pkg-config. Install: sudo apt install pkg-config libwebkit2gtk-4.1-dev "
             "libgtk-3-dev libxdo-dev libssl-dev librsvg2-dev clang libclang-dev")
    missing = [
        library
        for library in ("webkit2gtk-4.1", "gtk+-3.0")
        if subprocess.run(["pkg-config", "--exists", library]).returncode != 0
    ]
    if missing:
        fail(f"Missing {', '.join(missing)}. Install: sudo apt install libwebkit2gtk-4.1-dev "
             "libgtk-3-dev libxdo-dev libssl-dev librsvg2-dev clang libclang-dev")


def build(mode, jobs, rust_version, dx_version):
    check_system_libraries()
    pinned_rust = ensure_rust(rust_version)
    env = build_env(jobs, pinned_rust)
    dx = ensure_dx(dx_version, env, jobs)
    command = [dx, "build", "--platform", dx_platform()]
    if mode == "release":
        command.append("--release")
    run(command, cwd=GUI, env=env)


def launch(app, app_args):
    say(f"Launching {app.relative_to(ROOT)}")
    command = [str(app), *app_args]
    if os.name == "posix":
        os.execv(command[0], command)
    sys.exit(subprocess.call(command))


def main():
    parser = argparse.ArgumentParser(
        description="Launch MAGPIE's desktop app, building it first if anything changed.")
    parser.add_argument("--debug", action="store_true",
                        help="a debug build of the app (the engine is optimized either way)")
    parser.add_argument("--rebuild", action="store_true",
                        help="run the build even if nothing changed")
    parser.add_argument("--build-only", action="store_true", help="build if needed; don't launch")
    parser.add_argument("--jobs", "-j", type=int, default=4,
                        help="parallel jobs for cargo and make (default 4)")
    parser.add_argument("app_args", nargs="*", help="arguments for the app, after --")
    args = parser.parse_args()
    mode = "debug" if args.debug else "release"
    rust_version = pinned_version("RUST_VERSION")
    dx_version = pinned_version("DX_VERSION")

    ensure_data()

    stamp = output_dir(mode) / STAMP_NAME
    expected = input_hash(mode, rust_version, dx_version)
    app = find_app(mode)
    up_to_date = (
        app is not None
        and stamp.is_file()
        and stamp.read_text().strip() == expected
    )
    if up_to_date and not args.rebuild:
        say("Nothing changed since the last build.")
    else:
        if app is None:
            say(f"No {mode} build yet; building it.")
        elif args.rebuild:
            say("Rebuilding, as asked.")
        else:
            say("Sources changed since the last build; rebuilding.")
        build(mode, args.jobs, rust_version, dx_version)
        app = find_app(mode)
        if app is None:
            fail(f"dx finished, but no app is in {output_dir(mode)}.")
        # The hash from before the build: a file edited during the build makes
        # the next run build again.
        stamp.write_text(expected + "\n")

    if not args.build_only:
        launch(app, args.app_args)


if __name__ == "__main__":
    main()
