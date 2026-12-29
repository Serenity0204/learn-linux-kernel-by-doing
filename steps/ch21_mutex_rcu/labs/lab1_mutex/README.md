# Lab 21/1　自己写一个会睡的 mutex

> **你会做出**：一个由「锁字 + 等待链表」组成的 mutex：快路径、睡眠和唤醒、只许持锁者解锁、可被杀死的等待；再用 `rw_semaphore` 保护一张表，对比两者。  
> **难度**：★★★★  
> **需要先会**：[第 21 章](../../README.md) 第 3、5 节，[第 08 章](../../../ch08_waiting/README.md)的等待队列

---

## 目标

`my/mymutex.c` 和 `my/table.c` 里是空函数。写完后：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
✓ 第 2 步：拿不到锁的任务睡下去，解锁能叫醒它
✓ 第 3 步：只有持锁者能解锁
✓ 第 4 步：等待可以被 SIGKILL 打断，唤醒不会被吞掉
✓ 第 5 步：读者并行，写者独占且不会饿死
    4 readers x 25 naps of 2 ms: mutex 315 ms
    4 readers x 25 naps of 2 ms: rwsem 82 ms
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch21/1           # everything fails at first
env/lab test ch21/1 2         # steps 1 to 2
```

规则：

- 改 `my/mymutex.c` 和 `my/table.c`。结构体和接口在 `mymutex.h` 里，测试代码 `harness.c` 会看结构体成员。
- 不许用 `mutex`、`semaphore`、`completion`、`wait_event*`。等待队列用 `waiters` 链表自己做。
- 对锁字做比较交换**只用** `lkd_cmpxchg_acquire()`、`lkd_cmpxchg_release()`。它们和 `atomic_long_try_cmpxchg_*` 做的事一样，另外让测试能在最坏的时刻插进别的线程。读、写锁字的其他操作不限。

有一个测试等太久就认定线程睡死了，会先帮忙叫醒它并报 `✗`；实在叫不醒，内核会 panic，打印 `mutextest: stuck`，虚拟机退出。

---

## 第 1 步　快路径

**做什么**：写 `lkd_mutex_trylock()`，在 `lkd_mutex_lock()` 里调用它；在 `lkd_mutex_unlock()` 里释放。

**为什么**：绝大多数加锁没有竞争，这条路必须只花一次原子操作。锁字存持锁者指针，而不是 0/1，第 3 步靠它认主人。

**动手**：锁字 0 表示空闲，否则是 `(long)current`。加锁用带 acquire 的比较交换，解锁用带 release 的。这一步里 `lock()` 遇到锁被占可以先什么都不做。

**你应该看到**：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
```

---

## 第 2 步　睡下去，叫得醒

**做什么**：拿不到锁时排进 `waiters`、睡眠；解锁时唤醒队首。

**为什么**：这是整个 lab 的核心。顺序错一点，就会出现「解锁发生在睡下之前，唤醒丢了」。

**动手**：等待者用栈上的 `struct lkd_waiter`。链表用 `wait_lock` 保护。用到 `set_current_state()`、`schedule()`、`wake_up_process()`。先想清楚这三件事的先后：进链表、设任务状态、再看一次锁。`schedule()` 可能无缘无故返回，所以它得在循环里。

测试会做三件事：4 个线程抢着数数；检查等待者是否安静地睡着（反复醒来轮询的不算）；**在等待者即将睡下的那一刻解锁**。

**你应该看到**：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
✓ 第 2 步：拿不到锁的任务睡下去，解锁能叫醒它
```

<details><summary>提示</summary>

循环体：`set_current_state(TASK_UNINTERRUPTIBLE)` → 试着拿锁，成功就跳出 → `schedule()`。跳出后 `__set_current_state(TASK_RUNNING)`，再把自己从链表摘掉。解锁方：先放锁字，再拿 `wait_lock`，看链表里有没有人。

</details>

---

## 第 3 步　只有主人能解锁

**做什么**：`lkd_mutex_unlock()` 由别人调用，或锁本来就空着时，返回 `-EPERM`，锁不受影响。

**为什么**：A 加锁 B 解锁，几乎总是 bug。内核的 mutex 在调试配置下会对此报警。

**动手**：第 1 步如果用了「直接写 0」，现在要换。一次比较交换就能同时完成「检查主人」和「释放」。

**你应该看到**：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
✓ 第 2 步：拿不到锁的任务睡下去，解锁能叫醒它
✓ 第 3 步：只有持锁者能解锁
```

---

## 第 4 步　可以被杀死的等待

**做什么**：写 `lkd_mutex_lock_killable()`：等待中收到致命信号就返回 `-EINTR`。

**为什么**：等锁的进程如果完全不理 `kill -9`，一个卡住的设备就能攒出一堆杀不掉的进程。而放弃等待有个陷阱：解锁者的唤醒可能正好发给了要放弃的你。

**动手**：任务状态换成 `TASK_KILLABLE`，用 `signal_pending_state(state, current)` 判断。放弃时要把自己摘出链表，并想一想：队列里的下一个人怎么知道锁空了？

**你应该看到**：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
✓ 第 2 步：拿不到锁的任务睡下去，解锁能叫醒它
✓ 第 3 步：只有持锁者能解锁
✓ 第 4 步：等待可以被 SIGKILL 打断，唤醒不会被吞掉
```

<details><summary>提示</summary>

因信号退出时，如果链表里还有人，替自己把唤醒转交给新的队首。多叫一次没有害处，因为被叫醒的人会重新看锁。

</details>

---

## 第 5 步　读者并行：rwsem

**做什么**：在 `my/table.c` 里用 `t->sem` 保护两个总应该相等的数：读者可以同时进，写者独占。

**为什么**：mutex 让读者也排队。读多写少、读里要睡时，rwsem 更合适。同时看它怎样不让写者饿死。

**动手**：`down_read`/`up_read`、`down_write`/`up_write`。测试会检查：两个读者能同时在里面；有读者时写者进不去；写者排队后，**新来的读者**进不去；没有读者看到只改了一半的表。最后打印耗时对比（不评分）。

**你应该看到**：

```
✓ 第 1 步：锁空着时，trylock 和 lock 走快路径
✓ 第 2 步：拿不到锁的任务睡下去，解锁能叫醒它
✓ 第 3 步：只有持锁者能解锁
✓ 第 4 步：等待可以被 SIGKILL 打断，唤醒不会被吞掉
✓ 第 5 步：读者并行，写者独占且不会饿死
    4 readers x 25 naps of 2 ms: mutex 315 ms
    4 readers x 25 naps of 2 ms: rwsem 82 ms
```

---

## 做完了？

- `env/lab test ch21/1` 全部 `✓`。
- 在调试内核上再跑一次：先 `env/build-kernel.sh debug`，再 `CONFIG=debug env/lab test ch21/1`，应当没有任何内核报告。
- 能说出：为什么要先设状态再看锁？为什么唤醒队首就够了？

## 想更进一步

- 现在新来的任务可以一直插队。加一个「队首被插队后交接」的机制（对照内核的 `HANDOFF`）。
- 加乐观自旋：持锁者的 `on_cpu` 为 1 时先转一会儿。想一想：凭什么保证读 `owner->on_cpu` 时那个 `task_struct` 还没被释放？

回到：[第 21 章](../../README.md)
