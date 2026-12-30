# 第 29 章　容器与虚拟化

> **这一章你会得到**：能用系统调用手工拼出一个容器，说清 namespace 和 cgroup 各管什么；知道虚拟机靠什么硬件支持、KVM 怎么跑一个 vCPU；能把 Kubernetes 的字段对应到内核机制。  
> **内核源码**：`kernel/{nsproxy.c,user_namespace.c,cgroup/}`、`kernel/sched/fair.c`、`mm/memcontrol.c`、`fs/{namespace.c,overlayfs/}`、`security/commoncap.c`、`arch/arm64/kvm/`、`virt/kvm/`  
> **Labs**：[Lab 29/1　手工做一个容器](labs/lab1_minibox/README.md)、[Lab 29/2　最小的 KVM 程序](labs/lab2_kvmcon/README.md)、[Lab 29/3　部署到 Kubernetes](labs/lab3_k8s/README.md)

---

## 1. 为什么需要容器和虚拟机？

一台服务器上要跑十个团队的服务。直接都跑在一起会出三种麻烦：

- 甲装的库版本，乙不能用。
- 甲的服务内存泄漏，全机器一起倒霉（见[第 16 章](../ch16_reclaim_oom/README.md)的 OOM）。
- 甲的进程能看到、能杀掉乙的进程。

解决办法是让每个服务以为自己独占一台机器。有两条路：**虚拟机**造一台假的机器，里面另跑一个内核；**容器**只让同一个内核对不同进程“说不同的话”。

先记住结论：**内核里没有“容器”这个对象**。容器是几种独立机制的组合：namespace（看得见什么）、cgroup（能用多少）、换根和 overlayfs（文件从哪来）、capability 和 seccomp（能做什么）。runc 这类工具只是按顺序调用这些系统调用。

## 2. 类比：写字楼的隔间和独栋房子

![容器和虚拟机](images/ch29_building.svg)

| 写字楼 | 计算机 |
|---|---|
| 隔间的墙和门牌 | namespace：进程号、网卡、挂载点各自一套 |
| 每间的电表和跳闸 | cgroup：CPU、内存、进程数的限额 |
| 房间里的家具 | 镜像里的文件，overlayfs 叠出来 |
| 门禁卡能开哪些门 | capability、seccomp |
| 全楼共用的管道 | 一个内核。管道坏了，全楼受影响 |
| 独栋房子 | 虚拟机：自己的内核，硬件是假的 |

类比的边界：隔间的墙是内核里的检查代码。内核自己有漏洞时，墙就没了；虚拟机要多攻破一层 hypervisor。

---

## 3. namespace：看得见什么

6.18 有 8 种 namespace：

| 种类 | 标志 | 隔开的东西 |
|---|---|---|
| mount | `CLONE_NEWNS` | 挂载点列表 |
| UTS | `CLONE_NEWUTS` | 主机名 |
| IPC | `CLONE_NEWIPC` | System V IPC、POSIX 消息队列 |
| PID | `CLONE_NEWPID` | 进程号，里面的第一个进程是 1 |
| network | `CLONE_NEWNET` | 网卡、路由、端口、防火墙规则 |
| user | `CLONE_NEWUSER` | uid／gid 的映射和 capability |
| cgroup | `CLONE_NEWCGROUP` | 看到的 cgroup 树从哪里开始 |
| time | `CLONE_NEWTIME` | `CLOCK_MONOTONIC` 等的偏移 |

三个系统调用操作它们：

- `clone()`（[第 18 章](../ch18_process/README.md)）：建子进程时顺便给它新的 namespace。
- `unshare()`：自己换到新的 namespace。PID 和 time 例外：之后创建的子进程才进去。
- `setns()`：加入别人已有的。`nsenter`、`docker exec` 靠它。

每个进程在 `/proc/<pid>/ns/` 下有一组链接，方括号里的数字相同就是同一个 namespace。下面在实验虚拟机里看（命令在[第 10 节](#10-跑起来)）：

```
$ ls -l /proc/$$/ns | awk "NR>1 {print \$9, \$11}"
cgroup cgroup:[4026531835]
ipc ipc:[4026531839]
mnt mnt:[4026531832]
net net:[4026531833]
pid pid:[4026531836]
pid_for_children pid:[4026531836]
time time:[4026531834]
time_for_children time:[4026531834]
user user:[4026531837]
uts uts:[4026531838]
```

内核里，`task_struct->nsproxy` 指向一个小结构（`include/linux/nsproxy.h`），里面是一组指针：`uts_ns`、`ipc_ns`、`mnt_ns`、`pid_ns_for_children`、`net_ns`、`time_ns`、`cgroup_ns` 等。共享全部 namespace 的进程共用一个 `nsproxy`，`copy_namespaces()` 只在有 `CLONE_NEW*` 时复制。user namespace 不在里面，它跟着凭证（`struct cred`）走。

namespace 按引用计数：没有进程、没有打开的 fd 或挂载指着它时就消失。所以容器退出后，它的 veth 会自己不见。

---

## 4. user namespace 和 capability

root 的权力在内核里被拆成一张位图，叫 **capability**：`CAP_NET_ADMIN` 配网络，`CAP_SYS_ADMIN` 挂载文件系统等。

user namespace 让一个普通用户在里面“当 root”。里面的 uid 0 经 `uid_map` 映射到外面的普通 uid：

```
$ setpriv --reuid=1000 --regid=1000 --clear-groups unshare --user --map-root-user sh -c "id -u; cat /proc/self/uid_map"
0
         0       1000          1
```

三列的意思：里面从 0 开始，对应外面从 1000 开始，长度 1。

关键在于**权限检查永远带着“对哪个 user namespace”**。`security/commoncap.c` 的 `cap_capable_helper()`：

```c
for (;;) {
	/* 到了自己所在的 namespace：看位图 */
	if (likely(ns == cred_ns))
		return cap_raised(cred->cap_effective, cap) ? 0 : -EPERM;
	/* 目标比自己高或平级：没有权限 */
	if (ns->level <= cred_ns->level)
		return -EPERM;
	/* 这个子 namespace 是我建的：在里面拥有全部权限 */
	if ((ns->parent == cred_ns) && uid_eq(ns->owner, cred->euid))
		return 0;
	ns = ns->parent;
}
```

所以在新的 user namespace 里，`CapEff` 全是 1，改自己的主机名可以，挂载宿主的磁盘不行，因为磁盘上的文件系统归最初的 user namespace 管：

```
$ unshare --user --map-root-user --uts sh -c "id; cat /proc/self/uid_map; grep CapEff /proc/self/status; hostname box && hostname; mount -t ext4 /dev/vda /mnt"
uid=0(root) gid=0(root) groups=0(root)
         0          0          1
CapEff:	000001ffffffffff
box
mount: /mnt: permission denied.
       dmesg(1) may have more information after failed mount system call.
```

这叫 rootless 容器的基础。代价是普通用户能走到更多内核代码，攻击面变大，有些发行版因此加了限制（如 Ubuntu 24.04 的 AppArmor 限制，未在本环境验证）。

---

## 5. 文件：换根和 overlayfs

![pivot_root](images/ch29_pivot.svg)

`pivot_root(new, put_old)`（`fs/namespace.c`）把当前挂载 namespace 的根换成 `new`。它要求 `new` 是挂载点（所以常见做法是先把目录 bind 到自己），并且相关挂载不是 shared。换完把旧根卸掉，宿主的文件就真的不可达了。在 initramfs 上 `pivot_root` 会失败，因为初始的 rootfs 没有父挂载。

**overlayfs** 让一百个容器共用一份只读镜像：

```
$ mkdir lower upper work merged; echo from-lower > lower/a; echo delete-me > lower/b
$ mount -t overlay overlay -o lowerdir=lower,upperdir=upper,workdir=work merged
$ echo changed >> merged/a; rm merged/b; echo new > merged/c
$ ls merged; ls -l upper | tail -n +2; cat lower/a
a  c
-rw-r--r-- 1 root root   19 Dec 30 12:24 a
c--------- 2 root root 0, 0 Dec 30 12:24 b
-rw-r--r-- 1 root root    4 Dec 30 12:24 c
from-lower
```

挂载时内核日志里会打出几行 `overlayfs: ... falling back to ...`：虚拟机的 `/tmp` 所在的文件系统存不了 overlayfs 想写的扩展属性，它关掉几个附加功能继续工作，这里可以忽略。

看三件事：改 `a` 时整个文件先复制到 upper（**copy-up**，`fs/overlayfs/copy_up.c`），lower 里原样不动；删 `b` 在 upper 里留一个 0:0 的字符设备，叫 **whiteout**；新文件直接写在 upper。所以在容器里改一个大文件的一个字节，第一次要复制整个文件（默认配置下）。

---

## 6. cgroup v2：能用多少

cgroup 是一棵目录树，挂在 `/sys/fs/cgroup`。建目录就是建组，往 `cgroup.procs` 写 pid 就是搬进去，子进程自动跟着。v2 只有**一棵**树，规则有两条：

- 子组里能用哪些控制器，由父组的 `cgroup.subtree_control` 决定。
- 除根之外，向下分发控制器的组里不能直接放进程。

| 控制器 | 常用文件 | 超过了会怎样 |
|---|---|---|
| cpu | `cpu.max`、`cpu.weight` | 节流（停跑到下个周期） |
| memory | `memory.high`、`memory.max` | 减速回收；收不回来就在组内 OOM |
| pids | `pids.max` | `fork` 返回 `EAGAIN` |
| io | `io.max` | I/O 排队变慢 |

### 6.1 cpu.max：配额和节流

![CPU 节流](images/ch29_throttle.svg)

`cpu.max` 写 `配额 周期`（微秒）。手算：`50000 100000` 就是半个 CPU；`200000 100000` 是两个 CPU 的量，4 个线程同时跑会在 50 ms 时用完。实测忙循环 3 秒：

```
$ echo "50000 100000" > demo/cpu.max
$ cat demo/cpu.stat
usage_usec 1604285
...
nr_periods 33
nr_throttled 32
throttled_usec 1559970
```

`cpu.weight` 不同：它是分蛋糕的比例，CPU 闲着时不限制任何人（权重见[第 19 章](../ch19_scheduler/README.md)）。

6.18 里节流的做法：配额用完时不当场把任务从内核里拽下来（它可能拿着锁），而是给任务挂一个 task_work，等它**返回用户态前**再摘下队列（`kernel/sched/fair.c`）：

```c
static void throttle_cfs_rq_work(struct callback_head *work)
{
	/* ... 任务正在退出，或换了调度类：算了 */
	scoped_guard(task_rq_lock, p) {
		/* ... */
		if (!cfs_rq->throttle_count)	/* 配额已经补上了 */
			return;
		/* ... */
		dequeue_task_fair(rq, p, DEQUEUE_SLEEP | DEQUEUE_THROTTLE);
		list_add(&p->throttle_node, &cfs_rq->throttled_limbo_list);
		p->throttled = true;
		resched_curr(rq);
	}
}
```

### 6.2 memory、pids、io

`memory.max` 是硬上限。分配时记账超了，内核先在组里回收，还不够就在组里挑一个进程杀掉，`memory.events` 的 `oom_kill` 加一，组外不受影响。`memory.high` 是软上限：超过后分配者被要求去回收并被迫睡一会儿（一次最多 2 秒），不杀人。文件页缓存也记在组里。

`pids.max` 在 `fork` 时检查。`kernel/cgroup/pids.c` 的 `pids_try_charge()` 从当前组一路加到根，任何一级超限就回滚并返回 `-EAGAIN`。线程也算。

`io.max` 按设备号限速。给虚拟机的磁盘（`253:0`）限到每秒写 2 MiB，写 8 MiB 就要 4 秒：

```
$ sh -c "echo \$\$ > demo/cgroup.procs; exec dd if=/dev/zero of=/root/f bs=1M count=8 oflag=direct" 2>&1 | tail -1
8388608 bytes (8.4 MB, 8.0 MiB) copied, 0.307673 s, 27.3 MB/s
$ echo "253:0 wbps=2097152" > demo/io.max
$ sh -c "echo \$\$ > demo/cgroup.procs; exec dd if=/dev/zero of=/root/f bs=1M count=8 oflag=direct" 2>&1 | tail -1
8388608 bytes (8.4 MB, 8.0 MiB) copied, 4.06932 s, 2.1 MB/s
```

### 6.3 PSI：压力有多大

每个组还有 `cpu.pressure`、`memory.pressure`、`io.pressure`。`some` 是“至少一个任务因为缺这个资源在等”的时间比例，`full` 是“想跑的全在等”。上面节流的组读出 `some avg10=7.78`（10 秒均值，忙循环只跑了 3 秒）。限额设得对不对，看它比看使用率直接（系统级 PSI 见[第 16 章](../ch16_reclaim_oom/README.md)）。

### 6.4 面试里的 v1

很多老系统和文章还是 v1：

| | v1 | v2 |
|---|---|---|
| 层级 | 每个控制器一棵树，进程在各树里位置可以不同 | 一棵树 |
| CPU 配额 | `cpu.cfs_quota_us`、`cpu.cfs_period_us` | `cpu.max` |
| CPU 权重 | `cpu.shares`（默认 1024） | `cpu.weight`（默认 100） |
| 内存上限 | `memory.limit_in_bytes` | `memory.max`，另有 `memory.high` |
| 写回记账 | 内存和 blkio 分属两树，难以配合 | 脏页回写能算到组头上 |
| 线程级分组 | 可以 | 默认按进程，另有 threaded 模式 |

---

## 7. capability 之外：seccomp 和运行时

**seccomp** 是一段挂在进程上的过滤程序，每次系统调用前检查号和参数，决定放行、返回错误、杀进程，或者交给另一个进程决定（`SECCOMP_RET_USER_NOTIF`）。轮廓和动手在[第 09 章](../ch09_syscall/README.md)及 [lab 09/2](../ch09_syscall/labs/lab2_trace_syscall/README.md)。Docker 默认给容器装一份过滤表（Kubernetes 默认不装，要在 `securityContext` 里设 `seccompProfile: RuntimeDefault`）；过滤器装上后子进程继承，不能撤销。看一个进程有没有：

```
$ grep -E "^(Seccomp|NoNewPrivs|CapBnd)" /proc/self/status
CapBnd:	000001ffffffffff
NoNewPrivs:	0
Seccomp:	0
Seccomp_filters:	0
```

**运行时的分工**（从上到下）：

1. **kubelet**：节点上的 Kubernetes 代理，按清单要求“起这个 pod”，走 CRI 接口。
2. **containerd**：管镜像、用 overlayfs 准备根文件系统、管容器生命周期。`docker` 底下也是它。
3. **runc**：读 OCI 的 `config.json`，建 namespace 和 cgroup、`pivot_root`、丢 capability、装 seccomp，最后 `exec` 你的程序，然后退出。
4. 留下一个 shim 进程收容器的退出码。

lab 29/1 写的 `minibox` 就是极简的 runc。

---

## 8. 虚拟化：假装有一台机器

### 8.1 陷入并模拟，和 EL2

客户机内核以为自己在最高特权级。老办法叫 **trap and emulate**：让客户机跑在低特权级，它一碰敏感操作就陷入，hypervisor 假装执行一遍。ARMv8 为此专门给了一级 **EL2**（异常级见[第 04 章](../ch04_mmu_exceptions/README.md)）：客户机内核照常在 EL1 运行，只有 `HCR_EL2` 里挑出来的事件陷到 EL2。

KVM 有两种跑法：

- **nVHE**（ARMv8.0）：宿主内核在 EL1，EL2 里只放一小段切换代码。进出客户机要多一次换级。
- **VHE**（ARMv8.1 起）：宿主内核直接跑在 EL2，省掉这次往返。

同一个 6.18 内核开机时自己选。实验里换 QEMU 的 CPU 型号能看到两种：`cortex-a72` 打印 `Hyp nVHE mode initialized successfully`，`cortex-a76` 打印 `VHE mode initialized successfully`。

### 8.2 内存：stage-2

![两级翻译](images/ch29_stage2.svg)

客户机管自己的页表，得到的“物理地址”叫 IPA。硬件再用 KVM 的 stage-2 页表翻一次。KVM 起初什么都不映射，客户机第一次访问时缺页，KVM 才找到对应的宿主页填进去（`arch/arm64/kvm/mmu.c` 的 `kvm_handle_guest_abort()`）。没有登记内存的地址就当作设备，交给用户态。

### 8.3 中断和时钟

虚拟中断靠 **vGIC**：GICv3 硬件有一组 list register，KVM 往里写“给这个 vCPU 挂一个中断”，客户机应答和结束中断时不用退出；访问分发器（distributor）的寄存器仍然陷入，由内核模拟。定时器：客户机用虚拟计时器，硬件减去一个偏移（`CNTVOFF_EL2`），到期的物理中断由 KVM 转成虚拟中断。

### 8.4 KVM 怎么跑一个 vCPU

KVM 把虚拟机做成几层 fd：打开 `/dev/kvm`，`KVM_CREATE_VM` 得到 VM，`KVM_CREATE_VCPU` 得到 vCPU。**vCPU 就是宿主上的一个线程在调 `ioctl(KVM_RUN)`**，它照样被调度器调度。

![一次 MMIO 退出](images/ch29_kvmexit.svg)

`arch/arm64/kvm/arm.c` 的循环，删掉了大部分：

```c
	ret = 1;
	run->exit_reason = KVM_EXIT_UNKNOWN;
	while (ret > 0) {
		ret = kvm_xfer_to_guest_mode_handle_work(vcpu);	/* 信号、调度 */
		/* ... */
		if (ret > 0)
			ret = check_vcpu_requests(vcpu);
		preempt_disable();
		local_irq_disable();
		/* ... 把挂起的中断装进 vGIC */
		ret = kvm_arm_vcpu_enter_exit(vcpu);	/* 进客户机，直到陷出来 */
		/* ... */
		ret = handle_exit(vcpu, ret);	/* >0 回去继续，0 返回用户态 */
	}
```

大多数退出（stage-2 缺页、部分系统寄存器）内核自己处理完就回去。内核办不了的才带着 `exit_reason` 回用户态。MMIO 的指令解码靠硬件给的信息（`mmio.c` 的 `io_mem_abort()`）：寄存器号、大小、读还是写。带回写的寻址（如 `strb w3, [x1], #1`）硬件不给这些信息，`KVM_RUN` 返回 `ENOSYS`（除非用户态另开了 `KVM_CAP_ARM_NISV_TO_USER`）。

### 8.5 virtio 和直通

每个字节一次退出太慢。**virtio** 让客户机和设备共享内存里的环（vring）：描述符表（`struct vring_desc`：地址、长度、标志、下一个）、available 环（驱动放）、used 环（设备还）。客户机放一批请求，只“踢”（kick）一次。

| 环节 | 作用 |
|---|---|
| ioeventfd | 踢门铃的 MMIO 写在内核里直接变成 eventfd 信号，不回用户态 |
| irqfd | 往 eventfd 写一下，内核就向客户机注入中断 |
| vhost | 内核线程直接处理 vring（网络常用），数据不经过 QEMU |

再快一步是**直通**：用 **VFIO** 把整块物理网卡交给虚拟机。设备做 DMA 时用的是客户机地址，所以必须有 IOMMU（ARM 上叫 SMMU）替设备翻译并限制它能碰哪里。代价是这个设备别人不能共用，热迁移也变难。

### 8.6 容器还是虚拟机

| | 容器 | 虚拟机 |
|---|---|---|
| 内核 | 共用宿主的 | 各自一个 |
| 启动 | 建一个进程的开销 | 要启动内核 |
| 内存 | 按进程算 | 每台预留一份内核和缓存 |
| 隔离边界 | 整个系统调用接口 | 硬件虚拟化和设备模型，面小得多 |
| 能跑别的内核 | 不能 | 能 |

多租户云常两层一起用：每个租户一台虚拟机，里面跑容器。轻量虚拟机（Kata、Firecracker 一类）则是用虚拟机跑单个容器。

---

## 9. 版本差异

| 旧说法或旧写法 | 6.18 里 |
|---|---|
| cgroup 每个控制器单独挂载（v1） | v2 单一层级是主流；v1 的代码还在 |
| 配额一用完就在原地节流整个队列 | 任务返回用户态时才摘下（基于任务的节流） |
| `clone()` 带 `CLONE_NEWTIME` | 这一位和退出信号位重叠，只能用 `unshare()` 或 `clone3()` |
| ARM64 的 KVM 必须经 EL2 跳板 | 有 VHE 的 CPU 上宿主内核整个在 EL2 |
| 设备直通用 pci-stub、旧的 KVM device assignment | 用 VFIO |

## 10. 跑起来

这一章用一个新内核（base 加缺少的 namespace 和 KVM）和一个带 `ip`、`unshare` 的 Ubuntu 根文件系统：

```sh
env/build-kernel.sh virt        # 4 核机器上约 8 分钟，占 1.9 GB
env/make-ubuntu-rootfs.sh       # 约半分钟，约 0.8 GB
CONFIG=virt ROOTFS=${LKD_WORK:-$HOME/lkd-work}/ubuntu-arm64.ext4 MEM=1G env/vm shell
```

虚拟机的默认 shell 是 busybox，它会用自带的简化版 `unshare`、`mount`、`dd`。先换成 dash，才会用到 Ubuntu 里的完整命令。然后看 namespace 和换名字（输出见第 3、4 节）：

```sh
exec dash
ls -l /proc/$$/ns | awk "NR>1 {print \$9, \$11}"
unshare --pid --fork --mount-proc ps -o pid,ppid,comm     # 只看得到 ps 自己，PID 1
unshare --user --map-root-user --uts sh -c "id; cat /proc/self/uid_map; grep CapEff /proc/self/status; hostname box && hostname; mount -t ext4 /dev/vda /mnt"
setpriv --reuid=1000 --regid=1000 --clear-groups unshare --user --map-root-user sh -c "id -u; cat /proc/self/uid_map"
```

overlayfs（第 5 节）先 `cd /tmp` 再照那四行做。cgroup（第 6 节）：

```sh
mount -t cgroup2 none /sys/fs/cgroup; cd /sys/fs/cgroup
echo "+cpu +memory +io +pids" > cgroup.subtree_control; mkdir demo
echo "50000 100000" > demo/cpu.max
sh -c "echo \$\$ > demo/cgroup.procs; exec timeout 3 sh -c \"while :; do :; done\""
cat demo/cpu.stat demo/cpu.pressure
# io.max：先记下 /sys/block/vda/dev 里的设备号
sync; echo 3 > /proc/sys/vm/drop_caches; cat /sys/block/vda/dev
sh -c "echo \$\$ > demo/cgroup.procs; exec dd if=/dev/zero of=/root/f bs=1M count=8 oflag=direct" 2>&1 | tail -1
echo "253:0 wbps=2097152" > demo/io.max
sh -c "echo \$\$ > demo/cgroup.procs; exec dd if=/dev/zero of=/root/f bs=1M count=8 oflag=direct" 2>&1 | tail -1
grep -E "^(Seccomp|NoNewPrivs|CapBnd)" /proc/self/status
```

退出用 `poweroff -f`。磁盘的写入关机后丢弃。

## 11. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 换根前没把 `/` 设成 private | 宿主的挂载跟着变，`pivot_root` 返回 `EINVAL` | 新 mount namespace 里先 `MS_REC\|MS_PRIVATE` |
| 只 `chroot` | 容器里的 root 能走出来 | `pivot_root` 再卸掉旧根 |
| 新 PID namespace 不重新挂 `/proc` | `ps` 仍看到宿主进程 | 在新的挂载 namespace 里挂新的 proc |
| 把进程放在开了 `subtree_control` 的组里 | 写文件返回 `EBUSY` | 进程只放叶子组 |
| 只设 `memory.max`，机器有 swap | 超限后换出而不是被杀 | 同时设 `memory.swap.max` |
| PID 1 不装 SIGTERM 处理函数 | `docker stop` 要等超时才强杀 | 程序自己处理，或放一个小 init |
| 客户机用回写寻址访问设备 | `KVM_RUN` 返回 `ENOSYS` | 设备访问用普通的单寄存器读写 |

---

## 12. Labs

<!-- labs -->

| Lab | 内容 |
|---|---|
| [29/1　手工做一个容器](labs/lab1_minibox/README.md) | `clone`、`pivot_root`、veth、cgroup v2 限额并逐项证明生效 |
| [29/2　最小的 KVM 程序](labs/lab2_kvmcon/README.md) | 一个 VM、一个 vCPU、几条 ARM64 指令、MMIO 串口、PSCI 关机 |
| [29/3　部署到 Kubernetes](labs/lab3_k8s/README.md) | 小镜像、Deployment、Service、探针、requests／limits 对应到内核 |

---

## 13. 面试常见问题

<details><summary>容器和虚拟机的本质区别是什么？</summary>

容器是一组受限的进程，和宿主共用内核：隔离靠 namespace，限量靠 cgroup。虚拟机有自己的内核，靠 CPU 的虚拟化扩展（ARM64 的 EL2、stage-2）和模拟或直通的设备隔离。容器轻，但内核漏洞就是逃逸面；虚拟机重，但接口窄得多。
</details>

<details><summary>服务 CPU 使用率不高，延迟却有尖刺，跑在 Kubernetes 里，你查什么？</summary>

查 `cpu.stat` 的 `nr_throttled` 和 `throttled_usec`。CPU limit 按 100 ms 周期算，多线程服务可能在周期的头几十毫秒就用完配额，剩下时间全停着，平均使用率看起来很低。办法：提高或去掉 CPU limit、减少线程数、保留 request。
</details>

<details><summary>容器里 <code>free</code> 看到的是整机内存，为什么？</summary>

`/proc/meminfo` 没有按 cgroup 分开，namespace 不管它。限额要读 `memory.max` 和 `memory.current`。老的运行时按整机内存设堆大小，容器里就会被 OOM。
</details>

<details><summary>user namespace 里的 root 能做什么？</summary>

在这个 namespace 以及它拥有的资源上有全部 capability，比如给自己的 net namespace 配网卡。对最初 namespace 拥有的东西（宿主的磁盘、模块、时钟）没有权限，因为检查时要看资源属于哪个 user namespace。
</details>

<details><summary>pod 的 OOMKilled 和节点内存不足时的杀进程有什么不同？</summary>

OOMKilled 是容器自己撞了 `memory.max`，在组内选进程，节点可能很空。节点不足时是全局 OOM 或 kubelet 驱逐，按 `oom_score_adj` 和用量挑：BestEffort 是 1000，Guaranteed 是 −997，Burstable 按请求量在中间。
</details>

<details><summary>KVM_RUN 返回用户态的常见原因？vCPU 在宿主上是什么？</summary>

MMIO 访问（设备模拟）、客户机关机或复位（`KVM_EXIT_SYSTEM_EVENT`）、被信号打断（返回 `EINTR`）等。vCPU 是宿主进程里的一个线程，受调度器和 cgroup 管；内核能处理的退出（stage-2 缺页等）不回用户态。
</details>

<details><summary>virtio 为什么比模拟真实网卡快？</summary>

模拟真实网卡时客户机每碰一次寄存器就退出一次。virtio 把请求批量放进共享内存的环里，只在需要时通知一次；配合 ioeventfd、irqfd、vhost，通知和数据还能绕开用户态。
</details>

## 14. 练习

1. `cpu.max` 是 `50000 100000`，一个单线程任务每 200 ms 需要做 60 ms 的计算。它会被节流吗？
<details><summary>答案</summary>

每个 100 ms 周期最多 50 ms。这 60 ms 如果集中在一个周期开头，会跑 50 ms、停 50 ms、再跑 10 ms，被节流一次，完成时间从 60 ms 变成 110 ms。平均只用了 30%，仍然被节流。
</details>

2. 容器里 `ps` 能看到宿主上的所有进程，最可能漏了什么？
<details><summary>答案</summary>

两者之一：没有 `CLONE_NEWPID`，或者没有在新的挂载 namespace 里重新挂 proc（旧的 `/proc` 显示的是挂载它时所在的 PID namespace）。
</details>

3. 为什么直通设备一定要 IOMMU？
<details><summary>答案</summary>

客户机给设备的 DMA 地址是它自己的“物理地址”。没有 IOMMU，设备会直接当宿主物理地址用：地址是错的，而且恶意客户机能读写任意内存。
</details>

## 本章小结

- 内核里没有容器对象：namespace、cgroup、换根、capability、seccomp 各管一件事。
- 8 种 namespace，`clone`／`unshare`／`setns` 操作，`/proc/<pid>/ns` 查看。
- 权限检查总是相对某个 user namespace。
- overlayfs：写时整文件复制上去，删除靠 whiteout。
- cgroup v2 一棵树：`cpu.max` 节流，`memory.max` 组内 OOM，`pids.max` 让 fork 失败，`io.max` 限速。
- ARM64 虚拟化靠 EL2、stage-2、vGIC；VHE 让宿主内核直接住在 EL2。
- KVM 的 vCPU 是一个调 `KVM_RUN` 的线程；virtio 和直通都是为了少退出。

上一章：[第 28 章 网络：从 socket 到网卡](../ch28_net/README.md)
