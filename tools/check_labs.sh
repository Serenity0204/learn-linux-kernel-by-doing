#!/bin/bash
# tools/check_labs.sh [-n repeats] [lab ...]    e.g. tools/check_labs.sh -n 3 ch07/1 ch08/2 (default: all labs)
# Every starter must fail and every solution must pass, <repeats> times. Different labs run side by side.
set -uo pipefail
cd "$(dirname "$0")/.."; n=1; [ "${1:-}" = -n ] && { n=$2; shift 2; }
[ $# -gt 0 ] || set -- $(ls -d steps/ch*/labs/lab*_* | sed -E 's|steps/(ch[0-9]+)_[^/]*/labs/lab([0-9]+)_.*|\1/\2|')
one() {
  local out; out=$(env/lab test "$1" --starter 2>&1) && { echo "✗ $1: the starter passes"; return 1; }
  for ((i = 1; i <= $2; i++)); do
    out=$(env/lab test "$1" --solution 2>&1) || { printf '✗ %s: the solution fails (run %d)\n%s\n' "$1" "$i" "$out"; return 1; }
  done
  echo "✓ $1: starter fails, solution passes $2 times"
}
export -f one
printf '%s\n' "$@" | xargs -P "${JOBS:-3}" -I{} bash -c "one {} $n"
