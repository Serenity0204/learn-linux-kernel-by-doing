# Lab 22/2　共用一条中断线

> **你会做出**：两张 `edu` 卡共用一根 INTx 线的驱动：各认各的中断，慢活放进线程，数据有锁保护。顺手修好一个让内核喊 `nobody cared` 的驱动。  
> **难度**：★★★★  
> **需要先会**：[Lab 22/1](../lab1_edu_irq/README.md)、[第 22 章](../../README.md)、[第 20 章](../../../ch20_spinlock/README.md)

---

## 目标

```
✓ 第 1 步：共享一条线：两个处理函数，各认各的卡
✓ 第 2 步：计数：谁被问过，谁应了
✓ 第 3 步：修好 broken.ko
✓ 第 4 步：慢活放进线程，硬中断部分立刻返回
    slow work done by irq/15-edushare; longest hard handler: 354 us
✓ 第 5 步：进程和处理函数共用的数据
```

---

## 准备

两张卡插在插槽 5 和 9（见 `vm.conf`）。`virt` 机器按「插槽号除以 4 的余数」把 INTA 接到 4 根线上，5 和 9 余数相同，都是 INTID 36。

这个 lab 用**调试内核**（lab 目录里的 `config`），因为第 5 步靠 lockdep 检查：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh debug     # once
env/lab test ch22/2 1         # fails for now
```

你改 `my/edushare.c`（第 1、2、4、5 步）和 `my/broken.c`（第 3 步）。寄存器见 Lab 22/1；这里只用 `0x24`、`0x60`、`0x64`。写进 `raise` 的 `0x100` 位在本驱动里表示「这个事件有慢活」。

---

## 第 1 步　共享

**做什么**：写处理函数，用 `IRQF_SHARED` 为每张卡登记一次；不是自己的返回 `IRQ_NONE`；`remove` 里释放。

**为什么**：线上任何一张卡响，两个处理函数都会被调用。只有读自己卡的状态才知道是谁。

**动手**：`TODO(1)`。`request_irq(pdev->irq, ..., IRQF_SHARED, edu->name, edu)`。想清楚 `dev_id`：`free_irq` 靠它决定摘掉哪一个。

**你应该看到**：`✓ 第 1 步：共享一条线：两个处理函数，各认各的卡`。`/proc/interrupts` 里一行挂着两个名字：

```
           CPU0       CPU1       
 15:          0          0    GICv3  36 Level     edushare0, edushare1
```

<details><summary>提示</summary>

起始代码的失败信息是 `expected two handlers on one line of /proc/interrupts`。第二次登记返回 `-EBUSY` 说明有一方没带 `IRQF_SHARED`。

</details>

---

## 第 2 步　计数

**做什么**：`edu->asked` 数处理函数被调用几次，`edu->mine` 数其中是本卡的几次。

**为什么**：看清共享的代价：别人的中断你也要陪着读一次寄存器。

**动手**：`TODO(2)`，两个 `atomic_inc()`。

**你应该看到**：`✓ 第 2 步：计数：谁被问过，谁应了`。测试让卡 A 响 3 次、卡 B 响 1 次，`stats`（asked mine）应该是 `4 3` 和 `4 1`。

---

## 第 3 步　修好 broken.ko

**做什么**：`broken.c` 是同一张卡的另一个驱动，处理函数有一个错。先跑测试读内核的报告，再修。

**为什么**：现场最常见的中断故障之一。要能从日志里认出它。

**动手**：`env/lab shell ch22/2`，然后 `insmod broken.ko; echo 1 > /sys/bus/pci/devices/0000:00:05.0/raise; dmesg`。对照寄存器表看处理函数读了什么。

**你应该看到**（修之前，有删节）：

```
[   23.580109] irq 15: nobody cared (try booting with the "irqpoll" option)
...
[   23.580558]  __report_bad_irq+0x6c/0x1a8
[   23.580588]  note_interrupt+0x678/0x7f0
[   23.580614]  handle_irq_event+0x180/0x1e0
[   23.580640]  handle_fasteoi_irq+0x2bc/0xa08
...
[   23.581331] handlers:
[   23.581346] [<00000000df7ab71d>] broken_irq [broken]
[   23.581448] [<00000000df7ab71d>] broken_irq [broken]
[   23.581486] Disabling IRQ #15
```

读法：`irq 15` 是哪条线；调用栈只说明「第 10 万次时打断了谁」，不重要；`handlers:` 是嫌疑人名单，两张卡所以两项；最后一行表示这条线从此没人能用。`/proc/interrupts` 里计数停在 10 万左右。

修好后：`✓ 第 3 步：修好 broken.ko`

<details><summary>提示</summary>

处理函数看的寄存器能说明「这张卡为什么在中断」吗？

</details>

---

## 第 4 步　慢活放进线程

**做什么**：状态里有 `0x100` 时调用 `edu_slow_work()`（它睡 500 ms）。硬中断部分只应答、记数。

**为什么**：硬中断里不能睡，而且一直占着 CPU。

**动手**：`TODO(4)`。改用 `request_threaded_irq()`：硬函数对慢事件返回 `IRQ_WAKE_THREAD`，`thread_fn` 干活；标志加上什么？

**你应该看到**：

```
✓ 第 4 步：慢活放进线程，硬中断部分立刻返回
    slow work done by irq/15-edushare; longest hard handler: 354 us
```

自己用 ftrace 看（`events/irq/irq_handler_entry` 和 `irq_handler_exit`）。向卡 A 写 `0x100`，紧接着向卡 B 写 `1`：

```
          <idle>-0       [000] d.h1.     5.222287: irq_handler_entry: irq=15 name=edushare0
          <idle>-0       [000] d.h1.     5.223105: irq_handler_exit: irq=15 ret=handled
          <idle>-0       [000] dNh1.     5.223583: irq_handler_entry: irq=15 name=edushare1
          <idle>-0       [000] dNh1.     5.223602: irq_handler_exit: irq=15 ret=unhandled
 irq/15-edushare-64      [000] d.H1.     5.739168: irq_handler_entry: irq=15 name=edushare0
 irq/15-edushare-64      [000] d.H1.     5.739188: irq_handler_exit: irq=15 ret=unhandled
 irq/15-edushare-64      [000] d.H1.     5.739198: irq_handler_entry: irq=15 name=edushare1
 irq/15-edushare-64      [000] d.H1.     5.739275: irq_handler_exit: irq=15 ret=handled
```

读法：卡 A 的硬部分不到 1 ms 就返回（`ret=handled` 是 `IRQ_WAKE_THREAD` 和 `IRQ_HANDLED` 在 trace 里的显示）。之后线被屏蔽，**卡 B 的中断要等线程做完**（约 0.5 s 后）才送到。这就是 `IRQF_ONESHOT` 在共享线上的代价。

不带 `IRQF_ONESHOT` 时测试会说：

```
    card B was served while the thread of A worked: IRQF_ONESHOT?
```

本例硬部分已经应答了设备，所以不带它也不会风暴；这个测试要求带上，是因为「应答放在线程里」的设备离不开它。

<details><summary>提示</summary>

`the write to raise returned after the slow work` 说明慢活还在硬函数里（日志里还会有 `scheduling while atomic`）。

</details>

---

## 第 5 步　锁

**做什么**：硬函数用 `edu_account()` 记录每个事件；读 sysfs 的 `events` 用 `edu_snapshot()` 取走并清零。两处都要拿 `edu->lock`。

**为什么**：`count` 和 `sum` 要一起变。没锁时，读者可能拿走一半，或清掉刚记的事件。这类竞争很难撞上，所以靠 `lockdep_assert_held()` 和 lockdep 来查。

**动手**：`TODO(5)`，硬函数一处，`events_show()` 一处。选对变体。注意锁的类型是 `raw_spinlock_t`。

**你应该看到**：`✓ 第 5 步：进程和处理函数共用的数据`

进程侧用了不关中断的版本时：

```
WARNING: inconsistent lock state
--------------------------------
inconsistent {IN-HARDIRQ-W} -> {HARDIRQ-ON-W} usage.
cat/97 [HC0[0]:SC0[0]:HE1:SE1] takes:
ffff000007964cc8 (&edu->lock){?...}-{2:2}, at: events_show+0x50/0x158 [edushare]
{IN-HARDIRQ-W} state was registered at:
```

意思是：这把锁在硬中断里用过，现在又在开着中断时拿。不需要真的死锁，两条路各走一次就报。

<details><summary>为什么是 raw_spinlock_t</summary>

带自己硬函数的 `IRQF_ONESHOT` 中断，在 PREEMPT_RT 上不会被强制线程化，硬函数里不能用会睡的锁，而 RT 上 `spinlock_t` 会睡。把类型改回 `spinlock_t`，lockdep 会报 `[ BUG: Invalid wait context ]`。

</details>

---

## 做完了？

参考答案在 `solution/`。

## 想更进一步

- 让慢活在卡自己的 workqueue 里做，硬函数返回 `IRQ_HANDLED`。比较卡 B 的延迟。
- 启动参数加 `threadirqs`（在仓库根目录 `KARGS=threadirqs env/lab shell ch22/2`），用 `ps | grep irq/` 看哪些处理函数变成了线程。本虚拟机里串口、RTC、virtio 的会出现，时钟中断（`arch_timer`）不会：它是每 CPU 中断。

回到：[第 22 章](../../README.md)
