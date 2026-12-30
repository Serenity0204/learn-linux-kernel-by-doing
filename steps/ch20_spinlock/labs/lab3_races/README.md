# Lab 20/3　找出并修好四个 race

> **你会做出**：从一个小驱动里自己找出四处竞争，说清楚每一处，用够用的最小工具修好，再证明修好了。  
> **难度**：★★★★  
> **需要先会**：[第 20 章](../../README.md) 第 1、3、5 节；[第 22 章](../../../ch22_interrupts/README.md)的硬中断概念

---

## 目标

`mininic` 是一张网卡驱动的四个小片段。它能编译、能加载，单线程怎么用都对。每个文件里藏着**一个**竞争，四个的种类各不相同：

| 文件 | 管什么 |
|---|---|
| `tx.c` | 发送环的空位 |
| `stats.c` | 收包统计 |
| `events.c` | 中断交给 `read()` 的事件队列 |
| `capture.c` | 抓包缓冲区的开和关 |

前两个 lab 里，问题是给定的：20/1 让你写锁，20/2 让 lockdep 指给你看。这个 lab 练的是之前那一步：**没有人告诉你错在哪，也不一定有报告**。

修完是这样：

```
✓ 第 1 步：发送环的空位
✓ 第 2 步：接收统计
✓ 第 3 步：事件队列
✓ 第 4 步：停止抓包
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch20/3           # all four fail
env/lab test ch20/3 2         # steps 1 to 2
```

你改 `my/` 里的四个驱动文件和 `mininic.h`。`harness.c` 是测试台兼假硬件，不用改；**先别读它**，读了就等于看答案。`hw_` 开头的函数代表访问网卡，很慢。它们的注释和调用位置是硬件的要求：比如拿不到空位就不许调用 `hw_write_desc()`。

四步在默认内核上就能判对错。另外两个内核给你**第二份证据**：`debug` 内核在做 lab 20/2 时已经编过，第 3、4 步会用到；`kcsan` 内核是**可选的**，只有想看第 2 步的 KCSAN 报告才需要，编之前先知道它要花多久：在本书的实验环境里约 18 分钟（只给了 2 个编译任务，同时还跑着虚拟机），占 1.7 GB 磁盘，核多的机器会快。以后[第 05 章](../../../ch05_cache_barriers/README.md)的 lab 用的也是这个内核。

```bash
env/build-kernel.sh debug     # KASAN, lockdep, ...
env/build-kernel.sh kcsan     # optional: KCSAN, the data race detector
CONFIG=debug env/lab test ch20/3
CONFIG=kcsan env/lab test ch20/3
```

KCSAN 和 KASAN 不能开在同一个内核里，所以要分开。

### 方法：怎样找一个还不知道的 race

测试很少能撞上竞争，所以要**读代码找**。固定做六件事。

**1. 列访问表。** 一行是一份共享数据（字段、缓冲区、硬件里的计数），填四列：哪些函数读写它、各在什么上下文、现在靠什么保护、这份数据必须一直成立的规矩是什么。上下文决定谁能插进来：

| 正在运行的是 | 别的 CPU 上能同时跑 | 本 CPU 上能打断它 |
|---|---|---|
| 进程上下文（系统调用、内核线程） | 任何代码 | 别的任务（抢占）、软中断、硬中断 |
| 软中断、普通定时器回调 | 任何代码 | 硬中断 |
| 硬中断处理函数 | 任何代码 | 一般没有（处理时本 CPU 中断是关着的，NMI 除外） |

**2. 找危险的格子。** 同一行里有两个访问能在时间上重叠、至少一个在写，就要追问：现在是什么在阻止它们重叠？答不上来就是嫌疑。别只盯单个变量：「先查再做」「先释放再停用户」这种错，每一次单独的访问都可能没问题。

**3. 把它写成一句话。** 「A（上下文）做到 X 和 Y 之间时，B（上下文）做了 Z，结果是……」。写不出这句话，就还没找到，也没法知道改得对不对。

**4. 把缝撑大。** 在 X 和 Y 之间让 A 停住，等 B 到了再走。原来百万次撞一次的事，现在次次撞上。测试台就是借 `hw_` 函数做这件事的。

![把缝撑大](images/lab3_window.svg)

测试台只能在它自己的函数（`hw_` 开头那些）里让人停住。缝要是在**你的**两行代码之间，它插不进去，只能靠全速反复跑去撞：4 个核上，本 lab 的这类半吊子改法跑了 6 次，6 次都撞上了；把虚拟机压到宿主机的 1 个核上再跑 2 次，2 次都漏了。所以有怀疑时**自己撑**，在那两行之间临时加一句（文件头上要 `#include <linux/delay.h>`）：

```c
mdelay(50);	/* temporary: widen the gap I suspect */
```

两个线程同时进来，先到的还在原地等，后到的就进了缝。第 1、2 步的测试都备了「两边同时各调一次」的检查，缝里有这 50 毫秒就次次撞上。改对以后也用它验一次：这时应当只报「代码里还留着很长的延时」（全速对跑几万次，带着延时跑不完，所以先跳过）。看到这句，删掉 `mdelay` 再跑一遍。

**5. 选够用的最小工具。** 从上往下看，前面的能解决就不用后面的：

| 情况 | 工具 |
|---|---|
| 根本不该同时发生（比如释放时还有人在用） | 调整顺序，先让对方停下来 |
| 只有一个整数，读改写要合成一步 | 原子操作 |
| 几个字段或几步操作要一起成立 | 自旋锁（按第 5 节选变体）或 mutex |

**6. 证明。** 三样都要：撑大缝以后通过；全速反复跑也对；在能看见这类错的内核上没有报告。工具各有盲区：

| 工具 | 看见什么 | 看不见什么 |
|---|---|---|
| lockdep | 锁的用法自相矛盾（顺序、中断上下文） | 根本没加锁的数据 |
| KASAN | 访问已释放或越界的内存 | 值算错了但内存合法 |
| KCSAN | 同时发生、至少一个是写、且有一方是普通访问（data race） | 每次访问都是原子的、只是顺序拼错 |

KCSAN 靠抽样：在某个访问上设观察点，停几十微秒，看有没有别人来碰。所以它没报告**不等于**没有竞争。

**走一遍给你看**（例子不在这四个文件里）。某个驱动的 `probe` 是这样写的：

```c
request_irq(irq, handler, 0, "demo", d);	/* interrupts may arrive from here on */
d->ring = kzalloc(RING_SIZE, GFP_KERNEL);
```

而 `handler()` 往 `d->ring` 里写。

1. 访问表的一行：`d->ring`｜`probe`（进程）写指针，`handler`（硬中断）读指针再写内容｜现在没有任何保护｜规矩：处理函数能跑的时候，`ring` 一定已经分配好。
2. 危险的格子：两边能重叠，一边在写。没有东西拦着。
3. 一句话：「`probe`（进程）做完 `request_irq`、还没给 `ring` 赋值时，中断来了，`handler` 往空指针里写。」
4. 撑缝：在两行之间加 `mdelay(50)`，再让假硬件这时发一个中断。
5. 工具：根本不该同时发生，所以不用锁，把两行**换个顺序**。
6. 证明：撑着缝，中断照发，不再出错。

现在轮到你。

现在就做第 1、2 件事：打开四个 `.c` 文件，画出访问表，圈出嫌疑，再往下做。

---

## 第 1 步　发送环的空位

**做什么**：找出 `tx.c` 的竞争并修好。只有 1 个空位时，两个 CPU 同时发包，必须恰好一个成功。

**为什么**：这种竞争不需要任何一次「不安全的访问」。

**动手**：在表里写下 `free` 的规矩。然后看 `tx_send()`：规矩在哪两行之间可能不成立？修完想一想，`tx_complete()` 要不要改。跑 `env/lab test ch20/3 1`。测试先在 `hw_write_desc()` 里把缝撑大跑一次，再让两个 CPU 对发 2 万轮。只把两行代码挪近一点，第一项会过，靠第二项撞出来；想当场看到，就用上面的 `mdelay(50)`。

**你应该看到**：

```
✓ 第 1 步：发送环的空位
```

<details><summary>提示 1</summary>

`atomic_read()` 是原子的，`atomic_dec()` 也是原子的。它们合起来呢？

</details>

<details><summary>提示 2</summary>

需要一个「大于 0 才减一，并告诉我减没减成」的单个操作。在 `include/linux/atomic/atomic-instrumented.h` 里找 `if_positive`。

</details>

<details><summary>做完再看：这个 race 怎么说</summary>

发送者 A 读到还有空位、还没减之前，发送者 B 也读到有空位，两人都往环里写，空位数变成 -1。这是**先查后做**（check-then-act）。修法是用 `atomic_dec_if_positive()` 把查和占合成一步，拿到了才写描述符。用自旋锁把三行包起来也对，但要连硬件访问一起关在锁里。

在 `kcsan` 内核上，即使让没修的代码两个 CPU 对发 2 万轮，KCSAN 也一声不响：两次访问都是原子的，没有 data race，只有逻辑上的 race。

</details>

---

## 第 2 步　接收统计

**做什么**：找出 `stats.c` 的竞争并修好：收了几个包、多少字节，一个都不能少。

**为什么**：统计数字偶尔偏小，没有崩溃也没有报错，可以在驱动里藏很多年。

**动手**：先看 `rx_account()` 头上的注释，把调用者和上下文填进表。注意有两种「插进来」：别的 CPU，和本 CPU 的中断。选的工具要两样都挡得住。改结构体的字段类型时，连 `rx_init()` 和两个读函数一起改。跑完 `env/lab test ch20/3 2`；编了 `kcsan` 内核的话，再在上面跑一次。

**你应该看到**：

```
✓ 第 1 步：发送环的空位
✓ 第 2 步：接收统计
```

这一步 KCSAN 能看见。没修时在 `kcsan` 内核上跑，会多出这样的行：

```
    内核报告：BUG: KCSAN: data-race in rx_account [mininic] / rx_account [mininic]
```

完整报告在 `$LKD_WORK/labs/kcsan/ch20-3-my/step2.log`，节选：

```
write to 0xffff8000794a4690 of 8 bytes by task 89 on cpu 0:
 rx_account+0x64/0x88 [mininic]
 account_many+0x60/0xa8 [mininic]
...
read to 0xffff8000794a4690 of 8 bytes by task 90 on cpu 1:
 rx_account+0x58/0x88 [mininic]
 account_many+0x60/0xa8 [mininic]
...
value changed: 0x0000000000000e72 -> 0x0000000000000e73
```

读法：同一个地址、8 字节，CPU0 在写，CPU1 在读，各给出调用栈；最后一行说明观察期间值真的变了。同一份日志里还有 `by interrupt on cpu 1` 的报告，那是中断这一方。修好后这些报告应当全部消失。

<details><summary>提示</summary>

两个计数互相不需要保持一致（统计而已），所以各自做成一步就够：`atomic64_t`。如果选锁，先回答：哪个调用者在硬中断里？该用哪个变体？

</details>

<details><summary>做完再看：这个 race 怎么说</summary>

A 读出旧的 `bytes`，还没写回时，B（另一个 CPU 的线程，或打断 A 的中断）加了一个包；A 再写回「旧值＋自己的」，B 的就丢了。`packets++` 同样是读、改、写三步。这是**丢失更新**。`atomic64_add()`、`atomic64_inc()` 够用；`spin_lock_irqsave` 也对但更重；用不带 `_irqsave` 的 `spin_lock` 会被中断卡死，测试报 `rx_lock_irq_on`。网络驱动里常见的做法是每 CPU 计数加 `u64_stats_sync`，读的时候求和。

</details>

---

## 第 3 步　事件队列

**做什么**：找出 `events.c` 的竞争并修好。注意 `ev_read()` 的注释里对调用者和硬件的两条要求。

**为什么**：这里处处加了锁，看起来没问题。锁能不能起作用，要看所有拿它的上下文。

**动手**：在表里写下每个拿 `f->lock` 的函数在什么上下文。假设其中一个持锁时，另一个在**同一个 CPU** 上开始执行，会发生什么？跑 `env/lab test ch20/3 3`，再跑一次 `CONFIG=debug` 的。

**你应该看到**：

```
✓ 第 1 步：发送环的空位
✓ 第 2 步：接收统计
✓ 第 3 步：事件队列
```

没修时，测试不会真的让机器卡死：它只是在你持锁时放一个中断进来，看进不进得来。进不来的话，它接着从**另一个 CPU** 调一次 `ev_irq()`，看队列能不能在你手里被改。`debug` 内核上的 lockdep 给出另一份证据（节选）：

```
WARNING: inconsistent lock state
inconsistent {IN-HARDIRQ-W} -> {HARDIRQ-ON-W} usage.
mininic/0/105 [HC0[0]:SC0[0]:HE1:SE1] takes:
ffff80007b9a5d18 (&f->lock){?...}-{3:3}, at: ev_read+0x24/0x140 [mininic]
{IN-HARDIRQ-W} state was registered at:
  lock_acquire+0x2d8/0x338
  _raw_spin_lock+0xac/0xe0
  ev_irq+0x24/0x100 [mininic]
```

意思是：这把锁在硬中断里拿过（`ev_irq`），现在又在**开着硬中断**时拿（`ev_read`）。`HE1` 就是硬中断开着。

<details><summary>提示</summary>

改进程这一侧。`_irq` 和 `_irqsave` 的区别，看注释里「调用者可能本来就关着中断」。

</details>

<details><summary>做完再看：这个 race 怎么说</summary>

`ev_read()` 持锁时本 CPU 来了中断，`ev_irq()` 在同一把锁上自旋；持锁者被压在它下面，永远放不了锁。这是**中断上下文和进程上下文之间的死锁**。修法是 `ev_read()` 用 `spin_lock_irqsave()`。`spin_lock_irq()` 解锁时无条件开中断，调用者原来关着就错了。只用 `local_irq_save()`、不要锁也不行：它只挡本 CPU，另一个 CPU 上的中断照样进来（测试报 `ev_other_cpu`）。锁管别的 CPU，关中断管本 CPU，两样都要。

</details>

---

## 第 4 步　停止抓包

**做什么**：找出 `capture.c` 的竞争并修好：`capture_stop()` 返回后，缓冲区已经释放，并且不再有任何代码会碰它。

**为什么**：驱动的关闭、卸载、拔出路径平时很少走，这类错常常在这里。

**动手**：表里这一行是 `c->buf`。`capture_stop()` 执行到一半时，另一个 CPU 上的 `capture_irq()` 可能正在哪一行？这一步先想清楚：加锁是不是最小的办法。跑 `env/lab test ch20/3 4`，再跑一次 `CONFIG=debug` 的。

**你应该看到**：

```
✓ 第 1 步：发送环的空位
✓ 第 2 步：接收统计
✓ 第 3 步：事件队列
✓ 第 4 步：停止抓包
```

没修时，`debug` 内核上的 KASAN 报告（节选）：

```
BUG: KASAN: slab-use-after-free in hw_sample+0x200/0x210 [mininic]
Write of size 4 at addr ffff000005b55800 by task swapper/0/0
...
 capture_irq+0x70/0xb8 [mininic]
...
Freed by task 122:
...
 kfree+0x31c/0x568
 hw_free+0x80/0xd8 [mininic]
 capture_stop+0x3c/0x88 [mininic]
```

谁在用（`capture_irq`）、谁放掉的（`capture_stop`），两个调用栈都有。

<details><summary>提示</summary>

`hrtimer_cancel()` 返回时保证两件事：回调不在任何 CPU 上运行，也不会再运行。它应该排在谁前面？只给回调加一个 `if (c->buf)` 为什么不够？

</details>

<details><summary>做完再看：这个 race 怎么说</summary>

`capture_stop()` 释放了缓冲区，定时器还在另一个 CPU 上跑着或还会再触发，往释放了的内存里写：**释放后使用**（use-after-free）。修法不需要锁，只要换顺序：先 `hrtimer_cancel()`，再释放。只加 `if (c->buf)` 是又一个先查后做：查完、写之前，缓冲区照样能被释放。

加一把锁，让回调和 `capture_stop()` 都在锁里查指针、用指针，也能堵住。但 `capture_irq()` 是硬中断里的 hrtimer 回调，PREEMPT_RT 下它不进线程，只能用 `raw_spinlock_t`（[第 20 章 5.3 节](../../README.md)）。用了 `spinlock_t`，默认内核上测试会通过，`debug` 内核上 lockdep 报 `BUG: Invalid wait context`。锁还拦不住定时器继续触发，`hrtimer_cancel()` 一样要调。所以换顺序是最小的办法。

</details>

---

## 做完了？

对照 `solution/`。然后把你的访问表补成四句话，每句包括：谁和谁、缝在哪、后果、用什么修、靠什么证明。面试里问「你怎么查竞争」，讲这张表比背工具名有用。

<details><summary>全部做完再看：访问表</summary>

| 共享数据 | 谁在什么上下文访问 | 规矩 | 缺的保护 |
|---|---|---|---|
| `tx->free` 和发送环的空位 | `tx_send`（进程，多 CPU）；`tx_complete`（硬中断） | 拿到空位的人才能写描述符 | 查和占不是一步 |
| `rx->packets`、`rx->bytes` | `rx_account`（进程，多 CPU；硬中断）；读函数 | 每个包记一次 | 读、改、写能被插进来 |
| `f->head`、`tail`、`ev[]` | `ev_irq`（硬中断）；`ev_read`（进程） | 持锁才能动，且持锁者不能被 `ev_irq` 压住 | 进程这一侧没关中断 |
| `c->buf` | `capture_start`、`capture_stop`（进程）；`capture_irq`（硬中断） | 回调还可能运行时，缓冲区必须在 | 先释放、后停定时器 |

`atomic_inc()` 那样的 `tx_complete()` 不用改；`capture_start()` 在定时器启动前就分配好了缓冲区，顺序是对的。检查过、没问题的行，也值得写进表里。

</details>

## 想更进一步

- 第 2 步改用 `spin_lock_irqsave` 实现一遍，在 `debug` 和 `kcsan` 内核上都跑通。比较两种改法各要改几处。
- 读 `Documentation/dev-tools/kcsan.rst` 里的 `data_race()`：什么样的访问可以声明「我知道它有竞争，没关系」？（本 lab 不需要它。）

回到：[第 20 章](../../README.md)
