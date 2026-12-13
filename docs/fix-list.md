# Fix list

Review findings, commit fc389f0, by priority. Each item: problem, fix checklist, "done when".

## 1. Unlocked memory gives only a one-line warning [medium]

**Problem.** `plat::alloc` returns the region after a failed `mlock` (`src/engine/platform_posix.cpp:110-125`) and the
run continues. Only notice: one header line (`src/engine/suite.cpp:358-362`). `print_final_summary`
(`src/engine/suite.cpp:449`) does not repeat it, so the summary can read "total coverage: 100.0% ... no errors" for a run
whose pages may have been swapped. Reproduced without `CAP_IPC_LOCK` and with a 64 KiB `RLIMIT_MEMLOCK`: run completed,
exit 0. Nothing calls `setrlimit`; this is the default for a non-root Linux user.

**Fix.**
- [x] Raise `RLIMIT_MEMLOCK` to the needed size (`setrlimit`) before allocating.
- [x] Memory still unlockable: exit 2 unless `--allow-unlocked`.
- [x] When allowed: repeat "memory NOT locked" in the final summary and the log header. `print_final_summary` prints
      `WARNING: the memory was NOT locked into RAM, ...` under the verdict line; `run_header()` (`suite_summary.cpp`) adds
      `, memory NOT locked` to the first line of the error log. Verdict and exit code unchanged. Unit test
      `suite.unlocked_memory_is_repeated` (it fails when the warning is removed).

**Done when.** Without the memlock right, the run fails fast with a clear message, or its summary says the memory was
not locked.
**Result.** Done. Unit test for the texts; selftest section 2g has a new check for the summary line and the log's first
line. Root ignores `RLIMIT_MEMLOCK`, so 2g skips for a plain root shell; run it as
`setpriv --bounding-set=-ipc_lock,-sys_resource env ONLY=2g VERBOSE=1 bash tools/selftest.sh` (3 checks pass, 0 skipped).
A non-root CI job runs it without that.

## 2. `--coverage` has no range check and can overflow [low]

**Problem.** `--coverage` accepts values up to 2^55 (`src/cli/main_cli.cpp:112`). The stop test multiplies it by the page
count (`src/engine/run.h:249-250`). `--coverage 281474976710656` on a 256 MB region wraps to 0: the run stops at 0.0%
coverage with "coverage target reached", exit 0 (reproduced).

**Fix.**
- [x] Reject values above 100 in the CLI.
- [x] Overflow-safe comparison in `run.h` (`__int128`/`mulhi64`, or divide instead of multiply).
- [x] Unit test for a huge value.

**Done when.** `--coverage 281474976710656` exits 2 with a message; the stop logic has a test that cannot wrap.

## 3. Interrupted or under-covered run exits 0 with "no errors" [low, deliberate at the time]

**Problem.** Ctrl-C after 1 s gives exit 0 and "finished ... no errors" (`src/engine/suite.cpp:204`,
`src/engine/suite.cpp:449-452`). `tools/selftest.sh` asserted this. Automation cannot tell "passed" from "stopped early".

**Fix.**
- [x] Policy decided: exit code and summary label both. Exit 4 and `stopped after Ns: INCOMPLETE, no errors found so far`
      for a stop not requested in advance (Ctrl-C, GUI Stop). Errors found: still 1. `--coverage` target or `--minutes`
      limit ending the run: exit 0, `finished in`, with the reason. Coverage below 100% after all tests is not
      "incomplete" (some tests verify no region pages by design); the summary shows the coverage.
- [x] `tools/selftest.sh` section 4 and the exit-code text in `usage()` updated.

**Done when.** Exit code or summary line distinguishes a finished run from a stopped one.

## 4. Missing README, formatter config, linter config, CI [medium for trust]

**Problem.** No README, no `.clang-format` (`tools/format.sh` names it), no `.clang-tidy`, no tracked CI config.
`build.bat` and a comment at `src/main_gui.cpp:145` refer to a GitHub Actions job and a Windows runner; if one exists
outside the repo, commit it. Nothing in the repo ran the unit tests or `tools/selftest.sh`.

**Fix.**
- [x] README: scope, build, run, exit codes, coverage definition (virtual 4 KiB pages), memory locking, why the
      read/write storm tests race by design.
- [x] `.clang-format` matching the current style, so `tools/format.sh --check` works.
- [x] `.clang-tidy` (`bugprone-*`, `performance-*`, `clang-analyzer-*`).
- [x] CI: build, `unit_tests`, `tools/selftest.sh` (also `SAN=address,undefined`, `SAN=thread`):
      `.github/workflows/ci.yml`. At the time of writing not yet run on GitHub; Windows job never run (no Windows
      toolchain). clang-tidy is report-only.

**Done when.** A fresh clone builds from the README alone; CI is green on a pull request.

## 5. Stricter warnings, at least for the hot-path headers [low]

**Problem.** Build used `-Wall -Wextra` only (`CMakeLists.txt:65`, `:72`). `-Wconversion -Wsign-conversion` gives ~500
warnings, nearly all small non-negative `int` to `u64`, plus `u64` to `double` in printing code. None changes a value on
real input; they would hide a future real one.

**Fix.**
- [x] `-Wconversion -Wsign-conversion -Wshadow` in `ddr5_flags`; warnings fixed, starting with `src/engine/lineio.h`,
      `gen.h`, `coverage.h`, `order.h`, `run.h`. (`DDR5_WARN_FLAGS` in `CMakeLists.txt`, also used by the `ddr5_cpucheck`
      libraries. Clang 18: 65 distinct warnings in 16 files; 457 sign-conversion and 114 `u64`-to-`double` lines before
      de-duplicating header repeats. No `-Wshadow`, no narrowing.)
- [x] `u64`/`size_t` loop counters where the value indexes arrays or multiplies by `kLineBytes`. `kLinesPerPage` is
      `u64`; `u64`-to-`double` conversions in printing code are explicit (`gib()` in `src/engine/suite.cpp`).
- [x] MSVC: keep `/W4`, add `/w44365` (signed/unsigned); C4244/C4267 already on at `/W4`. Not compiled with MSVC at the
      time; the Windows CI job is the first check.

**Done when.** Strict build warning-free, or each remaining warning justified in one line.
**Result.** Clang 18 strict build: 0 warnings. `unit_tests` and `tools/selftest.sh` pass (the selftest fails on any
warning in its own build). One real, harmless sign issue: `sa_flags = SA_RESETHAND` in
`src/engine/platform_posix.cpp` stored an unsigned sign-bit constant in an `int`; now an explicit cast with a comment.
`SAN=address,undefined` and `SAN=thread` selftests not run (no sanitizer runtime there); their compile step is
warning-free.

## 6. Read-after-flush ordering on real hardware [unverified, needs a decision]

**Problem.** `IO::store` and `IO::verify` (`src/engine/lineio.h:13-72`) wrap `CLFLUSH`/`CLFLUSHOPT` with a compiler
barrier (`CBAR()`) only, no `MFENCE`. Write-to-verify phases are safe: the algorithms use `sfence` plus a barrier sync.
Within one march element with several ops on the same line (e.g. `r0 w1 r1`, `src/algos/algo_march.cpp:208-221`) the read
after the flush is unfenced; not confirmed that it comes from DRAM rather than cache.

**Fix.**
- [x] Measure on hardware, with and without `MFENCE`. `tools/flush_order_bench.cpp`
      (`cmake --build <dir> --target flush_order_bench`, not in the default build) times a dependent chain
      `store; flush; [fence]; load` on a 256 MB region against a cache-hit and a DRAM reference. Intel Xeon @ 2.30 GHz
      (cloud VM, 2 vCPUs, DRAM generation unknown; two runs, ns per step, best of 5):

      | sequence                          | CLFLUSH | CLFLUSHOPT |
      |-----------------------------------|---------|------------|
      | HIT: store; load, 4 KiB set       | 14      | 14         |
      | DRAM: plain load, big set         | 183-200 | 143-185    |
      | store; flush; load (as `IO::store`) | 246-248 | **34-39** |
      | store; flush; sfence; load        | 245-248 | 248-304    |
      | store; flush; mfence; load        | 561-633 | 637-657    |
      | store; load, no flush, big set    | 34      | 37         |
      | store NT; load (with or without sfence) | 567-653 | 660-766 |

      **Result.** With CLFLUSHOPT (`--flush auto` on any CPU that has it) the unfenced read after the flush costs a
      cache hit: served from cache or store buffer, not DRAM. With CLFLUSH, or with `sfence`/`mfence` after
      CLFLUSHOPT, the read costs a DRAM access. Non-temporal stores unaffected.
- [x] Fence or document. `src/algos/algo_march.cpp` issues `_mm_mfence()` before every op group that reads lines an
      earlier op of the same element touched, when flush is on (once per burst group; per line only at `burst=1`). Other
      algorithms separate write and verify of a line with `sfence` and a barrier sync; the read/write storm tests read
      another thread's chunk; neither needs a fence. `src/engine/lineio.h` says so in a comment.

**Done when.** A measurement or a written statement of what same-line reads guarantee exists.
**Guarantee.** Flush on: a march read following an op on the same lines reads DRAM. Not covered: other CPUs and real DDR5
hardware (one VM measured; rerun the benchmark on the target), and whether `sfence` alone suffices (measured as DRAM
here, but only `mfence` is architecturally guaranteed to order a load after CLFLUSHOPT).

## 7. Prove it finds real bad memory [validation, not code]

**Problem.** Fault-injection tests plant simulated faults in software; they do not show detection of a failing DIMM.

**Do.**
- [ ] Run on known-bad memory (e.g. a kit at unstable timings that fails MemTest86 or TestMem5); confirm errors reported.
- [ ] Compare time-to-detect against a second tester.
- [ ] Record results in the README.

**Done when.** At least one documented case of real faults caught.

## 8. March parser accepts malformed ops silently [low]

**Problem.** `parse_march` (`src/algos/algo_march.cpp:65-67`) drops ops that are not exactly two characters and takes any
character as the data digit (`op[1] - '0'`). Only the built-in suite feeds it, but a typo in `src/engine/suite_data.cpp`
would change a test with no message.

**Fix.**
- [x] Log every dropped or malformed op like bad elements (`bad march op 'w2' in element 'u(r0,w2)' (use r0, r1, w0 or
      w1)`); a token shorter than 3 characters is reported as a bad element.
- [x] Accept only `0` and `1` as the digit.
- [x] Unit test: `w2`, `x1`, `w10`, `r`, bare `u` each give a message (`tests/algo_tests.cpp`).

**Done when.** `bad_values()` reports a malformed march op.
**Result.** Done; `unit_tests` pass, strict build 0 warnings, built-in suite clean.

## 9. Error log cap fixed at 200 lines [low]

**Problem.** `Cfg::maxLog = 200` (`src/engine/params.h:77`), no option to change it. After 200 errors only counters grow
(deliberate), but a full capture is impossible.

**Fix.**
- [x] `--max-log N` (0 = unlimited) in the CLI and `usage()` (`Settings::maxLog`, default 200, copied to `Cfg::maxLog`;
      in the README option table).
- [x] Console and log say when the cap is reached: `Run::report` writes `NOTE: error log limit reached (N errors
      logged); further errors are only counted...` after the last logged block, once per run.

**Done when.** Option works; cap message appears once per run.
**Result.** Unit tests (cap 200, custom cap, 0 = unlimited, cap above error count); two selftest fault-injection checks
(`--max-log 10` and `0` on the 42 planted lines). GUI keeps 200 (no option there).

## 10. `DDR5TEST_INJECT` defined per library, not per executable [low, fragile]

**Problem.** `CMakeLists.txt:133` set `DDR5TEST_INJECT` PRIVATE on `ddr5engine_inject`, while `src/engine/lineio.h:65`
changes an inline function body on it. `main_cli.cpp` does not include `lineio.h` today, so no mismatch; a future include
from an executable's own source would give one inline function two definitions (ODR violation).

**Fix.**
- [x] Definition PUBLIC on the inject libraries (`ddr5engine_inject`, `ddr5_cpucheck_inject` in `CMakeLists.txt`), so every
      linking target gets it.
- [x] Rule documented: CMake comment above `ddr5_cpucheck_inject`, plus a configure-time `FATAL_ERROR` if a program links
      both `ddr5engine` and `ddr5engine_inject`.

**Done when.** No translation unit of `ddr5test_cli_inject` sees `lineio.h` without the define.
**Result.** `compile_commands.json`: `main_cli.cpp` of `ddr5test_cli_inject` has `-DDDR5TEST_INJECT`, normal targets do
not. A project copy linking both engines into one target fails at configure time with a clear message. `unit_tests` and
full `tools/selftest.sh` pass; strict build 0 warnings.

## 11. GUI problems

Fixed by the GUI rewrite (`gui-rewrite-plan.md`); on Windows only the CI build and smoke test have run.

- [x] After an internal error the status line says "Finished" [medium] (1df64d0)
- [x] GUI never shows the memory size really tested or whether it was locked [medium] (1df64d0)
- [x] Manual input silently clamped; parsed with `_wtoi`/`_wtoi64` [low] (794c391)
- [x] Narrow-to-wide string widening wrong for non-ASCII text [low] (2cde9fc)
- [x] DPI: system-aware only, blurry on mixed-DPI monitors [low] (14af46c)
- [x] Shutdown/logoff and second Ctrl-C not handled defensively [low] (6479d51; no console Ctrl-C in a GUI program)
- [x] Small cleanups (fonts, manifest OS list) [trivial] (9aee406, b1eca62)

## Not reviewed (open)

- [x] `src/engine/inject.cpp`, `src/engine/suite_data.cpp` read. No defect found. Checked: the coverage map floors its page
      count, so `audit_report` cannot index past the audit array; the engine gives each thread at least 2 MB, more than
      the ~4,136 lines `after_fill` touches (it has no `w.n` guard, unlike the other hooks; the smallest window of the
      built-in suite is 64 MB, and only the built-in suite runs in the inject build); suite counts (28 tests, 12 quick) and the test names against their keys (stride list,
      checkerboard scales, dwell and burst lists, 32 chains for `chase_after_fill`). Fixed: two comments named test
      cases that no longer exist (`test_extra_algos`, `test_gui_input`). The hooks that fire "once" use a `static`, so
      they fire once per process, which suits the one-process-per-run selftest.
- [ ] `tools/selftest.sh` not run in full (unit tests and short real runs were).
- [ ] GUI and `platform_win.cpp` read, never compiled or run (no Windows toolchain).
- [ ] Nothing tested on real DDR5 hardware with many cores.
