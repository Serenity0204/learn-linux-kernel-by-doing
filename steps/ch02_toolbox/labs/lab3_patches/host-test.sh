#!/bin/bash
# $1 = the last step to test (default: 5). Runs on your computer, in a copy of the lab folder.
last=${1:-5}
bad=0
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
export LINUX
file=samples/kfifo/bytestream-example.c
work=$PWD

fail() { echo "    $*"; return 1; }
g() { git -C "$work/repo" "$@"; }

check() {
	local step=$1 title=$2 out; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

git send-email -h 2>&1 | grep -q 'git send-email' ||
	{ echo "✗ git send-email is missing: sudo apt-get install -y git-email"; exit 1; }

# the reference solution does the work first
if [ -f solve.sh ]; then
	LINUX=$LINUX ./solve.sh > solve.log 2>&1 || { tail -5 solve.log; echo "✗ solve.sh failed"; exit 1; }
fi

commits() { g rev-list --reverse base..HEAD; }

# One commit message against the kernel's rules.
message_ok() {
	local c=$1 subject body author
	subject=$(g log -1 --format=%s "$c")
	case $subject in
	"samples: kfifo: "*) ;;
	*) fail "subject must start with 'samples: kfifo: ': $subject" || return 1 ;;
	esac
	[ ${#subject} -le 75 ] || fail "subject is ${#subject} characters, at most 75: $subject" || return 1
	case $subject in *.) fail "no full stop at the end of the subject: $subject" || return 1 ;; esac
	body=$(g log -1 --format=%b "$c" | grep -v '^[A-Za-z-]*-by: ')
	[ -n "$(tr -d '[:space:]' <<< "$body")" ] || fail "no explanation below the subject: $subject" || return 1
	author=$(g log -1 --format='%an <%ae>' "$c")
	g log -1 --format=%B "$c" | grep -qxF "Signed-off-by: $author" ||
		fail "no 'Signed-off-by: $author' (git commit -s): $subject" || return 1
	case $author in
	*"@example.com>") ;;
	*) fail "use an example.com address in this lab: $author" || return 1 ;;
	esac
	[ "$(g diff --name-only "$c~" "$c")" = "$file" ] || fail "a commit must change only $file: $subject"
}

# build <commit> <dir> [dynamic]: the file of that commit as a module, warnings are errors
build() {
	mkdir -p "$2"
	g show "$1:$file" > "$2/bytestream-example.c"
	[ -z "${3:-}" ] || sed -i 's/^#if 0$/#if 1/' "$2/bytestream-example.c"
	echo 'obj-m += bytestream-example.o' > "$2/Kbuild"
	make -s -C "$KBUILD" M="$2" KCFLAGS=-Werror modules 2>&1 | grep -v '^make' | head -5
	[ -f "$2/bytestream-example.ko" ]
}

step1() {
	[ -d repo/.git ] || fail "no repo/ yet: run ./setup.sh in your lab folder" || return 1
	[ "$(commits | wc -l)" -ge 1 ] || fail "no commit on top of the tag 'base'" || return 1
	first=$(commits | head -1)
	message_ok "$first" || return 1
	! g show "$first:$file" | grep -q 'printk(' || fail "the first commit still calls printk()" || return 1
	g show "$first:$file" | grep -q 'pr_info(' || fail "the first commit has no pr_info()" || return 1
	build "$first" "$work/b1" || fail "the first commit does not build"
}

step2() {
	n=$(commits | wc -l)
	[ "$n" = 3 ] || fail "expected 3 commits on top of 'base', found $n" || return 1
	[ -z "$(g status --porcelain)" ] || fail "uncommitted changes in repo/" || return 1
	i=0
	for c in $(commits); do
		i=$((i + 1))
		message_ok "$c" || return 1
		build "$c" "$work/c$i" || fail "commit $i does not build by itself" || return 1
		build "$c" "$work/d$i" dynamic || fail "commit $i does not build with DYNAMIC" || return 1
	done
	g show "HEAD:$file" | grep -q 'ret = testfunc()' ||
		fail "example_init() must keep the return value: ret = testfunc()" || return 1
	g show "HEAD:$file" | grep -q 'goto ' || fail "no goto to a common error label" || return 1
	n=$(g show "HEAD:$file" | grep -c 'kfifo_free(&test)')
	[ "$n" = 2 ] || fail "kfifo_free() should appear twice (error label and exit), found $n" || return 1
	for v in c3 d3; do
		log=$("$ROOT/env/vm" run -d "$work/$v" 'insmod bytestream-example.ko; rmmod bytestream_example; dmesg')
		grep -q 'test passed' <<< "$log" || fail "the module of the last commit fails in the VM ($v)" || return 1
		! grep -Eq 'BUG:|WARNING:|Oops|Call trace' <<< "$log" || fail "kernel warning in the VM ($v)" || return 1
	done
}

# patches <dir> <version prefix> <subject tag>
patches() {
	local dir=$1 p=$2 tag=$3 f n
	cover=$dir/${p}0000-cover-letter.patch
	[ -f "$cover" ] || fail "no $cover (format-patch --cover-letter -o ../$dir)" || return 1
	! grep -q '\*\*\* [A-Z]* HERE \*\*\*' "$cover" || fail "$cover: fill in the subject and the blurb" || return 1
	n=$(ls "$dir"/${p}000[1-9]*.patch 2>/dev/null | wc -l)
	[ "$n" = 3 ] || fail "$dir: expected 3 patches, found $n" || return 1
	for f in "$dir"/${p}000[0-9]*.patch; do
		grep -q "^Subject: \[$tag [0-3]/3\]" "$f" || fail "$f: the subject should be [$tag n/3]" || return 1
	done
	for f in "$dir"/${p}000[1-9]*.patch; do
		out=$(perl "$LINUX/scripts/checkpatch.pl" --no-tree --strict "$f" 2>&1)
		grep -q '^total: 0 errors, 0 warnings, 0 checks' <<< "$out" ||
			fail "checkpatch: $(grep -m3 -A3 -E '^(ERROR|WARNING|CHECK):' <<< "$out")" || return 1
	done
}

step3() { patches outgoing/v1 "" PATCH; }

step4() {
	patches outgoing/v2 v2- "PATCH v2" || return 1
	grep -q '^v2:' outgoing/v2/v2-0000-cover-letter.patch ||
		fail "the v2 cover letter needs a 'v2:' list of what changed" || return 1
	[ "$(commits | wc -l)" = 3 ] || fail "still 3 commits: fold the fix into patch 1" || return 1
	first=$(commits | head -1)
	g show "$first:$file" | grep -q '^#define pr_fmt(fmt) KBUILD_MODNAME' ||
		fail "patch 1 does not define pr_fmt() with KBUILD_MODNAME (see review.txt)" || return 1
	g log -1 --format=%b "$first" | grep -q 'pr_fmt' ||
		fail "the message of patch 1 does not mention pr_fmt(): it describes more than printk() now" || return 1
	grep -q '^+#define pr_fmt' outgoing/v2/v2-0001*.patch ||
		fail "the v2 patches are older than the fix: run format-patch again"
}

step5() {
	grep -q 'linux-kernel@vger.kernel.org' maintainers.txt 2>/dev/null ||
		fail "maintainers.txt: save the output of get_maintainer.pl there" || return 1
	[ -f dryrun.txt ] || fail "no dryrun.txt: save the output of git send-email --dry-run" || return 1
	n=$(grep -c '^Dry-OK' dryrun.txt)
	[ "$n" = 4 ] || fail "dryrun.txt: expected 4 mails marked Dry-OK, found $n" || return 1
	others=$(grep -E '^(To|Cc|Bcc):' dryrun.txt | grep -oE '[[:alnum:]._+-]+@[[:alnum:].-]+' | grep -v '@example\.com$')
	[ -z "$others" ] || fail "recipients outside example.com: $others"
}

check 1 "第一个提交：改动和提交说明" step1
check 2 "三个提交，每个都能编译，模块在虚拟机里通过" step2
check 3 "v1：三个补丁加 cover letter，checkpatch 干净" step3
check 4 "按评审意见改出 v2" step4
check 5 "收件人清单和 send-email 演练" step5
exit $bad
