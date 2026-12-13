# Changelog

## Unreleased
- A run on memory that could not be locked (`--allow-unlocked`, or a stop during the locking) now says so in the final
  summary and in the first line of the error log, not only in the start header.
- GUI: tooltips on the number fields, a label for the run text, errors also named in words, taskbar flash on errors.
- GUI: a run interrupted by sleep says so; theme and text-size changes apply while running.
- GUI: "Large pages" says why there are none, before a run too; new Large pages help button on the Advanced tab.
- GUI: the log file moved from next to the exe to `%LOCALAPPDATA%\ddr5ramtest\ddr5ramtest.log` (falls back to the temp
  folder); the Output tab names it and has Open log and Open log folder buttons.
- GUI: logoff and shutdown stop a running test and close the log; closing the window twice no longer force-quits.
- GUI: shows the tested memory, lock state and large pages; new Output tab with copy to clipboard; each way a run can
  end has its own status text; group boxes are painted correctly.
- Sources moved to `src/engine`, `src/algos`, `src/gui`, `src/cli`; `run.h`, `suite.cpp` and the unit tests split by module.
- Unit tests use doctest (vendored in `third_party/`); each test case is also a ctest test.
- `Run` has a lifecycle API and read-only views instead of friend classes; one registry row per algorithm.
- Quiet scripts: `tools/check.sh`, summary-mode `selftest.sh`, `tools/ci_failures.sh`.
- Compiled binaries are no longer tracked in `build/`.
