# 第 25 章　时间花在哪：perf 与 eBPF

> **这一章你会得到**：会用 `perf` 数事件、抽样、画火焰图，知道抽样看不见什么；能写 bpftrace 单行脚本和一个 libbpf CO-RE 程序，读得懂验证器的拒绝日志。  
> **内核源码**：`kernel/events/core.c`、`arch/arm64/kernel/{stacktrace.c,perf_callchain.c}`、`drivers/perf/arm_pmuv3.c`、`kernel/bpf/{verifier.c,helpers.c,ringbuf.c}`、`arch/arm64/net/bpf_jit_comp.c`、`tools/lib/bpf/`  
> **Labs**：[25/1 用 perf 和火焰图找热点](labs/lab1_flamegraph/README.md) · [25/2 bpftrace 与第一个 libbpf 程序](labs/lab2_bpf/README.md)

---

## 1. 为什么需要 perf 和 eBPF？

你的驱动结果完全正确，可是慢。慢在哪？

[第 24 章](../ch24_oops_ftrace/README.md)的 ftrace 能告诉你某个函数调没调、花了多久。但面对“整台机器慢”，你还不知道该盯哪个函数。把所有函数都跟踪下来，记录多到读不完，跟踪本身还会把系统拖慢。你需要两样别的东西：

| 问题 | 工具 |
|---|---|
| 一共发生了多少次系统调用、缺页、切换？ | `perf stat`（计数） |
| CPU 时间主要花在哪些函数上？ | `perf record`（抽样）＋火焰图 |
| 只看某个进程，按大小、按调用栈汇总 | bpftrace、eBPF |
| 上面的汇总要做成长期运行的工具 | libbpf 写的 eBPF 程序 |

---

## 2. 类比：研究一条路为什么堵

![计数、抽样、跟踪](images/ch25_analogy.svg)

| 路上 | 计算机里 |
|---|---|
| 车 | 事件，或者正在执行的指令 |
| 路口计数器 | 计数器：PMU 寄存器、内核里的软件计数 |
| 定时航拍 | 抽样：定时器或计数器溢出时记下“此刻在执行谁” |
| 卡口逐车登记 | 跟踪：tracepoint、kprobe、fentry |
| 登记员按车牌筛选、只记总数 | eBPF 程序在内核里过滤和汇总 |

三种办法的代价不同。计数最便宜；抽样的代价由频率决定，和事件多少无关；跟踪的代价和事件次数成正比。

---

## 3. 计数：perf stat

`perf stat 命令` 在命令运行期间让计数器一直走，结束时读出总数。下面是 lab 25/1 里的程序向一个设备写 20000 次记录：

```console
/tmp/lab # perf stat -e task-clock,context-switches,page-faults,syscalls:sys_enter_write,cycles,instructions -- ./user/load 20000
ok: 20000 records, checksum matches

 Performance counter stats for './user/load 20000':

            716.00 msec task-clock                       #    0.987 CPUs utilized             
                 6      context-switches                 #    8.380 /sec                      
                23      page-faults                      #   32.123 /sec                      
             20001      syscalls:sys_enter_write         #   27.934 K/sec                     
         709352503      cycles                           #    0.991 GHz                       
   <not supported>      instructions                                                          

       0.725200320 seconds time elapsed
```

事件有三种来源：

| 种类 | 例子 | 从哪来 |
|---|---|---|
| 硬件事件 | `cycles`、`instructions`、`cache-misses` | CPU 里的 **PMU**（性能监控单元）寄存器 |
| 软件事件 | `task-clock`、`context-switches`、`page-faults` | 内核自己在相应代码路径上计数 |
| tracepoint | `syscalls:sys_enter_write`、`sched:sched_switch` | 第 24 章的记录点 |

读这份输出先看第一行：`CPUs utilized` 接近 1，说明程序一直在算；如果很小，时间花在等待上。20001 次 write 是 20000 条记录加上最后打印的一行，一次不差，计数是精确的。

`<not supported>`：实验虚拟机是 QEMU 纯软件模拟，PMU 只模拟了周期计数器，没有指令数和缓存未命中。真机上才能算 IPC（每周期指令数）。硬件计数器个数有限（本虚拟机启动日志说有 7 个），要的事件多于计数器时，perf 轮流测量再按比例放大，输出末尾会标出百分比，那是估计值。

ARM64 上 PMU 驱动是 `drivers/perf/arm_pmuv3.c`，它把通用事件名翻译成架构规定的事件号。

---

## 4. 抽样：perf record

计数告诉你“有多少”，不告诉你“在哪”。抽样的办法是：每隔一段时间打断 CPU，记下当时的 `pc`（程序计数器）和调用链，最后数每个函数出现了几次。样本里占 30% 的函数，就大约用了 30% 的 CPU 时间。

本书用事件 `cpu-clock`：一个高精度定时器，到点时处理函数拿到被打断的寄存器。

```c
/* kernel/events/core.c：perf_swevent_hrtimer()，有删节 */
	perf_sample_data_init(&data, 0, event->hw.last_period);
	regs = get_irq_regs();		/* 中断打断时的寄存器 */

	if (regs && !perf_exclude_event(event, regs)) {
		if (!(event->attr.exclude_idle && is_idle_task(current)))
			if (perf_event_overflow(event, &data, regs))
				ret = HRTIMER_NORESTART;
	}
	/* ... 重新定时 */
```

`perf_event_overflow()` 把样本写进一块环形缓冲区，`perf record` 进程把缓冲区映射到自己的地址空间，搬进 `perf.data`。`perf report` 读这个文件做统计。

改用 `-e cycles` 时，打断来自 PMU：周期计数器减到溢出就发中断。两者对读者的区别不大，虚拟机和没有可用 PMU 的板子上用 `cpu-clock` 最稳妥。

频率用 `-F 999` 指定每秒 999 次。取 999 而不是 1000，是为了避免和周期性活动同步，每次都抽到同一个位置。

### 4.1 样本落点会偏：打滑（skid）

![抽样看得见什么](images/ch25_sampling.svg)

记下的 `pc` 不一定是真正花时间的那条指令。两个原因：

1. **中断被关着**。定时器中断要等到开中断才进得来，样本就记在“开中断”后面那条指令上。写 lab 时用默认的 cortex-a72 抽样，一个驱动函数的 700 个样本里有 645 个落在两条紧跟 `msr daif`（开中断）的指令上：时间其实花在关中断区间里切换页表寄存器。
2. **PMU 中断本身有延迟**。计数器溢出到 CPU 响应之间，又执行了若干条指令。

所以函数级的比例可信，单条指令的归属要打折扣。想在关中断区间里也采到样本，需要不可屏蔽中断；arm64 有用中断优先级模拟的 pseudo-NMI（`CONFIG_ARM64_PSEUDO_NMI`，本书内核没开）。

---

## 5. 调用链从哪来

只记 `pc` 只知道“在 `memcpy` 里”，不知道谁叫的。`-g` 让每个样本带上整条调用链。内核怎么倒推出调用者？

ARM64 的约定：非叶子函数一进来就把旧的 `x29`（帧指针）和 `x30`（返回地址）两个 8 字节压栈，叫**帧记录**（frame record），再让 `x29` 指向它。帧记录串成链表，沿着走就是调用链。

```c
/* arch/arm64/kernel/stacktrace.c：arch_stack_walk_user()，有删节 */
	if (!consume_entry(cookie, regs->pc))
		return;
	if (!compat_user_mode(regs)) {
		struct frame_tail __user *tail;

		tail = (struct frame_tail __user *)regs->regs[29];
		while (tail && !((unsigned long)tail & 0x7))
			tail = unwind_user_frame(tail, cookie, consume_entry);
	}
```

先报 `pc`，再从 `x29` 一路走。由此得到两条结论。

- **用户程序要保留帧指针**。用 `-fomit-frame-pointer` 编译的代码里 `x29` 不指向帧记录，链在那里断掉或乱掉。这时用 `perf record --call-graph=dwarf`：每个样本拷一段用户栈，事后按调试信息展开，数据大得多。本书虚拟机里用一个 `-fomit-frame-pointer` 编译、调用链为 `main → outer → middle → spin` 的小程序试过：`-g` 的样本是 `spin;middle;__libc_start_main;_start`，丢了 `outer` 和 `main`；`--call-graph=dwarf` 能看到它们，数据文件从几十 KB 变成两 MB 多。
- **叶子函数会让它的调用者消失**。叶子函数不建帧记录，`x29` 指着的还是调用者的记录，里面存的返回地址指向“调用者的调用者”。调用者的名字只在 `x30` 里，上面的代码不读它。

![帧记录与漏掉的一层](images/ch25_frames.svg)

这不是理论。lab 25/1 里折叠后的一行真实数据，`record_checksum` 明明只被 `hot_write` 调用，链里却没有 `hot_write`：

```text
...;__arm64_sys_write;ksys_write;vfs_write;record_checksum 1
```

内核打开了 `-fno-omit-frame-pointer`（顶层 `Makefile`，开 `CONFIG_FRAME_POINTER` 时），所以 oops 和 perf 的内核调用链一般都可用，只要记得叶子函数这个缺口。

---

## 6. 火焰图，和它看不见的时间

几百条调用链用文字读很累。**火焰图**（flame graph）把相同的前缀合并：一格是一个函数，上面的格子是它调用的函数，宽度是样本数。

![火焰图怎么读](images/ch25_flame.svg)

`perf report` 里的两列对应火焰图的两种宽度：

| 列 | 意思 | 火焰图里 |
|---|---|---|
| `Self` | `pc` 正好在这个函数里 | 格子露在顶上的部分 |
| `Children` | 这个函数连同它调用的一切 | 整个格子的宽度 |

手算一次：总共 757 个样本，`vsnprintf` 的 Self 是 31%，也就是约 236 个样本停在它自己的指令上；Children 是 50%，约 380 个样本在它或它调用的 `format_decode`、`number` 里。只看 Self 会以为问题在 `vsnprintf`，其实要问的是“谁在大量调用它”。

火焰图只画**在 CPU 上**的时间（on-CPU）。进程睡着等磁盘、等锁、等网络时没有指令在执行，一个样本也没有：

```console
/tmp/lab # perf stat -e task-clock,context-switches -- sleep 1

             30.69 msec task-clock                       #    0.030 CPUs utilized             
                 2      context-switches                 #   65.176 /sec                      

       1.039963312 seconds time elapsed
```

用户等了 1 秒，CPU 只干了 30 毫秒。看睡眠时间要在调度事件上记账：换出时记时间戳和内核栈，换回时相减。bpftrace 几行就能做到（第 9 节的语法）：

```console
/tmp/lab # bpftrace -e 'tracepoint:sched:sched_switch /args.prev_comm == "sleep"/ { @t[args.prev_pid] = nsecs; @s[args.prev_pid] = kstack(8); }
tracepoint:sched:sched_switch /@t[args.next_pid]/ { @off_ms[@s[args.next_pid]] = sum((nsecs - @t[args.next_pid]) / 1000000); delete(@t[args.next_pid]); delete(@s[args.next_pid]); }
END { clear(@t); clear(@s); }' -c '/usr/bin/sleep 1'
Attaching 3 probes...

@off_ms[
    __schedule+1476
    __schedule+1476
    schedule+56
    exit_to_user_mode_loop+316
    el0_interrupt+216
    __el0_irq_handler_common+20
    el0t_64_irq_handler+12
    el0t_64_irq+344
]: 1
@off_ms[
    __schedule+1476
    __schedule+1476
    schedule+56
    do_nanosleep+116
    hrtimer_nanosleep+124
    common_nsleep+72
    __arm64_sys_clock_nanosleep+192
    invoke_syscall.constprop.0+80
]: 1000
```

1000 毫秒全在 `do_nanosleep` 上。第一条是被别的任务抢占的 1 毫秒。

---

## 7. perf script 与 perf trace

`perf script` 把 `perf.data` 里的样本逐条打印出来，是自己做后处理的入口（lab 里用它折叠调用链）。

`perf trace` 像 strace，但走 tracepoint，不让目标进程停下来。`-s` 只给汇总（节选）：

```console
/tmp/lab # perf trace -s -- ./user/load 1000
ok: 1000 records, checksum matches

 Summary of events:

 load (85), 2038 events, 99.8%

   syscall            calls  errors  total       min       avg       max       stddev
                                     (msec)    (msec)    (msec)    (msec)        (%)
   --------------- --------  ------ -------- --------- --------- ---------     ------
   write               1001      0    45.898     0.033     0.046     0.646      2.17%
   brk                    5      0     0.325     0.023     0.065     0.168     40.58%
```

---

## 8. eBPF：往内核里装一小段你的程序

perf 能回答固定格式的问题。“只统计进程 A 里大于 4 KB 的写，按调用栈分组”这种问题，需要在事件发生的地方跑你自己的逻辑。写内核模块可以做到，但一个空指针就能让整台机器倒下。**eBPF** 让内核先证明你的程序安全，再运行它。

![eBPF 从 C 到运行](images/ch25_bpf.svg)

| 零件 | 是什么 |
|---|---|
| 程序 | 受限的 C，编译成 BPF 指令集（11 个 64 位寄存器，栈 512 字节） |
| 验证器（verifier） | 加载时走遍程序的所有路径，证明不越界、不解引用空指针、一定结束 |
| map | 内核里的键值容器：hash、array、每 CPU 版本、ring buffer 等。程序两次运行之间的状态，以及和用户态的交换，都靠它 |
| helper | 内核开放给程序的固定函数，如 `bpf_map_lookup_elem`。编号和参数属于稳定接口 |
| kfunc | 直接开放的内核函数，如 `bpf_task_acquire`。新功能一般走它；**不保证稳定** |
| JIT | 把 BPF 指令翻译成本机指令，arm64 在 `bpf_jit_comp.c` |

加载要权限（root，或 `CAP_BPF` 加 `CAP_PERFMON`）。本虚拟机 `/proc/sys/kernel/unprivileged_bpf_disabled` 是 2：普通用户不能用。

### 8.1 挂在哪里

程序由事件触发。同样是“`vfs_write` 被调用”，有几种挂法：

| 挂载方式 | 挂在哪 | 特点 |
|---|---|---|
| tracepoint | 内核预留的记录点 | 字段经过整理，比较稳定；只能挂现有的点 |
| raw_tp、tp_btf | 同一个记录点，拿原始参数 | 开销小；`tp_btf` 按类型直接读结构体 |
| kprobe、kretprobe | 几乎任意函数 | arm64 靠 `BRK` 异常进来（第 24 章） |
| fentry、fexit | 带 BTF 的函数入口、返回 | 借 ftrace 在函数开头预留的指令跳进蹦床，不进异常；`fexit` 同时看得到参数和返回值 |

记录点和内核函数都**不是稳定接口**，换版本可能改名、改参数或被内联。能用 tracepoint 就用 tracepoint。

### 8.2 bpftrace

bpftrace 把一行脚本编译成 eBPF 程序，替你做加载和打印。格式是 `挂载点 /过滤条件/ { 动作 }`，`@` 开头的是 map。

```console
/tmp/lab # bpftrace -lv 'kfunc:vfs_write'
kfunc:vmlinux:vfs_write
    struct file * file
    const char * buf
    size_t count
    loff_t * pos
    ssize_t retval
```

（本书用的 0.20 版把 fentry 写成 `kfunc`。）跑着脚本时，`bpftool prog show` 能看到内核里多出的程序，以及 JIT 出来的大小（节选）：

```console
/tmp/lab # bpftool prog show | grep -A3 -E "kprobe|tracing"
18: tracing  name vfs_write  tag 8489de36aaac1fb4  gpl
	loaded_at 2026-12-29T19:36:47+0000  uid 0
	xlated 256B  jited 216B  memlock 4096B  map_ids 13
	btf_id 6
```

---

## 9. BTF 与 CO-RE：编译一次，到处能跑

eBPF 程序常要读内核结构体，比如 `task->real_parent->tgid`。成员的偏移随内核版本和配置而变。老办法是在目标机器上带着内核头文件现场编译。现在靠两样东西：

- **BTF**（BPF Type Format）：紧凑的类型信息。开 `CONFIG_DEBUG_INFO_BTF` 后，内核自带全部类型，就在 `/sys/kernel/btf/vmlinux`（本书内核约 3.4 MB），模块各有一份。
- **CO-RE**（Compile Once, Run Everywhere）：编译器记下“这里访问的是 `task_struct` 的 `real_parent`”，加载时 libbpf 对照目标内核的 BTF 改成正确的偏移。

用法上只有两件事：`bpftool btf dump file vmlinux format c > vmlinux.h` 得到一个包含全部内核类型的头文件；用 `BPF_CORE_READ()` 读成员。

```c
e->ppid = BPF_CORE_READ(p, real_parent, tgid);	/* p->real_parent->tgid */
```

CO-RE 解决“偏移变了”。成员被删掉、改了含义，它救不了；可以用 `bpf_core_field_exists()` 分情况处理。

---

## 10. 验证器拒绝什么

验证器不运行程序，而是模拟每条路径上 11 个寄存器里“可能是什么”：指针指向哪类对象、标量的范围、是否可能为 NULL。对每条指令检查这些信息够不够证明安全。

| 你写了 | 为什么拒绝 |
|---|---|
| map 查找结果不判空就解引用 | 寄存器类型是 `map_value_or_null` |
| 用事件里的长度直接当下标 | 证明不了在界内；先 `if (i < N)` 或 `i &= N - 1` |
| 证明不了会结束的循环 | 有界循环可以；上限要验证器看得出来，或用 `bpf_loop()` |
| 局部大数组 | 栈只有 512 字节，大缓冲放进 map |
| 在不能睡眠的挂载点调可能睡眠的函数 | `helper call might sleep in a non-sleepable prog` |
| 非 GPL 许可证调 GPL 专用 helper | `cannot call GPL-restricted function ...` |
| 申请了 ringbuf 记录，某条路径既不提交也不丢弃 | 引用泄漏 |
| 程序太复杂 | 验证器最多检查 100 万条指令（`BPF_COMPLEXITY_LIMIT_INSNS`） |

一段真实的拒绝日志（lab 25/2 第 5 步，删去前面的部分）：

```text
26: (85) call bpf_map_lookup_elem#1   ; R0=map_value_or_null(id=1,map=writes,ks=4,vs=8)
; *n += 1; @ reject.bpf.c:32
27: (79) r1 = *(u64 *)(r0 +0)
R0 invalid mem access 'map_value_or_null'
```

读法：最后一行是结论；往上找出错指令里的寄存器（`r0`）最后一次在哪得到类型（第 26 条，查找的返回值）。判空以后，验证器在不为空的分支上把类型改掉：

```c
/* kernel/bpf/verifier.c：mark_ptr_or_null_regs()，有删节 */
	u32 id = regs[regno].id;
	/* ... */
	bpf_for_each_reg_in_vstate(vstate, state, reg, ({
		mark_ptr_or_null_reg(state, reg, id, is_null);
	}));
```

同一个 `id` 的副本一起更新，所以先把指针拷到别的寄存器再判空也认得。

验证器保证程序不弄坏内核，**不保证结果对**。过滤条件写错，它照样通过。

---

## 11. 跟踪要花多少钱

同一条命令 `dd if=/dev/zero of=/dev/null bs=64 count=200000`（20 万次 write），在实验虚拟机里实测。模拟环境的绝对值不代表真机，看相对大小：

| 做法 | 用时（秒） |
|---|---|
| 什么都不挂 | 2.6 |
| fentry 计数（`kfunc:vfs_write`） | 2.7 |
| tracepoint 计数 | 3.1–3.3 |
| kprobe 计数 | 3.4–3.6 |
| kprobe 里每次 `printf` 一行 | 7.2–7.9，还打印 `Lost 383630 events` |
| `perf record` 记下每一次 tracepoint | 4.9 |
| `perf trace -e write` | 10.1 |

规律：**在内核里汇总**最便宜；每个事件都送到用户态就贵得多，还会丢。高频事件（网络收包、调度）上先算一算每秒次数乘单次开销。

---

## 12. 版本差异

| 旧写法（书和网上常见） | 现在（6.18） |
|---|---|
| “eBPF 不支持循环” | 5.3 起允许有界循环，还有 `bpf_loop()` 和开放编码迭代器 |
| 全用 helper，新功能加新 helper | 新功能一般做成 kfunc |
| perf ring buffer 向用户态送事件 | 优先 `BPF_MAP_TYPE_RINGBUF`（5.8 起）：所有 CPU 共用，保持顺序 |
| BCC：目标机现场编译 | libbpf ＋ CO-RE：开发机编译，目标机只要 BTF |
| `bpf_probe_read()` 读一切 | 分清 `bpf_probe_read_kernel()` 和 `_user()`；BTF 指针可直接读 |
| `struct bpf_map_def SEC("maps")` | `SEC(".maps")` 里用 `__uint`、`__type` 定义；旧写法 libbpf 1.0 起不支持 |
| 调度器文章里的 CFS 抢占路径 | 6.18 是 EEVDF（[第 19 章](../ch19_scheduler/README.md)），跟踪脚本里的函数名要核对 |

---

## 13. 跑起来

这一章需要另一个内核和一个大一点的根文件系统，在仓库根目录各做一次：

```bash
sudo apt install dwarves clang mmdebstrap e2fsprogs qemu-user-static fakeroot   # part of env/setup.sh
env/build-kernel.sh bpf          # 开了 BPF、BTF 的内核，在 build-bpf/，约 2.1 GB
env/make-ubuntu-rootfs.sh        # Ubuntu arm64 根文件系统，带 perf、bpftrace、bpftool
```

本书的 4 核机器上，内核用 3 个编译任务约 9 分钟；根文件系统约半分钟（看网速；用普通用户运行即可），镜像加解开的文件约 800 MB。

然后进 lab 25/1 的虚拟机，本章的 `perf` 命令都在这里跑：

```console
$ env/lab shell ch25/1
/mnt # cp -r /mnt /tmp/lab; cd /tmp/lab; insmod hotlog.ko
```

为什么先拷到 `/tmp`：`/mnt` 是和电脑共享的目录（9p），`perf record` 往那里写会报 `failed to write perf data, error: Bad address`，`perf script` 从那里读程序也非常慢。

---

## 14. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 在共享目录里直接 `perf record` | 写数据失败 | 数据放本地盘或 `/tmp` |
| 忘了 `-g` | 只有函数名，不知道谁调的 | `perf record -g` |
| 只看 Self 排序 | 停在库函数上，找不到源头 | 再看 `--children` 或火焰图 |
| 用火焰图查“请求为什么要 1 秒” | 睡眠时间不在图上 | 跟踪 `sched_switch` 算 off-CPU |
| 把火焰图横轴当时间顺序 | 读出不存在的先后 | 同层按名字排，只比宽度 |
| kprobe 挂在会被内联的函数上 | 找不到符号，或只漏掉内联的那些调用 | 换 tracepoint，或确认函数确实存在 |
| 每个事件 `printf` | 丢事件，拖慢系统 | 在 map 里汇总 |
| `bpf_ringbuf_reserve` 返回值不检查 | 验证器拒绝 | 判空；缓冲满时丢掉并计数 |

---

## 15. Labs

| Lab | 做什么 |
|---|---|
| [25/1 用 perf 和火焰图找热点](labs/lab1_flamegraph/README.md) | 计数、抽样、写脚本折叠调用链、画火焰图，修掉驱动里埋的热点 |
| [25/2 bpftrace 与第一个 libbpf 程序](labs/lab2_bpf/README.md) | 两个 bpftrace 脚本，一个带 map 和 ring buffer 的 CO-RE 程序，修一个被验证器拒绝的程序 |

<!-- labs -->

---

## 16. 面试常见问题

<details><summary>perf stat 和 perf record 有什么区别？</summary>

stat 是计数：事件计数器一直累加，结束时读总数，结果精确、开销很小，但不知道发生在哪。record 是抽样：定时或每 N 个事件打断一次，记下 pc 和调用链，得到的是统计分布。一般先 stat 判断是算得慢还是在等，再 record 定位。
</details>

<details><summary>perf 抽样为什么可能指错地方？</summary>

中断要在指令边界上进来，计数器溢出到中断响应之间还会执行若干指令，这叫 skid。关中断的区间里普通中断进不来，样本会堆在开中断处。叶子函数不建帧记录时调用链还会漏掉一层。所以函数级比例可信，单条指令要结合反汇编判断。
</details>

<details><summary>火焰图里看不到的时间去哪了？怎么查？</summary>

抽样只采到正在 CPU 上执行的代码，睡眠等待 I/O、锁、定时器的时间没有样本。查法是跟踪 sched_switch：换出时记时间戳和调用栈，换回时相减，按栈累加，得到 off-CPU 时间分布。要区分自愿睡眠和被抢占。
</details>

<details><summary>eBPF 验证器保证什么，不保证什么？</summary>

保证内存访问在界内、指针用前判空、程序会结束、资源引用成对、只调用该类型程序允许的函数。它靠加载时模拟所有路径上寄存器的类型和范围。它不保证逻辑正确，也不保证开销小。
</details>

<details><summary>什么是 CO-RE？解决什么问题？</summary>

内核结构体成员的偏移随版本和配置变化。编译时 clang 把成员访问记成重定位项，加载时 libbpf 用目标内核的 BTF 算出真实偏移并改写指令。这样一个目标文件能在多个内核上跑，目标机不需要编译器和内核头文件。
</details>

<details><summary>kprobe 和 fentry 有什么区别？</summary>

kprobe 能挂在几乎任意地址，arm64 上靠断点异常实现，参数要从寄存器里取。fentry 只能挂带 BTF 的函数入口，复用 ftrace 预留的指令跳到蹦床，开销小，参数按类型直接用。fexit 还能同时看到参数和返回值。
</details>

<details><summary>map 和 ring buffer 什么时候各用哪个？</summary>

要汇总结果（计数、直方图）就在 map 里累加，用户态偶尔读一次。要把每个事件的细节交给用户态就用 ring buffer。高频事件优先汇总，因为逐个传送开销大，缓冲满了就丢。
</details>

---

## 17. 练习

1. 999 Hz 抽样 10 秒，单个 CPU 上的程序一直在跑，大约几个样本？某函数占 2 个样本，能说它用了 0.02% 吗？

<details><summary>答案</summary>

约 9990 个。2 个样本太少，随机波动和它本身同一量级，只能说“很小”。比例要可信，样本数至少几百。
</details>

2. 一个服务响应要 200 ms，`perf stat` 显示 `CPUs utilized` 是 0.05。下一步做什么？

<details><summary>答案</summary>

CPU 只忙了约 10 ms，其余在等。火焰图帮不上大忙，应该用调度事件看 off-CPU 时间和睡眠时的调用栈。
</details>

3. 第 10 节的日志里，如果把 `if (n)` 写成 `if (!n) return 0;`，验证器接受吗？

<details><summary>答案</summary>

接受。两种写法在解引用那条路径上 `n` 都确定非空，验证器看的是每条路径上的状态，不是写法。
</details>

4. 为什么 bpftrace 的 `@ = count()` 用每 CPU 的 map？

<details><summary>答案</summary>

多个 CPU 同时加同一个值会争一条缓存行，还要原子操作。每 CPU 各加各的，读的时候相加。
</details>

---

## 本章小结

- 先计数，再抽样，最后才逐件跟踪。
- `perf stat` 给精确次数；`CPUs utilized` 区分“在算”和“在等”。
- 抽样靠中断拿 `pc`，有打滑；关中断区间里采不到。
- arm64 沿 `x29` 帧记录倒推调用链，叶子函数会让直接调用者漏掉。
- 火焰图的宽度是 CPU 时间份额；睡眠时间要另用调度事件查。
- eBPF 程序先过验证器，再 JIT 成本机指令；map 保存状态，和用户态交换。
- BTF ＋ CO-RE 让一次编译适配多个内核；内核函数和记录点仍不是稳定接口。
- 跟踪有代价：能在内核里汇总，就别把每个事件送出来。

上一章：[第 24 章 printk、oops 与 ftrace](../ch24_oops_ftrace/README.md)　｜　下一章：[第 26 章 kdump 与 crash](../ch26_kdump_crash/README.md)
