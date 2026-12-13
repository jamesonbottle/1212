# Shared by tools/selftest.sh and tools/inject_checks.sh (sourced, not run).
# Quiet by default: only FAIL lines (with their diagnostics) and the final line. VERBOSE=1 also prints every
# section header, PASS and SKIP line.
#   sec TITLE        start a section
#   check NAME CMD   run CMD with eval; PASS or FAIL
#   skip TEXT        a check that cannot run here
#   report_done WHAT print the final line; sets the exit status in $fail
V=${VERBOSE:-0}
fail=0 npass=0 nfail=0 nskip=0 SECTION=
sec() {
  local tag=${1%% *}
  SECTION=${tag%.}
  [ "$V" = 1 ] && printf '== %s\n' "$1"
  return 0
}
ok() {
  npass=$((npass + 1))
  [ "$V" = 1 ] && printf '  PASS  %s\n' "$1"
  return 0
}
bad() {
  nfail=$((nfail + 1))
  fail=1
  printf '  FAIL  [%s] %s\n' "$SECTION" "$1"
}
skip() {
  nskip=$((nskip + 1))
  [ "$V" = 1 ] && printf '  SKIP  %s\n' "$1"
  return 0
}
# want TAG: is section TAG selected? (ONLY is a list of tags separated by spaces or commas; empty = all)
want() {
  [ -z "${ONLY:-}" ] && return 0
  case " ${ONLY//,/ } " in *" $1 "*) return 0 ;; esac
  return 1
}
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
# report_done WHAT [WHERE]: WHERE is shown on failure (where the outputs are)
report_done() {
  [ "$V" = 1 ] && echo
  if [ "$fail" -eq 0 ]; then
    echo "$1 PASSED: $npass checks, $nskip skipped"
  else
    echo "$1 FAILED: $nfail of $((npass + nfail)) checks failed, $nskip skipped${2:+ ($2)}"
  fi
}
