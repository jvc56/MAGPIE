# Building MAGPIE

The [README](../README.md#compile-from-source) covers the build most people
need, `make release`. This page covers the rest: the other build flavors, the
release executables, profile-guided builds for particular workloads, and the
builder versions that derived data files carry.

## Release builds

The production release is a native profile-guided build. It needs Clang and
`llvm-profdata`; with no clang on PATH it builds the plain optimized release
instead and says so. Run:

```
make release
```

This always discards old profile data and replaces `bin/magpie` with a
profile-guided native build. The release profile comes from short games using
production WMP data: some simulate every play until the bag is empty, others
solve the endgame. Their profiles are merged by weight
(`PGO_RELEASE_WORKLOADS` in the Makefile). This was the fastest general profile
across static autoplay, simulation, endgame, and PEG measurements.

To build the optimized release without PGO:

```
make magpie BUILD=no_pgo_release
```

Both use `-march=native`, so the binary is fast on the machine that built it
and may not run on an older one.

With Clang, `no_pgo_release` links with ThinLTO, which uses every core and
keeps its results in `obj/thinlto-cache`. A link after an edit then takes a few
seconds, and switching back to a board or rack size built before takes less
than one. The linker drops what has gone unused for a week, and keeps the cache
within 5% of the disk's free space. GCC links the whole program again each
time.

## Focused profile-guided builds

Focused targets are available when the resulting binary will spend most of a
long-running job in one workload:

```
make leavegen_pgo_release  # leave generation
make pgo_sim               # experimental simulation profile
make pgo_peg               # experimental pre-endgame profile
make pgo_eg                # experimental endgame profile
make pgo                   # experimental mixed PlayChooser profile
```

The defaults train 16 games, give each player a 1000 ms clock in the mixed
PlayChooser workload, use 0.05 seconds per move in focused game workloads, and
use the machine's detected hardware concurrency. Override them with
`PGO_TRAIN_GAMES`, `PGO_TRAIN_TIME_MS`, `PGO_TRAIN_SECONDS`, and
`PGO_TRAIN_THREADS`.

The result is tailored to the machine that ran the build, making it suitable
for long-running jobs and release builds on that target.

Run the selected release target again after changing source, and run it
separately on each target architecture. Versioned LLVM binaries (`clang-18`,
`llvm-profdata-18`) are found automatically; override the tool names only when
they live outside `PATH` or you want a particular version:

```
make release \
  PGO_CC=clang-18 \
  LLVM_PROFDATA=/usr/lib/llvm-18/bin/llvm-profdata \
  PGO_LDFLAGS=-fuse-ld=lld
```

## Board and rack size

The board's height and width are the compile-time constant `BOARD_DIM`
(default 15), and the rack size is `RACK_SIZE` (default 7). For example,

```
make magpie BUILD=no_pgo_release BOARD_DIM=21
```

builds a MAGPIE that only accepts 21x21 layouts, such as `standard21`, which
the data set's `_super21` leaves are made for. Wordmaps are not built for
21x21 boards.

`RACK_SIZE` can be 2 to 8. A play of `RACK_SIZE` tiles earns the bingo bonus, so
in a build with 8 a play of 7 does not. With a `RACK_SIZE` of 8 the pre-endgame
solver refuses every position, and the endgame solver refuses alphabets of more
than 32 letters. Every alphabet in the data set fits.

## Portable builds

```
make magpie BUILD=portable_release
```

Identical to `no_pgo_release` except that the instruction set is fixed
(`-march=nehalem`) instead of being whatever the building machine happens to
have. The published executables are portable builds, those for Linux made with
the Clang that `.github/actions/setup-clang` installs. Use it whenever a
build's *output bytes* have to match another build's.

That matters for one thing in particular. A wordmap is built on each machine
that needs one and are far too large to ship, so [birdtest](https://github.com/jvc56/birdtest) checks them by
building its own reference copy on the server and comparing SHA-256s.
`-march=native` makes the binary's instruction set a property of whatever
compiled it, and two builds of one commit could then vectorize the same
floating-point reduction differently. Measurement says they do not —
`-march=native` and `-march=nehalem` produced byte-identical wordmaps and rack
info tables (since removed) on x86-64 with GCC 10 — but being right by construction beats being right by measurement, so birdtest's server image and
the released contributor binaries both use this flavor.

`PORTABLE_MARCH` overrides the target for a non-x86 host. `nehalem` rather than
`x86-64-v2`, which names the same instruction set but only reached GCC 11 and
Clang 12.

## Builder versions

For example, from a 0.1.4 portable build:

```
magpie> builders
{"magpie_version":"0.1.4","build_target":"nehalem","wmp_builder_version":1,"rit_builder_version":2,"klv_builder_version":1,"wit_builder_version":1}
```

A derived file's hash is only meaningful together with the builder that
produced it: a CSW24 wordmap built in December 2025 and one built nine months
later differ in 72,852,152 bytes with the same inputs and the same wordmap
format version 3, because the builder changed and the format did not have to.
So `src/def/builder_defs.h` versions the three builders separately from
`MAGPIE_VERSION`, and `test/builder_hash_test.c` pins their output — a change
that alters a derived builder fails that test until someone bumps the
version and updates the pinned hash. `wit_builder_version` is the last version
of the retired word info table's builder, which MAGPIE no longer has: the key
stays because birdtest's server requires it.

birdtest reads this command's output from the binary it runs, rather than being
told in configuration, so the builder recorded beside a published hash is always
the one that produced it.

## Windows executables

The Windows executables are cross-compiled on Linux or macOS in the pinned
llvm-mingw image (`windows/Dockerfile`), so any developer with Docker can build
and test them:

```
make windows                        # bin/magpie.exe, x86_64
make windows WINDOWS_ARCH=aarch64   # bin/magpie.exe, arm64
make windows_test                   # bin/magpie_test.exe
make windows_wine_test TESTS=compat # run magpie_test.exe under Wine (x86_64)
```

Both use the portable build: `nehalem` on x86_64 and `armv8-a`, which every
Windows on ARM device meets, on arm64.

## macOS universal executable

To build the universal executable yourself, run
`make magpie BUILD=portable_release` once with
`PORTABLE_MARCH=armv8-a CC="xcrun clang -arch arm64"` and once with
`CC="xcrun clang -arch x86_64"`, moving `bin/magpie` aside after each. Then
join the two with `lipo -create -output magpie <arm64 build> <x86_64 build>`.

## Browser build

The browser build uses Emscripten and `Makefile-wasm`. See
[wasmentry/README.md](../wasmentry/README.md) for building, serving and testing
it.

## Shared library

```
make libmagpie
```

builds `bin/libmagpie.so` (`bin/libmagpie.dylib` on macOS). See
[The C library](../README.md#the-c-library) in the README.
