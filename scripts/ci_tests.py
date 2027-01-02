#!/usr/bin/env python3
"""Runs CI's unit tests, several at a time.

    python3 scripts/ci_tests.py run release bin/magpie_test
    python3 scripts/ci_tests.py run sanitize bin/magpie_test --shard 2/3
    python3 scripts/ci_tests.py run windows bin/magpie_test.exe --scope pull-request
    python3 scripts/ci_tests.py check
    python3 scripts/ci_tests.py list

`run` runs every test of a suite, each in a process of its own, the slowest
first, and a few at a time. A suite is the tests of one of test/test.c's
tables, so a new test is in it without being named here. SUITES below names
the tests a suite adds or leaves out, and those it runs only on main and by
hand, not on pull requests. --scope says which of these is running, or the
environment's CI_TESTS_SCOPE; without either, every test of the suite runs.

Each process has a directory of its own, where what it writes is out of the
others' way, with its own copy of testdata/. The files of data/ are hard links
there, and the run fails if a test wrote into one, which all share. Each test's
output is printed in one piece when it ends.

`check` checks the names below against test/test.c and that the shards miss no
test; `list` prints which tests each suite runs, and where.
"""

import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from typing import Dict, List, NamedTuple, Optional, Sequence, Tuple

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEST_SOURCE = os.path.join(REPO_ROOT, "test", "test.c")
# What the tests read, relative to the directory they run in. data/ holds
# gigabytes, which no test should write over, so its files are shared. Tests do
# write over files in testdata/, so each process gets copies of the rest.
SHARED_DIRECTORY = "data"
COPIED_DIRECTORIES = ("testdata", "test", "notes")

# What a test that its suite's `seconds` doesn't name is taken to last.
DEFAULT_SECONDS = 2
# The longest that a test may take to run on a draft pull request.
DRAFT_SECONDS = 15
# How long one test may take before it is stopped and has failed.
TIMEOUT_SECONDS = 40 * 60
# How often to say what is running.
HEARTBEAT_SECONDS = 60

SCOPES = ("everything", "pull-request", "draft")


class Suite(NamedTuple):
    # The table in test/test.c that holds the suite's tests.
    table: str
    # Tests to run that the table leaves out.
    also: Tuple[str, ...] = ()
    # Tests of the table that the suite never runs.
    never: Tuple[str, ...] = ()
    # Tests that run on main and by hand, but not on pull requests: slow ones
    # that pull requests run elsewhere, in the release suite or a part of it.
    only_main: Tuple[str, ...] = ()
    # The tests that take long, in seconds on a CI runner that runs nothing
    # else, to start the slowest first and to balance the shards. Only the
    # speed of a run depends on it, and what a draft leaves out.
    seconds: Dict[str, float] = {}


SUITES: Dict[str, Suite] = {
    # Every test runs here on every pull request.
    "release": Suite(
        "test_table",
        also=("pegpoll", "analyze_sim"),
        seconds={
            "playchooser": 111,
            "peg": 100,
            "contributeplayers": 76,
            "infer": 45,
            "enginedispatch": 20,
            "autoplay": 32,
            "rlamc": 30,
            "analyze_sim": 25,
            "censusrollout": 20,
            "contribute": 17,
            "endgamerack": 25,
            "endgame": 13,
            "bai": 11,
            "sim": 11,
            "census": 10,
            "command": 9,
            "pegadjust": 8,
            "config": 6,
            "datafetch": 6,
            "poolshift": 6,
            "rolloutwmp": 6,
            "apsolvers": 5,
            "pegpoll": 5,
        },
    ),
    "sanitize": Suite(
        "test_table",
        also=(
            "pegpoll",
            "analyze_sim",
            "simdetigp",
            "endgameinject",
            "ap_default",
            "ap_rest",
            "ap_wmp",
        ),
        never=(
            # ap_default, ap_rest and ap_wmp are its parts.
            "autoplay",
            # Minutes of brute force, which rack-size-sanitize does once.
            "endgamerack",
            # They check what gets done within a time limit, which is too short
            # with sanitizers.
            "peg",
            "playchooser",
        ),
        only_main=(
            "analyze_sim",
            "ap_wmp",
            "apsolvers",
            "bestsmall",
            "census",
            "censusrollout",
            "contributeplayers",
            "enginedispatch",
            "lamc",
            "movebudget",
            "openingbook",
            "passinfer",
            "peg_embedding",
            "pegadjust",
            "poolshift",
            "racksize",
            "rlamc",
            "rolloutwmp",
            "woadwage",
        ),
        seconds={
            "contributeplayers": 507,
            "rlamc": 376,
            "analyze_sim": 192,
            "infer": 165,
            "ap_wmp": 143,
            "contribute": 124,
            "enginedispatch": 99,
            "censusrollout": 97,
            "sim": 94,
            "peg_embedding": 87,
            "endgame": 68,
            "openingbook": 67,
            "pateval": 62,
            "apsolvers": 55,
            "pegadjust": 55,
            "census": 50,
            "pat": 50,
            "rolloutwmp": 50,
            "poolshift": 46,
            "lamc": 43,
            "eldar_v": 42,
            "config": 41,
            "movebudget": 36,
            "racksize": 33,
            "passinfer": 32,
            "movegen": 26,
            "bestsmall": 20,
            "woadwage": 20,
            "ap_rest": 19,
            "wmp": 18,
            "bai": 17,
            "bingoodds": 17,
            "pegweights": 17,
            "wordprune": 17,
            "command": 16,
            "endgamesharelexica": 13,
            "pegfit": 11,
            "rvt": 11,
            "wmg": 11,
            "cmdapi": 9,
            "endgamefirstwinprobe": 9,
            "gameplay": 9,
        },
    ),
    # Pull requests keep the tests of what differs on Windows: files and paths,
    # text mode, threads, time and processes. What they leave out is the
    # engine's arithmetic.
    "windows": Suite(
        "test_table",
        # The part of autoplay that reads and writes files.
        also=("ap_rest",),
        only_main=(
            "autoplay",
            "census",
            "censusrollout",
            "contributeplayers",
            "endgamerack",
            "infer",
            "lamc",
            "movebudget",
            "pat",
            "peg",
            "playchooser",
            "poolshift",
            "rlamc",
            "rolloutwmp",
        ),
        seconds={
            "peg": 139,
            "playchooser": 126,
            "contributeplayers": 102,
            "rlamc": 46,
            "enginedispatch": 24,
            "infer": 60,
            "autoplay": 40,
            "censusrollout": 25,
            "contribute": 20,
            "endgamerack": 20,
            "sim": 18,
            "endgame": 17,
            "datafetch": 16,
            "bai": 12,
            "census": 12,
            "config": 11,
            "command": 10,
            "lamc": 10,
            "poolshift": 10,
            "rolloutwmp": 9,
            "movebudget": 7,
            "pat": 7,
        },
    ),
    # The 21x21 build's, and its tests with sanitizers.
    "super": Suite(
        "super_test_table",
        seconds={"censusrollout": 57, "census": 20, "endgamerack": 20},
    ),
    "super-sanitize": Suite(
        "super_test_table",
        never=("endgamerack",),
        only_main=("censusrollout",),
        seconds={"censusrollout": 240, "census": 109},
    ),
    # Those of the builds whose RACK_SIZE is not 7.
    "rack-size": Suite(
        "rack_size_test_table", seconds={"endgamerack": 22, "rvt": 10}
    ),
    "rack-size-sanitize": Suite(
        "rack_size_test_table",
        only_main=("endgamerack",),
        seconds={"endgamerack": 300, "rvt": 32},
    ),
    # A BIG=1 build's, by hand (test-big.yml). It refuses to contribute.
    "big": Suite("test_table", never=("contribute", "contributeplayers")),
}

# How many of the runner's cores a test keeps busy, for those that use more
# than one: how much it weighs in its shard. Each counts as one of the --jobs
# all the same, as the system shares the cores out better than keeping some
# free does.
CORES: Dict[str, float] = {
    "ap_rest": 2,
    "ap_wmp": 4,
    "apsolvers": 3,
    "autoplay": 3.5,
    "census": 1.8,
    "eldar_v": 4,
    "endgame": 1.5,
    "endgameinject": 3,
    "enginedispatch": 2.2,
    "peg": 1.8,
    "peg_embedding": 3,
    "pegpoll": 3,
    "playchooser": 1.5,
    "rlamc": 1.6,
    "rolloutwmp": 1.5,
    "sim": 1.5,
    "simdetigp": 3,
}


def table_tests(table: str) -> List[str]:
    """The names in one of test/test.c's tables."""
    with open(TEST_SOURCE, encoding="utf-8") as file:
        source = file.read()
    match = re.search(
        r"^static (?:const )?TestEntry " + table + r"\[\] = \{$(.*?)^\};$",
        source,
        re.MULTILINE | re.DOTALL,
    )
    if match is None:
        raise SystemExit(f"test/test.c has no table {table}")
    names = re.findall(r'\{\s*"([^"]+)"\s*,', match.group(1))
    if not names:
        raise SystemExit(f"test/test.c's {table} has no tests")
    return names


def suite_tests(suite_name: str, scope: str) -> List[str]:
    suite = SUITES[suite_name]
    left_out = set(suite.never)
    if scope != "everything":
        left_out.update(suite.only_main)
    tests = [
        name
        for name in [*table_tests(suite.table), *suite.also]
        if name not in left_out
    ]
    if scope == "draft":
        tests = [
            name
            for name in tests
            if expected_seconds(suite_name, name) <= DRAFT_SECONDS
        ]
    return tests


def expected_seconds(suite_name: str, test: str) -> float:
    return SUITES[suite_name].seconds.get(test, DEFAULT_SECONDS)


def slowest_first(suite_name: str, tests: Sequence[str]) -> List[str]:
    return sorted(tests, key=lambda test: -expected_seconds(suite_name, test))


def shard_tests(
    suite_name: str, tests: Sequence[str], shard: int, shards: int
) -> List[str]:
    """The tests of one of `shards` shards, from 1: each test, slowest first,
    goes to the shard with the least to do so far."""
    loads = [0.0] * shards
    mine = []
    for test in slowest_first(suite_name, tests):
        least = loads.index(min(loads))
        loads[least] += expected_seconds(suite_name, test) * CORES.get(test, 1)
        if least == shard - 1:
            mine.append(test)
    return mine


class Result(NamedTuple):
    test: str
    exit_code: int
    timed_out: bool
    seconds: float
    # Processor time and peak memory, where the platform gives them.
    cpu_seconds: Optional[float]
    peak_mb: Optional[float]


class Directories:
    """A directory for each test that runs at the same time as others, used
    again by the next, which finds it as the first did."""

    def __init__(self, root: str) -> None:
        self.root = root
        self.free: List[str] = []
        self.count = 0
        # What tells whether a test changed a file of a directory, by its path.
        self.contents: Dict[str, Dict[str, Tuple[int, int, int]]] = {}
        self.originals = self.stat_originals()

    @staticmethod
    def files_in(name: str) -> List[Tuple[str, str]]:
        """The path of each file in one of the repository's directories, from
        the repository's root, and the real file's."""
        top = os.path.join(REPO_ROOT, name)
        if not os.path.isdir(top):
            raise SystemExit(f"{top} is missing: run ./download_data.sh")
        files = []
        for directory, _, filenames in os.walk(top, followlinks=True):
            for filename in filenames:
                path = os.path.join(directory, filename)
                files.append((os.path.relpath(path, REPO_ROOT), os.path.realpath(path)))
        return files

    def stat_originals(self) -> Dict[str, Tuple[int, int]]:
        found = {}
        for relative_path, real_path in self.files_in(SHARED_DIRECTORY):
            status = os.stat(real_path)
            found[relative_path] = (status.st_mtime_ns, status.st_size)
        return found

    def written_originals(self) -> List[str]:
        """The shared files that a test wrote over."""
        now = self.stat_originals()
        written = [path for path, old in self.originals.items() if now.get(path) != old]
        self.originals = now
        return sorted(written)

    def take(self) -> str:
        while self.free:
            directory = self.free.pop()
            try:
                self.clean(directory)
                return directory
            except OSError as error:
                # Such as a file that Windows still holds open.
                print(f"Not using {directory} again: {error}", flush=True)
        self.count += 1
        directory = os.path.join(self.root, str(self.count))
        os.makedirs(os.path.join(directory, "tmp"))
        contents = {}
        for name in (SHARED_DIRECTORY, *COPIED_DIRECTORIES):
            os.makedirs(os.path.join(directory, name))
            for relative_path, real_path in self.files_in(name):
                path = os.path.join(directory, relative_path)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                contents[relative_path] = self.put(relative_path, real_path, path)
        self.contents[directory] = contents
        return directory

    @staticmethod
    def stamp(path: str) -> Tuple[int, int, int]:
        status = os.lstat(path)
        return status.st_ino, status.st_mtime_ns, status.st_size

    def put(
        self, relative_path: str, real_path: str, path: str
    ) -> Tuple[int, int, int]:
        if relative_path.split(os.sep)[0] == SHARED_DIRECTORY:
            os.link(real_path, path)
        else:
            shutil.copyfile(real_path, path)
        return self.stamp(path)

    def clean(self, directory: str) -> None:
        """Deletes what a test added, and puts back what it changed or
        deleted, so that no test's result depends on which ran before it."""
        contents = self.contents[directory]
        unchanged = set()
        for parent, names, filenames in os.walk(directory, topdown=False):
            for name in [*filenames, *names]:
                path = os.path.join(parent, name)
                relative_path = os.path.relpath(path, directory)
                if os.path.isdir(path) and not os.path.islink(path):
                    if not os.listdir(path):
                        os.rmdir(path)
                elif contents.get(relative_path) == self.stamp(path):
                    unchanged.add(relative_path)
                else:
                    os.remove(path)
        os.makedirs(os.path.join(directory, "tmp"))
        for name in (SHARED_DIRECTORY, *COPIED_DIRECTORIES):
            os.makedirs(os.path.join(directory, name), exist_ok=True)
        for relative_path in contents.keys() - unchanged:
            path = os.path.join(directory, relative_path)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            real_path = os.path.realpath(os.path.join(REPO_ROOT, relative_path))
            contents[relative_path] = self.put(relative_path, real_path, path)

    def give_back(self, directory: str) -> None:
        self.free.append(directory)


class Runner:
    def __init__(
        self, suite_name: str, command: Sequence[str], jobs: int, root: str
    ) -> None:
        self.suite_name = suite_name
        self.command = command
        self.jobs = jobs
        self.directories = Directories(root)
        self.changed = threading.Condition()
        self.running: Dict[str, Tuple[subprocess.Popen, float]] = {}
        self.results: List[Result] = []
        self.shared_writes: List[str] = []
        self.error: Optional[Exception] = None

    def start(self, test: str) -> None:
        directory = self.directories.take()
        output_path = os.path.join(directory, "output.txt")
        temporary = os.path.join(directory, "tmp")
        with open(output_path, "wb") as output:
            process = subprocess.Popen(
                [*self.command, test],
                cwd=directory,
                env=dict(os.environ, TMPDIR=temporary, TMP=temporary, TEMP=temporary),
                stdin=subprocess.DEVNULL,
                stdout=output,
                stderr=subprocess.STDOUT,
            )
        self.running[test] = (process, time.monotonic())
        threading.Thread(
            target=self.wait_for, args=(test, directory, output_path), daemon=True
        ).start()

    def wait_for(self, test: str, directory: str, output_path: str) -> None:
        try:
            self.finish(test, directory, output_path)
        except Exception as error:  # run() must not wait for a dead thread.
            with self.changed:
                self.error = error
                self.changed.notify_all()

    def finish(self, test: str, directory: str, output_path: str) -> None:
        """Waits for a running test and prints what it wrote."""
        process, started = self.running[test]
        timed_out = threading.Event()

        def stop() -> None:
            timed_out.set()
            process.kill()

        timer = threading.Timer(TIMEOUT_SECONDS, stop)
        timer.start()
        cpu_seconds = peak_mb = None
        if hasattr(os, "wait4"):
            _, status, usage = os.wait4(process.pid, 0)
            process.returncode = os.waitstatus_to_exitcode(status)
            cpu_seconds = usage.ru_utime + usage.ru_stime
            # In KB, but on macOS in bytes.
            peak_mb = usage.ru_maxrss / (1e6 if sys.platform == "darwin" else 1e3)
        else:
            process.wait()
        timer.cancel()
        result = Result(
            test,
            process.returncode,
            timed_out.is_set(),
            time.monotonic() - started,
            cpu_seconds,
            peak_mb,
        )
        with self.changed:
            del self.running[test]
            self.results.append(result)
            self.print_result(result, output_path)
            written = self.directories.written_originals()
            if written:
                tests = " or ".join([test, *self.running])
                message = (
                    f"{tests} wrote into {', '.join(written)}, which every test"
                    " shares: write to testdata/ or a temporary directory instead"
                )
                print(f"::error::{message}", flush=True)
                self.shared_writes.append(message)
            self.directories.give_back(directory)
            self.changed.notify_all()

    def print_result(self, result: Result, output_path: str) -> None:
        # A failed test's output is not folded away.
        failed = result.exit_code != 0
        if not failed:
            print(f"::group::{result.test}: {describe(result)}", flush=True)
        else:
            print(f"==== {result.test} FAILED: {describe(result)}", flush=True)
        with open(output_path, "rb") as file:
            output = file.read()
        sys.stdout.buffer.write(output)
        print(flush=True)
        if not failed:
            print("::endgroup::", flush=True)
        else:
            print(f"::error::{result.test} failed: {describe(result)}", flush=True)
            if os.environ.get("GITHUB_ACTIONS") and b"not found for data type" in output:
                print("CI has only the lexica that scripts/ci_data.sh names", flush=True)

    def run(self, tests: Sequence[str]) -> bool:
        """Runs the tests and returns whether all passed."""
        waiting = slowest_first(self.suite_name, tests)
        last_heartbeat = time.monotonic()
        with self.changed:
            try:
                while waiting or self.running:
                    if self.error:
                        raise self.error
                    if waiting and len(self.running) < self.jobs:
                        self.start(waiting.pop(0))
                        continue
                    self.changed.wait(HEARTBEAT_SECONDS)
                    if time.monotonic() - last_heartbeat >= HEARTBEAT_SECONDS:
                        last_heartbeat = time.monotonic()
                        self.print_progress(len(waiting))
            finally:
                for process, _ in self.running.values():
                    process.kill()
        return not self.shared_writes and all(
            result.exit_code == 0 for result in self.results
        )

    def print_progress(self, waiting: int) -> None:
        running = ", ".join(
            f"{test} ({time.monotonic() - started:.0f} s)"
            for test, (_, started) in self.running.items()
        )
        print(
            f"{len(self.results)} tests done, {waiting} waiting, running: {running}",
            flush=True,
        )


def describe(result: Result) -> str:
    text = f"{result.seconds:.1f} s"
    if result.cpu_seconds is not None and result.seconds >= 1:
        text += f" on {result.cpu_seconds / result.seconds:.1f} cores"
    if result.peak_mb is not None:
        text += f", {result.peak_mb:.0f} MB"
    if result.timed_out:
        return f"stopped after {text}"
    if result.exit_code < 0:
        try:
            return f"{signal.Signals(-result.exit_code).name} after {text}"
        except ValueError:
            pass
    if result.exit_code != 0:
        return f"exit code {result.exit_code} after {text}"
    return text


def report(runner: Runner, title: str, wall_seconds: float) -> None:
    """Every test's time, in the log, and the slow and failed ones in the
    job's summary."""
    results = sorted(runner.results, key=lambda result: -result.seconds)
    total = sum(result.seconds for result in results)
    headline = (
        f"{title}: {len(results)} tests in {wall_seconds:.0f} s"
        f" ({total:.0f} s one after another)"
    )
    print(headline)
    for result in results:
        mark = "FAILED " if result.exit_code != 0 else ""
        print(f"  {mark}{result.test}: {describe(result)}")
    for message in runner.shared_writes:
        print(f"  FAILED {message}")
    sys.stdout.flush()
    summary_path = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary_path:
        failures = [result for result in results if result.exit_code != 0]
        with open(summary_path, "a", encoding="utf-8") as summary:
            summary.write(f"### {headline}\n\n")
            for result in failures:
                summary.write(f"- FAILED `{result.test}`: {describe(result)}\n")
            for message in runner.shared_writes:
                summary.write(f"- FAILED {message}\n")
            summary.write("\n| Slowest tests | |\n|---|---|\n")
            for result in results[:15]:
                summary.write(f"| `{result.test}` | {describe(result)} |\n")
            summary.write("\n")


def run_suite(arguments: argparse.Namespace) -> int:
    check_names()
    if arguments.tests:
        tests = arguments.tests.split()
    else:
        tests = suite_tests(arguments.suite, arguments.scope)
    shard, shards = arguments.shard
    tests = shard_tests(arguments.suite, tests, shard, shards)
    title = arguments.suite + (f" {shard}/{shards}" if shards > 1 else "")
    if not tests:
        raise SystemExit(f"{title} has no tests")
    print(f"{title}, {arguments.jobs} at a time: {' '.join(tests)}", flush=True)
    if not arguments.tests:
        everything = suite_tests(arguments.suite, "everything")
        in_scope = suite_tests(arguments.suite, arguments.scope)
        left_out = [test for test in everything if test not in in_scope]
        if left_out:
            print(f"Not for a {arguments.scope}: {' '.join(left_out)}", flush=True)
    command = [*arguments.wrapper.split(), os.path.abspath(arguments.binary)]
    started = time.monotonic()
    # Beside the data, which hard links can't leave the disk of.
    root = tempfile.mkdtemp(prefix=".ci-tests-", dir=REPO_ROOT)
    try:
        runner = Runner(arguments.suite, command, arguments.jobs, root)
        passed = runner.run(tests)
    finally:
        shutil.rmtree(root, ignore_errors=True)
    report(runner, title, time.monotonic() - started)
    return 0 if passed else 1


def check_names() -> None:
    """Fails if this file names a test that test/test.c doesn't have, or a
    shard split would miss one."""
    on_demand = set(table_tests("on_demand_test_table"))
    errors = []
    for suite_name, suite in SUITES.items():
        table = table_tests(suite.table)
        known = set(table)
        for name in (*suite.never, *suite.only_main):
            if name not in known | set(suite.also):
                errors.append(f"{suite_name} names {name}, which {suite.table} lacks")
        for name in suite.also:
            if name not in on_demand:
                errors.append(f"{suite_name} adds {name}, which is not on demand")
        every_name = known | set(suite.also)
        for name in suite.seconds:
            if name not in every_name:
                errors.append(f"{suite_name} times {name}, which it lacks")
        tests = suite_tests(suite_name, "everything")
        if len(tests) != len(set(tests)):
            errors.append(f"{suite_name} runs a test twice")
        for shards in range(1, 9):
            split = [
                name
                for shard in range(1, shards + 1)
                for name in shard_tests(suite_name, tests, shard, shards)
            ]
            if sorted(split) != sorted(tests):
                errors.append(f"{suite_name} in {shards} shards is not the suite")
    if errors:
        raise SystemExit("scripts/ci_tests.py: " + "\n".join(errors))


def list_suites() -> None:
    for suite_name, suite in SUITES.items():
        everywhere = suite_tests(suite_name, "pull-request")
        print(f"{suite_name}, on pull requests ({len(everywhere)}):")
        print("  " + " ".join(everywhere))
        if suite.only_main:
            print(f"{suite_name}, on main and by hand only ({len(suite.only_main)}):")
            print("  " + " ".join(suite.only_main))
        if suite.never:
            print(f"{suite_name} leaves out ({len(suite.never)}):")
            print("  " + " ".join(suite.never))


def shard_argument(text: str) -> Tuple[int, int]:
    match = re.fullmatch(r"(\d+)/(\d+)", text)
    if not match or not 1 <= int(match.group(1)) <= int(match.group(2)):
        raise argparse.ArgumentTypeError("a shard is K/N, as 2/4")
    return int(match.group(1)), int(match.group(2))


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    commands = parser.add_subparsers(dest="action", required=True)
    run_parser = commands.add_parser("run", help="run a suite")
    run_parser.add_argument("suite", choices=sorted(SUITES))
    run_parser.add_argument("binary", help="the test executable")
    run_parser.add_argument(
        "--tests", default="", help="run these tests, not the suite's: \"sim peg\""
    )
    run_parser.add_argument(
        "--shard", type=shard_argument, default=(1, 1), help="K/N: one of N parts"
    )
    run_parser.add_argument(
        "--jobs",
        type=int,
        default=os.cpu_count() or 1,
        help="how many tests to run at a time (default: one for each core)",
    )
    run_parser.add_argument(
        "--scope",
        choices=SCOPES,
        default=os.environ.get("CI_TESTS_SCOPE") or "everything",
        help="leave out the tests that don't run on a pull request or a draft",
    )
    run_parser.add_argument(
        "--wrapper", default="", help="what runs the executable, as wine"
    )
    commands.add_parser("check", help="check the names in this file")
    commands.add_parser("list", help="print which tests run where")
    arguments = parser.parse_args()
    if arguments.action == "run":
        return run_suite(arguments)
    check_names()
    if arguments.action == "list":
        list_suites()
    return 0


if __name__ == "__main__":
    sys.exit(main())
