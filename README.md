# ddr5ramtest

In-OS DDR5 memory tester. Fills a large RAM region with test data, reads it back, reports every mismatching 64-byte line
with the failing DQ lanes and bits. One engine drives a console program (`ddr5test_cli`, Linux and Windows) and a Windows
GUI (`ddr5ramtest.exe`).

## Features

- Built-in suite of 28 tests (`ddr5test_cli --list`; `Q` = `--quick` set):
  - data patterns: solid, checkerboards, walking bits, stressapptest-style, per-DQ-lane (SSO, crosstalk, pulse, skew,
    PRBS), hash, address-in-address;
  - access orders: sequential, reverse, random, bit-reversed, Gray, butterfly, power-of-2 strides toggling every bank,
    bank group and row bit;
  - march tests (MATS+, March C-, PMOVI, others); bus-turnaround and write/read adjacency timing; non-temporal and SSE2
    accesses; idle gaps between write and verify; disturb traffic on a neighbouring window;
  - pointer chase, bulk copy engines, evolving data, page shuffle, read/write storms, cache coherency.
- Flushes each line after access (`CLFLUSHOPT`, else `CLFLUSH`) so reads hit DRAM; `--cache`, `--flush` change this.
- All logical CPUs; default 90 % of free memory, locked into RAM.
- Random seed per run; `--seed` with the same `-mb` and `-t` repeats it.
- Per bad line: address, expected and actual data, failing DQ lanes and bits, whether a re-read returned the same wrong
  data.

## Requirements

x86-64 with AVX2. Linux: Clang (C++20), CMake 3.20+. Windows: Visual Studio 2022 (MSVC), CMake.

## Build

Linux:

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --target ddr5test_cli unit_tests -j
```

Output goes to `build/` (`-DDDR5_OUTPUT_DIR=...` changes it).

Windows (x64 Native Tools Command Prompt for VS):

```bat
build.bat
```

Builds `build\ddr5ramtest.exe` (GUI), `build\ddr5test_cli.exe`, `build\unit_tests.exe`. `DDR5_WARNINGS_AS_ERRORS=ON`
adds `/WX`.

CMake options: `DDR5_SANITIZE` (`thread` or `address,undefined`), `DDR5_CHECK_SYNC=ON` (all workers must make the same
number of barrier calls), `DDR5_VERSION` (version text).

## Run

```sh
./build/ddr5test_cli                      # all tests, one loop
./build/ddr5test_cli --quick -mb 4096     # quick set, 4 GiB region
./build/ddr5test_cli --coverage 100       # until every page is verified
./build/ddr5test_cli --minutes 30 -l 0    # loop for 30 minutes
./build/ddr5test_cli -f "Page shuffle"    # tests whose name contains the filter
```

| Option | Meaning |
| --- | --- |
| `-mb MB` | Region size; `0` or omitted = 90 % of free memory. |
| `-t N` | Worker threads; default every logical CPU. |
| `-l N` | Suite loops (`0` = until another limit stops it). |
| `-f TEXT` | Only tests whose name contains `TEXT`. |
| `--quick` | Quick subset. |
| `--coverage PCT` | Stop when `PCT` percent of pages are verified. |
| `--minutes N`, `--test-seconds N` | Run time limit, per-test time budget. |
| `--seed N` | Repeat a run. |
| `--stop-on-error` / `--keep-going` | Stop at the first error / carry on (CLI default). |
| `--allow-unlocked` | Continue when memory cannot be locked. |
| `--no-large-pages` | Do not request large pages. |
| `--log FILE` | Log file (default `ddr5test.log`). |
| `--max-log N` | Error blocks written to console and log (default 200, `0` = unlimited). Later errors are only counted; a note says so once. |

`ddr5test_cli --help` lists all options.

### Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Finished, no errors (also when a `--coverage` or `--minutes` limit ended the run). |
| 1 | Memory errors found. |
| 2 | Could not start: bad option, unopenable log file, not enough memory, memory not lockable. |
| 3 | Internal error. |
| 4 | Stopped early (Ctrl-C, GUI Stop) with no errors so far; summary says `INCOMPLETE`. |

First Ctrl-C ends the current step and prints the summary; the second exits at once.

### Coverage

Share of the region's virtual 4 KiB pages whose 64 lines were all verified at least once. The summary prints it with the
number of verified passes (`total verified passes`).

### Memory locking

The region is locked (`mlock` on Linux, `VirtualLock` on Windows) so every access reaches memory. Linux: `RLIMIT_MEMLOCK`
is raised to the region size up to the hard limit; raise the hard limit (e.g. `/etc/security/limits.conf`,
`CAP_IPC_LOCK`/`CAP_SYS_RESOURCE`) or lower `-mb`. Locking failure: exit 2; `--allow-unlocked` continues and says
`memory NOT locked` three times: in the start header (normal header: `memory locked`), in the first line of the error log
(`..., version X, memory NOT locked ----`) and as a `WARNING` line under the verdict of the final summary. The verdict and
exit code do not change, but a "no errors" next to that warning is not a test of the RAM: pages may have been swapped.

### Output

Console: header (version, seed, threads, size, lock state), one line per test, summary. Log: up to 200 `ERROR` lines per
run, then only counters grow.

## Read/write storm tests

The four "Read/write storm" tests run a writer and a reader on the same memory. The writer rewrites a chunk with the data
it already holds; the reader verifies that chunk, so any mismatch is a real error whether the read lands before or after
a rewrite. Loads and stores are plain and unsynchronised on purpose, to create concurrent traffic on the same rows.
ThreadSanitizer flags them; `tools/selftest.sh` skips them under `SAN=thread`.

## Windows GUI

`ddr5ramtest.exe`, four tabs. No settings are saved: every start shows the defaults.

| Tab | Contents |
| --- | --- |
| Testing | Megabytes (empty = automatic), Threads (empty = all usable CPUs), beep and stop on error, status, Start/Stop. |
| Advanced | CPU cache mode, RNG, full or quick set, FPU stress, **Allow unlocked memory** (off by default), large pages help. |
| Limits | Loops, minutes, coverage percent (empty or 0 = until stopped), error reports written (empty = 200, 0 = all). |
| Output | Text of the run, copy to clipboard, the log file in use, open the log or its folder. |

A number that is not valid is never changed or clamped: the line under the field gives the range and Start is disabled.

The status line ends as **Finished** (no errors), **Stopped**, **Stopped (errors found)**, **Errors found - ...** (says
where the log is), **Could not start** or **Internal error**; "(interrupted by sleep)" is added when the computer slept.

The log is `%LOCALAPPDATA%\ddr5ramtest\ddr5ramtest.log` (appended), or `%TEMP%\ddr5ramtest.log` when that cannot be
opened.

Large pages need the "Lock pages in memory" right: run `secpol.msc` (not in Windows Home), Local Policies, User Rights
Assignment, add your account, sign out and in. With an administrator account also use "Run as administrator". The test
works without them.

`ddr5ramtest.exe --selftest` is the smoke test CI runs (hidden window, short run, exit code 0 or 3). Manual checks:
`docs/gui-test.md`.

## Tests

```sh
tools/check.sh                       # format + build + unit tests; one line on success
bash tools/selftest.sh               # Linux self-test; prints FAIL lines and one final line (VERBOSE=1: every check)
SAN=address,undefined bash tools/selftest.sh
SAN=thread bash tools/selftest.sh
ONLY="2b 4b" bash tools/selftest.sh   # only these sections (also `ctest -L slow`: one ctest test per section)
ctest --output-on-failure            # from the build directory
tools/ci_failures.sh [RUN_ID]        # failing lines of a CI run (default: latest of this branch; needs gh)
```

`tools/selftest.sh` builds the tester and runs: unit tests, a clean run of every test group, option checks, seed
reproduction, log-file and CPU-restriction behaviour, memory-lock refusal, fault injection (`ddr5test_cli_inject` plants
known faults; each must be found), coverage audit, SIGINT stop in every test. `CXX` selects the compiler (default
`clang++`). Unit tests: `tests/`, one `<module>_tests.cpp` per source module.

## Formatting and static analysis

```sh
bash tools/format.sh [--check]   # clang-format (config: .clang-format); --check is silent when clean
clang-tidy -p build/cmake FILES  # config: .clang-tidy; the file list is in .github/workflows/ci.yml
```

CI uses clang-format 18; `tools/format.sh` prefers `clang-format-18`. CI (`.github/workflows/ci.yml`), every push and pull
request: format check, clang-tidy (report only), Linux (Clang) and Windows (MSVC) builds with unit tests, self-test.

## Extra algorithms

`src/engine/suite_data.cpp` defines the built-in suite. Two further algorithms can be added to it: `hammer` (n-sided row
hammer; keys `rowstride`, `aggressors`, `acts`, `rounds`) and `probe` (row-hit vs row-conflict latency by address
distance, informational; keys `samples`, `stride`). Edit the suite, rebuild, run `unit_tests` (`algo.extra_algos` covers
both).

## Layout

| Path | Contents |
| --- | --- |
| `src/engine/` | Test engine: run loop, suite (`suite_data.cpp` = suite table), data generators, address orders, coverage, platform layer, fault-injection hooks. |
| `src/algos/` | `algo.{h,cpp}` registry; one `algo_<name>.{h,cpp}` per algorithm. |
| `src/gui/` | Windows GUI and its platform-independent logic. |
| `src/cli/` | Console front-end. |
| `tests/` | Unit tests, one file per source module. |
| `tools/` | `check.sh`, `selftest.sh`, `inject_checks.sh`, `report.sh`, `format.sh`, `ci_failures.sh`, `flush_order_bench.cpp`. |
| `docs/` | `fix-list.md` (review findings, with open items), `gui-rewrite-plan.md` (GUI plan), `gui-test.md`. |
| `third_party/` | doctest (vendored, unmodified). |
| `CHANGELOG.md` | Changes by release. |
| `build.bat` | Windows build. |
