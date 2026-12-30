# Lab 20/2　让 lockdep 说出死锁

> **你会做出**：读懂四份锁调试报告，并修好 `deadlocks.c` 里对应的四个错误。  
> **难度**：★★★  
> **需要先会**：[第 20 章](../../README.md) 第 5、6 节

---

## 目标

`my/deadlocks.c` 是四小段驱动代码，每段有一个加锁错误。`scenario=N` 选择运行哪一段。修好后：

```
✓ 第 1 步：递归加锁
✓ 第 2 步：AB-BA：两把锁的顺序
✓ 第 3 步：和定时器共享的锁
✓ 第 4 步：拿着自旋锁睡觉
```

## 准备

需要 **debug 内核**（开了 `PROVE_LOCKING`、`DEBUG_ATOMIC_SLEEP`、KASAN）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh debug
env/lab test ch20/2           # all four fail
env/lab test ch20/2 1         # up to step 1
```

lockdep 报过第一次就关掉自己，所以这个 lab 用 `host-test.sh`：**每一步启动一台全新的虚拟机**，只加载一个场景。跑全部四步要一两分钟。没有 `env/lab shell`；想手动玩，先跑一次 test，再：

```bash
CONFIG=debug env/vm shell $LKD_WORK/labs/debug/ch20-2-my
# inside: cd /mnt; insmod deadlocks.ko scenario=2
```

每一步的完整内核日志存在同一目录的 `scenarioN.log`。每台虚拟机最多跑 45 秒，可用 `TIMEOUT` 调整。

规则：

- `lockdep_assert_held()` 那几行不许删。它们声明「这份数据由哪把锁保护」，把锁整个拿掉会立刻报警。
- 函数仍要完成原来的工作（测试会查结果）。
- 修代码，不要关 lockdep。

---

## 第 1 步　递归加锁

**做什么**：让 `stats_add()` 不再重复拿 `stats_lock`，返回值照旧是总数。

**为什么**：内核的自旋锁不能递归。在普通内核上，这个 CPU 会永远自旋。

**动手**：跑 `env/lab test ch20/2 1`，找 `is trying to acquire` 和 `already holding` 两行，它们给出两处加锁的位置。`stats_total()` 别处也要用，怎样让它既能在锁外调用，也能在锁内调用？

**你应该看到**（修之前，节选）：

```
WARNING: possible recursive locking detected
insmod/64 is trying to acquire lock:
ffff80007afe2458 (stats_lock){+.+.}-{3:3}, at: stats_add+0x84/0xf0 [deadlocks]

but task is already holding lock:
ffff80007afe2458 (stats_lock){+.+.}-{3:3}, at: stats_add+0x2c/0xf0 [deadlocks]
...
✗ 第 1 步：递归加锁
    insmod never returned: a CPU is stuck
    WARNING: possible recursive locking detected
```

lockdep 在真正拿锁**之前**就报了，然后 CPU 才卡住。再过二十多秒还能看到 `rcu_preempt self-detected stall`。

<details><summary>提示</summary>

内核的常见写法：一个要求调用者已持锁的 `_locked` 版本，开头写 `lockdep_assert_held()`；外层函数加锁后调它。

</details>

---

## 第 2 步　AB-BA

**做什么**：让两条路径按同一个顺序拿 `free_lock` 和 `busy_lock`。

**为什么**：两个线程在这里是一先一后跑的，从没真的死锁。上了真实负载，它们会同时跑。

**动手**：读报告的 `dependency chain`，找出两个方向各来自哪个函数，选一个顺序，写进注释。

**你应该看到**（修之前，节选）：

```
WARNING: possible circular locking dependency detected
complete/66 is trying to acquire lock:
ffff80007afe2138 (free_lock){+.+.}-{3:3}, at: job_complete+0x34/0x60 [deadlocks]
...
✗ 第 2 步：AB-BA：两把锁的顺序
    WARNING: possible circular locking dependency detected
```

<details><summary>提示</summary>

改 `job_complete()` 一个函数就够。解锁顺序不影响死锁，习惯上反着解。

</details>

---

## 第 3 步　和定时器共享的锁

**做什么**：修 `rx_inject()` 和定时器回调之间的加锁。

**为什么**：`rx_inject()` 持锁时如果本 CPU 的定时器到期，回调会在它头上自旋，永远等不到。窗口很窄，测试几乎撞不上。

**动手**：报告里 `inconsistent {SOFTIRQ-ON-W} -> {IN-SOFTIRQ-W}` 是说：这把锁在**开着软中断**时拿过，又**在软中断里**拿过。哪一边要改？换成哪个变体？

**你应该看到**（修之前，节选）：

```
WARNING: inconsistent lock state
inconsistent {SOFTIRQ-ON-W} -> {IN-SOFTIRQ-W} usage.
swapper/1/0 [HC0[0]:SC1[1]:HE1:SE0] takes:
ffff80007afe20d8 (rx_lock){+.?.}-{3:3}, at: rx_timer_fn+0x24/0x50 [deadlocks]
...
{SOFTIRQ-ON-W} state was registered at:
  lock_acquire+0x2d8/0x338
  _raw_spin_lock+0xac/0xe0
  run_timer+0x24/0xa8 [deadlocks]
...
✗ 第 3 步：和定时器共享的锁
    WARNING: inconsistent lock state
```

`run_timer` 出现在这里，是因为编译器把 `rx_inject()` 内联了进去。

<details><summary>提示</summary>

要改的是进程上下文那一边。回调本身已经在软中断里。

</details>

---

## 第 4 步　拿着自旋锁睡觉

**做什么**：让 `name_add()` 不在持锁时做可能睡眠的事。

**为什么**：内存充足时它看起来一切正常，内存紧张时才出事。

**动手**：`GFP_KERNEL` 允许分配器睡眠。临界区里到底哪一步需要锁？出错路径也要对。

**你应该看到**（修之前，节选）：

```
BUG: sleeping function called from invalid context at include/linux/sched/mm.h:321
in_atomic(): 1, irqs_disabled(): 0, non_block: 0, pid: 62, name: insmod
preempt_count: 1, expected: 0
...
✗ 第 4 步：拿着自旋锁睡觉
    BUG: sleeping function called from invalid context at include/linux/sched/mm.h:321
```

`preempt_count: 1` 就是那把自旋锁关掉的抢占。这条检查来自 `DEBUG_ATOMIC_SLEEP`，即使这次分配并没有真的睡也会报。

<details><summary>提示</summary>

先分配、填好内容，最后只在挂链表时加锁。换成 `GFP_ATOMIC` 也能通过，想一想为什么它是较差的修法。

</details>

---

## 做完了？

对照 `solution/deadlocks.c`。给每个场景用一句话写下「报告的标题、原因、规矩」。

## 想更进一步

- 把 `free_lock`、`busy_lock` 换成两个 `struct pool` 里的成员，在同一处循环里 `spin_lock_init()`。即使顺序正确，lockdep 也会报递归。为什么？报告标题是 `possible recursive locking detected`，两把锁的名字都是 `&pools[i].lock`：同一处初始化的锁算同一类。查 `spin_lock_nested()`。

回到：[第 20 章](../../README.md)
