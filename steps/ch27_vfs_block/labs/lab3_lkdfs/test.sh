# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
M=/tmp/m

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

drop() { sync; echo 3 > /proc/sys/vm/drop_caches; }

step1() {
	grep -qw lkdfs /proc/filesystems || fail "lkdfs is not in /proc/filesystems" || return 1
	mkdir -p $M && mount -t lkdfs none $M || fail "mount failed" || return 1
	grep -q "$M lkdfs" /proc/mounts || fail "not listed in /proc/mounts" || return 1
	v=$(stat -f -c %t $M)
	[ "$v" = 6c6b6466 ] || fail "magic number: expected 6c6b6466, got $v" || return 1
	v=$(stat -c '%F %a' $M)
	[ "$v" = "directory 755" ] || fail "root: expected 'directory 755', got '$v'"
}

step2() {
	touch $M/a $M/bb $M/ccc || fail "cannot create files" || return 1
	v=$(echo $(ls $M))
	[ "$v" = "a bb ccc" ] || fail "ls: expected 'a bb ccc', got '$v'" || return 1
	# many names: readdir must resume where the buffer was full
	drop
	before=$(awk '{print $1}' /proc/sys/fs/dentry-state)
	(cd $M && touch $(seq 1 1000 | sed 's/^/p/')) || fail "cannot create 1000 files" || return 1
	v=$(ls $M | wc -l)
	[ "$v" = 1003 ] || fail "ls after 1000 more files: expected 1003 names, got $v" || return 1
	# names live in your list, so their dentries must be free to go
	drop
	kept=$(($(awk '{print $1}' /proc/sys/fs/dentry-state) - before))
	[ $kept -lt 500 ] || fail "$kept dentries survive drop_caches: something pins them" || return 1
	v=$(stat -c %i $M/bb)
	# forget all dentries: only ->lookup() and your own list can find the names now
	drop
	v2=$(stat -c %i $M/bb) || fail "bb is gone after drop_caches: ->lookup() does not find it" || return 1
	[ "$v" = "$v2" ] || fail "bb: inode number $v became $v2 after drop_caches" || return 1
	[ ! -e $M/nothing ] || fail "a name that was never created exists" || return 1
	touch $M/nothing && [ -e $M/nothing ] || fail "create after a failed lookup does not work"
}

step3() {
	echo "hello from the page cache" > $M/a || fail "cannot write" || return 1
	drop
	v=$(cat $M/a)
	[ "$v" = "hello from the page cache" ] || fail "after drop_caches: read '$v'" || return 1
	echo "second line" >> $M/a
	v=$(stat -c %s $M/a)
	[ "$v" = 38 ] || fail "size after append: expected 38, got $v" || return 1
	seq 1 20000 > /tmp/big && cp /tmp/big $M/big && drop && cmp /tmp/big $M/big ||
		fail "a file of 100 KiB does not read back" || return 1
	./user/fsprobe $M
}

step4() {
	rm $M/a || fail "rm failed" || return 1
	drop
	[ ! -e $M/a ] || fail "a is back after rm and drop_caches" || return 1
	./user/fsprobe $M unlink || return 1
	mkdir $M/d && echo x > $M/d/f || fail "mkdir or create inside it failed" || return 1
	v=$(stat -c %h $M)
	[ "$v" = 3 ] || fail "link count of the root with one subdirectory: expected 3, got $v" || return 1
	drop
	if rmdir $M/d 2> /dev/null; then
		fail "rmdir removed a directory that still has a file"; return 1
	fi
	[ "$(cat $M/d/f)" = x ] || fail "d/f is damaged" || return 1
	rm $M/d/f && rmdir $M/d || fail "cannot remove the empty directory" || return 1
	v=$(stat -c %h $M)
	[ "$v" = 2 ] || fail "link count of the root after rmdir: expected 2, got $v" || return 1
	# unmount with files and directories still there
	mkdir -p $M/x/y && echo z > $M/x/y/z
	umount $M || fail "umount failed" || return 1
	dmesg | grep -q 'Busy inodes' && { fail "'Busy inodes after unmount': someone still holds them"; return 1; }
	mount -t lkdfs none $M || fail "second mount failed" || return 1
	[ -z "$(ls $M)" ] || fail "a new mount should be empty" || return 1
	umount $M && rmmod lkdfs || fail "umount or rmmod failed"
}

insmod lkdfs.ko || { echo "✗ insmod lkdfs.ko failed"; exit 1; }

check 1 "注册、挂载、根目录" step1
check 2 "create、lookup、readdir" step2
check 3 "经页缓存读写文件内容" step3
check 4 "unlink、mkdir、rmdir、卸载" step4

if dmesg | grep -Eq 'BUG:|BUG |WARNING:|Oops|Call trace|VFS: Busy'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
