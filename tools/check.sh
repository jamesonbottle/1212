#!/usr/bin/env bash
# Pre-commit check: format, build, unit tests. One line on success; on failure only what failed.
#   tools/check.sh              VERBOSE=1 shows the full output of every step
# Environment: CXX (default clang++), BUILD_DIR (default build/check; never touches the binaries in build/).
# Not covered: the Win32 GUI files (src/gui/gui_main, gui_window, gui_text, gui_dpi) and platform_win.cpp need
# MSVC; the CI Windows job builds them. Slower checks: tools/selftest.sh.
set -u
cd "$(dirname "$0")/.."
CXX=${CXX:-clang++}
B=${BUILD_DIR:-build/check}
V=${VERBOSE:-0}
t0=$SECONDS
mkdir -p "$B"

die() { echo "check FAILED: $1"; shift; [ $# -gt 0 ] && printf '%s\n' "$@"; exit 1; }
# first N lines of stdin, with a note when more were cut
first() { local n=$1 buf; buf=$(cat); printf '%s\n' "$buf" | head -n "$n"; [ "$(printf '%s\n' "$buf" | wc -l)" -gt "$n" ] && echo "  ... (more in $B/)"; return 0; }

# 1. format (the same clang-format version as CI, see tools/format.sh)
out=$(bash tools/format.sh --check 2>&1)
if [ $? -ne 0 ]; then
  [ "$V" = 1 ] && printf '%s\n' "$out"
  die "format: run tools/format.sh" "$(printf '%s\n' "$out" | grep ': error:' | cut -d: -f1 | sort | uniq -c | first 20)"
fi

# 2. configure and build
gen=(); command -v ninja > /dev/null 2>&1 && gen=(-G Ninja)
cmake -S . -B "$B/cmake" "${gen[@]}" -DCMAKE_CXX_COMPILER="$CXX" -DDDR5_OUTPUT_DIR="$PWD/$B/out" > "$B/cmake.log" 2>&1 ||
  die "cmake configure" "$(first 20 < "$B/cmake.log")"
cmake --build "$B/cmake" --target ddr5test_cli ddr5test_cli_inject unit_tests ddr5gui_logic -j "$(nproc 2> /dev/null || echo 2)" \
  > "$B/build.log" 2>&1
rc=$?
[ "$V" = 1 ] && cat "$B/build.log"
[ $rc -eq 0 ] || die "build" "$(grep -E 'error|FAILED' "$B/build.log" | first 30)"
# the tree is kept free of warnings (see CMakeLists.txt)
grep -q 'warning:' "$B/build.log" && die "build has warnings" "$(grep 'warning:' "$B/build.log" | sort -u | first 20)"

# 3. unit tests
"$B/out/unit_tests" > "$B/unit.out" 2>&1
rc=$?
[ "$V" = 1 ] && cat "$B/unit.out"
[ $rc -eq 0 ] || die "unit tests" "$( { grep -E 'ERROR:|logged:|FAILED' "$B/unit.out" | grep . || tail -20 "$B/unit.out"; } | first 30)"

echo "check OK: format, build (0 warnings), unit tests in $((SECONDS - t0))s"
