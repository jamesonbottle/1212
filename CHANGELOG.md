# Changelog

## Unreleased
- Sources moved to `src/engine`, `src/algos`, `src/gui`, `src/cli`; `run.h`, `suite.cpp` and the unit tests split by module.
- Unit tests use doctest (vendored in `third_party/`); each test case is also a ctest test.
- `Run` has a lifecycle API and read-only views instead of friend classes; one registry row per algorithm.
- Quiet scripts: `tools/check.sh`, summary-mode `selftest.sh`, `tools/ci_failures.sh`.
- Compiled binaries are no longer tracked in `build/`.
