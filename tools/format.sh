#!/usr/bin/env bash
# Formats the C++ sources with clang-format (config: .clang-format). CI checks with clang-format 18.
#   tools/format.sh           rewrite files in place
#   tools/format.sh --check   report differences, change nothing; prints nothing when clean
# CLANG_FORMAT overrides the binary; otherwise clang-format-18 is used when installed.
set -eu
cd "$(dirname "$0")/.."
CF=${CLANG_FORMAT:-}
if [ -z "$CF" ]; then
  if command -v clang-format-18 > /dev/null 2>&1; then CF=clang-format-18; else CF=clang-format; fi
fi
case "$($CF --version)" in
  *"version 18."*) ;;
  *) echo "warning: $CF is not clang-format 18 (CI uses 18); results may differ from CI" >&2 ;;
esac
dirs=$(for d in src tests tools; do [ -d "$d" ] && echo "$d"; done)
# shellcheck disable=SC2086
files=$(find $dirs -type f \( -name '*.h' -o -name '*.cpp' \) | sort)
if [ "${1:-}" = "--check" ]; then
  # shellcheck disable=SC2086
  $CF --dry-run --Werror $files
else
  # shellcheck disable=SC2086
  $CF -i $files
fi
