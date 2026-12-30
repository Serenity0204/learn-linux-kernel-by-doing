# Lab 20/1　自己写三代自旋锁

> **你会做出**：test-and-set 锁、ticket 锁、MCS 锁和一个 trylock，全部用原子操作写成。  
> **难度**：★★★★  
> **需要先会**：[第 20 章](../../README.md) 第 3、4 节

---

## 目标

`my/mylock.c` 里有七个空函数。写完后，测试框架 `harness.c`（不用改）给每把锁压测：每个 CPU 一个绑定的内核线程，各进临界区 1 万次，给一个**普通变量**加一。临界区里故意放了 `udelay(1)`，锁只要有漏洞，数目就对不上。

```
✓ 第 1 步：test-and-set 锁保得住计数器
    tas: 20000 of 20000
✓ 第 2 步：ticket 锁按到达顺序放行
    FIFO: 3 rounds, 5 waiters served in order
    ticket: 20000 of 20000
✓ 第 3 步：MCS 锁保得住计数器
    mcs: 20000 of 20000
✓ 第 4 步：trylock 拿不到就立刻返回
    trylock: 20000 of 20000
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch20/1           # everything fails at first
env/lab test ch20/1 1         # up to step 1
SMP=4 env/lab test ch20/1     # more CPUs, more contention
```

规则：

- 只改 `my/mylock.c`。结构体在 `mylock.h` 里，测试框架会看它们的成员。
- 不许用 `spinlock_t`、`raw_spinlock_t`、`arch_spin_*()`。
- 等待循环里用 `cpu_relax()`，或者 `atomic_cond_read_acquire()`、`smp_cond_load_acquire()`（后两个在 ARM64 上会让 CPU 打盹等这个地址变化）。

**为什么 harness 在拿锁前 `preempt_disable()`**：持锁的线程若被换下，别的 CPU 只能空转；换上来的线程如果用同一个 per-CPU 的 MCS 节点，队列就坏了。内核的 `spin_lock()` 同样先关抢占。所以你的锁函数里不用再关。

**锁写错会怎样**：如果有 CPU 永远拿不到锁，30 秒后内核主动 panic，打印 `locktest: stuck for 30 s in <哪把锁>`，虚拟机退出，不用手动杀。

---

## 第 1 步　test-and-set

**做什么**：写 `tas_lock()` 和 `tas_unlock()`。

**为什么**：最简单的锁，也是理解「原子交换 + acquire/release」的最小例子。

**动手**：需要一个「写入 1 并拿到旧值」的原子操作，带 acquire；放锁用带 release 的原子写。想一想：锁被占着时，能不能不要一直做写操作？

**你应该看到**（写之前）：

```
✗ 第 1 步：test-and-set 锁保得住计数器
    tas: counter 10333, expected 20000, two CPUs inside 15045 times
```

数字每次不同。写好后：

```
✓ 第 1 步：test-and-set 锁保得住计数器
    tas: 20000 of 20000
```

<details><summary>提示</summary>

看 `atomic_xchg_acquire` 和 `atomic_set_release`。内层再套一个只读的循环。

</details>

---

## 第 2 步　ticket 锁

**做什么**：写 `ticket_lock()` 和 `ticket_unlock()`。`next`、`owner` 都从 0 开始。

**为什么**：tas 不保证先到先得。

**测法**：不靠运气。主线程先拿住锁，然后一个一个启动 5 个等待者；看到 `next` 变了（他取到号了）才启动下一个。放锁后检查进入顺序必须是 0 1 2 3 4，连做 3 轮。这一段里等待者可以被抢占，所以 2 个 CPU 也能排 5 个人。

**动手**：取号要一步完成「读出旧值并加一」。放锁时只有持锁者写 `owner`，需要原子加吗？需要什么顺序？

**你应该看到**（写之前）：

```
✗ 第 2 步：ticket 锁按到达顺序放行
    waiter 0 took no ticket: next is 0, expected 2
```

写好后：

```
✓ 第 2 步：ticket 锁按到达顺序放行
    FIFO: 3 rounds, 5 waiters served in order
    ticket: 20000 of 20000
```

<details><summary>提示</summary>

`atomic_fetch_inc()` 返回旧值。等待条件是「`owner` 等于我的号」。

</details>

---

## 第 3 步　MCS 锁

**做什么**：定义 per-CPU 的 `struct mcs_node`，写 `mcs_lock()` 和 `mcs_unlock()`。

**为什么**：让每个 CPU 只盯自己的内存。

**动手**：`DEFINE_PER_CPU`、`this_cpu_ptr`、`xchg`、`cmpxchg_release`、`smp_store_release`。先在纸上写清两件事：节点要在**什么时刻之前**初始化好？放锁时看到 `next == NULL`，可能是哪两种情况？

这个简化版每个 CPU 只有一个节点，所以不能同时拿两把 MCS 锁，也不能在中断里用。内核的 qspinlock 备了 4 个节点。

**你应该看到**（写之前）：

```
✗ 第 3 步：MCS 锁保得住计数器
    mcs: counter 15840, expected 20000, two CPUs inside 13352 times
```

写好后：

```
✓ 第 3 步：MCS 锁保得住计数器
    mcs: 20000 of 20000
```

<details><summary>提示 1</summary>

队尾换走之后、`prev->next` 写好之前有一道缝。放锁的一方要是 `cmpxchg` 失败，只能等 `next` 出现。

</details>

<details><summary>提示 2</summary>

如果虚拟机卡住后 panic：多半是漏了上面那道缝，或节点没有在 `xchg` 之前清零。

</details>

---

## 第 4 步　trylock

**做什么**：写 `ticket_trylock()`：能立刻拿到就返回 true，否则返回 false，**并且不留下号码**。

**为什么**：内核里有时宁可放弃也不能等，例如已经拿着另一把锁、顺序不对时。取了号又走掉，后面的人全部卡死。

**动手**：只有「没人持有也没人排队」时才能取号，而且「检查」和「取号」必须是一步。

**你应该看到**（写之前）：

```
✗ 第 4 步：trylock 拿不到就立刻返回
    trylock on free, taken, free gave 0 0 0, expected 1 0 1
```

写好后：

```
✓ 第 4 步：trylock 拿不到就立刻返回
    trylock: 20000 of 20000
```

<details><summary>提示</summary>

用 `atomic_read_acquire()` 读出 `owner`，然后 `atomic_cmpxchg_acquire(&l->next, owner, owner + 1)`。为什么 cmpxchg 成功就说明 `owner` 这期间没变？

读 `owner` 为什么也要 acquire：放锁时 release 写的是 `owner`，acquire 要和它读写**同一个字**才配得上对。只给 `next` 上的 cmpxchg 加 acquire，新的持锁者可能读到临界区里的旧数据。测试在 QEMU 上分不出这两种写法。内核的 `ticket_spin_trylock()` 把两半当一个 32 位字读写，没有这个问题。

</details>

---

## 第 5 步　读对照表

**做什么**：前四步全过后，跑一次 `env/lab test ch20/1`，再跑一次 `SMP=4 env/lab test ch20/1`。

**为什么**：正确只是起点，选锁要看代价和公平。

**动手**：看 `ms` 和 `streak`（同一个 CPU 最多连续拿到几次）。时间**只供参考，从不评分**：QEMU 里的时间受宿主机影响很大。

**你应该看到**（一次实际输出，2 个虚拟 CPU）：

```
    lock     threads  counter expected     ms   streak
    tas            2    20000    20000     39      816
    ticket         2    20000    20000     42      897
    mcs            2    20000    20000     43      174
    trylock        2    20000    20000     42       80
✓ 第 5 步：对照表（时间只供参考，不评分）
```

想一想：为什么公平的锁 `streak` 也能大于 1？（放锁的 CPU 回来排队时，别人可能还没到，例如被宿主机换下了。）

---

## 做完了？

连跑几次。对照 `solution/mylock.c`，再读内核的 `ticket_spin_lock()` 和 `mcs_spin_lock()`，找出和你写法的差别。

## 想更进一步

- 给 MCS 写 `mcs_trylock()`（一次 `cmpxchg` 就够）。
- 故意把放锁的 release 换成普通写。测试很可能照样通过（QEMU 上很少表现出乱序，未在本环境验证真机行为）。想一想这说明测试能证明什么、不能证明什么。

回到：[第 20 章](../../README.md)
