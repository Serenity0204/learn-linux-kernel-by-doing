# Shared by env/lab and env/project: copy one piece of code out of the repository, build it, run it in the VM.
# Source after common.sh.

# A folder with a file named config needs another kernel, for example: debug or kcsan.
# KEEP_CONFIG=1 keeps the CONFIG of the caller: the gate uses it to run every driver under debug too.
use_config() {  # use_config <dir>
  [ -f "$1/config" ] && [ -z "${KEEP_CONFIG:-}" ] || return 0
  export CONFIG; CONFIG=$(cat "$1/config"); source "$ROOT/env/common.sh"
  [ -f "$KBUILD/arch/arm64/boot/Image" ] || { echo "this needs the $CONFIG kernel: env/build-kernel.sh $CONFIG" >&2; exit 2; }
}

# An empty build folder, locked: a second run would delete the files of the first.
# RUN_TAG gives runs that should go side by side their own folder.
new_out() {  # new_out <path> <what to call it>  ->  sets OUT
  export OUT=$1${RUN_TAG:+-$RUN_TAG}
  mkdir -p "$(dirname "$OUT")"   # never build inside the repository
  exec 9> "$OUT.lock"
  flock -n 9 || { echo "waiting for another run of $2 to finish" >&2; flock 9; }
  rm -rf "$OUT"; mkdir -p "$OUT"
}

# Extra hardware for the VM, for example: QEMU_ARGS='-device edu' or SMP=${SMP:-4}.
# It is read once $OUT exists, so it can create files there, for example a disk image:
#   truncate -s 64M "$OUT/disk.img"
use_vm_conf() {  # use_vm_conf <dir>
  if [ -f "$1/vm.conf" ]; then set -a; source "$1/vm.conf"; set +a; fi
}

build_out() {
  if [ -f "$OUT/Kbuild" ]; then
    make -s -C "$KBUILD" M="$OUT" modules || return 1
  elif [ -f "$OUT/Makefile" ]; then
    make -s -C "$OUT" KBUILD="$KBUILD" LINUX="$LINUX" CROSS_COMPILE="$CROSS_COMPILE" || return 1
  fi
  for c in "$OUT"/user/*.c; do
    [ -f "$c" ] || continue
    "${CROSS_COMPILE}gcc" -static -O2 -Wall -pthread -I"$OUT" -o "${c%.c}" "$c" || return 1
  done
}

# run_out build|shell|test <what to call it> [step]
# A host-test.sh is run on your computer: it starts the VM (or GDB) itself.
run_out() {
  local action=$1 what=$2 step=${3:-}
  if [ -f "$OUT/host-test.sh" ]; then
    [ "$action" = test ] || { echo "this one has only: test $what"; exit 2; }
    export ROOT WORK KBUILD LINUX INITRD IMAGE=$KBUILD/arch/arm64/boot/Image
    cd "$OUT" && exec bash host-test.sh $step
  fi
  build_out || { echo "build failed" >&2; exit 1; }
  case $action in
  build) echo "built in $OUT" ;;
  shell) "$ROOT/env/vm" shell "$OUT" ;;
  test)  "$ROOT/env/vm" run -d "$OUT" "sh test.sh $step" ;;
  esac
}
