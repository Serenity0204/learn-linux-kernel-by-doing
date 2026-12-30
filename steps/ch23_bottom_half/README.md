# 第 23 章　下半部与定时器

> **这一章你会得到**：会把驱动里「不必在硬中断做完」的活交给合适的机制；说得清 softirq、tasklet、workqueue 的区别；会用 timer 和 hrtimer，卸载时停得干净。  
> **内核源码**：`kernel/softirq.c`、`kernel/workqueue.c`、`include/linux/workqueue.h`、`kernel/time/{timer.c,hrtimer.c}`  
> **Labs**：[Lab 23/1　一件活，四种下半部](labs/lab1_bottom_half/README.md)、[Lab 23/2　时间轮和高精度定时器](labs/lab2_timers/README.md)

---

## 1. 为什么需要把中断分成两半？

[第 22 章](../ch22_interrupts/README.md)讲过：硬中断处理函数执行时，本 CPU 的中断是关着的。假设网卡每收一个包都要解析协议、查连接、拷数据，在硬中断里做要几十微秒。这段时间里，同一个 CPU 上的时钟、磁盘、别的网卡都在排队。包来得再密一点，系统就像卡住了一样。

办法是分两半：

- **上半部（top half）**：硬中断处理函数。只做非做不可的事：应答设备，把会丢的数据抄下来，安排后面的活。
- **下半部（bottom half）**：中断已经打开，稍后做剩下的事。

「稍后」有好几种做法，区别在两件事：**多快能开始**，**能不能睡**。这一章就是讲这几种做法，外加一种特殊的「稍后」：到了某个时间再做（定时器）。

---

## 2. 类比：前台、托盘、后勤部

![前台接铃以后](images/ch23_desk.svg)

接着第 22 章的酒店：前台接铃必须快。复杂的事写张条子，放在手边托盘里自己抽空办，或者交给后勤部。

| 酒店里的东西 | 内核里的东西 |
|---|---|
| 接铃的前台动作 | 硬中断处理函数 |
| 手边的托盘，放下铃就办，但不能走开 | 软中断（softirq），包括 tasklet 和 BH work |
| 托盘堆太高时叫来的替班 | `ksoftirqd` 线程 |
| 后勤部的任务单 | workqueue 里的 work |
| 后勤员工 | `kworker` 线程 |
| 闹钟、秒表 | `timer_list`、`hrtimer` |

---

## 3. 软中断：硬中断返回时顺手做

**软中断（softirq）**是内核里最底层的下半部。种类在编译时就定死了（`include/linux/interrupt.h`），一共 10 个：

```c
enum
{
	HI_SOFTIRQ=0,
	TIMER_SOFTIRQ,
	NET_TX_SOFTIRQ,
	NET_RX_SOFTIRQ,
	BLOCK_SOFTIRQ,
	IRQ_POLL_SOFTIRQ,
	TASKLET_SOFTIRQ,
	SCHED_SOFTIRQ,
	HRTIMER_SOFTIRQ,
	RCU_SOFTIRQ,    /* Preferable RCU should always be the last softirq */

	NR_SOFTIRQS
};
```

驱动**不能**新增软中断，只能用现成的（tasklet、BH work 都搭在上面）。`NET_RX` 怎样收包见[第 28 章](../ch28_net/README.md)。每个 CPU 有一个位图，`raise_softirq(nr)` 就是把第 nr 位置 1。处理时从第 0 位往上找，号小的先做。

### 3.1 什么时候跑

![软中断时间线](images/ch23_softirq.svg)

硬中断返回时，`irq_exit_rcu()` 检查位图（`kernel/softirq.c`，`__irq_exit_rcu`，有删节）：

```c
preempt_count_sub(HARDIRQ_OFFSET);
if (!in_interrupt() && local_softirq_pending())
	invoke_softirq();
```

`!in_interrupt()` 的意思是：如果打断的本来就是软中断，这里不重入，让外层那一轮处理。所以**同一个 CPU 上软中断不会嵌套软中断**；但硬中断可以打断它，另一个 CPU 也可以同时跑同一种软中断。

### 3.2 一轮的上限

处理过程中又有人 raise 怎么办？一直做下去，用户进程就饿死了。`handle_softirqs()` 设了上限（有删节）：

```c
#define MAX_SOFTIRQ_TIME  msecs_to_jiffies(2)
#define MAX_SOFTIRQ_RESTART 10
/* ... */
	pending = local_softirq_pending();
	if (pending) {
		if (time_before(jiffies, end) && !need_resched() &&
		    --max_restart)
			goto restart;

		wakeup_softirqd();
	}
```

超过约 2 ms、超过 10 轮、或者有任务急着要 CPU，剩下的交给每 CPU 一个的 `ksoftirqd/N`。它是普通优先级的线程，和别人一起排队。`top` 里 `ksoftirqd` 占 CPU 高，就是软中断多到做不完。

### 3.3 软中断里能做什么

软中断借用被打断任务的时间，自己没有可以睡的身份：不能拿 mutex、不能 `msleep`、分配内存只能 `GFP_ATOMIC`。和[第 20 章](../ch20_spinlock/README.md)一致：进程代码和软中断共享数据，进程侧用 `spin_lock_bh()`。（`PREEMPT_RT` 实时内核里软中断改在线程里跑、可被抢占，但代码仍按「不能睡」来写。这一句按源码写，本教程没有编译实时内核，未在本环境验证。）

看统计（本教程虚拟机的真实输出，见第 9 节）：`/proc/softirqs` 每行是一种软中断在每个 CPU 上跑了几次。

---

## 4. tasklet：正在被淘汰

tasklet 是搭在软中断（`TASKLET_SOFTIRQ`、`HI_SOFTIRQ`）上的小工具，驱动可以随意建：

```c
static void my_fn(struct tasklet_struct *t);

tasklet_setup(&dev->tasklet, my_fn);
tasklet_schedule(&dev->tasklet);	/* usually in the hard handler */
/* ... */
tasklet_kill(&dev->tasklet);		/* before freeing */
```

两条性质：

- **同一个 tasklet 不会在两个 CPU 上同时跑**（不同的 tasklet 可以）；
- **安排了还没开始时，再安排一次无效**。所以处理函数要把积攒的数据一次取完，不能假设「一次中断对应一次调用」。

内核头文件直接写着 `This API is deprecated. Please consider using threaded IRQs instead`。原因：

1. 函数里不能睡，用起来却像普通回调，容易写错；
2. 回调返回以后内核还要碰 `t->state`（`tasklet_unlock`），所以**回调里不能释放装着 tasklet 的结构体**；
3. 停它容易踩坑：`tasklet_disable()` 只挡住以后的执行、等正在跑的那次结束，已经安排的并没有取消；对一个**已安排又被 disable** 的 tasklet 调 `tasklet_kill()` 会永远等下去（disable 状态下它不会执行，「已安排」那一位就清不掉）。两个函数都会睡，不能在中断里或持自旋锁时调用。

替代品两个：要能睡就用线程化中断或 workqueue；要保持软中断的速度就用 **BH workqueue**（`WQ_BH`），写法是普通的 work，跑在软中断里：

```c
INIT_WORK(&dev->work, my_work_fn);
queue_work(system_bh_wq, &dev->work);	/* softirq context: must not sleep */
```

系统里老代码还在用 tasklet，读源码和面试都会遇到。

---

## 5. workqueue：交给线程做

**workqueue** 让一个函数在内核线程里执行，所以能睡。你把要做的事包成 `work_struct`，丢进一个队列：

```c
static void my_work_fn(struct work_struct *w)
{
	struct mydev *d = container_of(w, struct mydev, work);

	mutex_lock(&d->lock);		/* sleeping is fine here */
	/* ... */
	mutex_unlock(&d->lock);
}

INIT_WORK(&d->work, my_work_fn);
schedule_work(&d->work);		/* the shared "events" queue */
```

同一个 work 还在排队时，再 `schedule_work` 返回 `false`，不会排两次；但**它开始执行以后**又能排进去。内核保证：同一个 work 项在同一个队列里，不会被两个 worker 同时执行。要传多份数据，就用链表或 kfifo 存数据，work 里取空（Lab 23/1）。

延后一段时间再做用 `delayed_work`：`schedule_delayed_work(&dwork, msecs_to_jiffies(10))`。它内部就是一个定时器加一个 work。

### 5.1 cmwq：线程不是按队列建的

![workqueue 和 worker 池](images/ch23_cmwq.svg)

早期每个 workqueue 有自己的一套线程，线程多到浪费。现在的实现叫 **cmwq**（Concurrency Managed Workqueue）：

- **workqueue** 只是「策略」：名字、标志、最多同时做几个（`max_active`）；
- **worker_pool** 才有线程：每个 CPU 两个（普通、高优先级），所有绑核队列共享；`WQ_UNBOUND` 的队列用不绑核的池；
- **pool_workqueue** 是两者的连接。

绑核池做**并发管理**：希望这个 CPU 上正好有一个 worker 在跑。worker 在 work 里睡下时，调度器通知池（`wq_worker_sleeping`），池发现没人在跑，就唤醒另一个 worker 处理下一个 work。手算：两个 work 各「算 1 ms、睡 10 ms」，丢进 `events`。

| 做法 | 时间线 | 总时间 |
|---|---|---|
| 只有一个线程 | 算 1、睡 10、算 1、睡 10 | 22 ms |
| cmwq | 第一个睡下，第二个接着开始 | 约 12 ms |

所以 work 里睡觉没问题。相反，长时间纯计算的 work 会挡住同一个池里的别人；内核发现一个 work 占着 CPU 超过阈值，会自动把它按 `WQ_CPU_INTENSIVE` 对待（`wq_worker_tick`）。

### 5.2 标志

`alloc_workqueue(名字, 标志, max_active)`：

| 标志 | 意思 | 什么时候用 |
|---|---|---|
| `WQ_PERCPU` | 在排队的那个 CPU 上做（6.18 里新名字，和 `WQ_UNBOUND` 相反） | 默认选择，缓存热 |
| `WQ_UNBOUND` | 不绑核，调度器挑 CPU，立刻尝试开始 | 长时间计算 |
| `WQ_HIGHPRI` | 用高优先级池 | 对延迟敏感 |
| `WQ_MEM_RECLAIM` | 多一个 **rescuer** 线程保底 | 这个队列在内存回收路径上 |
| `WQ_BH` | 在软中断里执行，不能睡；只能再加 `WQ_HIGHPRI`、`WQ_PERCPU` | 替代 tasklet |
| `WQ_CPU_INTENSIVE` | 这些 work 不算进并发管理 | 绑核的重计算 |
| `WQ_FREEZABLE` | 系统挂起时冻结 | 挂起期间不能碰硬件 |

`WQ_MEM_RECLAIM` 为什么重要？内存紧张时，建新 worker 本身要分配内存，可能建不出来。如果回收内存又在等你队列里的 work，就死锁了。rescuer 是提前建好的线程，专门处理这种时刻。块设备、文件系统、存储驱动的队列要带它。

**有序队列**：`alloc_ordered_workqueue("name", 0)`。同一时间只做一个，按排队顺序。它是 `WQ_UNBOUND` 加 `max_active=1`。只写 `alloc_workqueue(..., WQ_UNBOUND, 1)` 在现在的内核里**不再保证**有序。

系统现成队列：`system_percpu_wq`（`schedule_work` 用它）、`system_highpri_wq`、`system_long_wq`（可能做很久的）、`system_dfl_wq`（不绑核）、`system_bh_wq`。

### 5.3 取消和刷新

| 调用 | 返回时保证 |
|---|---|
| `flush_work(&w)` | 这次排进去的做完了（不阻止别人再排） |
| `cancel_work_sync(&w)` | 不在排队，也没在执行；work 自己重新排队也能取消 |
| `cancel_delayed_work_sync(&dw)` | 同上，连定时器一起。**不能**对 `delayed_work` 用 `cancel_work_sync` |
| `disable_work_sync(&w)` | 取消，并且之后排队无效，直到 `enable_work` |
| `destroy_workqueue(wq)` | 队列里现有的 work 做完，队列释放 |

保证只在「没有别人再排」时成立。所以顺序永远是：**先停掉排队的来源**（中断、定时器），**再取消 work**，最后释放内存。`destroy_workqueue` 不管还停在定时器上的 `delayed_work`，要单独取消。

带 `_sync` 的要睡，不能在中断里调；也不要在持有 work 里会拿的锁时调用，否则死锁。

---

## 6. 怎么选

| | 线程化中断 | tasklet | BH workqueue | workqueue | 自己的内核线程 |
|---|---|---|---|---|---|
| 上下文 | 进程 | 软中断 | 软中断 | 进程 | 进程 |
| 能睡 | 能 | 否 | 否 | 能 | 能 |
| 开始得多快 | 快（默认 FIFO） | 最快 | 最快 | 取决于调度 | 取决于优先级 |
| 能不能定 CPU、优先级 | 能 | 否 | 否 | 队列级 | 完全自己定 |
| 适合 | 中断的下半段 | 老代码 | 很短、很频繁 | 大多数延后工作 | 长期循环（[第 08 章](../ch08_waiting/README.md)） |

简单规则：**默认 workqueue**；下半部紧跟中断且要睡，用线程化中断；只有测出 workqueue 延迟不够时才用 BH work；新代码不写 tasklet。

---

## 7. 时间：jiffies 和定时器

### 7.1 jiffies 和 HZ

内核有个每秒加 HZ 次的计数器 `jiffies`。本教程内核 `HZ=250`，一个 jiffy 是 4 ms。

```c
unsigned long deadline = jiffies + msecs_to_jiffies(10);	/* 10 ms -> 3 */
/* ... */
if (time_after(jiffies, deadline))
	/* timed out */;
```

手算：10 ms 是 2.5 个 jiffy，向上取整成 3。比较要用 `time_after()`，不能用 `>`：计数器会回绕（内核故意让它开机约 5 分钟就回绕一次，好让 bug 早点暴露，见 `INITIAL_JIFFIES`）。

### 7.2 timer_list 和时间轮

```c
static void my_timeout(struct timer_list *t)
{
	struct mydev *d = timer_container_of(d, t, timer);
	/* softirq context: must not sleep */
}

timer_setup(&d->timer, my_timeout, 0);
mod_timer(&d->timer, jiffies + msecs_to_jiffies(100));	/* arm or re-arm */
/* ... */
timer_shutdown_sync(&d->timer);
```

到点的回调在 `TIMER_SOFTIRQ` 里跑。`mod_timer` 既能启动也能改时间，所以「看门狗」写法是：每收到一次响应就往后推。

![时间轮](images/ch23_wheel.svg)

定时器放在**时间轮（timer wheel）**里：按离现在多远分层，每层 64 个桶，层与层的粒度差 8 倍（`kernel/time/timer.c`，`calc_wheel_index`）。放进去只算一次下标，删掉只摘链表，都是 O(1)。代价是**粗**：为了不提早，到期时间向上取整到本层粒度（`calc_index` 里的 `+ 1`）。

手算 `mod_timer(t, jiffies + 250)`（1 秒）：250 落在第 1 层（63 到 503 个 jiffy），粒度 8 个 jiffy（32 ms），所以可能晚几十毫秒。Lab 23/2 量出来在几毫秒到三十毫秒之间。超时类定时器绝大多数在到期前就被取消，这点误差无所谓。

**回调在哪个 CPU 上跑？** `mod_timer` 把定时器挂在调用者所在 CPU 的时间轮上。但开了 `NO_HZ` 时，如果到期那一刻这个 CPU 正空闲、节拍停着，内核通常不叫醒它，而是让一个醒着的 CPU 代为执行回调（`kernel/time/timer_migration.c`，`timer_expire_remote`）。所以别在回调里假设 CPU 号。一定要固定，就用 `add_timer_on()`，或者 `timer_setup()` 时给 `TIMER_PINNED` 标志。在 4 个 CPU 的虚拟机里（`SMP=4 env/vm shell`）让每个 CPU 上的线程装一个几百毫秒后到期的定时器、装完就退出，回调打印装定时器的和正在跑的 CPU 号：多数时候两个号不一样。

### 7.3 hrtimer

要准，用**高精度定时器（hrtimer）**：时间单位是纳秒，按到期时间排在红黑树上，硬件被设成「到最近的那个时刻叫我」。

```c
static enum hrtimer_restart my_hr(struct hrtimer *t)
{
	/* hard interrupt context unless started with a _SOFT mode */
	hrtimer_forward_now(t, ms_to_ktime(5));
	return HRTIMER_RESTART;		/* or HRTIMER_NORESTART */
}

hrtimer_setup(&d->hr, my_hr, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
hrtimer_start(&d->hr, ms_to_ktime(5), HRTIMER_MODE_REL);
/* ... */
hrtimer_cancel(&d->hr);		/* waits for a running callback */
```

| | `timer_list` | `hrtimer` |
|---|---|---|
| 精度 | jiffy 及更粗 | 由硬件定时器决定，微秒级 |
| 数据结构 | 时间轮，O(1) | 红黑树，O(log n) |
| 回调上下文 | 软中断 | 默认硬中断（`PREEMPT_RT` 上默认软中断）；`_SOFT` 模式在软中断 |
| 适合 | 超时、重试、看门狗 | 周期采样、音视频节拍、精确延时 |

本虚拟机里实测 10 ms 一次性定时，`timer_list` 迟到约 4 ms（中位数），`hrtimer` 约 0.2 ms。没有虚拟化加速的模拟机，数字比真机大。

**周期定时器别漂移。** 写 `mod_timer(t, jiffies + period)` 会把每次的迟到累积起来；要在**上一次的到期时间**上加：`mod_timer(t, t->expires + period)`。hrtimer 用 `hrtimer_forward_now()`，它按整数个周期往后挪。

### 7.4 时钟从哪来

- **clocksource**：一个一直在走、可读的计数器，用来回答「现在几点」。ARM64 上是 `arch_sys_counter`。
- **clockevent**：能在指定时刻发中断的定时器。这里是 `arch_sys_timer`（第 22 章看到的 PPI 27）。
- **tick**：每个 jiffy 一次的节拍，更新时间、给调度器记账。开了高精度定时器后，它本身就是一个 hrtimer（`tick_nohz_handler`）。
- **NO_HZ**：CPU 空闲时停掉节拍（`NO_HZ_IDLE`，本教程内核开着），省电；`NO_HZ_FULL` 让只有一个任务的 CPU 也几乎不被节拍打扰，用于低延迟场景。

### 7.5 卸载时的竞争

回调可能正在另一个 CPU 上跑。停定时器要选对函数：

| 函数 | 做什么 |
|---|---|
| `timer_delete(t)` | 从轮上摘掉；**不等**正在跑的回调 |
| `timer_delete_sync(t)` | 摘掉，并等回调结束；别人还能再装上 |
| `timer_shutdown_sync(t)` | 摘掉、等结束，**之后再装无效** |
| `hrtimer_cancel(t)` | 摘掉并等回调结束 |

最典型的坑是定时器和 work 互相启动：

![卸载竞争](images/ch23_race.svg)

---

## 8. 版本差异

| 书和旧文章里 | 6.18 |
|---|---|
| `del_timer()`、`del_timer_sync()` | `timer_delete()`、`timer_delete_sync()` |
| `from_timer()` | `timer_container_of()` |
| `hrtimer_init()` 后设 `.function` | `hrtimer_setup()` |
| `tasklet_init()` 带 `unsigned long` 参数 | `tasklet_setup()`，回调拿 `struct tasklet_struct *`；旧接口还在 |
| 没有 `WQ_BH`、`system_bh_wq` | 6.9 起有，用来替代 tasklet |
| `system_wq`、`system_unbound_wq` | `system_percpu_wq`、`system_dfl_wq`（旧名还在，准备删） |
| `create_workqueue()`、`create_singlethread_workqueue()` | `alloc_workqueue()`、`alloc_ordered_workqueue()` |

---

## 9. 跑起来

`demo/whereami.c` 让同一个小函数经过每种机制，打印自己在什么上下文。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/whereami && cp -r steps/ch23_bottom_half/demo /tmp/whereami
make -C $LKD_WORK/build-base M=/tmp/whereami ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/whereami
```

虚拟机里：

```
# insmod whereami.ko
whereami: loading out-of-tree module taints kernel.
hard hrtimer  hardirq  cpu1  swapper/1        must not sleep
bh work       softirq  cpu1  swapper/1        must not sleep
tasklet       softirq  cpu1  swapper/1        must not sleep
work          task     cpu1  kworker/1:1      may sleep
soft hrtimer  softirq  cpu1  swapper/1        must not sleep
timer_list    softirq  cpu1  swapper/1        must not sleep
delayed work  task     cpu1  kworker/1:1      may sleep
```

输出前面的时间戳这里省略了。`comm` 是 `swapper/1`，因为打断时 CPU 正空闲；软中断借的是谁的壳，就看到谁。接着看系统里的软中断和线程：

```
# cat /proc/softirqs
                    CPU0       CPU1       
          HI:          0          0
       TIMER:         74         91
      NET_TX:          0          0
      NET_RX:          0          0
       BLOCK:          0          0
    IRQ_POLL:          0          0
     TASKLET:          0          2
       SCHED:        246        223
     HRTIMER:          0          1
         RCU:        172        279
# ps | grep -E 'ksoftirqd|kworker/1'
   14 root     [ksoftirqd/0]
   24 root     [ksoftirqd/1]
   25 root     [kworker/1:0-eve]
   26 root     [kworker/1:0H]
   44 root     [kworker/1:1-eve]
   45 root     [kworker/1:1H-ev]
```

`ps` 的最后一行（`grep` 自己）删掉了，数字每次不同。`kworker/1:0` 读作「CPU 1 的池，0 号 worker」；`H` 结尾是高优先级池，`u` 开头是不绑核的池，`kworker/R-xxx` 是 rescuer。

---

## 10. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| tasklet、定时器回调、BH work 里 `mutex_lock`、`msleep` | `scheduling while atomic` | 换 workqueue |
| 一次安排当一次事件 | 丢数据：重复安排被合并 | 数据放队列里，回调取空 |
| `exit` 里不取消 work、定时器 | 卸载后跳进已释放的代码，Oops | 先停来源，再 `_sync` 取消 |
| 对 `delayed_work` 调 `cancel_work_sync` | 定时器还在 | `cancel_delayed_work_sync` |
| 持锁调 `cancel_work_sync`，work 里也拿这把锁 | 死锁 | 放锁后再取消 |
| work 会重新启动定时器，只用 `timer_delete_sync` | 定时器又被装上 | `timer_shutdown_sync` |
| 在全局队列里排很久的 work，卸载时 `flush_workqueue(system_percpu_wq)` | 等到别人的 work，甚至死锁 | 建自己的队列 |
| 周期定时器 `jiffies + period` | 越走越慢 | `t->expires + period` |

---

## 11. Labs

| Lab | 内容 |
|---|---|
| [Lab 23/1](labs/lab1_bottom_half/README.md) | 假设备每次中断送一个数：分别用 tasklet、workqueue、BH workqueue、有序队列处理，卸载干净 |
| [Lab 23/2](labs/lab2_timers/README.md) | 量 `timer_list` 和 `hrtimer` 的迟到，写不漂移的周期定时器，停掉互相启动的定时器和 work |

<!-- labs -->

---

## 12. 面试常见问题

<details><summary>为什么中断处理要分上半部和下半部？</summary>

硬中断里本 CPU 中断关着，处理越久，别的中断延迟越大，还可能丢事件。上半部只应答设备、抢救数据、安排后续；下半部在开中断的环境里做耗时的部分。

</details>

<details><summary>softirq、tasklet、workqueue 有什么区别？</summary>

softirq 静态定义，同一种可在多个 CPU 上并行，不能睡。tasklet 建在 softirq 上，可动态创建，同一个实例不并行，不能睡，已不推荐。workqueue 在内核线程里执行，能睡，但要经过调度。

</details>

<details><summary>软中断什么时候执行？ksoftirqd 干什么？</summary>

主要在硬中断返回时（`irq_exit`），另外 `local_bh_enable()` 时也会。为了不饿死进程，一次最多约 2 ms 或 10 轮；做不完就唤醒本 CPU 的 `ksoftirqd`，让调度器来平衡。

</details>

<details><summary>work 函数里能睡吗？一个 work 睡了，后面的会不会卡住？</summary>

能睡。cmwq 在 worker 睡下时唤醒另一个 worker 接着做，所以一般不会卡。例外：有序队列或 `max_active` 用满时要等；内存紧张建不出 worker 时靠 `WQ_MEM_RECLAIM` 的 rescuer。

</details>

<details><summary>卸载模块时 work 和定时器怎么停？</summary>

先切断来源（关设备中断、`free_irq`），再用 `_sync` 版本取消定时器和 work，最后释放内存和队列。两者互相启动时用 `timer_shutdown_sync` 或 `disable_work_sync` 断开循环。

</details>

<details><summary>timer 和 hrtimer 怎么选？</summary>

超时、重试这类多半被取消、差几毫秒无所谓的用 `timer_list`，开销小。要微秒级精度或精确周期用 `hrtimer`。注意 `hrtimer` 默认在硬中断里回调。

</details>

<details><summary>jiffies 回绕怎么处理？</summary>

用 `time_after()`、`time_before()` 比较。它们把两数相减当有符号数看，只要间隔小于计数范围一半，回绕也判断正确。

</details>

---

## 13. 练习

1. 硬中断里 `tasklet_schedule()` 连续调用三次，回调会跑几次？

<details><summary>答案</summary>

如果三次都发生在回调开始之前，只跑一次。回调开始后（`SCHED` 位已清）再调用，会再跑一次。

</details>

2. `HZ=250` 时，`msecs_to_jiffies(1)` 是多少？用它设的定时器大约多久后到期？

<details><summary>答案</summary>

1。到期要到下一个节拍之后再过一格，大约 4–8 ms。要 1 ms 精度请用 hrtimer。

</details>

3. 一个 work 在最后一行 `kfree` 掉包含自己的结构体，可以吗？tasklet 呢？

<details><summary>答案</summary>

work 可以：回调返回后内核不再碰这个 work 项（要保证没人再排它）。tasklet 不行：返回后 `tasklet_unlock` 还要写 `t->state`。

</details>

4. 驱动的队列用来在内存回收时写回数据，该带什么标志？

<details><summary>答案</summary>

`WQ_MEM_RECLAIM`，保证至少有一个执行者。

</details>

---

## 本章小结

- 硬中断只做必须立刻做的；其余交给下半部，先问「能不能睡」。
- 软中断在硬中断返回时执行，有 2 ms／10 轮的上限，做不完归 `ksoftirqd`。
- tasklet 已不推荐；要软中断速度用 `WQ_BH`。
- workqueue 是默认选择；线程属于共享的 worker 池，不属于队列。
- 需要顺序用 `alloc_ordered_workqueue`，内存回收路径带 `WQ_MEM_RECLAIM`。
- `timer_list` 快而粗，`hrtimer` 准而贵一点。
- 卸载：先停来源，再 `_sync` 取消；会互相启动的用 `timer_shutdown_sync`。

上一章：[第 22 章](../ch22_interrupts/README.md)　｜　下一章：[第 24 章](../ch24_oops_ftrace/README.md)
