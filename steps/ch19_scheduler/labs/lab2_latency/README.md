# Lab 19/2　唤醒延迟与实时

> **你会做出**：一个量“该醒的时刻到真正运行”的小程序，比较 `SCHED_OTHER` 和 `SCHED_FIFO`；一次必然发生的优先级反转，在用户态和内核里各修一次。  
> **难度**：★★★  
> **需要先会**：[第 19 章](../../README.md)、[第 21 章](../../../ch21_mutex_rcu/README.md)第 6 节

---

## 目标

做完之后，全部测试是这样的（时间来自 QEMU 模拟器，只看相对大小）：

```
✓ 第 1 步：周期性睡眠，量出醒来晚了多少
    mode=other policy=0 hogs=0 p50_us=534 p90_us=684 max_us=1919 avg_wait_us=4
✓ 第 2 步：有 4 个忙进程时，SCHED_FIFO 排队时间短得多
    mode=other policy=0 hogs=4 p50_us=409 p90_us=4008 max_us=5039 avg_wait_us=1087
    mode=fifo policy=1 hogs=4 p50_us=326 p90_us=412 max_us=920 avg_wait_us=9
✓ 第 3 步：复现优先级反转
    mode=plain H waited 357 ms; order: L_lock H_wants M_done L_unlock H_lock
✓ 第 4 步：优先级继承：H 不再等 M
    mode=pi H waited 52 ms; order: L_lock H_wants L_unlock H_lock M_done
✓ 第 5 步：内核里：rt_mutex
    order: L_lock H_wants L_unlock H_lock M_done
```

---

## 准备

虚拟机默认 2 个 CPU，实验都在 CPU 1 上做。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch19/2 1     # fails for now
```

改 `my/user/wakelat.c`（第 1、2 步）、`my/user/inversion.c`（第 3、4 步）和 `my/invlab.c`（第 5 步）。

---

## 第 1 步　量唤醒延迟

**做什么**：每 7 ms 该醒一次，记下实际开始运行比预定时刻晚了多少，共 300 次。

**为什么**：这是实时性最常用的量法（`cyclictest` 就这么干）。

**动手**：`TODO(1)`，`measure()`。用 `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)` 睡到一个**绝对**时刻，醒来读 `clock_gettime()`，差值（纳秒）存进 `late[i]`。下一个时刻在上一个时刻上加周期，注意 `tv_nsec` 进位。为什么不用相对睡眠 `usleep(7000)`？

**你应该看到**：`✓ 第 1 步：周期性睡眠，量出醒来晚了多少`，下面一行 `p50_us` 通常几百微秒（模拟器上的定时器中断和切换本身就慢）。

---

## 第 2 步　换成 SCHED_FIFO

**做什么**：`fifo` 模式下把测量线程设为 `SCHED_FIFO`、优先级 50，同一 CPU 上有 4 个普通忙进程。

**为什么**：普通任务醒来不一定马上抢到 CPU：当前任务还在保护期、或还没到下一个抢占时机。实时任务一醒就顶掉任何普通任务。

**动手**：`TODO(2)`，`use_fifo()`：`sched_setscheduler()`。想想它为什么要放在 `fork()` 忙进程**之后**。

**你应该看到**：

```
✓ 第 2 步：有 4 个忙进程时，SCHED_FIFO 排队时间短得多
    mode=other policy=0 hogs=4 p50_us=409 p90_us=4008 max_us=5039 avg_wait_us=1087
    mode=fifo policy=1 hogs=4 p50_us=326 p90_us=412 max_us=920 avg_wait_us=9
```

测试比的是 `avg_wait_us`：`/proc/thread-self/schedstat` 里记的“在运行队列上等了多久”除以上 CPU 的次数，是内核的账，不含定时器本身的误差。`p50` 两者差不多，尾部（`p90`、`max`）和平均排队时间才拉开。实时调度买的是**确定性**。

<details><summary>提示</summary>

如果忙进程也成了 FIFO，同优先级的 FIFO 之间不分时，测量线程要等到对方让出，也就是等不到。

</details>

---

## 第 3 步　复现优先级反转

**做什么**：三个 `SCHED_FIFO` 线程绑在 CPU 1：L（10）拿锁后用 50 ms CPU，H（30）要这把锁，M（20）只用 300 ms CPU。

**为什么**：反转要三个条件凑在一起。靠 `sleep` 碰运气复现不稳，这里用优先级把顺序定死。

**动手**：`TODO(3)`，两处。
- `start_rt()`：用 `pthread_attr_t` 指定策略、优先级和 CPU。别忘了 `PTHREAD_EXPLICIT_SCHED`。
- `run_threads()`：主线程自己绑到 CPU 1、设为 FIFO 40（导演）；起 L，`sem_wait(&l_has_lock)`；然后起 H 和 M，最后 `pthread_join` 三个。

想清楚：导演睡下之前，H 和 M 为什么一步也跑不了？

**你应该看到**：

```
✓ 第 3 步：复现优先级反转
    mode=plain H waited 357 ms; order: L_lock H_wants M_done L_unlock H_lock
```

H 排在 M 后面，而 M 根本不碰锁。

---

## 第 4 步　PI mutex

**做什么**：`pi` 模式下用带优先级继承的 mutex。

**为什么**：让 L 在持锁期间有 H 的优先级，M 就抢不走它。

**动手**：`TODO(4)`，`init_lock()`：`pthread_mutexattr_setprotocol()`。

**你应该看到**：

```
✓ 第 4 步：优先级继承：H 不再等 M
    mode=pi H waited 52 ms; order: L_lock H_wants L_unlock H_lock M_done
```

H 只等 L 的临界区。想亲眼看继承，在 `env/lab shell ch19/2` 里：

```bash
cd /sys/kernel/tracing; echo 1 > events/sched/sched_pi_setprio/enable; /mnt/user/inversion pi; cat trace
```

能看到 L 的 `oldprio=89 newprio=69`，放锁时反过来。

---

## 第 5 步　内核里的同一件事

**做什么**：`invlab.ko` 用三个内核线程演同一出戏，锁是普通 `struct mutex`。换成有优先级继承的锁。

**为什么**：内核的 `mutex` 没有继承（非 `PREEMPT_RT`）。实时内核线程和普通驱动代码抢锁时就可能反转。

**动手**：`TODO(5)`。需要 `linux/rtmutex.h`：`struct rt_mutex`、`rt_mutex_init()`、`rt_mutex_lock()`、`rt_mutex_unlock()`。只改锁。`echo 1 > /sys/kernel/debug/invlab/run` 跑一次，`cat result` 看顺序。

**你应该看到**：没改时是

```
✗ 第 5 步：内核里：rt_mutex
    expected H to get the lock before M is done, order: L_lock H_wants M_done L_unlock H_lock
```

改后是 `✓ 第 5 步：内核里：rt_mutex`。

---

## 做完了？

用调试内核（lockdep）再跑：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch19/2`。参考答案在 `solution/`。

## 想更进一步

- 在 `wakelat` 里加一个模式：保持 `SCHED_OTHER`，用 `sched_setattr()` 把 `sched_runtime` 设成 100 µs。和默认值比几次（本书没量出稳定的差别，你可以试不同的忙进程数）。
- 把 `M` 换成 `SCHED_OTHER` 任务，反转还会发生吗？先推理再试。
- 让 L 在持 A 时等 B，B 被更低的任务拿着，看优先级沿链传下去。

回到：[第 19 章](../../README.md)
