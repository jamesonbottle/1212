# ddr5ramtest

DDR5 memory tester, C++20. One engine, two front-ends: CLI (`ddr5test_cli`) and Windows GUI.
Clang on Linux, MSVC on Windows.

## Commands
- `tools/check.sh`: format + build + unit tests, one line on success. Run before every commit.
- `tools/format.sh [--check]`: clang-format 18. CI checks with 18; the script prefers `clang-format-18`,
  else set `CLANG_FORMAT=clang-format-18`.
- `bash tools/selftest.sh`: slow (minutes). Prints FAIL lines and one final line; `VERBOSE=1` lists every check.
  `SAN=address,undefined` or `SAN=thread` for sanitizers; `ONLY="2b 3"` runs just those sections (also `ctest -L slow`,
  one ctest test per section).
- `tools/ci_failures.sh [RUN_ID]`: only the failing lines of the latest CI run of this branch (needs `gh`).
  Never dump raw CI logs.
- Manual build: `cmake -S . -B build/check/cmake -G Ninja -DCMAKE_CXX_COMPILER=clang++
  -DDDR5_OUTPUT_DIR=$PWD/build/check/out`. Targets: `ddr5test_cli ddr5test_cli_inject unit_tests ddr5gui_logic`.
  Test binary: `build/check/out/unit_tests`.
- Default output dir is `build/` (untracked).

## Layout (`src/`; includes are rooted there: `#include "engine/run.h"`)
- `engine/`: everything except algorithms and front-ends.
  - run loop and API: `run.h`, `run.cpp`, `run_data.h`.
    Templates `run_loops.h` (for_jobs, walk*) and `run_parallel.h` (Run::parallel): users include them, run.h does not.
  - suite: `suite.*` (selection, driver), `suite_summary.*` (end-of-run report), `fpu.*` (--fpu stress).
  - `params.*`, `seed.*`, `sizing.h`.
  - data generators `gen.*`, address orders `order.*`, `coverage.h`, line access and flush `lineio.h`, `flush.*`.
  - OS layer: `platform.h`, `platform_posix.cpp`, `platform_win.cpp`; CPU checks `cpu_check.*`, `cpu_set.h`.
  - `suite_data.cpp`: built-in test table, data only.
  - `inject.*`, `audit.h`: fault-injection hooks, only in the `*_inject` targets.
    A program links `ddr5engine` or `ddr5engine_inject`, never both.
- `algos/`: `algo.h` (registry, shared helpers, `IoOpts`).
  - `algo.cpp`: the registry, one row per algorithm with its entry point and keys.
  - One `algo_<name>.{h,cpp}` per algorithm: fill march hammer copy chase rwstorm evolve probe pagemix coherency.
  - Each header holds the entry point, `<Name>Opts` and private helpers.
- `gui/`: Windows GUI.
  - Win32 only in `gui_main/gui_window/gui_text/gui_dpi.cpp` and `app.rc`.
  - `gui_run.cpp`, `gui_model.h`, `gui_layout.h`, `start_guard.h`, `stop_gate.h`: plain C++, built and tested on Linux.
- `cli/main_cli.cpp`: console front-end.
- `tests/`: doctest. One `<module>_tests.cpp` per source module, `main.cpp`, `test_harness.h`, `direct_run.h`.
- `third_party/doctest/`: vendored, unmodified.

## Conventions
- New unit test: add a `TEST_CASE("<module>.<name>")` to `tests/<module>_tests.cpp`; it registers itself.
  `CHECK(a == b)` prints both values; `CHECK_MESSAGE(cond, "text " << value)` adds context. Wrap a condition with
  `&&`, `||` or `?:` in parentheses. New test file: list it in `UNIT_TEST_SOURCES` (CMakeLists.txt) and nothing else.
- Run one test: `build/check/out/unit_tests -tc='gen.*'` (`--list-test-cases` lists them).
  `ctest -LE slow` runs every test case as its own ctest test.
- New source file: add it to `ENGINE_SOURCES` or the target in CMakeLists.txt.
- New suite test: edit `suite_data.cpp`. Its keys must be read by the algorithm and listed in its registry row
  (`algo.cpp`); `suite.suite_keys` and `algo.shared_key_sets` catch drift.
- Keep the Clang build at 0 warnings (`-Wconversion -Wsign-conversion -Wshadow`; `check.sh` fails on any).
  CI builds MSVC with `/WX`.
- Windows-only code cannot be compiled here; the CI Windows job is the check.

## Skip (do not read unless asked)
- `docs/`: `fix-list.md`, `gui-rewrite-plan.md` (long plans with open items; read only when working on them).
- `build/`: build output. `third_party/`: vendored code.
- Linux tasks: `src/gui/gui_{main,window,text,dpi}.cpp`, `src/gui/app.*`, `src/engine/platform_win.cpp`, `build.bat`.
- `src/engine/suite_data.cpp` (table) unless changing a test.
- `tools/selftest.sh`, `tools/inject_checks.sh` (about 400 lines of shell) unless changing them.
- `.github/workflows/ci.yml`: jobs are format (clang-format 18), tidy (report only), linux,
  selftest (SAN none, `address,undefined`, `thread`), windows.
