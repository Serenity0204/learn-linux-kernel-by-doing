# Lab 23/1　一件活，四种下半部

> **你会做出**：一个驱动，把假设备送来的数分别用 tasklet、workqueue、BH workqueue 和有序 workqueue 处理掉，随时能安全卸载。  
> **难度**：★★☆  
> **需要先会**：[Lab 22/1](../../../ch22_interrupts/labs/lab1_edu_irq/README.md)、[第 23 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的（运行次数每次不同）：

```
✓ 第 1 步：tasklet：软中断里处理
    200 次中断，bh_tasklet_fn 跑了 190 次
✓ 第 2 步：workqueue：进程上下文，可以睡
    200 次中断，bh_work_fn 只跑了 2 次
✓ 第 3 步：BH workqueue：work 的写法，软中断的上下文
✓ 第 4 步：有序 workqueue：同一时间只有一个
✓ 第 5 步：心跳与卸载：取消干净
```

---

## 准备

不需要额外硬件。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch23/1 1     # fails for now
```

**你只改 `my/bh.c`。** `my/fakedev.c` 是假设备：一个硬中断模式的 `hrtimer`，每次到点就像来了一次中断，往 4 个通道之一放一个序号，然后调你的 `bh_irq()`。往 `/proc/bhlab` 写 `200`，就发 200 次中断，间隔 200 µs。模块参数 `mode=1..4` 选做法。

你能用的函数（`bhlab.h`）：

| 函数 | 做什么 |
|---|---|
| `bh_pop(通道, &seq)` | 取下一个数；通道填 `BH_ANY` 表示任意。空了返回 `false` |
| `bh_record(seq)` | 记下「处理完了」，并记下你在什么上下文、哪个 CPU |
| `bh_store(seq)` | 写到慢设备上：拿 mutex、睡 1 ms。**只能在能睡的地方调** |
| `bh_beat()` | 一次心跳，睡 5 ms |
| `fake_irq_stop()` | 停掉假设备，之后不再有中断 |

`cat /proc/bhlab` 看计数。函数名不要改，测试用 ftrace 找它们。

---

## 第 1 步　tasklet

**做什么**：`bh_irq()` 里安排 tasklet；tasklet 里把数取空，每个数调一次 `bh_record()`；卸载时停掉它。

**为什么**：最传统的下半部。你要看到它跑在软中断里、在中断所在的 CPU 上。

**动手**：三处 `TODO(1)`。`tasklet_setup()` 起始代码已经写好。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：tasklet：软中断里处理
    200 interrupts: expected 200 items processed, got 0
```

改对后是 `✓`，下面那行说 `bh_tasklet_fn` 跑了多少次：比 200 少，因为有时还没开始跑又来了一次中断，两次安排合成一次。

<details><summary>提示</summary>

回调里写 `while (bh_pop(BH_ANY, &seq))`，不要只取一个。卸载用 `tasklet_kill()`。

</details>

---

## 第 2 步　workqueue

**做什么**：同样的活放进 `work`，多一件事：每个数先 `bh_store()` 再 `bh_record()`。

**为什么**：`bh_store` 要睡，软中断里做不了。交给线程就行。

**动手**：三处 `TODO(2)`。`schedule_work()` 或 `queue_work(system_percpu_wq, ...)`。

**你应该看到**：`✓`，以及 `bh_work_fn 只跑了 2 次`。处理一个数要睡 1 ms，中断 200 µs 一个，排队时的重复安排全被合并了。

想看看违规会怎样：把 `bh_store()` 临时放进 tasklet 再测第 1 步。日志里出现 `BUG: scheduling while atomic`，随后这台虚拟机直接 panic。记得改回来。

---

## 第 3 步　BH workqueue

**做什么**：第 1 步的活，用 `work_struct` 写一遍，排到系统的 BH 队列。

**为什么**：这是 tasklet 的替代品。写法和普通 work 一样，上下文是软中断。

**动手**：三处 `TODO(3)`，队列是 `system_bh_wq`。

**你应该看到**：`✓ 第 3 步：BH workqueue：work 的写法，软中断的上下文`

---

## 第 4 步　有序 workqueue

**做什么**：每个通道有自己的 work（`channel_work[4]`），但它们要写同一台慢设备，不许同时写。建一个有序队列，把它们都排进去。

**为什么**：不同的 work 项在系统队列上会并发：一个睡下，cmwq 就开下一个。你需要串行。

**动手**：四处 `TODO(4)`。`channel_work_fn` 里用 `container_of()` 找到自己的通道。队列用完要 `destroy_workqueue()`。

**你应该看到**：`✓`。如果排到 `system_percpu_wq` 上：

```
✗ 第 4 步：有序 workqueue：同一时间只有一个
    items stored at the same time: expected at most 1, got 4
```

<details><summary>提示</summary>

`alloc_ordered_workqueue("bhlab", 0)`。

</details>

---

## 第 5 步　心跳与卸载

**做什么**：让 `heartbeat` 每隔 `BEAT_DELAY` 跑一次（自己重新排自己）；卸载时所有下半部都要停干净。测试会在中断还在来的时候 `rmmod`，四种模式都试。

**为什么**：卸载是下半部最常出事的地方。模块代码释放以后，还挂着的定时器或 work 一跑就是跳进空地。

**动手**：`TODO(5)`：启动、重排、取消。想清楚顺序：**先停来源**（起始代码已经调了 `fake_irq_stop()`），再取消各个下半部。心跳自己排自己，哪个取消函数能对付它？

**你应该看到**：`✓ 第 5 步：心跳与卸载：取消干净`。忘了重新排队时：

```
✗ 第 5 步：心跳与卸载：取消干净
    after 0.5 s: expected at least 5 heartbeats, got 1
```

忘了取消时，虚拟机会直接崩溃，日志里有：

```
Unable to handle kernel paging request at virtual address ffff800079026628
pc : __run_timer_base+0x114/0x2d8
```

定时器子系统到点去碰已经释放的模块内存。

<details><summary>提示</summary>

用 `cancel_delayed_work_sync()`，不是 `cancel_delayed_work()`：后者不等正在跑的那次，它跑完又会把自己排进去。

</details>

---

## 做完了？

用调试内核（KASAN、lockdep）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch23/1`。参考答案在 `solution/`。

## 想更进一步

- `ftrace` 里打开 `events/workqueue/workqueue_queue_work`，看每个 work 排到了哪个队列、哪个 CPU。
- 把有序队列换成 `alloc_workqueue("bhlab", WQ_UNBOUND, 1)`，查 `Documentation/core-api/workqueue.rst` 里为什么它不再等于有序。
- 把第 1 步改成线程化中断的思路：`irq/N-名字` 线程和 tasklet 相比，延迟和可控性各怎样？

回到：[第 23 章](../../README.md)
