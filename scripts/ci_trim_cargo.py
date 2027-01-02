#!/usr/bin/env python3
"""Leaves only the dependencies in Cargo's directories, for CI to cache.

    python3 scripts/ci_trim_cargo.py api gui

Given the directories of our workspaces, before the cache is saved, it deletes
from their target directories what Cargo makes again on every run anyway:

- our own crates. Their sources are newer than any cached build of them, as a
  checkout dates every file to when it ran;
- what other tools put there: dx's copy of the web app, with all of its data,
  and the contract suite's;

and from ~/.cargo the sources of the dependencies, which Cargo unpacks again
from the downloads beside them when it needs one.
"""

import json
import os
import re
import shutil
import subprocess
import sys
from typing import List, Set


def local_crates(workspaces: List[str]) -> Set[str]:
    """The names our crates' files have in target directories: the packages',
    and their libraries', executables' and tests'."""
    names = set()
    for workspace in workspaces:
        metadata = json.loads(
            subprocess.run(
                ["cargo", "metadata", "--no-deps", "--format-version", "1"],
                cwd=workspace,
                check=True,
                stdout=subprocess.PIPE,
            ).stdout
        )
        for package in metadata["packages"]:
            names.add(package["name"])
            names.update(target["name"] for target in package["targets"])
    return names | {name.replace("-", "_") for name in names}


def remove(path: str) -> None:
    if os.path.isdir(path) and not os.path.islink(path):
        shutil.rmtree(path)
    else:
        os.remove(path)


def trim_profile(profile: str, crates: Set[str]) -> None:
    """Trims a directory such as target/debug."""
    for entry in os.scandir(profile):
        # Beside deps/, build/ and .fingerprint/, which hold every crate, are
        # our crates' own results.
        if entry.name not in ("deps", "build", ".fingerprint"):
            if entry.name != ".cargo-lock":
                remove(entry.path)
            continue
        for item in os.scandir(entry.path):
            # As magpie-types-0123456789abcdef and libmagpie_types-....rlib.
            match = re.match(r"(lib)?(.+)-[0-9a-f]{16}(\..+)?$", item.name)
            if match and match.group(2) in crates:
                remove(item.path)


def size_mb(paths: List[str]) -> int:
    """What files take, each once however many links it has."""
    sizes = {}
    for top in paths:
        for directory, _, names in os.walk(top):
            for name in names:
                status = os.lstat(os.path.join(directory, name))
                sizes[status.st_ino] = status.st_size
    return sum(sizes.values()) // 1_000_000


def main() -> int:
    workspaces = sys.argv[1:]
    if not workspaces:
        print(__doc__, file=sys.stderr)
        return 2
    # It deletes from the home directory.
    if os.environ.get("GITHUB_ACTIONS") != "true":
        raise SystemExit("ci_trim_cargo.py is for CI")
    registry = os.path.expanduser("~/.cargo/registry")
    targets = [os.path.join(workspace, "target") for workspace in workspaces]
    before = size_mb([registry, *targets])
    crates = local_crates(workspaces)
    for target in targets:
        if not os.path.isdir(target):
            continue
        # target/debug, and target/wasm32-unknown-unknown/debug.
        profiles = {
            directory
            for directory, names, _ in os.walk(target)
            if ".fingerprint" in names
        }
        for entry in os.scandir(target):
            if entry.is_dir() and not any(
                profile == entry.path or profile.startswith(entry.path + os.sep)
                for profile in profiles
            ):
                remove(entry.path)
        for profile in profiles:
            trim_profile(profile, crates)
    shutil.rmtree(os.path.join(registry, "src"), ignore_errors=True)
    print(f"{before} MB before, {size_mb([registry, *targets])} MB after")
    return 0


if __name__ == "__main__":
    sys.exit(main())
