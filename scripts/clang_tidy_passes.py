#!/usr/bin/env python3
"""Runs clang-tidy on one file, unless it passed before with the same input.

    passes=clang_tidy_passes/default
    export CLANG_TIDY_ID=$(python3 scripts/clang_tidy_passes.py identify clang-tidy-18)
    python3 scripts/clang_tidy_passes.py run "$passes" "$passes.new" \\
        clang-tidy-18 src/a.c -checks=... -- -std=c99

tidy.sh calls it for every file when CLANG_TIDY_PASSES names a directory, as it
does in CI, which keeps that directory from run to run.

A list of passes holds a line for each file that clang-tidy found nothing in: a
hash of everything the verdict depends on, and the file's name. `run` looks the
hash up in the first list; when it isn't there, it runs the command. Either way
it adds a pass to the second list, which tidy.sh then puts before the first.
Findings are never kept: such a file is checked, and reported, every time.

The hash covers:
- clang-tidy itself, with the LLVM libraries it loads (`identify`);
- the whole command: the checks, the header filter and the compiler's flags;
- the file and every header it includes, the system's too, byte for byte, with
  their paths. Comments count (NOLINT), and so do lines that #if leaves out;
- the file as preprocessed, with its macros, for what else can decide that, as a
  header that __has_include looks for;
- any .clang-tidy above the file, this script and tidy.sh.

When a hash can't be made, because clang is missing or the file doesn't compile,
clang-tidy runs and nothing is kept.

Delete the directory to have every file checked again.
"""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from typing import List, Optional

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# What decides how clang-tidy is run and what counts as a pass.
SCRIPTS = (os.path.abspath(__file__), os.path.join(REPO_ROOT, "tidy.sh"))
# As in tidy.sh, which fails on these whatever clang-tidy's exit code was.
FINDING = re.compile(rb"warning:|error:")


def file_digest(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def clang_beside(clang_tidy: str) -> Optional[str]:
    """The clang of clang-tidy's own LLVM, which reads headers as it does."""
    found = shutil.which(clang_tidy)
    if found is None:
        return None
    clang = os.path.join(os.path.dirname(os.path.realpath(found)), "clang")
    return clang if os.access(clang, os.X_OK) else None


def identify(clang_tidy: str) -> str:
    """A hash of clang-tidy, its clang and the LLVM libraries they load. Once a
    run, as they are large."""
    clang = clang_beside(clang_tidy)
    if clang is None:
        raise SystemExit(f"there is no clang beside {clang_tidy}")
    binaries = {os.path.realpath(shutil.which(clang_tidy) or ""), os.path.realpath(clang)}
    if shutil.which("ldd"):
        for binary in sorted(binaries):
            libraries = subprocess.run(
                ["ldd", binary], check=True, capture_output=True, text=True
            ).stdout
            binaries.update(
                os.path.realpath(path)
                for path in re.findall(r"=> (/\S+)", libraries)
                if re.search(r"clang|LLVM", path)
            )
    digest = hashlib.sha256()
    for binary in sorted(binaries):
        digest.update(f"{binary} {file_digest(binary)}\n".encode())
    return digest.hexdigest()


def included_files(dependencies: str) -> List[str]:
    """The files that a make rule, as clang writes it, depends on."""
    with open(dependencies, encoding="utf-8") as file:
        rule = file.read().replace("\\\n", " ")
    names = re.findall(r"(?:\\.|[^\s\\])+", rule.split(":", 1)[1])
    return [re.sub(r"\\(.)", r"\1", name).replace("$$", "$") for name in names]


def configurations(source: str) -> List[str]:
    """Every .clang-tidy that could apply to a file."""
    found = []
    directory = os.path.dirname(os.path.abspath(source))
    while True:
        path = os.path.join(directory, ".clang-tidy")
        if os.path.exists(path):
            found.append(path)
        parent = os.path.dirname(directory)
        if parent == directory:
            return found
        directory = parent


def input_hash(command: List[str]) -> Optional[str]:
    """The hash of what clang-tidy's verdict depends on, or None."""
    tool = os.environ.get("CLANG_TIDY_ID")
    clang = clang_beside(command[0])
    if not tool or clang is None or "--" not in command:
        return None
    source = command[1]
    flags = command[command.index("--") + 1 :]
    with tempfile.TemporaryDirectory() as directory:
        dependencies = os.path.join(directory, "dependencies")
        preprocessed = subprocess.run(
            # clang-tidy defines __clang_analyzer__ too.
            [clang, *flags, "-D__clang_analyzer__=1", "-E", "-dD"]
            + ["-MD", "-MT", "rule", "-MF", dependencies, source],
            check=False,
            capture_output=True,
        )
        if preprocessed.returncode != 0:
            return None
        files = included_files(dependencies)
    if source not in files:
        return None
    digest = hashlib.sha256()
    digest.update(repr((tool, command)).encode())
    digest.update(hashlib.sha256(preprocessed.stdout).digest())
    digest.update(hashlib.sha256(preprocessed.stderr).digest())
    for path in [*files, *configurations(source), *SCRIPTS]:
        digest.update(f"{path} {file_digest(path)}\n".encode())
    return digest.hexdigest()


def run(passes: str, new_passes: str, command: List[str]) -> int:
    key = input_hash(command)
    line = f"{key} {command[1]}\n"
    passed = False
    if key is not None and os.path.exists(passes):
        with open(passes, encoding="utf-8") as file:
            passed = line in file.readlines()
    if not passed:
        result = subprocess.run(
            command, check=False, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        )
        sys.stdout.buffer.write(result.stdout)
        sys.stdout.flush()
        if key is None or result.returncode != 0 or FINDING.search(result.stdout):
            return result.returncode
        # A file that was edited meanwhile passed as we don't know what.
        if input_hash(command) != key:
            return 0
    # One write of a short line to the end of a file, which those of the other
    # files' processes can't split.
    with open(new_passes, "a", encoding="utf-8") as file:
        file.write(line)
    return 0


def main() -> int:
    arguments = sys.argv[1:]
    if len(arguments) == 2 and arguments[0] == "identify":
        print(identify(arguments[1]))
        return 0
    if len(arguments) >= 5 and arguments[0] == "run":
        return run(arguments[1], arguments[2], arguments[3:])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
