# 第 26 章　宕机分析：kdump 与 crash

> **这一章你会得到**：知道内核 panic 之后有哪些留证据的办法；能配出 kdump，拿到整机内存镜像 `vmcore`；会用 drgn 从镜像里查任务、调用栈、对象和锁；能在没有帧指针的 x86_64 上手工恢复调用栈。  
> **内核源码**：`kernel/{panic.c,kexec_file.c,crash_core.c,crash_reserve.c,vmcore_info.c}`、`fs/proc/vmcore.c`、`arch/arm64/kernel/machine_kexec*.c`、`arch/x86/kernel/dumpstack.c`  
> **Labs**：[Lab 26/1　从一份内存镜像里破案](labs/lab1_vmcore/README.md)、[Lab 26/2　手工恢复 x86_64 的调用栈](labs/lab2_x86_stack/README.md)

---

## 1. 为什么需要内存镜像？

一台线上服务器凌晨崩溃重启。你手里只有串口日志里的一份 oops（读法见[第 24 章](../ch24_oops_ftrace/README.md)）。它告诉你**哪条指令、哪个坏地址**，但回答不了这些问题：

- 这个指针指向的对象是什么？什么时候被谁释放的？
- 其他几百个线程当时在干什么？谁拿着那把锁？
- 那个全局链表里还剩几项？计数器是多少？

答案都在内存里，而重启会把内存清掉。解决办法是：崩溃时把整机内存存成一个文件，事后在自己电脑上慢慢查。这个文件叫 **vmcore**，Linux 生成它的机制叫 **kdump**。

---

## 2. 类比：出事的大楼和锁着的小屋

一栋楼结构出了问题，你不会让楼里的人边躲边拍照：他自己可能就站在裂缝上。更稳妥的办法是事先在旁边留一间锁好的小屋，里面放着相机和一个平时不进楼的人。出事后让他出来，把现场原样拍下。

![kdump 的类比](images/ch26_scene.svg)

| 类比 | kdump 里的东西 |
|---|---|
| 出事的大楼 | 崩溃内核用的内存 |
| 锁着的小屋 | `crashkernel=` 预留的内存 |
| 提前把人和相机放进去 | `kexec` 装载捕获内核和 initrd |
| 拍照的人 | 捕获内核（capture kernel） |
| 照片 | `vmcore` |
| 建筑图纸 | 带调试信息的 `vmlinux` 和 `.ko` |

---

## 3. panic 之后能做什么

oops 默认只杀掉当前进程。下面几种情况会 **panic**（整机停下）：oops 发生在中断里、发生在 1 号进程或 idle 进程里，或者 `panic_on_oops=1`。服务器常开最后一项：内核已经带伤，与其继续写数据，不如立刻留证据再重启。

卡死类问题默认只打印警告，也可以让它们 panic，好抓镜像：

| 开关 | 触发条件 |
|---|---|
| `kernel.panic_on_oops` | 任何 oops |
| `kernel.hung_task_panic` | 任务在 D 状态超过 `hung_task_timeout_secs` |
| `kernel.softlockup_panic` | 一个 CPU 超过 `2 × watchdog_thresh` 秒不让出 |
| `kernel.panic=N` | panic 之后 N 秒重启（负数立即重启） |
| `echo c > /proc/sysrq-trigger` | 手动触发，用来演练 |

两个卡死开关在本章虚拟机上试过（`bpf` 内核加 Ubuntu 根文件系统）。把 `watchdog_thresh` 设成 2，让一个内核线程关抢占死循环；或者 `fsfreeze -f /` 冻住根文件系统后再去写它（超时设 5 秒）。分别得到：

```
[    8.725970] Kernel panic - not syncing: softlockup: hung tasks
[   10.501893] Kernel panic - not syncing: hung_task: blocked tasks
```

留证据的办法不止 kdump：

| 办法 | 存什么 | 存到哪 | 适合 |
|---|---|---|---|
| 串口控制台 | 日志 | 另一台机器 | 开发板、服务器带外管理 |
| netconsole | 日志 | 用 UDP 发给别的机器 | 没有串口的机器 |
| pstore／ramoops | 最后一段日志，可选控制台和 ftrace 记录 | 重启后不丢的一小块内存或闪存 | 嵌入式、手机、固件 |
| kdump | **整机内存**和寄存器 | 磁盘或网络 | 服务器 |

嵌入式设备常常没有几百 MB 余量跑第二个内核，就用 ramoops：在设备树里划一小块内存（`compatible = "ramoops"`），下次开机从 `/sys/fs/pstore/` 读出上次的日志。它的前提是这次重启没有把那块内存清掉。netconsole 是一个启动参数：`netconsole=@/,@10.0.0.2/`。这两种本章没有跑，未在本环境验证。

有个顺序要知道。`kernel/panic.c` 的 `vpanic()` 里：

```c
	/*
	 * If we have crashed and we have a crash kernel loaded let it handle
	 * everything else.
	 * If we want to run this after calling panic_notifiers, pass
	 * the "crash_kexec_post_notifiers" option to the kernel.
	 *
	 * Bypass the panic_cpu check and call __crash_kexec directly.
	 */
	if (!_crash_kexec_post_notifiers)
		__crash_kexec(NULL);
	/* ... */
	kmsg_dump_desc(KMSG_DUMP_PANIC, buf);
```

装了捕获内核时，默认直接跳走，后面的 panic 通知链和 `kmsg_dump()`（pstore 靠它）都不会执行。由 oops 触发时跳得更早：arm64 的 `die()`、x86 的 `oops_end()` 直接调 `crash_kexec()`，根本走不到 `panic()`，所以 `vmcore` 的日志里只有 oops，没有 `Kernel panic` 那一行。

---

## 4. kdump 是怎么工作的

![kdump 的时间线](images/ch26_timeline.svg)

**预留。** 启动参数 `crashkernel=128M` 让内核开机时划出一段物理内存。原内核不在里面放任何东西，所以原内核的 bug 和还在进行的 DMA 一般碰不到它。大小要装得下捕获内核、initrd 和它运行所需的内存。本章虚拟机的启动日志：

```
[    0.000000] crashkernel reserved: 0x000000004f800000 - 0x0000000057800000 (128 MB)
```

**装载。** 用户态用 `kexec_file_load` 系统调用（或较老的 `kexec_load`）把捕获内核、initrd、命令行交给内核，内核把它们复制进预留区。命令行工具是 `kexec -p`（第 11 节跑一遍；lab 里自己写这十几行）。装好以后 `/sys/kernel/kexec_crash_loaded` 是 1。

**跳转。** 崩溃时 `__crash_kexec()` 让其他 CPU 停下并各自保存寄存器，屏蔽中断，然后直接跳到捕获内核的入口，不经过固件，也就不会清内存。

**捕获。** 捕获内核只使用预留区。旧内核内存的布局（ELF 头）在装载时就准备好了，它的位置通过设备树（arm64）或命令行（x86）传过去。捕获内核据此提供 `/proc/vmcore`。脚本把它复制出来，再重启。

捕获内核常带这几个参数：`nr_cpus=1`（省内存，少出事）、`reset_devices`（设备可能停在半途，让驱动先复位）、`irqpoll`。

**压缩和过滤。** 服务器有几百 GB 内存，不能原样存。`makedumpfile -l -d 31` 去掉全零页、页缓存、用户进程页和空闲页，再压缩。代价是这些页里的内容查不到了。本环境试了 Ubuntu 24.04 的 makedumpfile 1.7.5，它处理不了这个内核的 52 位虚拟地址配置：

```
calculate_plat_config: PAGE SIZE 0x1000 and VA Bits 52 not supported
```

所以本章直接用 `cp`。工具版本必须跟得上内核，这是实际工作里常踩的坑。

发行版把这套打包成了服务（Ubuntu 是 `linux-crashdump` 和 `kdump-tools`，结果放在 `/var/crash/`；未在本环境验证）。**配完一定要演练一次**：预留太小、驱动在捕获内核里起不来，都只有真跳过去才知道。

---

## 5. vmcore 里有什么

![vmcore 的结构](images/ch26_vmcore.svg)

`vmcore` 是标准的 ELF 文件。看 lab 抓到的这份（输出删去了后两列）：

```
$ readelf -lW vmcore
  Type   Offset    VirtAddr           PhysAddr           FileSiz   MemSiz
  NOTE   0x001000  0x0000000000000000 0x0000000000000000 0x001078  0x001078
  LOAD   0x003000  0xffff800080000000 0x0000000040200000 0x1540000 0x1540000
  LOAD   0x1543000 0xffff000000000000 0x0000000040000000 0xf800000 0xf800000
  LOAD   0x10d43000 0xffff000017800000 0x0000000057800000 0x800000 0x800000
```

`PT_LOAD` 段是内存本身，同时写着虚拟地址和物理地址（线性映射见[第 04 章](../ch04_mmu_exceptions/README.md)）。两段之间空出来的 128 MiB 就是预留区。`PT_NOTE` 里是各 CPU 的寄存器和 **vmcoreinfo**：一小段文本，告诉工具内核版本、BUILD-ID、页大小、几个关键符号的地址和结构体偏移。

分析时还需要两样东西：

- **同一次编译**的、带调试信息（DWARF 或 BTF）的 `vmlinux`，模块要有对应的 `.ko`。版本号相同但重新编译过也可能对不上，看 BUILD-ID。
- **KASLR 偏移**。内核开机时把自己随机平移，`vmlinux` 里的地址要加上这个偏移才对得上。vmcoreinfo 里的 `KERNELOFFSET=` 就是它，工具自动处理；手工查 `System.map` 时要自己减掉。本章虚拟机用了 `nokaslr`，所以是 0。

---

## 6. 分析的套路

固定按这个顺序走，不要一上来就猜：

1. **日志**：第一份 oops 或 panic 信息。后面的往往是连锁反应。
2. **调用栈**：崩溃任务的栈，再看其他 CPU 和所有 D 状态任务。
3. **寄存器**：哪个寄存器装着坏值，哪个装着对象指针。
4. **结构体**：沿指针读对象、链表、锁，直到能讲出一个前后一致的故事。

传统工具是 `crash`（在 gdb 上加了内核命令）。它要跟着内核结构一起更新：本环境用 Ubuntu 24.04 的 crash 8.0.4 打开这份 6.18.71 的镜像，直接失败：

```
crash: read error: kernel virtual address: ffff000017f17e40  type: "memory section root table"
```

本章改用 **drgn**：一个用 Python 访问内核内存的工具，能从 PyPI 装到新版本。面试常问 `crash` 的命令，对照如下。`crash` 一列对照它源码里的帮助文本核对过（GitHub `crash-utility/crash`，2026 年 12 月），未在本环境运行；新版编译时要从 ftp.gnu.org 下载 gdb，本环境访问不到，没有试。

| 想看什么 | crash | drgn |
|---|---|---|
| 内核日志 | `log` | `print_dmesg()` |
| 崩溃任务的栈 | `bt` | `prog.crashed_thread().stack_trace()` |
| 所有任务 | `ps` | `for t in prog.threads()` |
| D 状态任务的栈 | `foreach UN bt` | `task_state_to_char()` 过滤 |
| 结构体内容 | `struct task_struct ffff...` | `Object(prog, "struct task_struct *", 地址)` |
| 全局变量 | `p jiffies` | `prog["jiffies"]` |
| 读内存 | `rd 地址 16` | `prog.read(地址, 128)` |
| 遍历链表 | `list` | `list_for_each_entry()` |
| 地址属于哪个 slab | `kmem 地址` | `slab_object_info()` |
| 反汇编 | `dis` | 用 `objdump`、gdb |

下面是 lab 26/1 某一次现场上的真实会话（模块的 pid、会话号和对象地址每次现场都不同，你的数和这里对不上是正常的）。崩溃线程和它的栈：

```
>>> t = prog.crashed_thread()
>>> t.tid, t.object.comm.string_()
(234, b'lkd_audit')
>>> trace = t.stack_trace()
>>> trace
#0  lkd_audit_one (.../lkdstore.c:106:2)
#1  lkd_audit_fn (.../lkdstore.c:128:2)
#2  kthread (.../linux/kernel/kthread.c:432:9)
#3  ret_from_fork+0x10/0x20 (.../linux/arch/arm64/kernel/entry.S:860)
```

最内层函数里的局部变量 `s` 还在，读它指向的对象：

```
>>> trace[0]["s"][0]
(struct lkd_session){
	.node = (struct list_head){
		.next = (struct list_head *)0x6b6b6b6b6b6b6b6b,
		.prev = (struct list_head *)0x6b6b6b6b6b6b6b6b,
	},
	.id = (u32)1802201963,
	.hits = (u32)1802201963,
	.ops = (const struct lkd_session_ops *)0x6b6b6b6b6b6b6b6b,
	.user = (char [16])"kkkkkkkkkkkkkkk\xa5",
}
```

`0x6b` 是 SLUB 给已释放对象填的毒值。和反汇编对上（`//` 后是加上的说明）：

```
 174:	ldr	x1, [x19, #24]     // x1 = s->ops，读到 0x6b6b6b6b6b6b6b6b
 178:	mov	x0, x19
 17c:	ldr	x1, [x1]           // 出错的指令
 180:	blr	x1
```

日志里的出错地址是 `006b6b6b6b6b6b6b`，最高字节和寄存器里的不同：arm64 允许指针的最高字节放标签，`do_mem_abort()` 打印之前用 `untagged_addr()` 把它去掉了。

一个细节：此时 `for_each_online_cpu()` 只列出崩溃的那个 CPU，其他 CPU 在跳转前被标记下线。要看全部 CPU，用 `for_each_present_cpu()`。

---

## 7. 四种常见故障在镜像里的样子

![顺着指针走](images/ch26_chain.svg)

lab 26/1 的 bug 一次带出两类问题：崩溃的是一个线程，另外两个卡着不动。日志里只有前者。

**use-after-free。** 认毒值（`0x6b`，开了调试时），或者对象内容和类型对不上（内存已经给了别人）。用 `slab_object_info()` 问这个地址现在是“已分配”还是“空闲”。谁释放的要靠事先开的记录：`slub_debug=U`、KASAN 或 KFENCE（[第 17 章](../ch17_memory_debug/README.md)）。什么都没开，就只能从“哪些代码路径会释放这种对象”反推。

**死锁和 hung task。** 找出所有 D 状态任务，看各自停在哪个加锁函数，再问锁的主人：

```
>>> for th in prog.threads():
...     if task_state_to_char(th.object) == "D": print(th.tid, th.object.comm.string_().decode())
... 
235 lkd_expire
236 lkd_stats
```

`mutex_owner()` 给出持锁任务；主人如果也在等别的东西，就继续往下追，直到成环（死锁）或者找到一个在等别的事件的源头。`task_struct.blocker` 记着任务正在等哪把锁。rwsem 读者和信号量往往没有主人可查，只能翻每个任务的栈。

**soft lockup。** 镜像里直接看那个 CPU 当前任务的栈（`cpu_curr(prog, cpu)`，再 `prog.stack_trace()`）。停的位置在某个循环里；读循环条件涉及的变量，看它为什么退不出来。检测器为什么会触发见第 17 章。

**空指针和野指针。** 出错地址就是成员偏移，从寄存器找到结构体，再查它为什么没初始化或被改坏。

---

## 8. ARM64 和 x86_64 的栈有什么不同

| | ARM64 | x86_64（默认配置） |
|---|---|---|
| 返回地址怎么来的 | `bl` 放进 `x30`，函数自己存到栈上 | `call` 直接压栈 |
| 帧指针 | 内核强制开启，`x29` 串成链 | 通常不用，`rbp` 是普通寄存器 |
| 内核怎么回溯 | 沿 `x29` 链走 | ORC 表：编译后由 objtool 生成“每条指令处栈有多深” |
| 前几个参数 | `x0`–`x7` | `rdi rsi rdx rcx r8 r9` |
| 被调用者保存 | `x19`–`x28` | `rbx rbp r12`–`r15` |

ARM64 上手工回溯很直接：`x29` 指向的两个字是“上一个 `x29`”和“返回地址”。在镜像上照着读：

```
x29=0xffff800082fc3e20  lr=0xffff8000795402ac lkd_audit_fn+0x24
x29=0xffff800082fc3e50  lr=0xffff80008006ee68 kthread+0x140
x29=0xffff800082fc3e60  lr=0xffff800080016bf0 ret_from_fork+0x10
```

x86_64 上没有这条链。内核靠 ORC 表回溯，日志里带 `?` 的行是“栈上扫到的像代码地址的值，但回溯链里没有它”，多半是上一次调用留下的旧数据：

```
[    0.625517]  lkdx_direct+0x4a/0x70 [lkdx]
[    0.625879]  ? lkdx_prepare+0x46/0x70 [lkdx]
[    0.626041]  lkdx_read+0x52/0x60 [lkdx]
```

生产服务器和面试题大多是 x86_64，下一节手工做一遍。

---

## 9. 只有原始栈时，怎么手工恢复

情景：ORC 出错了，或者栈被写坏了一部分，`bt` 给不出结果。你有 RSP、寄存器、一段原始栈和反汇编。

**方法：读序言（prologue）。** 函数开头的 `push` 和 `sub $N,%rsp` 决定它的栈帧多大。返回地址在

```
RSP + 8 × push 个数 + N
```

取出它，查出属于哪个函数，RSP 改成“返回地址所在位置 + 8”，对那个函数重复。手算第一步：`lkdx_submit` 开头只有一条 `push %rbx`，RSP 是 `...c90`，返回地址在 `...c98`，里面是 `ffffffffa000016a`，即 `lkdx_direct+0x4a`。`lkdx_direct` 有 5 个 `push` 和 `sub $0x18`，共 64 字节；RSP 现在是 `...ca0`，下一个返回地址在 `...ce0`。

![x86_64 的栈帧](images/ch26_x86stack.svg)

图里走的是 `lkdx_read` → `lkdx_direct` 这条路（lab 给你的现场一定是另外几条之一）。红格子长得像返回地址，其实是旧值和函数指针。函数没写过的局部数组，会保留以前调用留下的内容。

排除一个“像返回地址的值”，要说得出理由，任意一条就够：

1. **位置**：它落在某个函数的栈帧里面（按序言算出的帧，除了最后那一格返回地址，全是局部变量和保存的寄存器）。图里的 `...cb0`、`...d00` 是这种。
2. **指向函数开头**：偏移是 `+0x0` 的值是函数指针。返回地址指向 `call` 的下一条指令，不可能是第一条。图里的 `...d58` 就是 `lkdx_init+0x0`。
3. **前一条指令不对**：反汇编里它前面必须是一条 `call`，而且调的应该是下一层函数。`lkdx_prepare+0x46` 前面是 `call lkdx_mix`，出错路径上 `lkdx_write` 并没有在这里调用它。

**参数去哪了？** `rdi` 之类早被覆盖。但函数如果在调用别人之后还要用某个值，会把它放进被调用者保存寄存器，比如开头的 `mov %rdi,%r12`。更深处第一个想用 `r12` 的函数，会先 `push %r12`，你要的值就在那一格。一直没人 push，它还在崩溃时的 `r12` 里。第 n 个 `push` 的位置是“该函数的返回地址位置 − 8n”。

这套办法假设你看的是序言之后的指令，函数在中途又调整 `rsp`（例如传很多参数）时，要接着数。

---

## 10. 版本差异

| 旧写法或旧印象 | 6.18 的情况 |
|---|---|
| `kexec_load`，由用户态拼好各段 | 多用 `kexec_file_load`，只交两个文件描述符和命令行；内核 lockdown 时（开了安全启动的发行版常见）`kexec_load` 被拒绝，只能用它 |
| `crash` 是唯一选择 | drgn 可编程，跟新内核快；有些环境仍只有 `crash` |
| `crashkernel=auto`（某些旧发行版内核） | 主线没有这个写法，写明大小，或按内存分档 `range:size` |
| x86 靠帧指针回溯 | x86_64 默认是 ORC（4.14 引入） |

---

## 11. 跑起来

用现成的 `kexec` 命令走一遍。先在自己电脑上准备（`bpf` 内核编译过就不用重编）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh bpf                  # 带 kexec 的内核
env/make-rootfs.sh                       # 捕获内核用的小 initramfs
env/make-ubuntu-rootfs.sh kexec-tools    # Ubuntu 根文件系统，外加 kexec 命令
mkdir -p $LKD_WORK/kdump-try
cp $LKD_WORK/build-bpf/arch/arm64/boot/Image $LKD_WORK/initramfs.cpio.gz $LKD_WORK/kdump-try/
CONFIG=bpf ROOTFS=$LKD_WORK/ubuntu-arm64.ext4 MEM=384M KARGS=crashkernel=128M \
    env/vm shell $LKD_WORK/kdump-try
```

虚拟机里装载捕获内核，然后弄崩：

```bash
grep -i crash /proc/iomem
cp Image initramfs.cpio.gz /tmp/
kexec -p -s /tmp/Image --initrd=/tmp/initramfs.cpio.gz \
    --append="console=ttyAMA0 nokaslr irqpoll nr_cpus=1 reset_devices quiet"
cat /sys/kernel/kexec_crash_loaded /sys/kernel/kexec_crash_size
echo c > /proc/sysrq-trigger
```

`-p` 表示装到预留区、崩溃时启动，`-s` 表示用 `kexec_file_load`。一次试跑的真实输出（`kexec-tools` 2.0.28），删掉了命令本身和大部分调用栈：

```
  4f800000-577fffff : Crash kernel
1
134217728
[    7.630288] sysrq: Trigger a crash
[    7.630540] Kernel panic - not syncing: sysrq triggered crash
[    7.630988] CPU: 1 UID: 0 PID: 71 Comm: sh Kdump: loaded Not tainted 6.18.71 #1 PREEMPT 
...
[    7.633827] SMP: stopping secondary CPUs
[    7.635547] Starting crashdump kernel...
[    7.635854] Bye!
```

几秒后又出现一个提示符，这已经是捕获内核（它从小 initramfs 启动）。存下镜像，关机：

```bash
ls -l /proc/vmcore
cp /proc/vmcore /mnt/vmcore
poweroff -f
```

镜像就在 `$LKD_WORK/kdump-try/vmcore`（约 280 MB，看完删掉）。装好 drgn（见 lab 26/1 的“准备”）后打开它：

```bash
$LKD_WORK/drgn/bin/drgn -c $LKD_WORK/kdump-try/vmcore -s $LKD_WORK/build-bpf/vmlinux
```

`prog.crashed_thread().stack_trace()` 能看到从 `write` 系统调用到 `sysrq_handle_crash`、`panic`、`__crash_kexec` 的整条链。

lab 26/1 里做的是同一件事，只是装载程序和存盘脚本由你来写。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 没有 `crashkernel=` 就 `kexec -p` | 装载失败 | 加启动参数并重启 |
| 配好从不演练 | 出事时才发现没存下来 | 上线前 `echo c` 一次 |
| 预留太小 | 捕获内核自己内存不足，什么也没留下 | 按内核和驱动实测 |
| 只存 `vmcore`，不存 `vmlinux` 和 `.ko` | 打不开或看到的是错的 | 每个发布版本归档带调试信息的产物 |
| 拿版本号相同的另一次编译分析 | 偏移错位，结论错 | 核对 BUILD-ID |
| 把栈上所有像地址的值当调用链 | 多出不存在的调用 | 用回溯工具，或按序言核对 |
| 盯着崩溃的那一行改 | 修掉了受害者，原因还在 | 追到是谁破坏了状态 |

---

## 13. Labs

| Lab | 做什么 |
|---|---|
| [26/1 从一份内存镜像里破案](labs/lab1_vmcore/README.md) | 让 ARM64 内核带 bug 崩溃，抓 `vmcore`，用 drgn 找出对象、释放者和持锁者 |
| [26/2 手工恢复 x86_64 的调用栈](labs/lab2_x86_stack/README.md) | 只凭原始栈和反汇编找回调用链和参数 |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>kdump 为什么要另起一个内核，不让崩溃的内核自己写磁盘？</summary>

崩溃的内核状态不可信：锁可能被死掉的线程拿着，数据结构可能已经损坏，写盘路径很长，走到一半再出错就什么都没了，还可能写坏文件系统。kexec 出来的内核从预留内存全新启动，只依赖事先放好的代码。
</details>

<details><summary>crashkernel 预留的内存为什么是安全的？它绝对安全吗？</summary>

原内核开机时就把它排除在分配器之外，页表正常情况下不会指向它去写，驱动也不会把 DMA 缓冲区分到那里。不是绝对的：出错的设备或写错物理地址的代码仍可能改到它。x86 等架构还会在跳转时核对装载内容的校验和。
</details>

<details><summary>拿到一个 vmcore，你先做什么？</summary>

先确认有匹配的 `vmlinux` 和模块（BUILD-ID）。再看日志里第一个异常，然后看崩溃任务的栈和寄存器，接着查 D 状态任务和其他 CPU。之后沿指针读相关对象和锁，提出假设，再找镜像里能否定它的证据。
</details>

<details><summary>怎么从 vmcore 判断是死锁？</summary>

列出 D 状态任务和它们停在的加锁函数。对有主人的锁（mutex、写者持有的 rwsem）读出持锁任务，再看它在等什么。画出“谁等谁”，成环就是死锁；链的尽头在等一个永远不会来的事件，则是另一类卡死。
</details>

<details><summary>x86_64 上没有帧指针，内核怎么打印调用栈？日志里的 ? 是什么？</summary>

objtool 在编译后分析每个函数，生成 ORC 表，记录每个指令位置上栈顶到返回地址的距离，回溯时查表。`?` 表示栈上扫到了一个代码地址，但它不在回溯出的链上，多为旧数据，只能当线索。
</details>

<details><summary>函数的参数在崩溃时已经不在寄存器里了，怎么找？</summary>

看反汇编，跟着这个值走：它可能被搬到被调用者保存寄存器，之后被某个更深的函数 push 到栈上；也可能直接存进自己的栈帧。按序言算出那一格的地址去读。值若在调用后不再使用，可能根本没保存，只能从数据结构里间接推断。
</details>

<details><summary>嵌入式设备没条件做 kdump，怎么保留崩溃信息？</summary>

用 pstore／ramoops 把最后的日志留在一块重启不清零的内存里，下次开机读出来上报；配合串口日志和看门狗。设计时要确认引导程序和固件不会清掉或覆盖那块内存。
</details>

---

## 15. 练习

1. `panic_on_oops=0` 时，进程上下文里的一次 oops 会触发 kdump 吗？

<details><summary>答案</summary>

一般不会。`kexec_should_crash()` 只在中断里、idle 进程、1 号进程或 `panic_on_oops` 时返回真（开了 `crash_kexec_post_notifiers` 则这里直接返回假）。
</details>

2. 一台 64 GiB 的机器，存一份不过滤的 vmcore 到 200 MB/s 的磁盘，大约要多久？怎么缩短？

<details><summary>答案</summary>

64 × 1024 ÷ 200 ≈ 328 秒，约五分半。用 `makedumpfile -d 31` 过滤并压缩，写的数据通常少很多。
</details>

3. 某函数序言是 `push %r13; push %r12; push %rbx; sub $0x20,%rsp`。进入函数体后 RSP 是 `0xffffc90000103d00`。返回地址和保存的 `%r12` 各在哪？

<details><summary>答案</summary>

帧大小 3×8＋0x20 = 0x38，返回地址在 `0x...d38`。`r12` 是第 2 个 push，在返回地址下面 16 字节：`0x...d28`。
</details>

---

## 本章小结

- oops 只给一条指令的现场；`vmcore` 给整台机器的内存。
- kdump：开机预留，事先装载，崩溃时直接跳进捕获内核，从 `/proc/vmcore` 存盘。
- 装了捕获内核时，panic 默认直接跳走，pstore 收不到这次的日志。
- 分析要带上同一次编译的调试信息；顺序是日志、栈、寄存器、结构体。
- 崩溃的线程常常是受害者，释放者和持锁者要从内存里找。
- 工具版本要跟得上内核：本环境里旧版 crash 和 makedumpfile 都打不开这个内核，drgn 可以。
- ARM64 沿 `x29` 链回溯；x86_64 靠 ORC，手工时读序言算帧大小。

上一章：[第 25 章 perf 与 eBPF](../ch25_perf_ebpf/README.md)　｜　下一章：[第 27 章 VFS、文件系统与块层](../ch27_vfs_block/README.md)
