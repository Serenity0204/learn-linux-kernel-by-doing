#!/bin/sh
# test.sh [last step]   Runs in the VM, in the folder with the built lab.
last=${1:-5}
lab=$(pwd)
box=$lab/user/minibox
R=/tmp/rootfs
CG=/sys/fs/cgroup

fail() { echo "✗ 第 $step 步：$*"; cleanup; exit 1; }
pass() { echo "✓ 第 $step 步：$*"; }
cleanup() { touch $R/go 2>/dev/null; [ -z "$boxpid" ] || kill -9 $boxpid 2>/dev/null; wait 2>/dev/null; }
# wait (up to 60 s) until a condition is true
until_true() { n=0; while ! eval "$1"; do sleep 0.2; n=$((n + 1)); [ $n -lt 300 ] || return 1; done; }

# like a systemd machine: mounts are shared, so a container that forgets to
# make them private changes the mounts of the host
mount --make-rshared /
mount -t cgroup2 none $CG 2>/dev/null
ip link set lo up

# the root file system of the container: busybox and boxtool, nothing else
mkdir -p $R/bin $R/proc $R/dev $R/tmp
cp "$(command -v busybox)" $R/bin/busybox
for a in sh ls cat ps ip ping sleep touch hostname grep wc rm tr; do ln -sf busybox $R/bin/$a; done
cp user/boxtool $R/bin/
mknod -m 666 $R/dev/null c 1 3
echo "this file belongs to the host" > /HOST-MARKER
export PATH=$PATH:/usr/bin:/usr/sbin

step=1
hosts_before=$(hostname)
out=$(timeout 60 $box -h box -- /bin/sh -c 'echo "pid=$$ name=$(hostname) procs=$(ls /proc | grep -c "^[0-9]")"' 2>&1) ||
	fail "minibox 退出码非 0：$out"
case $out in *"pid=1 "*) ;; *) fail "容器里的第一个进程应该是 PID 1，实际：$out" ;; esac
case $out in *"name=box "*) ;; *) fail "容器里的主机名应该是 box，实际：$out" ;; esac
[ "$(hostname)" = "$hosts_before" ] || fail "宿主机的主机名被改成了 $(hostname)（没有新的 UTS namespace）"
procs=${out##*procs=}
[ "$procs" -le 4 ] || fail "容器里的 /proc 列出 $procs 个进程，应该只有自己的几个（要挂一个新的 proc）"
[ "$(cat /proc/1/comm 2>/dev/null)" != sh ] && [ "$(grep -c ' /proc proc ' /proc/mounts)" = 1 ] ||
	fail "宿主机的 /proc 变了：容器里的挂载传播出来了（先把 / 设成 private）"
pass "PID 1、主机名 box、/proc 只看得到自己，宿主机不受影响"
[ "$last" -ge 2 ] || exit 0

step=2
out=$(timeout 60 $box -r $R -- /bin/sh -c 'cat /proc/self/mountinfo' 2>&1) || fail "带 -r 运行失败：$out"
points=$(echo "$out" | awk '{print $5}' | sort | tr '\n' ' ')
[ "$points" = "/ /proc " ] || fail "容器里应该只剩 / 和 /proc 两个挂载点，实际：$points"
out=$(timeout 60 $box -r $R -- /bin/boxtool escape /HOST-MARKER 2>&1)
case $out in *"stayed inside"*) ;; *) fail "容器里的 root 走到了宿主机的文件系统（只 chroot 是不够的）：$out" ;; esac
rm -rf $R/.escape
[ -f /HOST-MARKER ] && [ "$(grep -c " $R " /proc/mounts)" = 0 ] || fail "宿主机上多出了 $R 的挂载：传播没有关掉"
# "cannot walk out" is not enough: the old root must be gone, not just covered.
# Peel the new root off the mount namespace and look what is underneath.
rm -f $R/go $R/done
timeout 120 $box -r $R -- /bin/sh -c 'touch /done; while [ ! -e /go ]; do sleep 0.2; done' > /tmp/box.log 2>&1 &
boxpid=$!
until_true "[ -e $R/done ]" || fail "容器没有跑起来：$(cat /tmp/box.log)"
init=$(pgrep -f 'while \[ ! -e /go' | tail -1)
nsenter -t $init -m /bin/busybox umount -l / 2>/dev/null
under=$(nsenter -t $init -m /bin/cat /HOST-MARKER 2>/dev/null)
touch $R/go; wait $boxpid; boxpid=
[ -z "$under" ] || fail "新根下面还压着宿主机的根：旧根只是被盖住，没有卸掉（pivot_root 之后要卸旧根）"
pass "只有新的根和 /proc；经典的 chroot 逃逸走不出去，旧根已经卸掉"
[ "$last" -ge 3 ] || exit 0

step=3
rm -f $R/go $R/done
timeout 120 $box -r $R -n -- /bin/sh -c 'ping -c 1 -W 10 10.29.0.1 > /ping.out 2>&1; echo $? > /ping.rc; ls /sys 2>/dev/null; cat /proc/net/dev > /netdev; touch /done; while [ ! -e /go ]; do sleep 0.2; done' > /tmp/box.log 2>&1 &
boxpid=$!
until_true "[ -e $R/done ]" || fail "容器没有跑起来：$(cat /tmp/box.log)"
[ "$(cat $R/ping.rc)" = 0 ] || fail "容器 ping 不通宿主机 10.29.0.1：$(cat $R/ping.out /tmp/box.log)"
grep -q 'eth0:' $R/netdev || fail "容器里没有 eth0：$(cat $R/netdev)"
grep -Eq ' *mbp?[0-9]+:' $R/netdev && fail "容器看得到宿主机一侧的网卡：它没有自己的网络 namespace"
busybox ping -c 1 -W 10 10.29.0.2 > /dev/null 2>&1 || fail "宿主机 ping 不通容器 10.29.0.2"
touch $R/go; wait $boxpid || fail "minibox 退出码非 0：$(cat /tmp/box.log)"
boxpid=
until_true "! grep -Eq '^ *mbp?[0-9]+:' /proc/net/dev" || fail "容器退出后宿主机还留着 veth"
pass "eth0 在容器里，两边互相 ping 通，退出后网卡消失"
[ "$last" -ge 4 ] || exit 0

step=4
rm -f $R/go $R/done
timeout 120 $box -r $R -c mb-test -p 16 -- /bin/sh -c '/bin/boxtool spawn 40 > /spawn.out; touch /done; while [ ! -e /go ]; do sleep 0.2; done' > /tmp/box.log 2>&1 &
boxpid=$!
until_true "[ -e $R/done ]" || fail "容器没有跑起来：$(cat /tmp/box.log)"
init=$(pgrep -f 'while \[ ! -e /go' | tail -1)
[ "$(cat /proc/$init/cgroup 2>/dev/null)" = "0::/mb-test" ] ||
	fail "容器进程应该在 cgroup /mb-test 里，实际：$(cat /proc/$init/cgroup 2>&1)"
[ "$(cat $CG/mb-test/pids.max 2>/dev/null)" = 16 ] || fail "pids.max 应该是 16"
n=$(sed -n 's/^spawned //p' $R/spawn.out)
[ "${n:-99}" -le 15 ] || fail "限额 16，容器里却又起了 $n 个进程"
[ "$n" -ge 8 ] || fail "只起了 $n 个进程，限额 16 不该这么紧"
hit=$(awk '/^max /{print $2}' $CG/mb-test/pids.events)
[ "$hit" -ge 1 ] || fail "pids.events 的 max 是 0：限额没有起过作用"
touch $R/go; wait $boxpid || fail "minibox 退出码非 0：$(cat /tmp/box.log)"
boxpid=
[ ! -d $CG/mb-test ] || fail "容器退出后应该删掉它的 cgroup"
pass "只起得了 $n 个子进程，pids.events 记下了撞限额"
[ "$last" -ge 5 ] || exit 0

step=5
# memory: a neighbour process outside the box must survive the OOM inside it
/tmp/rootfs/bin/boxtool burn 30000 > /dev/null & neighbour=$!
rm -f $R/go $R/done
dmesg -c > /dev/null
timeout 120 $box -r $R -c mb-test -m 32M -q "20000 100000" -- /bin/sh -c '/bin/boxtool eat 100 > /eat.out 2>&1; echo $? > /eat.rc; touch /done; while [ ! -e /go ]; do sleep 0.2; done' > /tmp/box.log 2>&1 &
boxpid=$!
until_true "[ -e $R/done ]" || fail "容器没有跑起来：$(cat /tmp/box.log)"
[ "$(cat $R/eat.rc)" = 137 ] || fail "限额 32 MiB，吃 100 MiB 的进程应该被 SIGKILL（退出码 137），实际 $(cat $R/eat.rc)：$(cat $R/eat.out)"
kills=$(awk '/^oom_kill /{print $2}' $CG/mb-test/memory.events)
[ "${kills:-0}" -ge 1 ] || fail "memory.events 里 oom_kill 是 ${kills:-无}"
dmesg | grep -q 'constraint=CONSTRAINT_MEMCG.*oom_memcg=/mb-test' || fail "内核日志里没有 /mb-test 的 cgroup OOM"
kill -0 $neighbour 2>/dev/null || fail "组外的进程也死了：这不是 cgroup 内的 OOM"
kill $neighbour; wait $neighbour 2>/dev/null
touch $R/go; wait $boxpid || fail "minibox 退出码非 0：$(cat /tmp/box.log)"
boxpid=
# CPU: 20 ms of every 100 ms
rm -f $R/go $R/done
timeout 120 $box -r $R -c mb-test -q "20000 100000" -- /bin/sh -c '/bin/boxtool burn 3000 > /burn.out; touch /done; while [ ! -e /go ]; do sleep 0.2; done' > /tmp/box.log 2>&1 &
boxpid=$!
until_true "[ -e $R/done ]" || fail "容器没有跑起来：$(cat /tmp/box.log)"
usage=$(awk '/^usage_usec /{print $2}' $CG/mb-test/cpu.stat)
throttled=$(awk '/^nr_throttled /{print $2}' $CG/mb-test/cpu.stat)
[ "${throttled:-0}" -ge 5 ] || fail "cpu.stat 里 nr_throttled=${throttled:-无}：cpu.max 没有限制到忙循环"
[ "$usage" -lt 1200000 ] || fail "忙了 3 秒，配额 20%，却用了 $usage 微秒 CPU"
touch $R/go; wait $boxpid || fail "minibox 退出码非 0：$(cat /tmp/box.log)"
boxpid=
pass "超内存的进程在组内被杀，邻居没事；忙 3 秒只用了 $((usage / 1000)) ms CPU，被节流 $throttled 次"
