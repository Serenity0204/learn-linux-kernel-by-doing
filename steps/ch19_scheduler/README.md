# 第 19 章　调度器：CFS、EEVDF、多核均衡、实时

> **这一章你会得到**：能说清内核怎么挑下一个任务（权重、vruntime、EEVDF 的资格和期限）、什么时候真的换人、任务醒来放到哪个 CPU；会用实时调度策略，会复现并解决优先级反转。  
> **内核源码**：`kernel/sched/core.c`、`fair.c`、`rt.c`、`deadline.c`、`kernel/locking/rtmutex.c`  
> **Labs**：[优先级、绑核和 per-CPU](labs/lab1_share/README.md)、[唤醒延迟与实时](labs/lab2_latency/README.md)

---

## 1. 为什么需要调度器？

一台 2 核的机器上，`ps` 里常常有几十个任务。多数在睡觉，但只要可运行的比 CPU 多，就得有人决定：现在谁跑，跑多久。

这个决定要同时顾到三件互相打架的事：

- **公平**：两个一样重要的编译进程，该各拿一半。
- **响应**：你敲一下键盘，被唤醒的终端程序应当很快运行，而不是排到编译后面。
- **吞吐**：换人有代价（存寄存器，缓存和 TLB 变冷），换得太勤，时间都花在换上。

怎么保存和恢复任务（`task_struct`、`cpu_switch_to`）是[第 18 章](../ch18_process/README.md)的事。本章只讲**挑谁、何时换、放在哪个 CPU**。

---

## 2. 类比：一台跑步机，一本账

![一台跑步机，一本账](images/ch19_treadmill.svg)

健身房只有一台跑步机。管理员不让人按“先到先得”霸占，而是记账：每个人本来应该分到多少分钟，实际用了多少。

| 健身房 | 内核 |
|---|---|
| 跑步机 | 一个 CPU |
| 等待名单 | 这个 CPU 的运行队列（run queue） |
| 会员等级 | 权重（weight），由 nice 决定 |
| 用过的分钟（按等级打折记） | 虚拟运行时间（vruntime） |
| 欠你的分钟 | lag |
| 这次想跑多久 | 请求长度（slice） |
| 最晚应该还清的时刻 | 虚拟期限（virtual deadline） |
| 管理员定时看表 | 时钟节拍（本书内核每 4 ms 一次） |
| 叫人下来 | 抢占（preemption） |

---

## 3. 调度类：先分等级，再在级内挑

![调度类是一架梯子](images/ch19_classes.svg)

内核里不止一种调度算法，它们叫**调度类（scheduling class）**，每类实现一组回调（`struct sched_class`：入队、出队、挑任务、时钟节拍、唤醒时能否抢占）。类之间有固定顺序：stop、deadline、实时（rt）、公平（fair）、可扩展（ext）、idle。

挑人的代码在 `kernel/sched/core.c` 的 `__pick_next_task()`（删节）：

```c
	if (likely(!sched_class_above(rq->donor->sched_class, &fair_sched_class) &&
		   rq->nr_running == rq->cfs.h_nr_queued)) {
		p = pick_next_task_fair(rq, rq->donor, rf);	/* common case */
		/* ... */
		return p;
	}
	/* ... */
	for_each_active_class(class) {
		if (class->pick_next_task) {
			p = class->pick_next_task(rq, rq->donor);
			if (p)
				return p;
		} else {
			p = class->pick_task(rq);
			/* ... */
```

第一段是快路径：队列里全是公平类任务时，直接问公平类。否则从上到下问一遍。`rq->donor` 是“记账对象”，不开代理执行（proxy execution）时就等于当前任务。

用户态用策略（policy）选类：`SCHED_NORMAL`（默认）、`SCHED_BATCH`、`SCHED_IDLE` 归公平类；`SCHED_FIFO`、`SCHED_RR` 归实时类；`SCHED_DEADLINE` 归 deadline 类。

---

## 4. 权重与 vruntime

公平类的 nice 值从 −20（最“不客气”）到 19。内核用表 `sched_prio_to_weight[]` 把它变成权重，相邻两档约差 1.25 倍：

| nice | −20 | −5 | 0 | 5 | 19 |
|---|---|---|---|---|---|
| 权重 | 88761 | 3121 | 1024 | 335 | 15 |

两个忙任务抢一个 CPU，份额按权重分。nice 0 对 nice 5：1024/(1024+335) = 75.3%，另一个 24.7%。Lab 19/1 会量到几乎一样的数。

怎么做到？每个任务记一个 **vruntime**：实际跑了 Δ，就加 Δ × 1024 / 权重（`calc_delta_fair()`）。手算：

- nice 0 跑 3 ms，vruntime 加 3 ms。
- nice 5 跑 1 ms，vruntime 加 1 × 1024/335 ≈ 3.06 ms。

只要调度器让大家的 vruntime 齐头并进，实际时间自然按权重分。`SCHED_IDLE` 的权重只有 3。

---

## 5. 经典 CFS（面试仍然常问）

6.6 之前的公平调度器叫 **CFS（Completely Fair Scheduler）**。规则很直接：

1. 所有可运行任务按 vruntime 放在一棵**红黑树**里，挑最左边的（vruntime 最小，也就是最“吃亏”的）。
2. 定一个调度周期 `sched_latency`（默认 6 ms，按 CPU 数放大），希望每个任务在一个周期内都轮到一次；各任务的时间片按权重分这个周期。
3. 任务太多时，时间片不能小于 `sched_min_granularity`（0.75 ms，同样放大），周期随任务数拉长。
4. 刚睡醒的任务，vruntime 放在队列最小值附近（给一点补偿），并且只有领先当前任务超过 `sched_wakeup_granularity` 才抢占。

它的毛病：只有一个旋钮（权重决定份额），没法表达“我要得不多，但要得急”。音频线程想快点上，只能靠提高权重多拿份额，或依赖第 4 条里那些经验补偿，而补偿又常被“睡一下再醒”的任务占便宜。

---

## 6. EEVDF：6.6 起的做法

6.6 把挑人规则换成 **EEVDF（Earliest Eligible Virtual Deadline First）**。vruntime 和权重还在，多了三个概念。

**V：队列的加权平均 vruntime。** 它代表“理想情况下每个人现在该到哪里”（`avg_vruntime()`）。

**lag：欠你多少。** 虚拟时间上 `lag = V − v`。`lag ≥ 0` 的任务还没拿够，叫**有资格（eligible）**；`lag < 0` 的多拿了，暂时不许上。

**虚拟期限：** 每个任务声明一个请求长度 r（slice），期限是 `d = v + r × 1024 / w`。用完这一片（v 到达 d），就换一个新期限，并要求重新挑人。

**挑人规则：在有资格的任务里，选期限最早的。**

![EEVDF：先看资格，再看期限](images/ch19_eevdf.svg)

默认的 r 是 `base_slice`：0.7 ms × (1 + log₂ CPU 数)，CPU 数按最多 8 个算；本书 2 核虚拟机是 1.4 ms。任务可以用 `sched_setattr()` 把自己的 `sched_runtime` 设成 0.1–100 ms：**短的请求期限早，醒来后更快轮到**，但总份额仍由权重决定。这正是 CFS 缺的那个旋钮。

和 CFS 比，树也变了：红黑树现在按**期限**排序，每个节点另外记着子树里最小的 vruntime，这样 `pick_eevdf()` 可以跳过没资格的子树。正在运行的任务不在树里，单独比。删节：

```c
	if (curr && (!curr->on_rq || !entity_eligible(cfs_rq, curr)))
		curr = NULL;
	if (curr && protect && protect_slice(curr))
		return curr;
	/* Pick the leftmost entity if it's eligible */
	if (se && entity_eligible(cfs_rq, se)) {
		best = se;
		goto found;
	}
	/* ... walk the tree, skipping subtrees with no eligible entity ... */
found:
	if (!best || (curr && entity_before(curr, best)))
		best = curr;
```

几个细节，面试追问常在这里：

- **保护期（RUN_TO_PARITY）**：刚换上的任务有一小段保护，别人期限更早也先不抢，避免来回切换。唤醒者的 slice 更短时可以打破它（`PREEMPT_SHORT`）。
- **睡觉保留 lag**：出队时记下 lag（有上限），醒来按这个 lag 放回去（`place_entity()`）。多跑过的不能靠睡一下清账。
- **延迟出队（DELAY_DEQUEUE）**：lag 为负的任务要睡觉时，先留在队列里“还债”，轮到它时才真正拿掉。
- **新任务**第一次只给半片期限。

---

## 7. 什么时候换人

调度器挑人发生在 `__schedule()` 里。进入它有两种方式：

- **主动**：任务要睡（拿不到 mutex、等 I/O、`wait_event()`），设好状态后调用 `schedule()`。
- **被动（抢占）**：时钟节拍发现当前任务的片用完，或唤醒了更该跑的任务。此时**不能立刻切**（可能正在中断里、拿着自旋锁），只置一个标志 `TIF_NEED_RESCHED`，到下一个**抢占点**再调 `schedule()`。目标在别的 CPU 上时，还要发一个 IPI（[第 22 章](../ch22_interrupts/README.md)）。

`__schedule()` 的骨架：

```c
	prev_state = READ_ONCE(prev->__state);
	if (/* ... */ !preempt && prev_state)
		try_to_block_task(rq, prev, &prev_state, /* ... */);	/* dequeue */
	next = pick_next_task(rq, &rf);
	clear_tsk_need_resched(prev);
	if (prev != next)
		rq = context_switch(rq, prev, next, &rf);
```

注意：**被抢占的任务即使状态已经写成睡眠，也不会出队**（`preempt` 为真）。所以“先改状态、再检查条件、再 `schedule()`”的写法（[第 08 章](../ch08_waiting/README.md)）被抢占打断也安全。

抢占点在哪里，由**抢占模型**决定：

![四种抢占模型](images/ch19_preempt.svg)

- `PREEMPT_NONE` / `VOLUNTARY`：内核代码里只在显式的 `cond_resched()` 之类处让出，吞吐好。
- `PREEMPT`（full，本书内核）：放掉最后一把锁、中断返回时都可以换。
- `PREEMPT_LAZY`（6.13 起）：实时类照旧立刻换；普通任务的时间片用完只置 `TIF_NEED_RESCHED_LAZY`，在返回用户态时处理，下一个时钟节拍还没换就升级。目的是让持锁的内核代码少被打断。arm64 支持。
- `PREEMPT_RT`：见第 10 节。

`preempt_disable()` 把一个每任务计数加一，计数非零时不抢占；持有普通自旋锁期间（[第 20 章](../ch20_spinlock/README.md)）也是如此。开了 `PREEMPT_DYNAMIC` 的内核可以用启动参数 `preempt=` 选模型；本书内核没开，这一点**未在本环境验证**。

---

## 8. 唤醒：放到哪个 CPU

`wake_up()` 最后走到 `try_to_wake_up()`：

1. 状态不匹配（没在睡）就返回；还在队列里（例如延迟出队）只改回运行状态。
2. 把状态设为 `TASK_WAKING`，调 `select_task_rq()` 选 CPU。
3. 入队，再问 `wakeup_preempt()`：新来的该不该顶掉当前任务。类更高一定顶；同属公平类，就看按 EEVDF 现在会不会挑中它。

公平类选 CPU（`select_task_rq_fair()`）权衡的是**缓存热**与**空闲**：

- `wake_affine()` 在“唤醒者所在 CPU”和“任务上次的 CPU”里选一个做出发点；
- `select_idle_sibling()` 在共享末级缓存的范围内找一个空闲 CPU；
- 只有 `fork`、`exec` 这类场合才走慢路径，在更大范围里找最闲的。

---

## 9. 多核：每 CPU 一条队列

每个 CPU 有自己的 `struct rq`，里面分别有公平、实时、deadline 队列。这样挑人只需拿本 CPU 的锁。代价是队列可能不均衡，需要搬任务。

**调度域（scheduling domain）** 按硬件距离分层：超线程、同簇、同一末级缓存、整个芯片（PKG）、NUMA 节点。越靠上，搬任务越贵，做得越少。本书虚拟机只有一层 `PKG`。均衡发生在：节拍触发的软中断（`sched_balance_softirq`）、CPU 快要空闲时（`sched_balance_newidle`）、唤醒和 `fork` 选位置时。刚跑过不久（默认 0.5 ms 内）的任务算缓存热，尽量不搬。实时类另用“推、拉”的办法，保证最高优先级的几个任务各占一个 CPU。

**PELT（按实体跟踪负载）**：均衡需要知道每个任务“有多重”。内核按约 1 ms 一格记录它的运行和等待时间，越久远的权值越小，32 格衰减一半。得到的 `util_avg` 还用来给 CPU 调频。

**能量感知调度（EAS）**：big.LITTLE 这类芯片上大小核能力不同。有能耗模型、用 `schedutil` 调频且系统没有过载时，唤醒路径先走 `find_energy_efficient_cpu()`，选预计最省电又放得下的核。过载后退回普通均衡。本书虚拟机核都相同，**未在本环境验证**。

**绑核**：`sched_setaffinity()`（命令 `taskset`）限制任务能跑的 CPU；内核线程用 `kthread_bind()`。按组限制 CPU（cpuset、cgroup 配额）在[第 29 章](../ch29_containers_virt/README.md)。

**per-CPU 数据**：`DEFINE_PER_CPU()` 给每个 CPU 一份变量，各写各的，不抢缓存行。但“读出、计算、写回”中间如果被抢占，另一个任务会在同一个 CPU 上改同一份。要用 `get_cpu_ptr()` / `put_cpu_ptr()`（关抢占）包起来；单个的 `this_cpu_inc()` 本身是安全的。关抢占挡不住中断，中断里也改时要关中断。

---

## 10. 实时调度

- `SCHED_FIFO`：优先级 1–99。一直跑到睡眠、让出，或更高优先级的任务出现。
- `SCHED_RR`：同 FIFO，但同优先级之间轮转（默认 100 ms 一片）。
- `SCHED_DEADLINE`：声明“每个周期 P 内需要 R 时间，并且要在 D 之前完成”。按最早期限优先调度，超出 R 会被限住；总带宽超过上限时拒绝加入。

**失控的实时任务怎么办？** 老资料会说“RT throttling：实时任务每秒最多 0.95 秒”。6.18 上要看配置：没开 `CONFIG_RT_GROUP_SCHED`（本书内核如此）时**没有这个限流**，`sched_rt_runtime_us` 只影响 deadline 类（准入检查和带宽回收）。普通任务靠另一个机制保命：每个 CPU 有一个 **fair server**，它是一个 deadline 实体，每 1 秒给公平类 50 ms，只在公平任务被饿着时才出手。第 13 节能量到这 5%。

所以一个死循环的 FIFO 任务仍能让它的 CPU 几乎停摆。

**PREEMPT_RT**（6.12 起进入主线，arm64 支持）把内核改得几乎处处可抢占：`spinlock_t` 换成能睡、带优先级继承的 rtmutex，中断处理大多放进线程，软中断也可被抢占。目标是**最坏**延迟有上界，不是跑得更快。本书没有构建 RT 内核，**未在本环境验证**。

---

## 11. 优先级反转

L（低）拿着锁，H（高）来等；这时与锁无关的 M（中）就绪，抢走 L 的 CPU。H 要等多久，就取决于 M 想跑多久了。1997 年火星探路者号的反复复位就是这类问题。

![优先级反转](images/ch19_inversion.svg)

**优先级继承**：让 L 暂时拿到 H 的优先级，放锁后还回去。内核里是 `rt_mutex`（[第 21 章](../ch21_mutex_rcu/README.md)第 6 节讲了结构），核心是 `rt_mutex_setprio()`；L 在等另一把锁时，还会沿链条传下去（`rt_mutex_adjust_prio_chain()`）。用户态用 `PTHREAD_PRIO_INHERIT`，背后是 PI futex（`kernel/futex/pi.c`），也落到 rtmutex。

打开跟踪点 `sched_pi_setprio` 能看到它发生（Lab 19/2 的 L 是实时优先级 10，H 是 30）：

```
       inversion-69      [001] d..3.     1.155277: sched_pi_setprio: comm=inversion pid=68 oldprio=89 newprio=69
       inversion-68      [001] d..3.     1.207759: sched_pi_setprio: comm=inversion pid=68 oldprio=69 newprio=89
```

内核内部优先级数字越小越高：实时优先级 p 对应 `99 − p`。pid 68（L）从 89 升到 69，放锁时降回。

普通 `mutex` 没有继承；`PREEMPT_RT` 上它基于 rtmutex。另有一个实验性的代理执行（`CONFIG_SCHED_PROXY_EXEC`）让持有 `mutex` 的任务借用等待者的调度身份，默认不开。

---

## 12. 版本差异

| 书和网上常见的说法 | 6.18 |
|---|---|
| CFS 挑 vruntime 最小的任务 | EEVDF：有资格的里面挑期限最早的；树按期限排序 |
| 调 `sched_latency_ns`、`sched_min_granularity_ns` | 这些旋钮没有了；`/sys/kernel/debug/sched/base_slice_ns` |
| `min_vruntime` | 本书的 6.18.71 里队列基准叫 `zero_vruntime`，跟着平均值 V 走 |
| 实时任务默认限流 95% | 仅 `RT_GROUP_SCHED` 下限流；公平任务由 fair server 保底 |
| 三种抢占模型 | 多了 `PREEMPT_LAZY`，并且 `PREEMPT_RT` 在主线 |
| 时间片用完就 `resched_curr()` | 公平类用 `resched_curr_lazy()` |
| 公平和实时之间没有别的 | 多了 `sched_ext`（BPF 调度器，6.12 起） |

---

## 13. 跑起来

`demo/schedpeek.c` 在 CPU 1 上放两个忙进程，4 秒后读 `/proc/<pid>/sched`。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/schedpeek && cp -r steps/ch19_scheduler/demo /tmp/schedpeek
aarch64-linux-gnu-gcc -static -O2 -Wall -o /tmp/schedpeek/schedpeek /tmp/schedpeek/schedpeek.c
env/vm shell /tmp/schedpeek
```

下面的数字来自 QEMU 模拟器，绝对值会变，比例应当接近：

```
/mnt # ./schedpeek share
          weight  slice_ms  runtime_ms   vrun_ms   preempted
nice 0      1024      1.40        3029      3029         255
nice 5       335      1.40         987      3018         248
```

实际时间差 3.07 倍，vruntime 却几乎一样。这就是第 4 节。

```
/mnt # ./schedpeek rt
          weight  slice_ms  runtime_ms   vrun_ms   preempted
FIFO 10     1024      0.00        3821         0           5
nice 0      1024      1.40         212       212           5
```

普通任务面对 FIFO 死循环仍拿到约 5%：fair server。（FIFO 任务没有 vruntime。）

```
/mnt # cd /sys/kernel/debug/sched
/sys/kernel/debug/sched # grep . base_slice_ns tunable_scaling fair_server/cpu1/*
base_slice_ns:1400000
tunable_scaling:1
fair_server/cpu1/period:1000000000
fair_server/cpu1/runtime:50000000
/sys/kernel/debug/sched # echo 1 > verbose
/sys/kernel/debug/sched # grep . domains/cpu0/domain0/name domains/cpu0/domain0/flags
domains/cpu0/domain0/name:PKG
domains/cpu0/domain0/flags:SD_BALANCE_NEWIDLE SD_BALANCE_EXEC SD_BALANCE_FORK SD_WAKE_AFFINE SD_PREFER_SIBLING 
```

再看一次睡眠和唤醒（[第 24 章](../ch24_oops_ftrace/README.md)讲 ftrace）：

```
/mnt # cd /sys/kernel/tracing
/sys/kernel/tracing # echo 1 > events/sched/sched_waking/enable
/sys/kernel/tracing # echo 1 > events/sched/sched_wakeup/enable
/sys/kernel/tracing # echo 1 > events/sched/sched_switch/enable
/sys/kernel/tracing # echo > trace; taskset 2 sleep 0.05; echo 0 > tracing_on; grep sleep trace
```

截取其中一段：

```
           sleep-69      [001] d..2.     1.254123: sched_switch: prev_comm=sleep prev_pid=69 prev_prio=120 prev_state=S ==> next_comm=swapper/1 next_pid=0 next_prio=120
          <idle>-0       [001] d.h3.     1.304565: sched_waking: comm=sleep pid=69 prio=120 target_cpu=001
          <idle>-0       [001] dNh4.     1.304635: sched_wakeup: comm=sleep pid=69 prio=120 target_cpu=001
          <idle>-0       [001] d..2.     1.304844: sched_switch: prev_comm=swapper/1 prev_pid=0 prev_prio=120 prev_state=R ==> next_comm=sleep next_pid=69 next_prio=120
```

睡下（`prev_state=S`）；约 50 ms 后定时器中断里唤醒（`h` 表示在硬中断中）；`N` 表示 need_resched 已置位；中断返回时切回来。

---

## 14. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 以为 nice 是优先级，高的一定先跑 | 它只决定份额，低权重任务照样轮到 | 要“一定先跑”用实时类 |
| 在 FIFO 线程里忙等另一个低优先级线程 | 同一 CPU 上对方永远跑不到，死锁 | 用会睡眠的同步手段 |
| 实时程序用普通 pthread mutex | 优先级反转 | `PTHREAD_PRIO_INHERIT` |
| `pthread_create` 时只设了调度属性 | 默认继承创建者策略，设置被忽略 | 加 `PTHREAD_EXPLICIT_SCHED` |
| `this_cpu_ptr()` 拿指针后分几步改 | 中途被抢占或迁移，丢更新 | `get_cpu_ptr()` / `put_cpu_ptr()` |
| 关抢占后调用可能睡眠的函数 | `scheduling while atomic` | 先放开，或换能睡的保护方式 |
| 用 `for_each_online_cpu` 汇总计数 | 漏掉下线 CPU 上留下的值 | `for_each_possible_cpu` |

---

## 15. Labs

| Lab | 做什么 | 难度 |
|---|---|---|
| [19/1 优先级、绑核和 per-CPU](labs/lab1_share/README.md) | 绑核、按 nice 量份额；内核模块里修复丢计数 | ★★ |
| [19/2 唤醒延迟与实时](labs/lab2_latency/README.md) | 量唤醒延迟，复现并修好优先级反转 | ★★★ |

<!-- labs -->

---

## 16. 面试常见问题

<details><summary>CFS 和 EEVDF 有什么区别？为什么换？</summary>

CFS 挑 vruntime 最小的任务，只有权重一个参数。EEVDF 先用 lag 判断谁有资格（拿得不够），再在其中挑虚拟期限最早的。期限由请求长度决定，所以任务能表达“要得急”而不多占份额。原来唤醒时的经验补偿被 lag 的记账取代。
</details>

<details><summary>vruntime 是什么？nice 怎样影响它？</summary>

按权重折算过的运行时间：Δ × 1024 / 权重。nice 越低权重越大，vruntime 长得越慢，于是拿到更多实际时间。相邻 nice 的权重约差 1.25 倍。
</details>

<details><summary>唤醒一个高优先级任务后，它立刻运行吗？</summary>

不一定。唤醒只是入队；如果该抢占，就给目标 CPU 的当前任务置 need_resched（远端 CPU 发 IPI）。要到抢占点才切换：当前任务关了抢占或中断，就要等它放开；抢占模型决定内核代码里哪里算抢占点。
</details>

<details><summary>FIFO、RR、DEADLINE 有什么区别？</summary>

FIFO 按固定优先级，不主动放弃就一直跑。RR 在同优先级之间按片轮转。DEADLINE 按（运行时间、期限、周期）做最早期限优先，有准入控制和超额限制，优先于 FIFO 和 RR。
</details>

<details><summary>什么是优先级反转，怎么解决？</summary>

高优先级任务等低优先级任务手里的锁，而中优先级任务抢了后者的 CPU，高优先级任务被无限期拖住。用优先级继承：内核的 rtmutex，用户态的 PI mutex。另一种办法是优先级天花板：拿锁时直接升到约定的高优先级。
</details>

<details><summary>per-CPU 变量为什么访问时要关抢占？</summary>

拿到“本 CPU 那一份”的地址后，任务可能被抢占甚至迁到别的 CPU，之后的读改写就和别人交错了。关抢占保证这段时间本任务独占这个 CPU。中断里也访问时还要关中断。
</details>

<details><summary>负载均衡什么时候发生？为什么不一直搬到绝对平均？</summary>

节拍触发的软中断、CPU 变空闲时、唤醒和 fork 选 CPU 时。搬任务会丢掉缓存热度，跨簇、跨 NUMA 节点更贵，所以按调度域分层，越远越保守。
</details>

---

## 17. 练习

1. nice 0、nice 0、nice −5 三个忙任务在同一个 CPU 上，各拿多少？
   <details><summary>答案</summary>权重 1024、1024、3121，总和 5169：约 19.8%、19.8%、60.4%。</details>

2. 队列里两个权重相同的任务，v 分别是 8 和 12。V 是多少？谁有资格？
   <details><summary>答案</summary>V = 10。v = 8 的 lag = +2，有资格；v = 12 的 lag = −2，没有。</details>

3. 音频线程每 5 ms 要算 0.2 ms，希望醒来快点上但不想多占 CPU。不用实时类能做什么？
   <details><summary>答案</summary>用 <code>sched_setattr()</code> 设一个较小的 <code>sched_runtime</code>（slice），nice 不变：期限更早，份额不变。它不保证上限，要硬保证仍要实时类。</details>

4. 为什么 `__schedule()` 在抢占路径上不把睡眠状态的任务出队？
   <details><summary>答案</summary>任务可能刚写完状态、还没检查条件就被抢占。出队的话，条件已经成立时不会再有人唤醒它。</details>

---

## 本章小结

- 调度类从高到低依次询问：stop、deadline、rt、fair、ext、idle。
- 公平类按权重分时间，账记在 vruntime 上。
- 6.18 用 EEVDF：有资格（lag ≥ 0）的任务里，虚拟期限最早的先上；slice 决定急不急，权重决定分多少。
- 唤醒和节拍只置标志，抢占点才真正换人；抢占模型决定抢占点。
- 每个 CPU 一条队列，靠唤醒选位和按调度域的负载均衡来平衡。
- 实时类会压住普通任务；本书内核靠 fair server 给普通任务留 5%。
- 优先级反转靠继承解决：rtmutex 和 PI mutex。

上一章：[第 18 章](../ch18_process/README.md)　｜　下一章：[第 20 章](../ch20_spinlock/README.md)
