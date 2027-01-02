ifeq ($(origin NPROCS), undefined)
NPROCS := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
endif
ifeq ($(filter -j% --jobs%,$(MAKEFLAGS)),)
MAKEFLAGS += -j$(NPROCS)
endif

SRC_DIR := src
TEST_DIR := test
CMD_DIR := cmd
TUI_DIR := tui
TOOLS_DIR := tools
BIN_DIR := bin
COV_DIR := cov

# Build knobs that change the compiled objects. Defined up here (before OBJ_DIR)
# so object files can be keyed by them.
# dev is the default. Use `make release` for the production PGO build, or
# BUILD=no_pgo_release for the old optimized build without PGO.
BUILD ?= dev
ifeq ($(BUILD),release)
$(error release is a target; run 'make release', or use BUILD=no_pgo_release)
endif
ifndef BOARD_DIM
BOARD_DIM = 15
endif
ifndef RACK_SIZE
RACK_SIZE = 7
endif
# BIG=1 builds magpie_big: larger alphabets, and wordmaps for them, for 21x21
# boards and for more than two blanks (see src/ent/big_wmp.h). BOARD_DIM and
# RACK_SIZE are chosen as for any build.
ifneq ($(filter-out 1,$(BIG)),)
$(error BIG is 1 or unset, not '$(BIG)')
endif
BIG_SUFFIX := $(if $(BIG),_big$(if $(filter-out 15,$(BOARD_DIM)),$(BOARD_DIM)))
SIZE_DEFINES := -DBOARD_DIM=$(BOARD_DIM) -DRACK_SIZE=$(RACK_SIZE)$(if $(BIG), -DMAGPIE_BIG)

# The portable optimized build. Identical to no_pgo_release except that the
# instruction set is fixed instead of being whatever the building machine
# happens to have.
#
# This exists because a wordmap's bytes have to be a function of its inputs
# alone. birdtest's server builds a reference copy of
# each derived file and sends its SHA-256 to workers, which build their own and
# refuse to use one whose hash differs (see birdtest's README.md, "MAGPIE on
# the server").
# -march=native makes the binary's instruction set a property of the machine
# that compiled it, so two builds of the same commit can vectorize the same
# floating-point reduction differently and produce different bytes for the same
# inputs.
#
# The target is spelled `nehalem` rather than `x86-64-v2`: they name the same
# instruction set (SSE4.2, POPCNT), which every machine this runs on already
# meets, Fargate included, but `x86-64-v2` only reached GCC in 11 and Clang in
# 12 -- Ubuntu 20.04's clang 10 rejects it outright -- and a target some
# compilers cannot parse is no use for a build meant to be reproducible
# everywhere. `nehalem` additionally tunes for that microarchitecture, which
# changes instruction scheduling and not results.
#
# PORTABLE_MARCH overrides the target for a non-x86 host; a build for one
# architecture is only comparable with another build for that same
# architecture, which is why the target travels with the binary and the server
# records it alongside every hash (see `magpie builders`).
PORTABLE_MARCH ?= nehalem

# A Windows build is a cross-compile with MinGW-w64 (llvm-mingw: see `make
# windows`), recognized from the compiler's target triple. It produces .exe
# files, links statically (one self-contained executable, no DLLs), and keeps
# its objects apart from the host's.
TARGET_TRIPLE := $(shell $(CC) -dumpmachine 2>/dev/null)
# GCC says x86_64-w64-mingw32, clang x86_64-w64-windows-gnu.
ifneq ($(findstring mingw,$(TARGET_TRIPLE))$(findstring windows,$(TARGET_TRIPLE)),)
WINDOWS := 1
EXE := .exe
OBJ_TARGET_PREFIX := $(TARGET_TRIPLE)-
endif

# The compiler, by family and major version (appleclang17, clang18, gcc13). An
# LTO object holds its compiler's own intermediate code, which another
# compiler, or an older version of the same one, cannot link. GCC does not
# always name itself: Ubuntu's cc says only "cc (Ubuntu 13.1.0-...) 13.1.0"
# above the Free Software Foundation's copyright. A compiler of no known
# family still keys on its version.
CC_VERSION_TEXT := $(shell $(CC) --version 2>/dev/null)
CC_MAJOR := $(firstword $(subst ., ,$(shell $(CC) -dumpversion 2>/dev/null)))
ifneq ($(findstring Apple clang,$(CC_VERSION_TEXT)),)
OBJ_CC := appleclang$(CC_MAJOR)
else ifneq ($(findstring clang,$(CC_VERSION_TEXT)),)
OBJ_CC := clang$(CC_MAJOR)
else ifneq ($(findstring GCC,$(CC_VERSION_TEXT))$(findstring gcc,$(CC_VERSION_TEXT))$(findstring Free Software Foundation,$(CC_VERSION_TEXT)),)
OBJ_CC := gcc$(CC_MAJOR)
else
OBJ_CC := cc$(CC_MAJOR)
endif

# Key every object (and its .d fragment) by what changes its contents: build
# flavor, compiler, board dim, rack size. Switching any of them selects a
# different obj subtree instead of relinking objects compiled with mismatched
# flags or by another compiler -- so no `make clean` is needed between them,
# and switching back reuses the cached objects. `clean` wipes the whole
# OBJ_ROOT.
OBJ_ROOT := obj
# The GUI's engine library (gui_core) built by gcc carries gcc's link-time
# optimization bytecode beside its machine code (fat LTO objects), so the
# app's release link, which gui/build.rs runs with gcc's LTO, optimizes the
# engine across files as the released command line is (D23). Any other link
# uses the machine code. Other compilers build plain objects.
ifeq ($(BUILD)$(findstring gcc,$(OBJ_CC)),gui_coregcc)
GUI_CORE_LTO := 1
endif
# portable_release additionally keys on its target: the whole point of that
# flavor is that the target is fixed, so changing it has to recompile rather
# than relink objects built for the old one.
ifneq ($(filter portable_release gui_core,$(BUILD)),)
OBJ_DIR := $(OBJ_ROOT)/$(OBJ_TARGET_PREFIX)$(BUILD)$(if $(GUI_CORE_LTO),-lto)-$(PORTABLE_MARCH)-$(OBJ_CC)-b$(BOARD_DIM)-r$(RACK_SIZE)$(if $(BIG),-big)
else
OBJ_DIR := $(OBJ_ROOT)/$(OBJ_TARGET_PREFIX)$(BUILD)-$(OBJ_CC)-b$(BOARD_DIM)-r$(RACK_SIZE)$(if $(BIG),-big)
endif
# magpie_tui keys its objects the same way, by its own flavor (see its flags
# below): debug, release, or pgo, the release compiled against its profile.
ifeq ($(BUILD),debug)
TUI_FLAVOR := debug
else ifeq ($(TUI_PGO_USE),1)
TUI_FLAVOR := pgo
else
TUI_FLAVOR := release
endif
TUI_OBJ_DIR := $(OBJ_ROOT)/tui-$(TUI_FLAVOR)-$(OBJ_CC)-b$(BOARD_DIM)-r$(RACK_SIZE)$(if $(BIG),-big)

# Profile-guided optimization data. The default lives below OBJ_ROOT so it is
# ignored by git and removed by `make clean` with the other build artifacts.
PGO_DIR ?= $(OBJ_ROOT)/pgo-data$(BIG_SUFFIX)
PGO_RAW_DIR ?= $(PGO_DIR)/raw
PGO_PROFILE ?= $(abspath $(PGO_DIR)/magpie.profdata)
# PGO needs clang's instrumentation and llvm-profdata. Distros often install
# only versioned names (clang-18, llvm-profdata-18), so look for those too. An
# explicit PGO_CC or LLVM_PROFDATA on the command line wins. With no clang at
# all, `make release` builds the plain optimized release and says so.
PGO_TOOL_VERSIONS := 21 20 19 18 17 16 15
# The oldest clang the PGO build supports; matches the versioned names above.
# Older clangs (Ubuntu 20.04 ships clang 10) lack flags the instrumented build
# relies on, so auto-selection skips them and `make release` degrades to the
# plain optimized build with a one-line explanation instead of failing on
# every object file.
PGO_MIN_CLANG_MAJOR := 15
# Major version of a clang ("Apple clang version 17.0.0", "clang version
# 10.0.0-4ubuntu1"), or empty if the command is missing or is not clang.
pgo_clang_major = $(shell $(1) --version 2>/dev/null | sed -n '1s/.*clang version \([0-9][0-9]*\).*/\1/p')
PGO_CC_CANDIDATES := clang $(addprefix clang-,$(PGO_TOOL_VERSIONS))
# Expanded once: a recursive `?=` would rerun every probe on each reference.
ifeq ($(origin PGO_CC),undefined)
PGO_CC := $(firstword $(foreach c,$(PGO_CC_CANDIDATES),$(shell v=$$($(c) --version 2>/dev/null | sed -n '1s/.*clang version \([0-9][0-9]*\).*/\1/p'); if test -n "$$v" && test "$$v" -ge $(PGO_MIN_CLANG_MAJOR); then echo $(c); fi)))
endif
# For diagnostics: the clang that would have been used, even if it is too old.
PGO_CC_FOUND := $(if $(PGO_CC),$(PGO_CC),$(firstword $(foreach c,$(PGO_CC_CANDIDATES),$(if $(shell command -v $(c) 2>/dev/null),$(c),))))
PGO_CC_FOUND_MAJOR := $(if $(PGO_CC_FOUND),$(call pgo_clang_major,$(PGO_CC_FOUND)))
# Non-empty when PGO_CC exists, is clang, and is new enough to train with.
PGO_CC_USABLE := $(if $(PGO_CC),$(shell if test -n "$(PGO_CC_FOUND_MAJOR)" && test "$(PGO_CC_FOUND_MAJOR)" -ge $(PGO_MIN_CLANG_MAJOR); then echo yes; fi))
PGO_LDFLAGS ?=
PGO_TRAIN_GAMES ?= 16
PGO_TRAIN_TIME_MS ?= 1000
PGO_TRAIN_SECONDS ?= 0.05
PGO_TRAIN_THREADS ?= $(NPROCS)
PGO_LEAVEGEN_TARGET ?= 100
PGO_LEAVEGEN_DATA_DIR ?= $(abspath $(PGO_DIR)/leavegen-data)
# The workloads the release is trained on, each with the weight its counts get
# in the merged profile. A simulated game runs move generation, static play and
# rollouts; endgame solves, which pre-endgame solves are mostly made of, run
# code it never reaches. Endgames weigh more because their training runs about
# a fourteenth as much code: unweighted, the compiler takes it for cold.
PGO_RELEASE_WORKLOADS ?= sim:1 eg:20
# The parts of a workload, as workload:weight: itself, or the release's.
pgo_workload_parts = $(if $(filter release,$(1)),$(PGO_RELEASE_WORKLOADS),$(1):1)
# Prefer the llvm-profdata matching a versioned clang (clang-18 pairs with
# llvm-profdata-18), then the unversioned one, then any versioned one; on macOS
# Xcode provides it through xcrun.
PGO_CC_VERSION_SUFFIX := $(patsubst clang%,%,$(notdir $(PGO_CC)))
LLVM_PROFDATA ?= $(firstword $(foreach p,llvm-profdata$(PGO_CC_VERSION_SUFFIX) llvm-profdata $(addprefix llvm-profdata-,$(PGO_TOOL_VERSIONS)),$(if $(shell command -v $(p) 2>/dev/null),$(p),)))
ifeq ($(LLVM_PROFDATA),)
ifneq ($(shell command -v xcrun 2>/dev/null),)
LLVM_PROFDATA := xcrun llvm-profdata
endif
endif

# find, not a wildcard: `**` is not recursive in make, and vendored code sits
# two levels down (src/compat/sha256/sha256.c).
SRC  := $(shell find $(SRC_DIR) -name '*.c')
TEST := $(wildcard $(TEST_DIR)/*.c)
CMD := $(wildcard $(CMD_DIR)/*.c)
TUI := $(wildcard $(TUI_DIR)/*.c)
OBJ_SRC := $(SRC:$(SRC_DIR)/%.c=$(OBJ_DIR)/$(SRC_DIR)/%.o)
OBJ_TEST := $(TEST:$(TEST_DIR)/%.c=$(OBJ_DIR)/$(TEST_DIR)/%.o)
OBJ_CMD := $(CMD:$(CMD_DIR)/%.c=$(OBJ_DIR)/$(CMD_DIR)/%.o)
TUI_OBJ_SRC := $(SRC:$(SRC_DIR)/%.c=$(TUI_OBJ_DIR)/$(SRC_DIR)/%.o)
TUI_OBJ_TUI := $(TUI:$(TUI_DIR)/%.c=$(TUI_OBJ_DIR)/$(TUI_DIR)/%.o)
# miniaudio (vendor/miniaudio), which plays the TUI's sound effects.
TUI_MINIAUDIO_OBJ := $(TUI_OBJ_DIR)/vendor/miniaudio/miniaudio_impl.o
PGO_TRAIN_OBJ := $(OBJ_DIR)/$(TOOLS_DIR)/pgo_train.o
CONVERT_OBJ := $(OBJ_DIR)/$(TOOLS_DIR)/convert.o

SRC_SUBDIRS := $(shell find $(SRC_DIR) -type d)
SRC_OBJ_SUBDIRS := $(patsubst $(SRC_DIR)/%,$(OBJ_DIR)/$(SRC_DIR)/%,$(SRC_SUBDIRS))
# Drop the bare $(SRC_DIR) entry that find emits; SRC_OBJ_SUBDIRS already
# carries it (untransformed) so its mkdir rule fires once. Listing it twice
# in the rule below trips a make warning.
TUI_SRC_OBJ_SUBDIRS := $(filter-out $(SRC_DIR),$(patsubst $(SRC_DIR)/%,$(TUI_OBJ_DIR)/$(SRC_DIR)/%,$(SRC_SUBDIRS)))

TEST_SUBDIRS := $(shell find $(TEST_DIR) -type d)
TEST_OBJ_SUBDIRS := $(patsubst $(TEST_DIR)/%,$(OBJ_DIR)/$(TEST_DIR)/%,$(TEST_SUBDIRS))

ifdef WINDOWS
    # MinGW's sanitizer runtimes need DLLs, which a static, self-contained
    # executable cannot use; Windows builds are checked by running the tests.
    FSAN_ARG :=
else ifeq ($(BUILD),thread)
    FSAN_ARG := -fsanitize=thread
else
    FSAN_ARG := -fsanitize=address,undefined,pointer-compare,pointer-subtract
    # Test whether the leak flag is supported by the compiler
    ifeq ($(shell echo "int main() { return 0; }" | $(CC) -x c - -fsanitize=leak -o /dev/null >/dev/null 2>&1; echo $$?),0)
        FSAN_ARG += -fsanitize=leak
    endif
endif

cflags.dev := -g -O0 -Wall -Wno-trigraphs -Wextra -Wshadow -Wstrict-prototypes -Werror $(FSAN_ARG)
# dev's checks at -O1, the level the sanitizers' own documentation asks for:
# locals live in registers rather than a stack slot each, so ASAN has far
# fewer loads and stores to instrument, and small inline functions inline.
# Frame pointers and sibling calls are kept so its stack traces stay whole.
# Optimizing turns on checks -O0 never runs, which GCC 13 fails on today, so
# they are turned back off to hold it to dev's warnings: _FORTIFY_SOURCE,
# whose call checks ASAN makes itself, and -Wmaybe-uninitialized and
# -Wformat-truncation, which guess from what the optimizer sees. Clang has no
# -Wmaybe-uninitialized and, under -Werror, refuses to turn off a warning it
# does not know, so each is passed only to a compiler that accepts it; the
# test compiles run only when this build is selected. CI's sanitizer jobs
# build this; dev stays -O0, for the debugger.
sanitize_quiet_warnings = $(foreach warning,-Wno-maybe-uninitialized -Wno-format-truncation,$(shell echo "int main(void) { return 0; }" | $(CC) -x c - -Werror $(warning) -o /dev/null >/dev/null 2>&1 && echo $(warning)))
cflags.sanitize = -g -O1 -fno-omit-frame-pointer -fno-optimize-sibling-calls -U_FORTIFY_SOURCE -Wall -Wno-trigraphs -Wextra -Wshadow -Wstrict-prototypes $(sanitize_quiet_warnings) -Werror $(FSAN_ARG)
cflags.thread := -g -O0 -Wall -Wno-trigraphs -Wextra -Wshadow -Wstrict-prototypes -Werror -fsanitize=thread
cflags.vlg := -g -O0 -Wall -Wno-trigraphs -Wextra
cflags.cov := -g -O0 -Wall -Wno-trigraphs -Wextra --coverage
# Every function of an optimized build starts on a 64-byte boundary. A
# function's offset in its cache line, and on x86 in the instruction
# decoder's windows, otherwise shifts with any edit that adds or removes code
# before it, which can change its speed by a few percent without changing
# its code. Measured against the default layout in #887: on an Intel
# i7-9750H aligned builds ran 0.6% to 3.4% faster; on an Apple M2, from 1.6%
# faster to 0.5% slower, by workload. Aligned, a change that moves code no
# longer moves the timings of code it leaves alone.
#
# GCC aligns every function from -falign-functions, which its LTO link takes
# too. With LTO, clang's -falign-functions misses functions made at the link
# (a third of them on macOS), so clang's link also passes LLVM's
# align-all-functions, in the form its linker takes: -mllvm for ld64 and
# lld, -plugin-opt for the LTO plugin of GNU ld and gold. Probed only for the
# optimized builds, with the compiler that will link.
align_cflags := -falign-functions=64
ALIGNED_BUILDS := no_pgo_release portable_release lib bai_stats pgo_generate pgo_use \
                  test_no_pgo_release test_portable_release test_bai_stats \
                  test_pgo_generate test_pgo_use
ifneq ($(filter $(ALIGNED_BUILDS),$(BUILD))$(if $(filter-out debug,$(TUI_FLAVOR)),$(filter magpie_tui%,$(MAKECMDGOALS))),)
ifneq ($(findstring clang,$(CC_VERSION_TEXT)),)
align_ldflags := $(shell for flag in -Wl,-mllvm,-align-all-functions=6 -Wl,-plugin-opt=-align-all-functions=6; do if printf 'int main(void) { return 0; }\n' | $(CC) -x c - -flto $$flag -o /dev/null >/dev/null 2>&1; then echo $$flag; break; fi; done)
else
align_ldflags := $(align_cflags)
endif
endif

# The optimized builds for everyday work link with clang's ThinLTO where they
# can. Full LTO optimizes the program as one piece, on one core, at every link.
# ThinLTO optimizes the files on every core and keeps the results in a cache,
# so a link after an edit redoes only the files the edit reaches. The cache
# goes by content, so every board and rack size shares it. The code is as fast
# on an Apple M4, and on Linux within 1.5% on x86-64 and arm64.
#
# make release, and portable_release, which ships, keep full LTO. So does GCC,
# which has no ThinLTO, and clang with a linker that takes none of the ways to
# name the cache: ld64's, lld's, and that of the LTO plugin of GNU ld and gold.
# Each way also limits it: the linker drops what has gone unused for a week, and
# keeps the rest within 5% of the disk's free space. It checks at most every 20
# minutes. make clean empties the cache.
#
# The probe links assembly, which leaves LTO nothing to do, so the linker reads
# the flags and writes no cache: reading the Makefile, as make -n does, must
# change nothing.
everyday_lto := -flto
ifneq ($(filter no_pgo_release test_no_pgo_release bai_stats test_bai_stats,$(BUILD)),)
ifneq ($(findstring clang,$(CC_VERSION_TEXT)),)
ifndef WINDOWS
THINLTO_CACHE := $(OBJ_ROOT)/thinlto-cache
thinlto_cache_ldflag := $(shell for flag in \
    -Wl,-cache_path_lto,$(THINLTO_CACHE),-prune_after_lto,604800,-max_relative_cache_size_lto,5 \
    -Wl,--thinlto-cache-dir=$(THINLTO_CACHE),--thinlto-cache-policy=prune_after=168h:cache_size=5% \
    -Wl,-plugin-opt=cache-dir=$(THINLTO_CACHE),-plugin-opt=cache-policy=prune_after=168h:cache_size=5%; \
    do if printf '.globl main, _main\nmain:\n_main:\n' | $(CC) -x assembler - -flto=thin $$flag -o /dev/null >/dev/null 2>&1; then echo $$flag; break; fi; done)
ifneq ($(thinlto_cache_ldflag),)
everyday_lto := -flto=thin
endif
endif
endif
endif

# The optimized builds carry debug information, so a profile of the binary
# that runs attributes its time to source lines and to the functions inlined
# there. It costs build time, not run time: it changes the code only a little
# (clang's registers and instruction order in a few functions, GCC 13's LTO
# partitioning) and not its speed. DWARF 4, since the binutils of older Linux
# distributions, which perf reads source lines through, cannot read DWARF 5.
cflags.no_pgo_release := -O3 $(everyday_lto) -march=native -DNDEBUG -Wall -Wno-trigraphs -gdwarf-4 $(align_cflags)
cflags.portable_release := -O3 -flto -march=$(PORTABLE_MARCH) -DNDEBUG -Wall -Wno-trigraphs $(align_cflags)
cflags.test_portable_release := -O3 -flto -march=$(PORTABLE_MARCH) -Wall -Wno-trigraphs $(align_cflags)
# Test-specific flags: like no_pgo_release but without DNDEBUG (asserts always enabled in tests)
cflags.test_no_pgo_release := -O3 $(everyday_lto) -march=native -Wall -Wno-trigraphs -gdwarf-4 $(align_cflags)
# no_pgo_release plus BAI scheduling instrumentation (src/ent/bai_sched_stats.h),
# read by the on-demand baisched test. Production builds compile it out.
cflags.bai_stats := $(cflags.no_pgo_release) -DBAI_SCHED_STATS
cflags.test_bai_stats := $(cflags.test_no_pgo_release) -DBAI_SCHED_STATS
# Training runs multithreaded, so counter updates must be atomic. clang 17
# added the GCC-style -fprofile-update=atomic; older clangs get the LLVM-native
# equivalent. Probed only for the instrumented builds, with the compiler that
# will do the compiling.
ifneq ($(filter pgo_generate test_pgo_generate,$(BUILD)),)
pgo_atomic_flag := $(shell if printf 'int main(void) { return 0; }\n' | $(CC) -fprofile-instr-generate -fprofile-update=atomic -x c -c - -o /dev/null >/dev/null 2>&1; then echo -fprofile-update=atomic; else echo -mllvm -instrprof-atomic-counter-update-all; fi)
endif
cflags.pgo_generate := $(cflags.no_pgo_release) -fprofile-instr-generate $(pgo_atomic_flag)
cflags.test_pgo_generate := $(cflags.test_no_pgo_release) -fprofile-instr-generate $(pgo_atomic_flag)
pgo_use_flags := -fprofile-instr-use=$(PGO_PROFILE) \
                 -Werror=profile-instr-out-of-date \
                 -Wno-profile-instr-unprofiled
cflags.pgo_use := $(cflags.no_pgo_release) $(pgo_use_flags)
cflags.test_pgo_use := $(cflags.test_no_pgo_release) $(pgo_use_flags)
# The GUI's engine library (api/magpie-sys builds it with `make core_lib
# BUILD=gui_core`): the portable instruction set, so the desktop app runs where
# the released command line does, and position-independent code, which Rust's
# executables are. With gcc, fat LTO objects (see GUI_CORE_LTO above).
cflags.gui_core := -O3 -march=$(PORTABLE_MARCH) -DNDEBUG -Wall -Wno-trigraphs -fPIC $(align_cflags)
ifeq ($(GUI_CORE_LTO),1)
cflags.gui_core += -flto -ffat-lto-objects
endif
# Shared library flavor: release optimization plus -fPIC, no sanitizers
cflags.lib := -O3 -flto -march=native -DNDEBUG -Wall -Wno-trigraphs -fPIC $(align_cflags)
lflags.cov := --coverage

ldflags.dev := -pthread $(FSAN_ARG)
ldflags.sanitize := -pthread $(FSAN_ARG)
ldflags.lib := -pthread -flto $(align_ldflags)
ldflags.thread := -pthread -fsanitize=thread
ldflags.vlg := -pthread
# GCC compiles an LTO build's code at the link, so the link takes the debug
# flag too.
ldflags.no_pgo_release := -pthread $(everyday_lto) $(thinlto_cache_ldflag) -gdwarf-4 $(align_ldflags)
ldflags.portable_release := -pthread -flto $(align_ldflags)
ldflags.bai_stats := -pthread $(everyday_lto) $(thinlto_cache_ldflag) -gdwarf-4 $(align_ldflags)
ldflags.pgo_generate := -pthread -flto -gdwarf-4 -fprofile-instr-generate $(PGO_LDFLAGS) $(align_ldflags)
ldflags.pgo_use := -pthread -flto -gdwarf-4 -fprofile-instr-use=$(PGO_PROFILE) $(PGO_LDFLAGS) $(align_ldflags)
ldflags.cov := -pthread
# The test builds link as the builds they test: without -pthread, a test that
# starts a thread itself failed to link under test_no_pgo_release.
ldflags.test_no_pgo_release := $(ldflags.no_pgo_release)
ldflags.test_portable_release := $(ldflags.portable_release)
ldflags.test_bai_stats := $(ldflags.bai_stats)
ldflags.test_pgo_generate := $(ldflags.pgo_generate)
ldflags.test_pgo_use := $(ldflags.pgo_use)

CFLAGS := ${cflags.${BUILD}}

# The instruction-set target compiled into this binary, reported by
# `magpie builders` and recorded by birdtest beside every derived-file hash.
# See src/def/builder_defs.h for why a hash is only meaningful together with
# the build that produced it.
ifneq ($(filter portable_release gui_core,$(BUILD)),)
BUILD_TARGET := $(PORTABLE_MARCH)
else ifneq ($(findstring -march=native,${cflags.${BUILD}}),)
BUILD_TARGET := native
else
BUILD_TARGET := default
endif
CFLAGS += -DMAGPIE_BUILD_TARGET=\"$(BUILD_TARGET)\"

# Emit a .d makefile fragment next to each .o listing the headers it includes
# (-MMD) plus phony targets for those headers (-MP, so deleting a header does
# not break the build). These fragments are -included at the bottom, so editing
# a header recompiles exactly the .c files that include it -- no `make clean`.
DEPFLAGS := -MMD -MP

CFLAGS += $(SIZE_DEFINES)
ifeq ($(BUILD),pgo_use)
CMD_CFLAGS := $(cflags.no_pgo_release) $(SIZE_DEFINES)
else
CMD_CFLAGS := $(CFLAGS)
endif


LFLAGS := ${lflags.${BUILD}}
# Expanded at each link, for the macOS LTO object path below.
LDFLAGS  = ${ldflags.${BUILD}}
LDLIBS   := -lm

# On macOS the debug information stays in the object files, which the
# executable points to. Clang's LTO link compiles its code into a temporary
# object and deletes it afterwards, and the debug information of that code with
# it, so keep that object beside the build's others, one per linked file, or
# with ThinLTO a folder of them. GCC runs its own LTO, and its link driver
# misreads the option.
ifndef WINDOWS
ifeq ($(shell uname -s),Darwin)
ifneq ($(filter -flto -flto=thin,${ldflags.${BUILD}}),)
ifneq ($(filter -gdwarf-4,${ldflags.${BUILD}}),)
ifneq ($(findstring clang,$(CC_VERSION_TEXT)),)
LDFLAGS += -Wl,-object_path_lto,$(OBJ_DIR)/$(@F)$(if $(filter -flto=thin,$(everyday_lto)),.thinlto,.lto.o)
endif
endif
endif
endif
endif

# The HTTP compat layer resolves libcurl with dlopen at runtime rather than
# linking it, so a machine without libcurl still runs every offline command.
# glibc before 2.34 keeps dlopen in a separate libdl; macOS and newer glibc
# have it in libc.
ifdef WINDOWS
  # Windows 10 APIs (FileRenameInfoEx's POSIX rename, VT processing). The
  # 8 MB main-thread stack matches Linux's default: PEG, the endgame and BAI
  # recurse on the calling thread, and MinGW's default is 2 MB.
  CFLAGS += -D_WIN32_WINNT=0x0A00
  CMD_CFLAGS += -D_WIN32_WINNT=0x0A00
  LDFLAGS += -static -Wl,--stack,8388608
  LDLIBS += -lwinhttp
else ifeq ($(shell uname -s),Linux)
  LDLIBS += -ldl
endif

# The belief networks (src/ent/belief_net.c and src/ent/observer_net.c) use
# Apple's Accelerate on macOS, through src/compat/cblas.h. Elsewhere
# BELIEF_USE_BLAS stays undefined and they run their plain C loops.
ifndef WINDOWS
ifeq ($(shell uname -s),Darwin)
  BELIEF_BLAS_CFLAGS := -DBELIEF_USE_BLAS
  CFLAGS += $(BELIEF_BLAS_CFLAGS)
  LDLIBS += -framework Accelerate
endif
endif

# The resources (manifest, icon, version) linked into Windows executables.
comma := ,
ifdef WINDOWS
WINDRES ?= $(subst -gcc,-windres,$(subst -clang,-windres,$(CC)))
MAGPIE_VERSION := $(shell sed -n 's/^\#define MAGPIE_VERSION "\(.*\)"/\1/p' $(SRC_DIR)/impl/config.c)
MAGPIE_VERSION_COMMAS := $(subst .,$(comma),$(MAGPIE_VERSION)),0
RES_OBJ := $(OBJ_DIR)/magpie_resources.o
endif

.PHONY: windows windows_test windows_wine_test windows_image
# notcurses detection for the optional magpie_tui target. Prefer pkg-config;
# fall back to a Homebrew prefix probe on macOS. magpie_tui is opt-in and is
# not part of `all`, so a missing notcurses does not break the default build.
NOTCURSES_HAS_PKGCONFIG := $(shell command -v pkg-config >/dev/null 2>&1 && pkg-config --exists notcurses-core 2>/dev/null && echo yes)
ifeq ($(NOTCURSES_HAS_PKGCONFIG),yes)
    NOTCURSES_CFLAGS := $(shell pkg-config --cflags notcurses-core)
    NOTCURSES_LDLIBS := $(shell pkg-config --libs notcurses-core)
else
    NOTCURSES_BREW_PREFIX := $(shell command -v brew >/dev/null 2>&1 && brew --prefix notcurses 2>/dev/null)
    ifneq ($(wildcard $(NOTCURSES_BREW_PREFIX)/include/notcurses/notcurses.h),)
        NOTCURSES_CFLAGS := -I$(NOTCURSES_BREW_PREFIX)/include
        NOTCURSES_LDLIBS := -L$(NOTCURSES_BREW_PREFIX)/lib -lnotcurses-core
    endif
endif

# FreeType is required for magpie_tui: the 2x board-tile mode rasterizes
# TTF glyphs through it, and the renderer links the library unconditionally
# so the same binary works at both 1x and 2x. Same detection pattern as
# notcurses — pkg-config preferred, Homebrew prefix as macOS fallback.
FREETYPE_HAS_PKGCONFIG := $(shell command -v pkg-config >/dev/null 2>&1 && pkg-config --exists freetype2 2>/dev/null && echo yes)
ifeq ($(FREETYPE_HAS_PKGCONFIG),yes)
    FREETYPE_CFLAGS := $(shell pkg-config --cflags freetype2)
    FREETYPE_LDLIBS := $(shell pkg-config --libs freetype2)
else
    FREETYPE_BREW_PREFIX := $(shell command -v brew >/dev/null 2>&1 && brew --prefix freetype 2>/dev/null)
    ifneq ($(wildcard $(FREETYPE_BREW_PREFIX)/include/freetype2/ft2build.h),)
        FREETYPE_CFLAGS := -I$(FREETYPE_BREW_PREFIX)/include/freetype2
        FREETYPE_LDLIBS := -L$(FREETYPE_BREW_PREFIX)/lib -lfreetype
    endif
endif

# magpie_tui builds engine and tui sources into a separate object tree
# without sanitizers. AddressSanitizer's munmap interception conflicts with
# notcurses/terminfo cleanup on macOS Darwin >= 25 and aborts on exit. The
# default obj/ tree (with sanitizers under BUILD=dev) is unaffected, and
# magpie_test still exercises the engine with ASAN.
#
# Engine sources use the project's release-style flags (no -Werror) since
# they are already linted under BUILD=dev for magpie/magpie_test. TUI
# sources use stricter flags so new code stays in project style.
# Use release-grade optimization for both engine and TUI sources. The
# 2x pixel composite + per-cell fill loops are tight per-pixel work
# that vectorizes well at -O3 -march=native, and the engine's move gen
# is the same code path the release magpie binary uses. -flto lets the
# linker inline across translation units (notably the engine's small
# accessor helpers called from the renderer).
# magpie_tui has its own build flags independent of the top-level BUILD
# variable used for `magpie`. Default is release-grade (-O3 -flto
# -march=native) for the 60fps-on-pixel-blits hot path. Pass
# BUILD=debug to swap in -O1 + AddressSanitizer + UBSan for crash
# troubleshooting; that build is slower, larger, and on macOS aborts on
# exit due to ASAN's munmap interception conflicting with notcurses/
# terminfo cleanup, but it prints a stack trace on SIGSEGV which is
# what makes it worth the noise.
ifeq ($(BUILD),debug)
    TUI_OPT := -O1
    TUI_LTO :=
    TUI_SAN := -fsanitize=address,undefined -fno-omit-frame-pointer
    # Debug build leaves NDEBUG undefined so engine asserts (e.g.,
    # rack_take_letter's underflow check) fire and produce a usable
    # backtrace alongside ASAN/UBSan output.
    TUI_NDEBUG :=
else
    TUI_OPT := -O3
    TUI_LTO := -flto
    TUI_SAN :=
    TUI_NDEBUG := -DNDEBUG
endif

# The release flavors align functions like the optimized magpie builds (see
# align_cflags).
ifneq ($(TUI_FLAVOR),debug)
    TUI_ALIGN_CFLAGS := $(align_cflags)
    TUI_ALIGN_LDFLAGS := $(align_ldflags)
endif

TUI_ENGINE_CFLAGS := $(TUI_OPT) $(TUI_LTO) -march=native -g $(TUI_NDEBUG) -Wall -Wno-trigraphs $(SIZE_DEFINES) $(TUI_ALIGN_CFLAGS) $(TUI_SAN) -MMD -MP
TUI_ENGINE_CFLAGS += $(BELIEF_BLAS_CFLAGS)
TUI_CFLAGS := $(TUI_OPT) $(TUI_LTO) -march=native -g $(TUI_NDEBUG) -Wall -Wno-trigraphs -Wextra -Wshadow -Wstrict-prototypes -Werror $(SIZE_DEFINES) $(TUI_ALIGN_CFLAGS) $(TUI_SAN) -MMD -MP
# The link's align-all-functions is for functions made at an LTO link.
# Without LTO (TUI_LTO=), -falign-functions aligns every function, and
# GNU ld rejects the -plugin-opt form with no LTO plugin loaded.
TUI_LDFLAGS := -pthread $(TUI_LTO) $(if $(TUI_LTO),$(TUI_ALIGN_LDFLAGS)) $(TUI_SAN)

# The release TUI is profile-guided like `make release`: magpie_tui trains
# magpie_pgo_train on TUI_PGO_WORKLOAD (the release's workloads) and
# compiles the engine's sources against that profile. The TUI's own sources
# take none, since training never runs them. The profile has a file of its
# own, which the pgo_* targets leave alone, and is retrained only when an
# engine source or the trainer changes. TUI_PGO=0 builds the release without
# it, which is quicker; without a usable clang it is built without it too.
TUI_PGO ?= 1
TUI_PGO_WORKLOAD ?= release
TUI_PGO_PROFILE ?= $(abspath $(PGO_DIR)/tui-$(TUI_PGO_WORKLOAD).profdata)
TUI_PGO_RAW_DIR ?= $(PGO_DIR)/tui-raw
ifeq ($(TUI_FLAVOR),pgo)
    TUI_ENGINE_CFLAGS += -fprofile-instr-use=$(TUI_PGO_PROFILE) \
                         -Werror=profile-instr-out-of-date \
                         -Wno-profile-instr-unprofiled
    TUI_LDFLAGS += -fprofile-instr-use=$(TUI_PGO_PROFILE)
else ifeq ($(TUI_FLAVOR)$(TUI_PGO),release1)
    # magpie_tui rebuilds itself with PGO_CC as the pgo flavor.
    TUI_PGO_CC := $(if $(PGO_CC_USABLE),$(PGO_CC))
endif

.PHONY: all clean iwyu release core_lib core_lib_path leavegen_pgo_release pgo pgo_sim pgo_peg word_frequencies \
	pgo_toolchain_check \
	pgo_eg peg_eg pgo_workload libmagpie examples magpie_tui \
	magpie_tui_test

all: magpie magpie_test

libmagpie_core.a: $(OBJ_SRC)
	ar rcs $@ $^

# The engine as a static library in this flavor's object folder, where builds
# for two targets or flavors can't overwrite each other. core_lib_path prints
# where it goes.
CORE_LIB := $(OBJ_DIR)/libmagpie_core.a
core_lib: $(CORE_LIB)

$(CORE_LIB): $(OBJ_SRC)
	$(RM) $@
	$(AR) rcs $@ $^

core_lib_path:
	@echo $(CORE_LIB)

# Shared library for embedding magpie; the API surface is src/impl/cmd_api.h
# and only magpie_* symbols are exported. Re-invokes make with BUILD=lib so
# objects are always compiled with -fPIC and without sanitizers.
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
SHARED_LIB := $(BIN_DIR)/libmagpie.dylib
else
SHARED_LIB := $(BIN_DIR)/libmagpie.so
endif

libmagpie:
	@$(MAKE) BUILD=lib $(SHARED_LIB)

$(OBJ_DIR)/libmagpie.map: | $(OBJ_DIR)
	printf '{ global: magpie_*; local: *; };\n' > $@

$(OBJ_DIR)/libmagpie.exports: | $(OBJ_DIR)
	printf '_magpie_*\n' > $@

$(BIN_DIR)/libmagpie.so: $(OBJ_SRC) $(OBJ_DIR)/libmagpie.map | $(BIN_DIR)
	$(CC) -shared $(LDFLAGS) $(LFLAGS) $(OBJ_SRC) $(LDLIBS) -Wl,--version-script=$(OBJ_DIR)/libmagpie.map -o $@

$(BIN_DIR)/libmagpie.dylib: $(OBJ_SRC) $(OBJ_DIR)/libmagpie.exports | $(BIN_DIR)
	$(CC) -dynamiclib $(LDFLAGS) $(LFLAGS) $(OBJ_SRC) $(LDLIBS) -Wl,-exported_symbols_list,$(OBJ_DIR)/libmagpie.exports -o $@

# Example programs embedding magpie through the shared library
ifeq ($(UNAME_S),Darwin)
EXAMPLE_RPATH := -Wl,-rpath,@loader_path
else
EXAMPLE_RPATH := -Wl,-rpath,'$$ORIGIN'
endif

examples: libmagpie
	$(CC) -O2 -Wall -Werror examples/generate_moves.c -L$(BIN_DIR) -lmagpie $(EXAMPLE_RPATH) -o $(BIN_DIR)/generate_moves

# Optimized big builds for both boards: bin/magpie_big and bin/magpie_big21.
.PHONY: big
big:
	$(MAKE) magpie BIG=1 BUILD=no_pgo_release BOARD_DIM=15
	$(MAKE) magpie BIG=1 BUILD=no_pgo_release BOARD_DIM=21

magpie: $(OBJ_SRC) $(OBJ_CMD) $(RES_OBJ) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $(LFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/$@$(BIG_SUFFIX)$(EXE)

magpie_test: $(OBJ_SRC) $(OBJ_TEST) $(RES_OBJ) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $(LFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/$@$(BIG_SUFFIX)$(EXE)

$(RES_OBJ): windows/magpie.rc windows/magpie.manifest windows/magpie.ico $(SRC_DIR)/impl/config.c | $(OBJ_DIR)
	$(WINDRES) -I windows -DMAGPIE_VERSION_TEXT=$(MAGPIE_VERSION) -DMAGPIE_VERSION_COMMAS=$(MAGPIE_VERSION_COMMAS) $< -o $@

ifneq ($(TUI_PGO_CC),)
magpie_tui:
	$(MAKE) magpie_tui CC="$(PGO_CC)" TUI_PGO_USE=1 PGO_LDFLAGS="$(PGO_LDFLAGS)"
else
magpie_tui: $(TUI_OBJ_SRC) $(TUI_OBJ_TUI) $(TUI_MINIAUDIO_OBJ) | $(BIN_DIR)
ifeq ($(TUI_FLAVOR)$(TUI_PGO),release1)
	@echo '*** No clang $(PGO_MIN_CLANG_MAJOR) or newer for the profile-guided TUI; building it without PGO. Pass PGO_CC=<clang> LLVM_PROFDATA=<llvm-profdata> to train it, or TUI_PGO=0 to skip this.'
endif
ifeq ($(strip $(NOTCURSES_CFLAGS)),)
	@echo "magpie_tui: notcurses not found. Install via 'brew install notcurses' (macOS) or 'apt install libnotcurses-dev' (Debian/Ubuntu)."
	@exit 1
else ifeq ($(strip $(FREETYPE_CFLAGS)),)
	@echo "magpie_tui: freetype not found. Install via 'brew install freetype' (macOS) or 'apt install libfreetype-dev' (Debian/Ubuntu)."
	@exit 1
else
	$(CC) $(TUI_LDFLAGS) $^ $(LDLIBS) $(NOTCURSES_LDLIBS) $(FREETYPE_LDLIBS) -lz -o $(BIN_DIR)/$@$(BIG_SUFFIX)
endif
endif

# Runs the instrumented trainer on each part of a workload and merges their
# profiles by weight: $(call pgo_train,workload,raw directory,profile).
define pgo_train
	set -e; set --; \
	for part in $(call pgo_workload_parts,$(1)); do \
		workload="$${part%%:*}"; weight="$${part##*:}"; \
		LLVM_PROFILE_FILE="$(2)/$$workload-%p.profraw" \
			./$(BIN_DIR)/magpie_pgo_train \
				"$$workload" \
				"$(PGO_TRAIN_GAMES)" \
				"$(PGO_TRAIN_TIME_MS)" \
				"$(PGO_TRAIN_SECONDS)" \
				"$(PGO_TRAIN_THREADS)" \
				"$(PGO_LEAVEGEN_DATA_DIR):./data" \
				"$(PGO_LEAVEGEN_TARGET)"; \
		for raw in "$(2)/$$workload"-*.profraw; do \
			set -- "$$@" "-weighted-input=$$weight,$$raw"; \
		done; \
	done; \
	$(LLVM_PROFDATA) merge -sparse -o "$(3)" "$$@"
endef

# Trains the TUI's profile as pgo_workload trains magpie's, into its own raw
# directory and profile.
$(TUI_PGO_PROFILE): $(SRC) $(shell find $(SRC_DIR) -name '*.h') $(TOOLS_DIR)/pgo_train.c
	$(MAKE) pgo_toolchain_check
	$(RM) -r $(TUI_PGO_RAW_DIR) $@
	mkdir -p $(TUI_PGO_RAW_DIR)
	$(MAKE) magpie_pgo_train BUILD=pgo_generate CC="$(PGO_CC)"
	$(call pgo_train,$(TUI_PGO_WORKLOAD),$(abspath $(TUI_PGO_RAW_DIR)),$@)

# Unit tests for the TUI's notcurses-free modules. Run from the repo root.
TUI_TEST_SRC := $(wildcard $(TUI_DIR)/test/*.c)
TUI_TEST_OBJ := $(TUI_TEST_SRC:$(TUI_DIR)/%.c=$(TUI_OBJ_DIR)/$(TUI_DIR)/%.o)
TUI_TESTED_OBJ := $(TUI_OBJ_DIR)/$(TUI_DIR)/tile_input.o

magpie_tui_test: $(TUI_OBJ_SRC) $(TUI_TESTED_OBJ) $(TUI_TEST_OBJ) | $(BIN_DIR)
	$(CC) $(TUI_LDFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/$@

# Tests that drive the TUI's input handling on a game state. They link every
# TUI module but main, so they need notcurses and freetype as magpie_tui does.
# Run from the repo root.
TUI_APP_TEST_SRC := $(wildcard $(TUI_DIR)/test/app/*.c)
TUI_APP_TEST_OBJ := $(TUI_APP_TEST_SRC:$(TUI_DIR)/%.c=$(TUI_OBJ_DIR)/$(TUI_DIR)/%.o)
TUI_APP_TESTED_OBJ := $(filter-out $(TUI_OBJ_DIR)/$(TUI_DIR)/main.o,$(TUI_OBJ_TUI)) $(TUI_MINIAUDIO_OBJ)

magpie_tui_app_test: $(TUI_OBJ_SRC) $(TUI_APP_TESTED_OBJ) $(TUI_APP_TEST_OBJ) | $(BIN_DIR)
	$(CC) $(TUI_LDFLAGS) $^ $(LDLIBS) $(NOTCURSES_LDLIBS) $(FREETYPE_LDLIBS) -lz -o $(BIN_DIR)/$@

# Before the rule for test/, which make 3.81 would otherwise pick first.
$(TUI_OBJ_DIR)/$(TUI_DIR)/test/app/%.o: $(TUI_DIR)/test/app/%.c | $(TUI_OBJ_DIR)/$(TUI_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(TUI_CFLAGS) $(NOTCURSES_CFLAGS) $(FREETYPE_CFLAGS) -c $< -o $@

$(TUI_OBJ_DIR)/$(TUI_DIR)/test/%.o: $(TUI_DIR)/test/%.c | $(TUI_OBJ_DIR)/$(TUI_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(TUI_CFLAGS) -c $< -o $@

magpie_pgo_train: $(OBJ_SRC) $(PGO_TRAIN_OBJ) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $(LFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/$@

word_frequencies: $(OBJ_SRC) $(OBJ_DIR)/$(TOOLS_DIR)/word_frequencies.o | $(BIN_DIR)
	$(CC) $(CFLAGS) $(LDFLAGS) $(LFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/word_frequencies

magpie_convert: $(OBJ_SRC) $(CONVERT_OBJ) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $(LFLAGS) $^ $(LDLIBS) -o $(BIN_DIR)/$@

$(OBJ_DIR)/$(SRC_DIR)/%.o: $(SRC_DIR)/%.c | $(OBJ_DIR) $(OBJ_DIR)/$(SRC_DIR) $(SRC_OBJ_SUBDIRS)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

# The training executable and CLI executable have different `main` functions.
# Keep the CLI entry point out of profile use so its shared symbol name is not
# mistaken for stale profile data; all shared Magpie code remains profiled.
$(OBJ_DIR)/$(CMD_DIR)/%.o: $(CMD_DIR)/%.c | $(OBJ_DIR) $(OBJ_DIR)/$(CMD_DIR)
	$(CC) $(CMD_CFLAGS) $(DEPFLAGS) -c $< -o $@

$(OBJ_DIR)/$(TOOLS_DIR)/%.o: $(TOOLS_DIR)/%.c | $(OBJ_DIR) $(OBJ_DIR)/$(TOOLS_DIR)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

$(TUI_OBJ_DIR)/$(SRC_DIR)/%.o: $(SRC_DIR)/%.c | $(TUI_OBJ_DIR) $(TUI_OBJ_DIR)/$(SRC_DIR) $(TUI_SRC_OBJ_SUBDIRS)
	$(CC) $(TUI_ENGINE_CFLAGS) -c $< -o $@

# Third-party code, built with the TUI's optimization but none of its
# warnings.
$(TUI_MINIAUDIO_OBJ): vendor/miniaudio/miniaudio_impl.c | $(TUI_OBJ_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(TUI_OPT) $(TUI_LTO) -march=native -g $(TUI_NDEBUG) $(TUI_ALIGN_CFLAGS) $(TUI_SAN) -w -MMD -MP -c $< -o $@

$(TUI_OBJ_DIR)/$(TUI_DIR)/%.o: $(TUI_DIR)/%.c | $(TUI_OBJ_DIR) $(TUI_OBJ_DIR)/$(TUI_DIR)
	$(CC) $(TUI_CFLAGS) $(NOTCURSES_CFLAGS) $(FREETYPE_CFLAGS) -c $< -o $@

# Compiler and linker flag changes in this file invalidate every object.
$(OBJ_SRC) $(OBJ_CMD) $(OBJ_TEST) $(PGO_TRAIN_OBJ) $(CONVERT_OBJ) $(OBJ_DIR)/$(TOOLS_DIR)/word_frequencies.o: Makefile

# A newly merged profile must rebuild every profile-use object. Without this
# dependency, make would reuse objects optimized against an older corpus.
ifeq ($(BUILD),pgo_use)
$(OBJ_SRC) $(OBJ_CMD) $(OBJ_TEST): $(PGO_PROFILE)
endif
$(TUI_OBJ_SRC) $(TUI_OBJ_TUI) $(TUI_MINIAUDIO_OBJ): Makefile
ifeq ($(TUI_FLAVOR),pgo)
$(TUI_OBJ_SRC): $(TUI_PGO_PROFILE)
endif

# Optimized test builds keep assertions enabled.
$(OBJ_DIR)/$(TEST_DIR)/%.o: $(TEST_DIR)/%.c | $(OBJ_DIR) $(OBJ_DIR)/$(TEST_DIR) $(TEST_OBJ_SUBDIRS)
	$(CC) $(if $(filter no_pgo_release portable_release bai_stats pgo_generate pgo_use,$(BUILD)),${cflags.test_$(BUILD)},$(CFLAGS)) $(DEPFLAGS) $(SIZE_DEFINES) -c $< -o $@

# Every link waits for $(BIN_DIR), and so for the folder its ThinLTO cache needs.
$(BIN_DIR): | $(THINLTO_CACHE)
$(BIN_DIR) $(OBJ_DIR) $(OBJ_DIR)/$(SRC_DIR) $(OBJ_DIR)/$(CMD_DIR) $(OBJ_DIR)/$(TEST_DIR) $(OBJ_DIR)/$(TOOLS_DIR) $(TUI_OBJ_DIR) $(TUI_OBJ_DIR)/$(SRC_DIR) $(TUI_OBJ_DIR)/$(TUI_DIR) $(SRC_OBJ_SUBDIRS) $(TUI_SRC_OBJ_SUBDIRS) $(TEST_OBJ_SUBDIRS) $(THINLTO_CACHE):
	mkdir -p $@

clean:
	@$(RM) -rv $(BIN_DIR) $(OBJ_ROOT) libmagpie_core.a

# Windows executables, cross-compiled in the pinned llvm-mingw image
# (windows/Dockerfile), so any developer with Docker can build and test them:
#   make windows                       bin/magpie.exe, x86_64
#   make windows WINDOWS_ARCH=aarch64  bin/magpie.exe, arm64
#   make windows_test                  bin/magpie_test.exe
#   make windows_wine_test TESTS=compat  run magpie_test.exe under Wine (x86_64)
# Both use the portable build: the same instruction set as contributor
# binaries (nehalem on x86_64; armv8-a, which every Windows on ARM device
# meets, on arm64), so derived files hash the same as Linux builds for it.
WINDOWS_ARCH ?= x86_64
WINDOWS_IMAGE ?= magpie-llvm-mingw:20261006
ifeq ($(WINDOWS_ARCH),aarch64)
WINDOWS_MARCH := armv8-a
else
WINDOWS_MARCH := nehalem
endif
WINDOWS_MAKE := docker run --rm -u "$$(id -u):$$(id -g)" -e HOME=/tmp/wine-home \
	-v "$(CURDIR)":/src -w /src $(WINDOWS_IMAGE) make BUILD=portable_release \
	PORTABLE_MARCH=$(WINDOWS_MARCH) CC=$(WINDOWS_ARCH)-w64-mingw32-clang

windows_image:
	docker build -q -t $(WINDOWS_IMAGE) windows

windows: windows_image
	$(WINDOWS_MAKE) magpie

windows_test: windows_image
	$(WINDOWS_MAKE) magpie_test

windows_wine_test: windows_test
	docker run --rm -u "$$(id -u):$$(id -g)" -e HOME=/tmp/wine-home -e WINEDEBUG=-all \
		-v "$(CURDIR)":/src -w /src $(WINDOWS_IMAGE) \
		sh -c 'mkdir -p "$$HOME" && wine bin/magpie_test.exe $(TESTS)'

# The production release is trained on simulated games and endgame solves
# (PGO_RELEASE_WORKLOADS), the best general profile in the measured workload
# matrix. Without clang there is nothing to train with, so build the plain
# optimized release rather than fail.
release:
	@if test -n "$(PGO_CC_USABLE)"; then \
		$(MAKE) pgo_workload PGO_WORKLOAD=release; \
	else \
		if test -n "$(PGO_CC_FOUND_MAJOR)"; then \
			echo '*** $(PGO_CC_FOUND) is clang $(PGO_CC_FOUND_MAJOR); the profile-guided release needs clang $(PGO_MIN_CLANG_MAJOR) or newer. Building the plain optimized release instead.'; \
		elif test -n "$(PGO_CC_FOUND)"; then \
			echo '*** $(PGO_CC_FOUND) is not clang; the profile-guided release needs clang $(PGO_MIN_CLANG_MAJOR) or newer. Building the plain optimized release instead.'; \
		else \
			echo '*** No clang on PATH for the profile-guided release; building the plain optimized release instead.'; \
		fi; \
		echo '*** Install clang $(PGO_MIN_CLANG_MAJOR) or newer (Debian/Ubuntu: apt.llvm.org), or pass PGO_CC=<clang> LLVM_PROFDATA=<llvm-profdata>, to train the PGO build.'; \
		$(MAKE) magpie BUILD=no_pgo_release; \
	fi

# Leave generation benefits from its own focused profile.
leavegen_pgo_release:
	$(MAKE) pgo_workload PGO_WORKLOAD=leavegen

# Build a balanced profile using fast PlayChooser games. The chooser sims in
# the midgame, runs PEG with 1..4 tiles in the bag, and solves the endgame.
pgo:
	$(MAKE) pgo_workload PGO_WORKLOAD=general

# Focused profiles for long-running workloads. These all replace bin/magpie
# with a fresh build optimized for the selected workload.
pgo_sim:
	$(MAKE) pgo_workload PGO_WORKLOAD=sim

pgo_peg:
	$(MAKE) pgo_workload PGO_WORKLOAD=peg

pgo_eg:
	$(MAKE) pgo_workload PGO_WORKLOAD=eg

# Accept the originally proposed endgame spelling as an alias.
peg_eg: pgo_eg

# Refuse to start a PGO build without its toolchain, instead of failing on the
# first object file. The instrumentation flags are clang's, so PGO_CC must be
# some clang; LLVM_PROFDATA may carry an `xcrun` prefix.
pgo_toolchain_check:
	@if test -z "$(PGO_CC)"; then \
		echo '*** PGO needs clang $(PGO_MIN_CLANG_MAJOR) or newer and none was found on PATH (clang, clang-21 .. clang-15).'; \
		echo '*** Install clang, or pass PGO_CC=<clang> LLVM_PROFDATA=<llvm-profdata>.'; \
		exit 1; \
	fi
	@if ! command -v "$(PGO_CC)" >/dev/null 2>&1; then \
		echo '*** PGO_CC=$(PGO_CC) was not found on PATH.'; exit 1; \
	fi
	@if ! "$(PGO_CC)" --version 2>/dev/null | grep -qi clang; then \
		echo '*** PGO_CC=$(PGO_CC) is not clang; the PGO instrumentation flags are clang-specific.'; exit 1; \
	fi
	@if test -z "$(PGO_CC_USABLE)"; then \
		echo '*** PGO_CC=$(PGO_CC) is clang $(PGO_CC_FOUND_MAJOR); PGO needs clang $(PGO_MIN_CLANG_MAJOR) or newer (Debian/Ubuntu: apt.llvm.org, e.g. PGO_CC=clang-18 LLVM_PROFDATA=llvm-profdata-18).'; exit 1; \
	fi
	@if test -z "$(LLVM_PROFDATA)" || ! command -v $(firstword $(LLVM_PROFDATA)) >/dev/null 2>&1; then \
		echo '*** PGO needs llvm-profdata (llvm-profdata, llvm-profdata-21 .. -15, or xcrun on macOS); pass LLVM_PROFDATA=<path>.'; exit 1; \
	fi

# Discard all previous profile data, train a freshly instrumented production
# engine, and replace bin/magpie with the profile-guided native build. The
# dedicated driver contains no benchmark harness; it invokes real engine
# workloads directly.
pgo_workload: pgo_toolchain_check
	$(RM) -r $(PGO_RAW_DIR) $(PGO_PROFILE)
	mkdir -p $(PGO_RAW_DIR)
	@if test "$(PGO_WORKLOAD)" = leavegen; then \
		$(RM) -r "$(PGO_LEAVEGEN_DATA_DIR)"; \
		mkdir -p "$(PGO_LEAVEGEN_DATA_DIR)/lexica"; \
	fi
	$(MAKE) -B magpie_pgo_train BUILD=pgo_generate PGO_PROFILE=$(PGO_PROFILE) CC="$(PGO_CC)"
	$(call pgo_train,$(PGO_WORKLOAD),$(abspath $(PGO_RAW_DIR)),$(PGO_PROFILE))
	$(MAKE) -B magpie \
		BUILD=pgo_use \
		PGO_PROFILE="$(PGO_PROFILE)" \
		CC="$(PGO_CC)" \
		PGO_LDFLAGS="$(PGO_LDFLAGS)"

-include $(OBJ_SRC:.o=.d)
-include $(OBJ_CMD:.o=.d)
-include $(OBJ_TEST:.o=.d)
-include $(TUI_OBJ_SRC:.o=.d)
-include $(TUI_OBJ_TUI:.o=.d)
-include $(TUI_MINIAUDIO_OBJ:.o=.d)
-include $(PGO_TRAIN_OBJ:.o=.d)
-include $(CONVERT_OBJ:.o=.d)

-include $(OBJ_DIR)/$(TOOLS_DIR)/word_frequencies.d
