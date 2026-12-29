# Runs on your computer, no VM. $1 = the last step to test (default: 4).
# Needs e2fsprogs: mke2fs, debugfs, e2fsck.
last=${1:-4}
bad=0

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out" | head -8
}

PATH=$PATH:/sbin:/usr/sbin
for tool in mke2fs debugfs e2fsck; do
	command -v $tool > /dev/null || { echo "✗ $tool not found: sudo apt install e2fsprogs"; exit 1; }
done
${HOSTCC:-cc} -O2 -Wall -o ext4cat ext4cat.c || { echo "✗ ext4cat.c does not compile"; exit 1; }

# ---- the files that go into the images ----
mkdir -p src/docs/deep/er src/many
echo "hello, ext4" > src/hello.txt
seq 1 60000 > src/docs/numbers.txt
echo "bottom" > src/docs/deep/er/bottom.txt
: > src/empty
for i in $(seq 1 3000); do echo "file $i" > src/many/f$i; done
# one block of data, then a hole, 500 times: more extents than one node holds
for i in $(seq 0 499); do
	printf 'chunk %d\n' $i | dd of=src/sparse bs=8k seek=$i conv=notrunc status=none
done

make_image() {	# make_image <file> <block size> <size>
	mke2fs -q -F -t ext4 -b $2 -d src $1 $3 > /dev/null 2>&1 || return 1
	# space that is allocated but never written has to read as zeros
	debugfs -w -R "write src/hello.txt prealloc" $1 > /dev/null 2>&1
	debugfs -w -R "fallocate prealloc 1 8" $1 > /dev/null 2>&1
	debugfs -w -R "sif prealloc size $((6 * $2))" $1 > /dev/null 2>&1
	e2fsck -fyD $1 > /dev/null 2>&1	# -D: give big directories a hash index
	[ $? -le 1 ]
}
make_image small.img 1024 64M && make_image big.img 4096 128M ||
	{ echo "✗ could not build the test images"; exit 1; }

dbg() { debugfs -R "$1" $2 2> /dev/null; }
ino_of() { dbg "stat $1" $2 | sed -n 's/^Inode: \([0-9]*\).*/\1/p'; }
want_eq() { [ "$2" = "$3" ] || fail "$1: expected '$3', got '$2'"; }

step1() {
	for img in small.img big.img; do
		info=$(./ext4cat $img info) || { echo "$info"; return 1; }
		for pair in "block size:Block size" "inode size:Inode size" \
			    "inodes:Inode count" "blocks:Block count" \
			    "inodes per group:Inodes per group"; do
			mine=$(echo "$info" | sed -n "s/^${pair%:*}: //p")
			ref=$(dumpe2fs -h $img 2> /dev/null | sed -n "s/^${pair#*:}:[[:space:]]*//p")
			want_eq "$img, ${pair%:*}" "$mine" "$ref" || return 1
		done
		ref=$(dumpe2fs $img 2> /dev/null | sed -n 's/^ *Inode table at \([0-9]*\)-.*/\1/p')
		mine=$(echo "$info" | sed -n 's/^group [0-9]*: inode table at //p')
		want_eq "$img, inode tables" "$(echo $mine)" "$(echo $ref)" || return 1
	done
}

step2() {
	for img in small.img big.img; do
		for path in / hello.txt docs/numbers.txt many/f2999 sparse empty; do
			ino=$(ino_of $path $img)
			[ $path = / ] && ino=2
			mine=$(./ext4cat $img stat $ino) || { echo "$mine"; return 1; }
			ref=$(dbg "stat <$ino>" $img)
			want_eq "$img, inode $ino ($path), size" \
				"$(echo "$mine" | sed -n 's/^size: //p')" \
				"$(echo "$ref" | sed -n 's/.*Size: \([0-9]*\).*/\1/p' | head -1)" || return 1
			want_eq "$img, inode $ino ($path), links" \
				"$(echo "$mine" | sed -n 's/^links: //p')" \
				"$(echo "$ref" | sed -n 's/^Links: \([0-9]*\).*/\1/p')" || return 1
			want_eq "$img, inode $ino ($path), permissions" \
				"$(echo "$mine" | sed -n 's/^mode: .*\(...\)$/\1/p')" \
				"$(echo "$ref" | sed -n 's/.*Mode: *0*\([0-7]\{3\}\) .*/\1/p')" || return 1
		done
	done
}

same_file() {	# same_file <image> <what to pass to cat> <inode> <name for messages>
	dbg "dump <$3> $PWD/ref.out" $1
	./ext4cat $1 cat $2 > mine.out 2> err.out || { fail "$1, cat $4: $(cat err.out)"; return 1; }
	cmp -s ref.out mine.out ||
		fail "$1, cat $4: differs from debugfs ($(cmp ref.out mine.out 2>&1 | head -1))"
}

step3() {
	for img in small.img big.img; do
		for path in hello.txt empty docs/numbers.txt prealloc sparse; do
			ino=$(ino_of $path $img)
			same_file $img $ino $ino "inode of $path" || return 1
		done
	done
}

step4() {
	for img in small.img big.img; do
		for path in hello.txt docs/numbers.txt docs/deep/er/bottom.txt sparse \
			    many/f1 many/f1500 many/f3000; do
			same_file $img /$path $(ino_of $path $img) /$path || return 1
		done
		for dir in / /docs /many; do
			ref=$(dbg "ls -p $dir" $img | awk -F/ '$2 > 0 {print $2, $6}' | sort)
			mine=$(./ext4cat $img ls $dir) || { echo "$mine"; return 1; }
			[ "$(echo "$mine" | sort)" = "$ref" ] ||
				{ fail "$img, ls $dir: names or inode numbers differ from debugfs"; return 1; }
		done
		if ./ext4cat $img cat /docs/nothing > /dev/null 2>&1; then
			fail "cat /docs/nothing: expected a non-zero exit code"; return 1
		fi
	done
}

check 1 "超级块与块组描述符" step1
check 2 "按编号读 inode" step2
check 3 "沿 extent 树读文件内容" step3
check 4 "目录与路径查找" step4
exit $bad
