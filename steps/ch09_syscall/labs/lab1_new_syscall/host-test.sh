#!/bin/bash
# Runs on your computer, in a copy of starter/, my/ or solution/. $1 = the last step to test.
# It keeps a kernel tree and a build folder of its own in $LKD_WORK/ch09/<my|solution>:
#   linux/         your kernel source: a full copy of $LKD_WORK/linux (without .git)
#   build-base/    seeded from $LKD_WORK/build-base (build-debug with CONFIG=debug)
set -euo pipefail
last=${1:-4}
case ${PWD##*/} in
ch09-1-my*) who=my ;;
ch09-1-solution*) who=solution ;;
*) who=starter ;;
esac
base=$WORK/ch09 tree=$WORK/ch09/$who
build=$tree/${KBUILD##*/}	# build-base or build-debug: env/vm looks for this name
jobs=${KJOBS:-$(nproc)}

# A full copy, not links: nothing you edit here can change the shared source in $LINUX.
make_tree() {
	echo "copying the kernel source to $tree/linux (1.7 GB)"
	rm -rf "$tree"; mkdir -p "$tree/linux.tmp"
	find "$LINUX/" -mindepth 1 -maxdepth 1 ! -name .git \
		-exec cp -a --reflink=auto -t "$tree/linux.tmp" {} +
	mv "$tree/linux.tmp" "$tree/linux"	# an interrupted copy is not used
}

seed_build() {
	echo "seeding $build from $KBUILD"
	rm -rf "$build" "$tree/build.tmp"
	cp -a "$KBUILD" "$tree/build.tmp"
	rm -f "$tree/build.tmp/vmlinux"
	# Kbuild remembers every command with its paths. Point them at the new folders,
	# or everything would be built again.
	find "$tree/build.tmp" \( -name '*.cmd' -o -name Makefile \) -print0 |
		xargs -0 sed -i "s|$LINUX\\([/ ]\\)|$tree/linux\\1|g; s|$LINUX\$|$tree/linux|g; s|$KBUILD\\b|$build|g"
	ln -sfn "$tree/linux" "$tree/build.tmp/source"
	mv "$tree/build.tmp" "$build"
	ln -sfn "$INITRD" "$tree/initramfs.cpio.gz"
}

# Copy only what changed: make looks at the time of a file.
put() { cmp -s "$1" "$2" || cp "$1" "$2"; }

build_kernel() {
	[ -f "$build/.config" ] || seed_build
	echo "building the kernel (log: $tree/build.log)"
	if ! { nice make -C "$tree/linux" O="$build" olddefconfig &&
	       nice make -C "$tree/linux" O="$build" -j"$jobs" Image; } > "$tree/build.log" 2>&1; then
		grep -E -A2 'error:|undefined reference|No rule' "$tree/build.log" | head -20
		echo "✗ 内核没有编译成功，完整日志在 $tree/build.log"
		exit 1
	fi
}

"${CROSS_COMPILE}gcc" -static -O2 -Wall -o user/echotest user/echotest.c

wired=
if [ $who != starter ]; then
	mkdir -p "$base"
	exec 8> "$base/$who.lock"
	flock 8
	if [ $who = solution ]; then
		stamp=$(cat wiring.patch | md5sum)
		if [ "$(cat "$tree/stamp" 2>/dev/null)" != "$stamp" ]; then
			make_tree
			patch -s -d "$tree/linux" -p1 < wiring.patch
			echo "$stamp" > "$tree/stamp"
		fi
	else
		[ -d "$tree/linux" ] || make_tree
	fi
	put lkd_echo.c "$tree/linux/kernel/lkd_echo.c"
	put lkd_echo.h "$tree/linux/include/uapi/linux/lkd_echo.h"
	# Nothing wired up yet: the shared kernel shows that just as well.
	if grep -q lkd_echo "$tree/linux/scripts/syscall.tbl"; then
		wired=1
		build_kernel
	fi
fi

if [ -n "$wired" ]; then
	LKD_WORK=$tree "$ROOT/env/vm" run -d . "sh vm-test.sh $last"
else
	"$ROOT/env/vm" run -d . "sh vm-test.sh $last"
fi
