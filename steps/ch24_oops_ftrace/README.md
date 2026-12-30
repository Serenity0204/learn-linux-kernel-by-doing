# 第 24 章　出事了怎么办：printk、oops 与 ftrace

> **这一章你会得到**：会用 printk 和 dynamic debug 记日志；能逐行读懂 ARM64 的 oops，从 pc 找到源码行和结构体成员；会用 ftrace、tracepoint、kprobe 看内核在做什么。  
> **内核源码**：`arch/arm64/{kernel/traps.c,mm/fault.c,kernel/ftrace.c}`、`kernel/{panic.c,kprobes.c}`、`kernel/trace/`、`include/linux/{printk.h,tracepoint.h,kprobes.h}`、`scripts/{faddr2line,decode_stacktrace.sh,decodecode}`  
> **Labs**：[Lab 24/1　五份事故报告](labs/lab1_oops/README.md)、[Lab 24/2　写一个分配追踪器](labs/lab2_ktrace/README.md)

---

## 1. 为什么需要一套专门的调试办法？

你的驱动加载后，敲一条命令，终端打出几十行十六进制，程序死了。用户态可以挂上 gdb 单步，内核不行：停住它，整台机器就停了；很多错误在中断里，只在高负载时出现。

所以内核的办法是**让代码自己留下证据**。先想清楚要问什么，再挑工具：

| 你想知道 | 用什么 | 什么时候准备 |
|---|---|---|
| 代码走到哪一步、变量是多少 | `printk`、`pr_debug` | 事先写进代码 |
| 某个模块的详细日志，平时不要 | dynamic debug | 写好 `pr_debug`，运行时开 |
| 它为什么死了 | oops 报告 | 出事时自动打印 |
| 谁调用了谁，花了多久 | ftrace | 运行时开 |
| 任意函数的参数和返回值 | kprobe | 运行时装，不改代码 |
| 时间花在哪、按条件聚合 | perf、eBPF | [第 25 章](../ch25_perf_ebpf/README.md) |
| 机器已经崩了，事后翻内存 | kdump + crash | [第 26 章](../ch26_kdump_crash/README.md) |

---

## 2. 类比：调查一起交通事故

![四种证据](images/ch24_scene.svg)

| 事故调查 | 内核里的东西 |
|---|---|
| 司机随手记的行车日志 | `printk`，记在环形缓冲区 |
| 出事后的事故报告 | oops |
| 路口监控，需要时才打开 | ftrace |
| 预先装在关键路口的固定机位 | tracepoint |
| 你自己临时架的摄像机 | kprobe |
| 报告上的门牌号换算成地图位置 | `faddr2line` |

和真事故不同：oops 之后“车”常常还在开。肇事进程被杀掉，它手里的锁和内存却没人收拾。

---

## 3. printk：最老也最常用

`printk` 把一行字写进内核的**环形缓冲区（ring buffer）**，`dmesg` 读的就是它。缓冲区大小固定，写满了覆盖最旧的。每条消息带一个**级别（log level）**：

| 级别 | 写法 | 用在 |
|---|---|---|
| 0–2 | `pr_emerg` `pr_alert` `pr_crit` | 系统快不行了 |
| 3 | `pr_err` | 操作失败 |
| 4 | `pr_warn` | 可疑 |
| 5–6 | `pr_notice` `pr_info` | 正常的重要事件 |
| 7 | `pr_debug` | 调试，默认不输出 |

写驱动时优先用 `dev_err(dev, ...)` 这一族：它自动带上设备名，三块同样的网卡不会分不清。指针用 `%p` 打出来是哈希值，防止泄露内核地址；`%pS` 打出“函数名+偏移”。

消息都进缓冲区，但**只有级别数值小于 console loglevel 的才同时打到控制台**：

```
/mnt # cat /proc/sys/kernel/printk
1	4	1	7
```

四个数依次是：当前控制台级别（这里执行过 `dmesg -n 1`）、没写级别时用的默认级别、最小值、开机默认的控制台级别。“默认消息级别”和“控制台级别”是两回事，网上常混在一起。

**限速**。一个每秒触发十万次的错误路径，会把有用的日志全部冲掉。用 `pr_err_ratelimited()`：默认每 5 秒最多 10 条（`include/linux/ratelimit_types.h`）。

**为什么热路径不能用**。要格式化字符串，控制台是串口时还很慢：115200 波特一秒只能吐约 11 KB，一行 80 字节要 7 毫秒。热路径用 tracepoint。

### 3.1 dynamic debug

`pr_debug` 和 `dev_dbg` 在开了 `CONFIG_DYNAMIC_DEBUG` 的内核里是一个个可单独开关的点：

```
/mnt # grep oopsdemo /sys/kernel/debug/dynamic_debug/control
oopsdemo.c:39 [oopsdemo]demo_work =_ "work id=%d len=%zu\n"
/mnt # echo 'module oopsdemo +p' > /sys/kernel/debug/dynamic_debug/control
/mnt # echo 2 > /sys/kernel/debug/oopsdemo/work
/mnt # dmesg | tail -2
[    8.204518] work id=0 len=32
[    8.204874] work id=1 len=40
```

`=_` 表示关着。除了 `module`，还能按 `file`、`func`、`line`、`format` 选。`+p` 打开打印，再加 `f` `l` `m` `t` 可附带函数名、行号、模块名、线程号。开机阶段的代码用启动参数 `模块名.dyndbg=+p`。

---

## 4. 读一份 oops

`demo/oopsdemo.c` 里有一个故意的错误：查不到设备时返回 `NULL`，调用者没检查。

```c
static noinline void demo_store(struct demo_dev *d, u32 val)
{
	d->last = val;		/* the bug: d may be NULL */
}
```

在虚拟机里触发它。要用 `sh -c` 开子进程，因为出错的进程会被杀掉：

```
/mnt # sh -c 'echo 7 > /sys/kernel/debug/oopsdemo/crash'
Unable to handle kernel access to user memory outside uaccess routines at virtual address 0000000000000018
Mem abort info:
  ESR = 0x0000000096000044
  EC = 0x25: DABT (current EL), IL = 32 bits
  ...
  FSC = 0x04: level 0 translation fault
  ...
  CM = 0, WnR = 1, TnD = 0, TagAccess = 0
user pgtable: 4k pages, 48-bit VAs, pgdp=000000004272b000
[0000000000000018] pgd=08000000421cd403, p4d=08000000421cd403, pud=08000000421d0403, pmd=0000000000000000
Internal error: Oops: 0000000096000044 [#1]  SMP
Modules linked in: oopsdemo(O)
CPU: 1 UID: 0 PID: 82 Comm: sh Tainted: G           O        6.18.71 #3 PREEMPT 
...
pstate: 20400005 (nzCv daif +PAN -UAO -TCO -DIT -SSBS BTYPE=--)
pc : demo_store.constprop.0+0xc/0x20 [oopsdemo]
lr : crash_write+0x44/0x90 [oopsdemo]
sp : ffff800081fdbcf0
...
x2 : ffff800081fdbc38 x1 : 000000000000002a x0 : 0000000000000000
Call trace:
 demo_store.constprop.0+0xc/0x20 [oopsdemo] (P)
 full_proxy_write+0x70/0xb0
 vfs_write+0xc8/0x2c0
 ksys_write+0x60/0xf0
 ...
Code: ffff8000 aa1e03e9 d503201f 52800541 (b9001801) 
---[ end trace 0000000000000000 ]---
```

![oops 的六块](images/ch24_anatomy.svg)

### 4.1 标题：别只看文字，看地址

你可能以为会看到 `NULL pointer dereference`。这台虚拟机上不会。内核开了 **PAN**（Privileged Access Never，内核不许直接碰用户地址；Cortex-A72 没有硬件支持，用软件实现）。`0x18` 落在用户地址范围里，缺页处理先按“内核乱碰用户内存”归类。在内核线程里触发同一个错误（`echo -1`），标题又变了：

```
Unable to handle kernel write to read-only memory at virtual address 0000000000000018
```

同一个空指针，三种说法都可能出现。**地址很小就是空指针加偏移**，以地址为准。

### 4.2 手算 ESR

`ESR`（Exception Syndrome Register）是硬件给出的异常原因。`0x96000044`：

| 位 | 值 | 含义 |
|---|---|---|
| [31:26] EC | `0x96000044 >> 26 = 0x25` | 当前异常级别的数据访问异常 |
| [25] IL | 1 | 出错指令是 32 位的 |
| [6] WnR | `0x44 & 0x40` 不为 0 | 是**写** |
| [5:0] DFSC | `0x44 & 0x3f = 0x04` | level 0 translation fault |

`[0000000000000018] pgd=... pmd=0000000000000000` 是按出错地址走页表（[第 04 章](../ch04_mmu_exceptions/README.md)）：走到 `pmd` 是 0，没有映射。它查的是当前进程的用户页表；而软件 PAN 在内核态把这张表整个换掉了，所以硬件报的是 level 0。

### 4.3 现场

- `Oops: ... [#1]`：开机后第一次。**优先看 #1**，后面的常是它引发的。
- `Comm: sh`、`PID`：出错时的当前进程。在中断里，它只是恰好被打断的那个，不一定有关。
- `Tainted`：内核“被污染”过什么。`O` 树外模块，`D` 之前 oops 过，`W` 之前 WARN 过，`G` 表示没有专有模块。`/proc/sys/kernel/tainted` 是同样的位图：这次之后读到 4224 = 4096（O）+ 128（D）。
- 内核线程里出错，还会多一行 `Workqueue: events demo_work_fn [oopsdemo]`（[第 23 章](../ch23_bottom_half/README.md)）。

### 4.4 寄存器、pc 和调用链

ARM64 用 `x0`–`x7` 传参数，`x29` 是栈帧指针，`x30`（lr）是返回地址。`pc` 是出错指令的位置，`demo_store+0xc/0x20` 表示函数开头偏移 0xc 字节、函数长 0x20 字节。

注意调用链里**没有 `crash_write`**，可它明明是调用者。`demo_store` 是**叶子函数**（不再调用别人），不建栈帧，回溯时就漏掉直接调用者。它在 `lr` 那一行。另外两种会让调用链“缺人”的情况：函数被**内联**（根本没有调用）；**尾调用**（最后一步直接跳过去，自己的帧没了）。后缀 `.constprop.0`、`.isra.0` 表示编译器按实际用法改造过的副本。

### 4.5 从地址到源码行

![从 pc 到源码](images/ch24_pc2line.svg)

先把日志存到共享目录（`dmesg > /mnt/oops.txt`），然后在**主机**上处理。模块要带调试信息编译（本书内核开了 `CONFIG_DEBUG_INFO`，模块自动带 `-g`）。命令见第 10 节。

| 手里有什么 | 用什么 |
|---|---|
| 一个 `函数+偏移/长度` | `scripts/faddr2line 模块.ko 函数+0xc/0x20` |
| 整份日志 | `scripts/decode_stacktrace.sh vmlinux 源码目录 模块目录 < oops.txt` |
| 想看前后几行、结构体布局 | `gdb-multiarch 模块.ko`，`list *(函数+0xc)`、`ptype /o struct x` |
| 想看指令 | `objdump -d 模块.ko` |
| 只有日志，没有二进制 | `scripts/decodecode`，反汇编 `Code:` 行 |

内核镜像里的函数用 `vmlinux`。真实机器默认开 **KASLR**（内核加载地址随机化），裸地址每次开机不同，所以要用“符号+偏移”；`decode_stacktrace.sh` 处理的就是这种形式。本书虚拟机用 `nokaslr` 启动。

### 4.6 几种一眼能认出的地址

| 出错地址 | 多半是 |
|---|---|
| 很小，如 `0x18` | 空指针 + 成员偏移 |
| `dead000000000100` / `...122` 附近 | 用了已经 `list_del()` 的节点（`LIST_POISON1/2`） |
| `6b6b6b6b6b6b6b6b` 附近（报告里常显示成 `006b...`） | 读了释放后被 SLUB 填毒的内存（[第 17 章](../ch17_memory_debug/README.md)） |
| 正常的用户地址 | 没用 `copy_from_user()`（[第 07 章](../ch07_chardev/README.md)） |

---

## 5. oops 之后

| 现象 | 触发 | 内核还能跑吗 |
|---|---|---|
| WARN | `WARN_ON()` | 能。打印现场，继续执行 |
| BUG | `BUG_ON()` | 当场 oops。别在新代码里用 |
| oops | 非法访问、BUG | 杀掉当前进程，勉强继续 |
| panic | 中断里 oops、`panic_on_oops=1` 等 | 不能，停机或重启 |
| soft lockup | 一个 CPU 长时间不让出（靠检测器发现） | 看情况 |
| hung task | 进程在 D 状态太久（靠检测器发现） | 能，但那些进程动不了 |

本书的 base 内核两个检测器都开了（`SOFTLOCKUP_DETECTOR`、`DETECT_HUNG_TASK`），默认超过 20 秒和 120 秒才打印报告；怎么读见[第 17 章](../ch17_memory_debug/README.md)第 10 节。源码里 `die()` 的结尾决定生死：

```c
/* arch/arm64/kernel/traps.c, die() */
	oops_enter();
	/* ... */
	ret = __die(str, err, regs);
	/* ... */
	add_taint(TAINT_DIE, LOCKDEP_NOW_UNRELIABLE);
	oops_exit();

	if (in_interrupt())
		panic("%s: Fatal exception in interrupt", str);
	if (panic_on_oops)
		panic("%s: Fatal exception", str);
	/* ... */
		make_task_dead(SIGSEGV);
```

`make_task_dead()` 只结束这个进程。**它拿着的锁不会释放，引用计数不会减，分配的内存不会还**。下一个拿同一把 mutex 的进程永远睡在 D 状态。所以很多服务器设 `panic_on_oops=1`：宁可重启，也不带伤运行。

还有两个容易绊倒人的副作用：`oops_enter()` 会调 `tracing_off()`，之后 ftrace 什么也记不到，要 `echo 1 > tracing_on`；控制台级别会被调到最高（上面的 `printk` 文件第一列变成 15）。

---

## 6. ftrace：让内核自己记录调用过程

接口在 **tracefs**，挂在 `/sys/kernel/tracing`。它就是一堆文件，`echo` 配置，`cat trace` 看结果。

### 6.1 开关怎么做到几乎不花钱

![函数入口补丁](images/ch24_patch.svg)

arm64 用 `-fpatchable-function-entry` 编译内核，每个函数开头留两个 `nop`（本书配置是 `=4,2`：函数符号之前还另有两个，用来存一个指针，让跳板知道该调用谁）。加载时第一个改成 `mov x9, x30`（保存返回地址）；开跟踪时第二个改成 `bl`：

```c
/* arch/arm64/kernel/ftrace.c, ftrace_make_call() */
	old = aarch64_insn_gen_nop();
	new = aarch64_insn_gen_branch_imm(pc, addr, AARCH64_INSN_BRANCH_LINK);

	return ftrace_modify_code(pc, old, new, true);
```

oops 的 `Code:` 行里能亲眼看到：`aa1e03e9`（`mov x9, x30`）和 `d503201f`（`nop`），而 `objdump` 磁盘上的 `.ko` 是两个 `nop`。

### 6.2 function 和 function_graph

```
/mnt # cd /sys/kernel/tracing
/mnt # echo demo_work kfree > set_ftrace_filter; echo function > current_tracer
/mnt # echo 2 > /sys/kernel/debug/oopsdemo/work
/mnt # grep -E "^#|demo_work|oopsdemo" trace | head -20
...
#           TASK-PID     CPU#  |||||  TIMESTAMP  FUNCTION
#              | |         |   |||||     |         |
              sh-63      [001] .....     1.574584: demo_work <-work_write
              sh-63      [001] .....     1.575070: kfree <-demo_work
              sh-63      [001] .....     1.575127: demo_work <-work_write
              sh-63      [001] .....     1.575129: kfree <-demo_work
```

`A <-B` 读作“B 调用了 A”。中间五个字符依次是：

| 列 | 常见字符 |
|---|---|
| 中断 | `d` 本地中断关着；`b` 下半部关着；`D` 两者都关 |
| need-resched | `N`、`n` 该调度了（还有 `p`、`l` 等变体） |
| 上下文 | `h` 硬中断，`s` 软中断，`H` 软中断里又进硬中断 |
| 抢占计数 | 数字，禁抢占的层数 |
| 迁移禁止 | 数字 |

`d.h1.` 就是：关中断、在硬中断里、抢占计数 1（[第 22 章](../ch22_interrupts/README.md)）。

`function_graph` 画出嵌套关系和耗时。全系统开很吵，用过滤限定：

```
/mnt # echo demo_work > set_graph_function; echo 2 > max_graph_depth; echo function_graph > current_tracer
/mnt # echo 1 > /sys/kernel/debug/oopsdemo/work
/mnt # cat trace
# tracer: function_graph
#
# CPU  DURATION                  FUNCTION CALLS
# |     |   |                     |   |   |   |
 1)               |  demo_work [oopsdemo]() {
 1) ! 177.840 us  |    __kmalloc_noprof();
 1)   7.664 us    |    kfree();
 1) ! 727.856 us  |  }
```

`!` 表示超过 100 µs（模拟器很慢，而且含跟踪开销）。`set_ftrace_pid` 只跟一个进程。另有几个量延迟的 tracer：`irqsoff` 记录关中断最久的一段（起点、终点、调用链），`wakeup` 记录从唤醒到真正运行的最长时间（[第 19 章](../ch19_scheduler/README.md)）。用完写回 `nop`。

### 6.3 事件、过滤和触发器

**trace event** 是作者预先放好的记录点，带具名字段。每个事件目录下有 `enable`、`format`、`filter`、`trigger`：

```
/mnt # echo 'len > 40' > events/oopsdemo/oopsdemo_work/filter
/mnt # echo 1 > events/oopsdemo/oopsdemo_work/enable; echo > trace
/mnt # echo 8 > /sys/kernel/debug/oopsdemo/work; echo hello > trace_marker
/mnt # grep -v "^#" trace
              sh-63      [000] .....     4.271023: oopsdemo_work: id=2 len=48
              sh-63      [000] .....     4.271180: oopsdemo_work: id=3 len=56
              sh-63      [000] .....     4.271184: oopsdemo_work: id=6 len=48
              sh-63      [000] .....     4.271186: oopsdemo_work: id=7 len=56
              sh-63      [000] ...1.     4.272532: tracing_mark_write: hello
```

写 `trace_marker` 能把用户程序的时间点插进同一条时间线。**触发器（trigger）** 让事件发生时做别的事：`stacktrace` 打调用栈，`hist` 在内核里直接做直方图：

```
/mnt # echo 'hist:keys=len:vals=hitcount' > events/oopsdemo/oopsdemo_work/trigger
/mnt # echo 100 > /sys/kernel/debug/oopsdemo/work; cat events/oopsdemo/oopsdemo_work/hist
...
{ len:         40 } hitcount:         25
{ len:         56 } hitcount:         25
{ len:         48 } hitcount:         25
{ len:         32 } hitcount:         25
```

---

## 7. 自己加一个 tracepoint

一个头文件定义事件（`demo/oopsdemo_trace.h`）：

```c
TRACE_EVENT(oopsdemo_work,
	TP_PROTO(int id, size_t len),
	TP_ARGS(id, len),
	TP_STRUCT__entry(
		__field(int, id)
		__field(size_t, len)
	),
	TP_fast_assign(
		__entry->id = id;
		__entry->len = len;
	),
	TP_printk("id=%d len=%zu", __entry->id, __entry->len)
);
```

| 部分 | 作用 |
|---|---|
| `TP_PROTO`、`TP_ARGS` | 生成 `trace_oopsdemo_work(int id, size_t len)` |
| `TP_STRUCT__entry` | 缓冲区里一条记录的字段，即 `format` 文件 |
| `TP_fast_assign` | 事发时只拷数据 |
| `TP_printk` | **读** `trace` 时才格式化，所以写入很快 |

`.c` 里恰好一处先 `#define CREATE_TRACE_POINTS` 再包含它。头文件不在 `include/trace/events/` 时，要设 `TRACE_INCLUDE_PATH`，并在 `Kbuild` 加 `-I$(src)`。内核样例在 `samples/trace_events/`。

关着时几乎不花钱，靠 **static key**：调用处编译成一条 `nop`，打开事件时内核把它改写成跳转。没有读变量、没有条件分支。

---

## 8. kprobe：在任意函数上临时装摄像头

![kprobe 与 tracepoint](images/ch24_probe.svg)

没有现成的记录点时用 **kprobe**。arm64 上它把目标指令换成 `BRK`（断点指令）：CPU 一执行到就进异常，内核调你的处理函数，再在别处执行原指令（或模拟它）。**kretprobe** 在入口把返回地址换成蹦床，函数返回时先经过你。

不写代码，从 shell 就能用：

```
/mnt # echo 'p:dw demo_work id=%x0 len=%x1' > kprobe_events
/mnt # echo 'r:dwret demo_work ret=$retval' >> kprobe_events
/mnt # echo 1 > events/kprobes/enable; echo > trace
/mnt # echo 2 > /sys/kernel/debug/oopsdemo/work; grep -v "^#" trace
              sh-63      [000] d....     4.575526: dw: (demo_work+0x0/0x110 [oopsdemo]) id=0x0 len=0x20
              sh-63      [000] d..1.     4.576286: dwret: (work_write+0x7c/0xb0 [oopsdemo] <- demo_work) ret=0x0
              ...
/mnt # echo 0 > events/kprobes/enable; echo > kprobe_events
```

C 接口是填一个结构体再注册（Lab 24/2）：

```c
static struct kprobe kp = {
	.symbol_name	= "kfree",
	.pre_handler	= my_pre,	/* (struct kprobe *, struct pt_regs *) */
};
register_kprobe(&kp);
```

处理函数的规矩：**不能睡眠**（抢占是关的，还可能在硬中断里）；共享数据用 raw 自旋锁关中断或每 CPU 变量（[第 20 章](../ch20_spinlock/README.md)）；里面再触发 kprobe 会被跳过，计入 `nmissed`。

不能探的：异常入口、kprobe 自己的代码、标了 `NOKPROBE_SYMBOL` 的函数，清单在 `/sys/kernel/debug/kprobes/blacklist`。被内联掉的函数没有符号，也探不到。

**fprobe** 是只探函数入口和返回的接口，走 ftrace 的入口补丁而不是断点，一次挂很多函数时开销小得多；做不到探函数中间的某条指令。

---

## 9. 版本差异

| 旧写法 | 6.18 |
|---|---|
| `-pg` 插入 `bl _mcount` | arm64 用 `-fpatchable-function-entry` |
| `/sys/kernel/debug/tracing` | `/sys/kernel/tracing`（独立的 tracefs） |
| `make ... SUBDIRS=$(PWD)` | `M=$(PWD)` |
| `%pF`、`%pf` | `%pS`、`%ps` |
| oops 里 `Exception class = DABT` | `EC = 0x25: DABT (current EL)` |
| latency 格式里 4 个状态字符 | 5 个，多了迁移禁止 |

---

## 10. 跑起来

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/oopsdemo && cp -r steps/ch24_oops_ftrace/demo /tmp/oopsdemo
make -C $LKD_WORK/build-base M=/tmp/oopsdemo ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/oopsdemo
```

虚拟机里先 `dmesg -n 1; insmod oopsdemo.ko`，按第 6、8、3.1 节的顺序敲命令，最后做第 4 节的 oops 并 `dmesg > /mnt/oops.txt`。（先 oops 的话记得 `echo 1 > /sys/kernel/tracing/tracing_on`。）

另开一个主机终端：

```bash
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
L=$LKD_WORK/linux; cd /tmp/oopsdemo
$L/scripts/faddr2line oopsdemo.ko demo_store.constprop.0+0xc/0x20 | sed 's|at /.*/|at |'
gdb-multiarch -batch -ex 'ptype /o struct demo_dev' oopsdemo.ko
grep Code: oops.txt | $L/scripts/decodecode
$L/scripts/decode_stacktrace.sh $LKD_WORK/build-base/vmlinux $L $PWD < oops.txt
```

前三条的输出（节选）：

```
demo_store.constprop.0+0xc/0x20:
demo_store at oopsdemo.c:29
/* offset      |    size */  type = struct demo_dev {
/*      0      |      16 */    char name[16];
/*     16      |       8 */    unsigned long hits;
/*     24      |       4 */    u32 last;
...
   c:	52800541 	mov	w1, #0x2a                  	// #42
  10:*	b9001801 	str	w1, [x0, #24]		<-- trapping instruction
```

合起来：`str w1, [x0, #24]` 把值写到 `x0 + 24`；`x0` 是 0，所以地址是 `0x18`；偏移 24 的成员是 `last`；源码第 29 行。四样证据对上了。

---

## 11. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 热路径里 `pr_info` | 变慢，日志被冲掉，时序问题消失 | tracepoint，或限速 |
| 只看 oops 标题 | 被 PAN 的措辞带偏 | 看地址、pc、寄存器 |
| 以为调用链里没有的函数就无关 | 叶子函数的调用者只在 `lr` 里 | 一起看 `lr` |
| 改了代码再去解析旧日志 | 行号全错 | 用出事时那份二进制 |
| 分析 `[#2]` 的报告 | 追的是连锁反应 | 从 `[#1]` 开始 |
| kprobe 处理函数里 `GFP_KERNEL` 或 mutex | 在原子上下文睡眠 | 预分配，raw 自旋锁 |
| 开着全系统 `function` 跟踪做性能测试 | 结果全是跟踪开销 | 过滤，用完写 `nop` |

---

## 12. Labs

| Lab | 做什么 | 难度 |
|---|---|---|
| [24/1　五份事故报告](labs/lab1_oops/README.md) | 只凭现象和报告，定位并修好五个崩溃 | ★★★ |
| [24/2　写一个分配追踪器](labs/lab2_ktrace/README.md) | 用 kretprobe 找出谁分配了内存没还 | ★★★ |

<!-- labs -->

---

## 13. 面试常见问题

<details><summary>拿到一个 oops，你怎么分析？</summary>

先确认是第一个（`[#1]`），看出错地址和读写方向。再看 `pc`、`lr` 和调用链，用 `faddr2line` 或 gdb 换算成源码行。然后反汇编出错指令，找到基址寄存器，用“寄存器值 + 立即数 = 出错地址”确认是哪个指针、哪个成员。最后回头看这个指针从哪来。
</details>

<details><summary>oops 和 panic 有什么区别？</summary>

oops 是内核发现自己出错，打印现场并杀掉当前进程，系统继续运行。panic 是整机停下。中断上下文里的 oops 没有进程可杀，直接 panic；`panic_on_oops=1` 让所有 oops 都 panic。oops 后锁和引用计数可能没释放，系统已不可信。
</details>

<details><summary>ftrace 的函数跟踪怎么实现？关着时有开销吗？</summary>

编译时在每个函数入口预留 NOP（arm64 是两条，`-fpatchable-function-entry`），并记下这些地址。开启时在运行中把 NOP 改写成对跟踪函数的调用。关着时只多执行一两条无害指令。
</details>

<details><summary>tracepoint 和 kprobe 怎么选？</summary>

tracepoint 是源码里预先放好的点，字段有名字、跨版本相对稳定，用 static key 做到关着时几乎免费。kprobe 能动态插在绝大多数指令上，不用改代码，但依赖函数名和参数布局，内联后会消失，开销也更大。有现成的点就用 tracepoint。
</details>

<details><summary>kprobe 处理函数里有什么限制？</summary>

不能睡眠，不能用 `GFP_KERNEL`、mutex。可能在任何上下文里跑，共享数据用关中断的 raw 自旋锁或每 CPU 变量。要考虑重入和漏探（`nmissed`），kretprobe 的实例数受 `maxactive` 限制。
</details>

<details><summary>怎么调试偶发的内存踩坏？</summary>

开 KASAN（[第 17 章](../ch17_memory_debug/README.md)）让越界和释放后使用当场报告；没法换内核时用 `slab_debug=FZPU` 填毒、加红区、记分配者。链表问题开 `CONFIG_DEBUG_LIST`。锁的问题开 lockdep（[第 20 章](../ch20_spinlock/README.md)）。
</details>

---

## 14. 练习

1. `ESR = 0x96000007`。是读还是写？什么故障？

<details><summary>答案</summary>

WnR（第 6 位）是 0，读。DFSC = 0x07，level 3 translation fault：前三级页表都在，最后一级没有映射。
</details>

2. `pc : foo+0x24/0x80`，出错指令是 `ldr x1, [x19, #40]`，出错地址 `dead000000000128`。`x19` 是多少？发生了什么？

<details><summary>答案</summary>

`x19 = 0xdead000000000128 − 40 = 0xdead000000000100`，即 `LIST_POISON1`。代码沿着一个已经 `list_del()` 的节点的 `next` 走下去了。
</details>

3. 为什么 `TP_printk` 的格式化放在读取时做？

<details><summary>答案</summary>

事件可能每秒几十万次，还可能在中断里。事发时只拷几个字段最便宜；格式化的开销由读日志的进程承担。
</details>

---

## 本章小结

- 先问清问题再选工具：日志、事故报告、监控、探针。
- console loglevel 决定控制台显示什么；所有消息都在环形缓冲区里。`pr_debug` 可运行时单独开关。
- 读 oops：地址和读写方向，`pc`/`lr`，基址寄存器 + 偏移，再换算成源码行。
- 叶子函数、内联、尾调用都会让调用链少一层。
- oops 不清理锁和引用；它还会关掉 ftrace 记录。
- ftrace 靠运行时改写函数入口的 NOP；tracepoint 靠 static key。
- kprobe 处理函数在原子上下文里跑。

上一章：[第 23 章](../ch23_bottom_half/README.md)　｜　下一章：[第 25 章 perf 与 eBPF](../ch25_perf_ebpf/README.md)
