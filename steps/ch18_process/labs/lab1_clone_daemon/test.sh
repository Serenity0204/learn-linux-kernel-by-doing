# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
p=/mnt/user/proclab

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

# run <args>: the "name=value" lines of proclab go to /tmp/out
run() { timeout 10 $p "$@" > /tmp/out || fail "proclab $* failed or hung"; }
val() { sed -n "s/^$1=//p" /tmp/out; }

# expect <name> <value> [context]
expect() {
	v=$(val $1)
	[ "$v" = "$2" ] || fail "${3:+$3: }$1: expected $2, got '$v'"
}

# seen <context> <counter> <fd_open> <offset or -> <cwd> <handler>
seen() {
	expect counter $2 "$1" && expect fd_open $3 "$1" &&
	{ [ $4 = - ] || expect offset $4 "$1"; } &&
	expect cwd $5 "$1" && expect handler $6 "$1"
}

step1() {
	run fork && seen fork 1 1 4 /tmp 0
}

step2() {
	run clone none && seen "clone none" 1 1 4 /tmp 0 &&
	run clone vm && seen "clone vm" 2 1 4 /tmp 0 &&
	run clone files && seen "clone files" 1 0 - /tmp 0 &&
	run clone fs && seen "clone fs" 1 1 4 / 0 &&
	run clone sighand && seen "clone sighand" 2 1 4 /tmp 1 &&
	run clone vfork && seen "clone vfork" 2 1 4 /tmp 0 &&
	expect done_at_return 1 "clone vfork"
}

step3() {
	run thread && expect wait_fails 1 && expect counter 2 &&
	expect same_pid 1 && expect own_tid 1
}

step4() {
	run zombie && expect before_wait Z && expect after_wait - &&
	expect exit_code 7 && expect killed_by 9 &&
	expect ignored_wait ECHILD && expect ignored_state -
}

step5() {
	run orphan && expect new_parent init "no subreaper" &&
	expect adopted 0 "no subreaper" &&
	run orphan subreaper && expect new_parent me "subreaper" &&
	expect adopted 1 "subreaper"
}

# field <pid> <n>: field n of /proc/<pid>/stat (4 ppid, 6 session, 7 tty)
field() { sed 's/.*) //' /proc/$1/stat | awk -v n=$(($2 - 2)) '{print $n}'; }

step6() {
	rm -f /tmp/d.pid
	# fd 7 stands for a file that the daemon must not keep open
	run daemon /tmp/d.pid 7< /init && expect leftover_children 0 || return 1
	i=0
	while [ ! -f /tmp/d.pid ]; do
		i=$((i + 1))
		[ $i -le 50 ] || fail "no daemon wrote /tmp/d.pid within 5 s" || return 1
		sleep 0.1
	done
	d=$(cat /tmp/d.pid)
	[ -d /proc/$d ] || fail "the daemon (pid $d) is not running" || return 1
	trap "kill $d 2>/dev/null" EXIT
	v=$(field $d 4)
	[ "$v" = 1 ] || fail "the parent of the daemon is $v, expected 1" || return 1
	sid=$(field $d 6)
	[ "$sid" != "$(field $$ 6)" ] || fail "the daemon is still in the session of the caller" || return 1
	[ "$sid" != "$d" ] || fail "the daemon leads its session: it could get a terminal" || return 1
	v=$(field $d 7)
	[ "$v" = 0 ] || fail "the daemon has a controlling terminal (tty_nr $v)" || return 1
	v=$(readlink /proc/$d/cwd)
	[ "$v" = / ] || fail "current directory of the daemon: $v, expected /" || return 1
	for fd in 0 1 2; do
		v=$(readlink /proc/$d/fd/$fd)
		[ "$v" = /dev/null ] || fail "fd $fd of the daemon is '$v', expected /dev/null" || return 1
	done
	v=$(ls /proc/$d/fd | grep -cv '^[012]$')
	[ "$v" = 0 ] || fail "the daemon holds $v descriptor(s) above 2 open: $(ls /proc/$d/fd | tr '\n' ' ')" || return 1
}

check 1 "fork：哪些复制了，哪些仍然共享" step1
check 2 "clone：一个标志共享一样东西" step2
check 3 "手工做一个线程" step3
check 4 "僵尸与 wait" step4
check 5 "孤儿与 subreaper" step5
check 6 "守护进程" step6
exit $bad
