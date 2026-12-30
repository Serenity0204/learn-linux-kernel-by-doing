#!/bin/bash
# The quality gate: all automatic checks of one unit.
#   tools/gate.sh ch11          the chapter and all its labs
#   tools/gate.sh ch11/1        one lab
#   tools/gate.sh mynvme 3      a project, steps 1 to 3
#   --static                    without the VM runs (quick, while writing; not enough to hand in)
# Quiet when all is well. JOBS = VMs side by side (default 3). Logs and PNGs: $GATE_OUT.
set -uo pipefail
cd "$(dirname "$0")/.." || exit 2
usage() { sed -n '2,7s/^# \?//p' "$0"; exit 2; }
static=; [ "${1:-}" = --static ] && { static=1; shift; }
[ $# -ge 1 ] && [ $# -le 2 ] || usage
source env/common.sh
[ -f "$LINUX/scripts/checkpatch.pl" ] || { echo "no kernel source in $LINUX: set LKD_WORK" >&2; exit 2; }
export PYTHONDONTWRITEBYTECODE=1
unit=$1; last=${2:-}
if [ -n "$last" ]; then
  [ -d "projects/$unit" ] || { echo "no project $unit" >&2; exit 2; }
  [[ $last =~ ^[0-9]+$ ]] || usage
else
  chapter=$(ls -d steps/"${unit%%/*}"_* 2>/dev/null) || { echo "no chapter ${unit%%/*}" >&2; exit 2; }
  labdirs=()
  pattern=lab*_*; [[ $unit == */* ]] && pattern=lab${unit##*/}_*
  for d in "$chapter"/labs/$pattern; do [ -d "$d" ] && labdirs+=("$d"); done
  [[ $unit != */* ]] || [ ${#labdirs[@]} -gt 0 ] || { echo "no lab $unit" >&2; exit 2; }
fi
export GATE_OUT=${GATE_OUT:-${TMPDIR:-/tmp}/lkd-gate/${unit/\//-}${last:+-$last}}
rm -rf "$GATE_OUT"; mkdir -p "$GATE_OUT/fail" "$GATE_OUT/skip"

# ---- static parts, each in the background; a part that fails leaves fail/<name> ----
part() {  # part <name> <command...>
  local name=$1; shift
  ( "$@" > "$GATE_OUT/$name.log" 2>&1 || cp "$GATE_OUT/$name.log" "$GATE_OUT/fail/$name" ) &
}

text() { python3 tools/check_chapter.py "$unit" $last > "$GATE_OUT/refs.txt"; }

# Folders whose C code must pass checkpatch --strict.
code_dirs() {
  if [ -n "$last" ]; then
    for ((n = 0; n <= last; n++)); do printf 'projects/%s/src/step%02d\n' "$unit" "$n"; done
    for d in projects/"$unit"/src/start*; do [ ! -d "$d" ] || echo "$d"; done
    echo "projects/$unit/tests"
  else
    [[ $unit == */* ]] || echo "$chapter/demo"
    for d in "${labdirs[@]}"; do echo "$d/solution"; done
  fi
}
style() {
  local bad=0 d f out ignore
  while read -r d; do
    [ -d "$d" ] || continue
    while read -r f; do
      ignore=
      # userspace programs have no ARRAY_SIZE() or READ_ONCE(); TRACE_EVENT() headers have their own layout
      [[ $f == */user/* || $f == */tests/* ]] && ignore=VOLATILE,ARRAY_SIZE,EMBEDDED_FUNCTION_NAME
      [[ $f == *_trace.h ]] && ignore=OPEN_ENDED_LINE,PARENTHESIS_ALIGNMENT
      # a checkpatch.ignore next to the code: one "TYPE  reason" per line
      [ -f "$(dirname "$d")/checkpatch.ignore" ] && ignore+=,$(awk '!/^#/ && NF > 1 {print $1}' "$(dirname "$d")/checkpatch.ignore" | paste -sd,)
      out=$(perl "$LINUX/scripts/checkpatch.pl" --no-tree --strict --terse --show-types ${ignore:+--ignore "${ignore#,}"} -f "$f" 2>&1) || { bad=1; echo "$out" | head -20; continue; }
      if grep -Eq ' (ERROR|WARNING|CHECK):' <<< "$out"; then grep -E ' (ERROR|WARNING|CHECK):' <<< "$out"; bad=1; fi
    done < <(find "$d" -name '*.[ch]' ! -name '*.mod.c' | sort)
  done < <(code_dirs)
  return $bad
}

figures() {
  local bad=0 d i=0 dirs=() svgs=()
  if [ -n "$last" ]; then
    dirs=("projects/$unit/images")
    for ((n = 1; n <= last; n++)); do dirs+=("$(printf 'projects/%s/docs/step%02d/images' "$unit" "$n")"); done
  else
    [[ $unit == */* ]] || dirs=("$chapter/images")
    for d in "${labdirs[@]}"; do dirs+=("$d/images"); done
  fi
  for d in "${dirs[@]}"; do
    svgs=("$d"/*.svg); [ -f "${svgs[0]}" ] || continue
    mkdir -p "$GATE_OUT/png/$((++i))"
    node tools/check_figures.js "$GATE_OUT/png/$i" "${svgs[@]}" || bad=1
  done
  [ $i = 0 ] || python3 tools/contact_sheet.py "$GATE_OUT/figures.png" "$GATE_OUT"/png/*/*.png || bad=1
  return $bad
}

pages() {
  python3 tools/site/build.py "$GATE_OUT/site" || return 1
  python3 tools/site/preview.py "$GATE_OUT/site" "$GATE_OUT/preview.html" || return 1
  local list=() d
  if [ -n "$last" ]; then
    list=("." "projects/$unit")
    for ((n = 1; n <= last; n++)); do list+=("$(printf 'projects/%s/docs/step%02d' "$unit" "$n")"); done
  else
    [[ $unit == */* ]] || list=("." "${chapter#steps/}")
    for d in "${labdirs[@]}"; do list+=("${d#steps/}"); done
  fi
  node tools/site/check_pages.js "$GATE_OUT/site" "${list[@]}"
}

part text text
part checkpatch style
part figures figures
part pages pages

# ---- VM runs: one line per job ----
# <name> <expect: pass|fail|clean> <RUN_TAG> <command...>
job() {
  local name=$1 expect=$2 tag=$3 log code why=; shift 3
  log=$GATE_OUT/$(tr -c 'a-zA-Z0-9\n' - <<< "$name").log
  RUN_TAG=$tag "$@" > "$log" 2>&1; code=$?
  # 77: a lab that needs a tool this computer does not have (nothing was tested)
  [ $code != 77 ] || { echo "$name: $(tail -1 "$log")" > "$GATE_OUT/skip/$(basename "$log" .log)"; return 0; }
  case $expect in
  pass|clean) [ $code = 0 ] || why="it fails (exit $code)" ;;
  # a starter has to build and load, and then fail a test
  fail) if [ $code = 0 ]; then why="it passes"; elif ! grep -q '✗' "$log"; then why="it fails without reaching a test (no ✗)"; fi ;;
  esac
  if [ -z "$why" ] && [ $expect = clean ] && grep -Eq 'BUG: |WARNING: |Oops|Call trace:|UBSAN: |suspicious RCU usage|unreferenced object' "$log"; then
    why="the kernel log is not clean"
  fi
  [ -z "$why" ] && return 0
  { echo "$name: $why    ($* ; log $log)"; grep -E -A3 '✗|BUG: |WARNING: |error:' "$log" | head -20; tail -8 "$log"; } > "$GATE_OUT/fail/$(basename "$log" .log)"
}
export -f job

jobs_of_labs() {
  local d id steps n kind last
  for d in "${labdirs[@]}"; do
    id=${d#steps/}; id=${id%%_*}/$(sed -E 's|.*/lab([0-9]+)_.*|\1|' <<< "$d")
    echo "'$id starter' fail gs env/lab test $id --starter"
    for n in 1 2 3; do echo "'$id solution run $n' pass g$n env/lab test $id --solution"; done
    steps=$(grep -c '^## 第 [0-9]* 步' "$d/README.md")
    for ((n = 1; n < steps; n++)); do echo "'$id solution step $n' pass gp$n env/lab test $id --solution $n"; done
    # a page in the new format: the code blocks up to step n must pass the tests up to step n
    # (the last step gives solution/ exactly, which the static check compares)
    if grep -q '^## 完整答案' "$d/README.md"; then
      last=$((steps - 1))
      # steps that are commands cannot be compared with solution/: test the result of the last one too
      grep -q '^<!-- run -->' "$d/README.md" && last=$steps
      for ((n = 1; n <= last; n++)); do echo "'$id follow step $n' pass gf$n env/lab test $id $n --follow"; done
    fi
    # drivers once more under KASAN and lockdep; expect-splats marks labs that provoke reports on purpose
    if [ -f "$d/solution/Kbuild" ] && [ ! -f "$d/host-test.sh" ]; then
      kind=clean; [ -f "$d/expect-splats" ] && kind=pass
      echo "'$id debug kernel' $kind gd env CONFIG=debug KEEP_CONFIG=1 LOGLEVEL=5 TIMEOUT=900 env/lab test $id --solution"
    fi
  done
}
jobs_of_project() {
  local n i kind=clean
  [ -f "projects/$unit/expect-splats" ] && kind=pass
  for ((n = 1; n <= last; n++)); do
    echo "'$unit step $n starter' fail gs env/project test $unit $n --starter"
    echo "'$unit step $n solution' pass g1 env/project test $unit $n --solution"
    echo "'$unit step $n debug kernel' $kind gd env CONFIG=debug KEEP_CONFIG=1 LOGLEVEL=5 TIMEOUT=900 env/project test $unit $n --solution"
  done
  for i in 2 3; do echo "'$unit step $last solution run $i' pass g$i env/project test $unit $last --solution"; done
}

if [ -z "$static" ]; then
  if [ -n "$last" ]; then jobs_of_project; else jobs_of_labs; fi |
    xargs -r -d '\n' -P "${JOBS:-3}" -I{} bash -c 'eval "job $1"' _ {}
fi
wait

if [ -n "$(ls "$GATE_OUT/skip")" ]; then
  echo "NOT TESTED:"; cat "$GATE_OUT/skip"/*
fi
if [ -n "$(ls "$GATE_OUT/fail")" ]; then
  for f in "$GATE_OUT/fail"/*; do echo "== ${f##*/}"; head -40 "$f"; done
  echo "gate $unit${last:+ $last}: FAILED (logs in $GATE_OUT)"; exit 1
fi
extra=; [ -f "$GATE_OUT/figures.png" ] && extra=", figures $GATE_OUT/figures.png"
[ -s "$GATE_OUT/refs.txt" ] && extra+=", chapter references $GATE_OUT/refs.txt"
[ -z "$(ls "$GATE_OUT/skip")" ] || extra+=", SOME VM OR HOST TESTS SKIPPED (see above)"
echo "gate $unit${last:+ $last}: OK${static:+ (static only, VM runs skipped)}$extra"
