# Lab 17/2　kmemleak 与 lockdep

> **你会做出**：用 kmemleak 找出两处泄漏、认出一处误报；用 lockdep 的报告修好三个加锁错误，其中没有一个需要真的死锁才能发现。  
> **难度**：★★★  
> **需要先会**：[第 17 章](../../README.md) 第 7、9 节；[Lab 20/2](../../../ch20_spinlock/labs/lab2_lockdep/README.md)

---

## 目标

`my/leaklock.ko` 有六段代码（`part1.c` 到 `part6.c`），**每个文件一个问题**。`harness.c`、`lab.h` 不用改。

```
✓ 第 1 步：kmemleak：出错路径漏掉的对象
✓ 第 2 步：kmemleak：卸载时漏掉的对象
✓ 第 3 步：kmemleak：藏起来的指针（误报）
✓ 第 4 步：lockdep：两个账户互相转账
✓ 第 5 步：lockdep：和硬中断共享的锁
✓ 第 6 步：原子上下文里睡眠
```

## 准备

需要 **debug 内核**（开了 `DEBUG_KMEMLEAK`、`PROVE_LOCKING`、`DEBUG_ATOMIC_SLEEP`、KASAN）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh debug
env/lab test ch17/2          # all six fail
env/lab test ch17/2 1        # up to step 1
```

lockdep 报过第一次就关掉自己，所以这个 lab 用 `host-test.sh`：**每一步启动一台全新的虚拟机**。跑全部六步要一两分钟。kmemleak 只报「至少 5 秒大」的对象，所以前三步要多等一会儿。

日志在 `$LKD_WORK/labs/debug/ch17-2-my/`：`step<N>.log` 是内核日志，`kmemleak.log` 是最后一次扫描的结果。想手动玩：先跑一次 test，再

```bash
CONFIG=debug env/vm shell $LKD_WORK/labs/debug/ch17-2-my
# inside: cd /mnt; insmod leaklock.ko part=1; sleep 6; echo scan > /sys/kernel/debug/kmemleak; cat /sys/kernel/debug/kmemleak
```

---

## 第 1 步　出错路径漏掉的对象

**做什么**：修 `part1.c`。

**为什么**：分配在前、检查在后，检查失败时直接 `return`。正常路径全对，只有非法输入会漏。

**动手**：`env/lab test ch17/2 1`，再打开 `kmemleak.log`。每条记录给出大小、分配它的进程和**分配时**的调用栈。20 条同样的记录说明什么？

**你应该看到**（修之前）：

```
✗ 第 1 步：kmemleak：出错路径漏掉的对象
    kmemleak: 20 unreferenced objects (module loaded), see kmemleak.log
    unreferenced object 0xffff0000093cb1c0 (size 32):
    client_add+0x50/0x178 [leaklock]
```

`kmemleak.log` 里一条完整记录（节选）：

```
unreferenced object 0xffff0000093cb1c0 (size 32):
  comm "insmod", pid 70, jiffies 4294894668
  hex dump (first 32 bytes):
    00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00  ................
    64 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00  d...............
  backtrace (crc ed70c100):
    kmemleak_alloc+0xb0/0xc8
    __kmalloc_cache_noprof+0x418/0x718
    client_add+0x50/0x178 [leaklock]
    part1_run+0x68/0x100 [leaklock]
```

`0x64` 是 100：这是第一个非法请求的 `id`。

---

## 第 2 步　卸载时漏掉的对象

**做什么**：修 `part2.c`。

**为什么**：模块卸载了，代码和全局变量都没了，还没释放的内存永远没人能释放。每个结构里还挂着别的分配时，最容易只还外层。

**动手**：`env/lab test ch17/2 2`。这次报告发生在 `rmmod` 之后，栈里模块的函数可能只剩裸地址，看大小和数量。链表节点里 `e->text` 是谁分配的？

**你应该看到**（修之前）：

```
✗ 第 2 步：kmemleak：卸载时漏掉的对象
    kmemleak: 30 unreferenced objects (after rmmod), see kmemleak.log
    unreferenced object 0xffff0000049ce4e0 (size 8):
    comm "insmod", pid 69, jiffies 4294894703
```

---

## 第 3 步　藏起来的指针

**做什么**：让 `part3.c` 在模块加载着的时候不再被报泄漏，同时描述符照常使用、照常释放。

**为什么**：这些描述符没有漏：卸载时 `part3_exit()` 顺着 `ring` 一个个释放。但 `ring` 里存的是**物理地址**，kmemleak 只认内核虚拟地址，所以认为没人指着它们。第 17 章第 7 节讲它怎么扫描。

**动手**：看 `kmemleak.log` 里报告的大小和 `hex dump` 开头的 `43 53 45 44`（小端的 `DESC_MAGIC`），确认是哪种对象。确认是误报后，用 `linux/kmemleak.h` 里的注解告诉它，并写注释说明理由。（另存一份虚拟指针也能通过，但这里请练注解。）

**你应该看到**（修之前）：

```
✗ 第 3 步：kmemleak：藏起来的指针（误报）
    kmemleak: 24 unreferenced objects (module loaded), see kmemleak.log
    unreferenced object 0xffff0000048b3600 (size 64):
    comm "insmod", pid 70, jiffies 4294894509
```

一共分配了 32 个，只报了一部分：别的地方恰好还残留着某些指针的副本。kmemleak 是保守扫描，**没报不等于没漏**，每次数量也可能不同。

<details><summary>提示</summary>

`kmemleak_not_leak(ptr)`。它和 `kmemleak_ignore()` 的区别：前者仍然扫描这个对象里的指针。

</details>

---

## 第 4 步　两个账户互相转账

**做什么**：修 `part4.c` 的 `transfer()`。`between_locks()` 这一行要保留。

**为什么**：A 转给 B、B 转给 A 同时进行时，各拿一把、各等一把。测试先顺序跑两次（让 lockdep 看见），修好后再让两个线程真的对撞。

**动手**：两把锁属于**同一个锁类**（同一行 `mutex_init`），所以 lockdep 在第一次嵌套时就报「可能递归」。要做两件事：让所有人按同一个顺序拿锁（比如按地址）；再告诉 lockdep 第二把是故意嵌套的（`mutex_lock_nested(..., SINGLE_DEPTH_NESTING)`）。只做第二件会怎样？试试看。

**你应该看到**（修之前，节选）：

```
WARNING: possible recursive locking detected
insmod/70 is trying to acquire lock:
ffff80007b9a48c0 (&accounts[i].lock){+.+.}-{4:4}, at: transfer+0x3c/0xd8 [leaklock]

but task is already holding lock:
ffff80007b9a4828 (&accounts[i].lock){+.+.}-{4:4}, at: transfer+0x2c/0xd8 [leaklock]
...
 May be due to missing lock nesting notation
```

两个地址不同、锁类名相同：这就是「同类嵌套」。

<details><summary>提示</summary>

`from < to ? from : to` 是先拿的那把。解锁不影响死锁。

</details>

---

## 第 5 步　和硬中断共享的锁

**做什么**：修 `part5.c` 里进程上下文那一边。

**为什么**：它用了 `spin_lock_bh()`，只挡软中断；`hrtimer` 回调默认在**硬中断**里跑。中断正好在持锁时打进来，就在自己头上自旋。

**动手**：报告里 `{IN-HARDIRQ-W} -> {HARDIRQ-ON-W}` 是说：硬中断里拿过它，又在开着硬中断时拿过它。

**你应该看到**（修之前，节选）：

```
WARNING: inconsistent lock state
inconsistent {IN-HARDIRQ-W} -> {HARDIRQ-ON-W} usage.
insmod/70 [HC0[0]:SC0[2]:HE1:SE0] takes:
ffff80007b9a3a98 (stats_lock){?...}-{3:3}, at: stats_collect+0x24/0x60 [leaklock]
{IN-HARDIRQ-W} state was registered at:
  ...
  tick_fn+0x24/0x60 [leaklock]
...
       CPU0
       ----
  lock(stats_lock);
  <Interrupt>
    lock(stats_lock);
```

`[HC0:SC0[2]:HE1:SE0]`：不在硬中断里，软中断关着，硬中断**开着**（`HE1`）。

<details><summary>提示</summary>

`spin_lock_irqsave()`。

</details>

---

## 第 6 步　原子上下文里睡眠

**做什么**：修 `part6.c`，让 `rate` 仍然会变成 200。

**为什么**：定时器回调在软中断里，不能睡，`mutex_lock()` 可能睡。

**动手**：先读报告，再想：这件事能挪到哪个上下文去做？测试第二轮会在定时器到期时**替你占住** `config_lock`，「拿不到就算了」的写法过不了。模块卸载时还要保证没有东西在排队。

**你应该看到**（修之前，节选）：

```
BUG: sleeping function called from invalid context at kernel/locking/mutex.c:575
in_atomic(): 1, irqs_disabled(): 0, non_block: 0, pid: 0, name: swapper/0
preempt_count: 101, expected: 0
...
[ BUG: Invalid wait context ]
swapper/0/0 is trying to lock:
ffff80007b9a3e08 (config_lock){....}-{4:4}, at: reload_fn+0x28/0x50 [leaklock]
```

第一条来自 `DEBUG_ATOMIC_SLEEP`，第二条来自 lockdep，说的是同一件事。`pid: 0` 表示软中断打断的是空闲任务。

<details><summary>提示</summary>

`schedule_work()`。卸载顺序：先 `timer_shutdown_sync()`，再 `cancel_work_sync()`。

</details>

---

## 做完了？

对照 `solution/`。回答自己：第 3 步如果用 `kmemleak_ignore()` 有什么不同？第 4 步只加注解不改顺序，lockdep 为什么会沉默？

## 想更进一步

- 把第 4 步改成 `mutex_lock_nest_lock()`：用一把外层锁 `bank_lock` 保证任何时候只有一个转账在嵌套拿锁。两把账户锁都要用它拿；只给第二把用，调试内核会报 `DEBUG_LOCKS_WARN_ON(!hlock->nest_lock)`。
- 读 `Documentation/dev-tools/kmemleak.rst`，试试 `echo dump=<地址>`。

回到：[第 17 章](../../README.md)
