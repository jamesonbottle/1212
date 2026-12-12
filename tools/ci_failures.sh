#!/usr/bin/env bash
# Prints only the failing lines of the failed jobs of a GitHub Actions run (needs the gh CLI).
#   tools/ci_failures.sh            latest run of the current branch
#   tools/ci_failures.sh RUN_ID     a given run
#   tools/ci_failures.sh -n 60      lines per job (default 40)
#   gh run view RUN_ID --log-failed | tools/ci_failures.sh --stdin     filter a log you already have
set -u
max=40 run= stdin=0
while [ $# -gt 0 ]; do
  case $1 in
    -n) max=${2:?-n needs a number}; shift 2 ;;
    --stdin) stdin=1; shift ;;
    -h | --help) sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) run=$1; shift ;;
  esac
done

# stdin: gh log lines "JOB<TAB>STEP<TAB>TIMESTAMP TEXT". Output: per job, a header and the matching lines.
filter() {
  awk -F'\t' -v max="$max" '
    function header(j, s) { if (!(j in hdr)) { hdr[j] = 1; print "== " j (s == "" || s == "UNKNOWN STEP" ? "" : " / " s) } }
    function emit(j, s, text) {
      header(j, s)
      if (++hits[j] <= max) print "  " substr(text, 1, 220)
      else if (hits[j] == max + 1) print "  ... (more; raise -n)"
    }
    # compiler and clang-format diagnostics, one line per file and message: file:first-last: message (xN)
    function flush_diag(j, s,   i, k, t) {
      for (i = 1; i <= nd; i++) {
        k = dk[i]
        t = sprintf("%s:%d%s: %s%s", df[k], dmin[k], (dmax[k] > dmin[k] ? "-" dmax[k] : ""), dm[k], (dn[k] > 1 ? " (x" dn[k] ")" : ""))
        emit(j, s, t)
      }
      nd = 0; delete dmin; delete dmax; delete dn; delete df; delete dm; delete dk
    }
    {
      job = $1; step = $2; line = $3; for (i = 4; i <= NF; i++) line = line "\t" $i
      sub(/^[0-9T:.Z-]+ /, "", line); gsub(/\033\[[0-9;]*m/, "", line); gsub(/\r/, "", line)
      if (job != pj) { if (pj != "") flush_diag(pj, ps); pj = job }
      ps = step
      if (!(job in seen)) { seen[job] = 1; order[++nj] = job }
      keep[job] = keep[job] "\n" line; if (++cnt[job] > 15) { sub(/^[^\n]*\n/, "", keep[job]); cnt[job]-- }
      if (match(line, /^[^ :]+:[0-9]+:[0-9]+: (error|warning): /)) {
        split(line, a, ":"); f = a[1]; ln = a[2] + 0
        kind = (substr(line, RSTART, RLENGTH) ~ /warning/) ? "warning: " : "error: "
        msg = substr(line, RLENGTH + 1); k = f SUBSEP kind msg
        if (!(k in dn)) { dk[++nd] = k; df[k] = f; dm[k] = kind msg; dmin[k] = ln; dmax[k] = ln }
        dn[k]++; if (ln < dmin[k]) dmin[k] = ln; if (ln > dmax[k]) dmax[k] = ln
        next
      }
      if (line ~ /##\[error\]|[Ee]rror:|^ *FAIL|FAILED|[Ff]ailed|Assertion|Sanitizer|undefined reference|fatal:|SELFTEST|unit tests:/)
        emit(job, step, line)
    }
    END {
      flush_diag(pj, ps)
      for (j = 1; j <= nj; j++) if (hits[order[j]] == 0) {   # a failed job with no recognised failure line: its last lines
        print "== " order[j] " (no failure pattern matched; last lines)"
        n = split(keep[order[j]], t, "\n"); for (i = 1; i <= n; i++) if (t[i] != "") print "  " substr(t[i], 1, 220)
      }
    }'
}

if [ $stdin = 1 ]; then filter; exit 0; fi

command -v gh > /dev/null 2>&1 || { echo "ci_failures: the gh CLI is not installed" >&2; exit 2; }
if [ -z "$run" ]; then
  br=$(git rev-parse --abbrev-ref HEAD 2> /dev/null) || { echo "ci_failures: not in a git repository" >&2; exit 2; }
  run=$(gh run list --branch "$br" --limit 1 --json databaseId --jq '.[0].databaseId // empty') || exit 2
  [ -n "$run" ] || { echo "ci_failures: no CI run for branch $br" >&2; exit 2; }
fi
head=$(gh run view "$run" --json status,conclusion,headBranch,headSha --jq '"\(.status)/\(.conclusion) on \(.headBranch) @ \(.headSha[0:7])"') || exit 2
echo "run $run: $head"
case $head in
  *completed/success*) exit 0 ;;
  *completed/*) ;;
  *) echo "not finished; failed jobs so far:" ;;
esac
gh run view "$run" --log-failed 2> /dev/null | filter
