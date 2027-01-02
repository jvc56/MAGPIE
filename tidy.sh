#!/bin/bash

CLANG_TIDY_EXEC="$1"
if [ -z "$CLANG_TIDY_EXEC" ]; then
    echo "No clang-tidy executable specified. Using 'clang-tidy'."
    CLANG_TIDY_EXEC="clang-tidy"
fi

echo "$CLANG_TIDY_EXEC version:"
$CLANG_TIDY_EXEC --version

SEARCH_DIRECTORIES="src/ test/ cmd/ tools/ wasmentry/"
# With "windows" as the second argument, lint src/compat's Windows branches:
# only src/compat, compiled for MinGW-w64 with _WIN32 defined. Use a
# clang-tidy that can find the MinGW headers, such as llvm-mingw's.
TIDY_PLATFORM="$2"
EXCLUDED_FILES="linenoise.c cjson.c sha256.c"
# Files that are empty, or nearly, but in a big build (BIG=1), and would not use
# their includes. With "big" as the second argument, lint these and the other source files
# that mention MAGPIE_BIG, as a big build compiles them.
BIG_ONLY_FILES="big_wmp_adapter.c big_wmp_filter_view.c big_wmp_maker_adapter.c big_blank_words.c big_left_out_tests.c big_build_test.c"
if [ "$TIDY_PLATFORM" != "big" ]; then
    EXCLUDED_FILES="$EXCLUDED_FILES $BIG_ONLY_FILES"
fi
CLANG_TIDY_CHECKS="*,
                  -readability-magic-numbers,
                  -cppcoreguidelines-avoid-magic-numbers,
                  -hicpp-signed-bitwise,
                  -cppcoreguidelines-init-variables,
                  -clang-analyzer-core.uninitialized.Assign,
                  -clang-analyzer-core.uninitialized.UndefReturn,
                  -clang-diagnostic-unknown-escape-sequence,
                  -llvmlibc-restrict-system-libc-headers,
                  -altera-struct-pack-align,
                  -readability-identifier-length,
                  -readability-function-cognitive-complexity,
                  -altera-unroll-loops,
                  -altera-id-dependent-backward-branch,
                  -bugprone-easily-swappable-parameters,
                  -concurrency-mt-unsafe,
                  -bugprone-multi-level-implicit-pointer-conversion,
                  -misc-no-recursion,
                  -llvm-header-guard,
                  -android-cloexec-pipe,
                  -cppcoreguidelines-avoid-non-const-global-variables"
CLANG_TIDY_EXCLUDE_HEADER_FILTER="^(?!.*(linenoise|cjson|sha256|miniaudio)\.(c|h)).*"
C_COMPILER_FLAGS="-std=c99 -Wno-trigraphs -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L -D__linux__ -U_WIN32 -U__APPLE__ "
if [ "$TIDY_PLATFORM" = "big" ]; then
    # move_gen.c does not mention MAGPIE_BIG, but is most of what uses the big
    # wordmap. Files that a big build leaves out are all but empty in it.
    SEARCH_DIRECTORIES="src/impl/move_gen.c test/big_build_test.c test/big_left_out_tests.c
        $(grep -rl --include='*.c' 'MAGPIE_BIG' src | xargs grep -L 'Left out of a big build' | tr '\n' ' ')"
    C_COMPILER_FLAGS="$C_COMPILER_FLAGS -DMAGPIE_BIG"
fi
if [ "$TIDY_PLATFORM" = "windows" ]; then
    SEARCH_DIRECTORIES="src/compat/"
    # MINGW_SYSROOT: the MinGW headers' root, for a clang-tidy that is not
    # llvm-mingw's own (e.g. CI's clang-tidy-18 with llvm-mingw unpacked).
    C_COMPILER_FLAGS="-std=c99 -Wno-trigraphs --target=x86_64-w64-mingw32 -D_WIN32_WINNT=0x0A00 -DBOARD_DIM=15 -DRACK_SIZE=7"
    if [ -n "$MINGW_SYSROOT" ]; then
        C_COMPILER_FLAGS="$C_COMPILER_FLAGS -isystem $MINGW_SYSROOT/x86_64-w64-mingw32/include -isystem $MINGW_SYSROOT/generic-w64-mingw32/include"
    fi
    # Windows' API is documented, and meant to be included, as <windows.h>,
    # whose declarations include-cleaner would rather each came from its own
    # internal header.
    CLANG_TIDY_CHECKS="$CLANG_TIDY_CHECKS,-misc-include-cleaner"
fi

# The TUI also needs the notcurses and FreeType headers. Their umbrella
# headers (notcurses/notcurses.h, FT_FREETYPE_H) are the supported entry
# points, so include-cleaner ignores those libraries' internal headers,
# along with glibc's and the kernel's internal ones (bits/, asm/), which
# it can't always attribute to the public header (CLOCK_MONOTONIC and
# <time.h>, for one).
# Without the headers tui/ is skipped, unless MAGPIE_TIDY_REQUIRE_TUI is
# set (as in CI), which makes that an error.
TUI_DIRECTORY="tui/"
TUI_COMPILER_FLAGS=""
TUI_TIDY_CONFIG="{CheckOptions: {misc-include-cleaner.IgnoreHeaders: 'notcurses/.*;freetype/.*;ft2build.h;zconf.h;zlib.h;bits/.*;asm/.*;asm-generic/.*'}}"
if [ -d "$TUI_DIRECTORY" ] && [ "$TIDY_PLATFORM" != "big" ]; then
    if pkg-config --exists notcurses-core freetype2 2>/dev/null; then
        TUI_COMPILER_FLAGS="$C_COMPILER_FLAGS $(pkg-config --cflags notcurses-core freetype2)"
        SEARCH_DIRECTORIES="$SEARCH_DIRECTORIES $TUI_DIRECTORY"
    elif [ -n "$MAGPIE_TIDY_REQUIRE_TUI" ]; then
        echo "ERROR: notcurses or FreeType development headers not found; cannot analyze $TUI_DIRECTORY" >&2
        exit 1
    else
        echo "Skipping $TUI_DIRECTORY: notcurses or FreeType development headers not found."
    fi
fi

MAX_CORES=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 1)
LOG_FILE=$(mktemp)
RESULT_DIR=$(mktemp -d)
trap 'rm -f "$LOG_FILE"; rm -rf "$RESULT_DIR"' EXIT
set -o pipefail

# With CLANG_TIDY_PASSES naming a directory, as in CI, a file that passed
# before is not checked again until it, a header it includes, the checks or
# clang-tidy itself changed: see scripts/clang_tidy_passes.py.
TIDY_WRAPPER=""
if [ -n "$CLANG_TIDY_PASSES" ]; then
    PASSES_FILE="$CLANG_TIDY_PASSES/${TIDY_PLATFORM:-default}"
    if ! CLANG_TIDY_ID=$(python3 scripts/clang_tidy_passes.py identify "$CLANG_TIDY_EXEC"); then
        echo "ERROR: cannot tell which clang-tidy this is; unset CLANG_TIDY_PASSES to check every file" >&2
        exit 1
    fi
    export CLANG_TIDY_ID
    mkdir -p "$CLANG_TIDY_PASSES"
    : > "$PASSES_FILE.new"
    TIDY_WRAPPER="python3 scripts/clang_tidy_passes.py run $PASSES_FILE $PASSES_FILE.new"
    echo "Files that passed before: $(cat "$PASSES_FILE" 2>/dev/null | wc -l)"
fi

# Export variables for use in parallel subprocesses
export CLANG_TIDY_EXEC CLANG_TIDY_EXCLUDE_HEADER_FILTER CLANG_TIDY_CHECKS C_COMPILER_FLAGS
export TUI_DIRECTORY TUI_COMPILER_FLAGS TUI_TIDY_CONFIG TIDY_WRAPPER

echo "Starting clang-tidy static analysis for C files in: $SEARCH_DIRECTORIES"
echo "Using $MAX_CORES parallel workers"
echo "Enabled checks: $CLANG_TIDY_CHECKS"
echo "---------------------------------------------------"

# Build grep pattern for excluding files from analysis
EXCLUDE_PATTERN=""
for file in $EXCLUDED_FILES; do
    if [ -z "$EXCLUDE_PATTERN" ]; then
        EXCLUDE_PATTERN="$file"
    else
        EXCLUDE_PATTERN="$EXCLUDE_PATTERN\|$file"
    fi
done

# Run clang-tidy on each file in parallel, the largest first: config.c alone
# takes minutes, and would otherwise be what the rest wait for.
# Each file's output is written to a separate temp file to avoid interleaving.
# Progress lines ("Analyzing: ...") go to stdout for real-time feedback.
find $SEARCH_DIRECTORIES -name "*.c" -print0 | grep -zv "$EXCLUDE_PATTERN" | \
    xargs -0 ls -S | tr '\n' '\0' | \
    xargs -0 -P "$MAX_CORES" -I{} bash -c '
        C_FILE="$1"
        RESULT_DIR="$2"
        SAFE_NAME=$(echo "$C_FILE" | tr "/" "_")
        OUTPUT_FILE="$RESULT_DIR/$SAFE_NAME"
        echo "Analyzing: $C_FILE"
        FILE_FLAGS="$C_COMPILER_FLAGS"
        set --
        case "$C_FILE" in
            "$TUI_DIRECTORY"*)
                FILE_FLAGS="$TUI_COMPILER_FLAGS"
                set -- --config="$TUI_TIDY_CONFIG"
                ;;
        esac
        $TIDY_WRAPPER $CLANG_TIDY_EXEC "$C_FILE" \
            --header-filter="$CLANG_TIDY_EXCLUDE_HEADER_FILTER" \
            -checks="$CLANG_TIDY_CHECKS" \
            "$@" \
            -- $FILE_FLAGS > "$OUTPUT_FILE" 2>&1
        TIDY_EXIT=$?
        if [ $TIDY_EXIT -ne 0 ]; then
            echo "ERROR: clang-tidy command failed for $C_FILE (exit code $TIDY_EXIT)." >> "$OUTPUT_FILE"
        fi
        exit "$TIDY_EXIT"
    ' _ {} "$RESULT_DIR"

XARGS_EXIT=$?

if [ -n "$CLANG_TIDY_PASSES" ]; then
    touch "$PASSES_FILE"
    echo "Files that passed before, unchanged: $(sort "$PASSES_FILE" | comm -12 - <(sort "$PASSES_FILE.new") | wc -l)"
    # Older passes stay true, and come back into use when a change is undone or
    # the next machine has other system headers. 4000 are about ten runs' worth.
    cat "$PASSES_FILE.new" "$PASSES_FILE" | awk '!seen[$0]++' | head -n 4000 > "$PASSES_FILE.merged"
    mv "$PASSES_FILE.merged" "$PASSES_FILE"
    rm "$PASSES_FILE.new"
fi

echo "---------------------------------------------------"
echo "All files analyzed. Combined output:"
echo "---------------------------------------------------"

# Combine per-file results in sorted order for readable output
for f in $(ls "$RESULT_DIR" 2>/dev/null | sort); do
    cat "$RESULT_DIR/$f"
done | tee "$LOG_FILE"

# Final check of the collected log file for "warning:" or "error:" strings.
if grep -q -E "warning:|error:" "$LOG_FILE"; then
    echo "ANALYSIS FAILED: Build output contains 'warning:' or 'error:' from clang-tidy." >&2
    exit 1
elif [ "$XARGS_EXIT" -ne 0 ]; then
    echo "ANALYSIS FAILED: One or more clang-tidy commands failed to execute properly." >&2
    exit 1
else
    echo "ANALYSIS SUCCESS: No 'warning:' or 'error:' strings found from clang-tidy."
    exit 0
fi
