# Lab 19/1　优先级、绑核和 per-CPU

> **你会做出**：一个用户态程序，把几个忙进程绑在同一个 CPU 上，量出各自按 nice 分到的份额；一个内核模块，用 per-CPU 计数器，先丢计数、再修好。  
> **难度**：★★  
> **需要先会**：[Lab 06/1](../../../ch06_modules/labs/lab1_stats/README.md)、[第 19 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的（数字来自 QEMU 模拟器）：

```
✓ 第 1 步：两个子进程都只能在 CPU 1 上运行
✓ 第 2 步：CPU 份额符合 nice 的权重
    child=0 nice=0 allowed=1 cpu_ms=2257 share=75.3
    child=1 nice=5 allowed=1 cpu_ms=739 share=24.7
    child=0 nice=-5 allowed=1 cpu_ms=2255 share=75.2
    child=1 nice=0 allowed=1 cpu_ms=745 share=24.8
✓ 第 3 步：per-CPU 计数器：每个 CPU 记自己的账
    cpu0 5000
    cpu1 5000
    total 10000
    expected 10000
✓ 第 4 步：同一个 CPU 上两个线程也不丢计数
    cpu0 10000
    cpu1 10000
    total 20000
    expected 20000
```

---

## 准备

虚拟机默认 2 个 CPU。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch19/1 1     # fails for now
```

改 `my/user/cpushare.c`（第 1、2 步）和 `my/pcpulab.c`（第 3、4 步）。用法是 `cpushare <秒数> <nice> <nice> ...`：每个 nice 值起一个忙进程，一起开始，结束后报告各自用掉的 CPU 时间。管道同步和计时已经写好。

---

## 第 1 步　绑核

**做什么**：让每个子进程只能在 CPU 1 上运行。

**为什么**：份额只有在“抢同一个 CPU”时才看得出来。两个进程分在两个 CPU 上，各拿 100%，nice 毫无作用。

**动手**：`TODO(1)`，`pin_to()`。用到 `cpu_set_t`、`CPU_ZERO`、`CPU_SET`、`sched_setaffinity()`（pid 填 0 表示自己）。失败要报错退出。

**你应该看到**：`✓ 第 1 步：两个子进程都只能在 CPU 1 上运行`。起始代码是：

```
✗ 第 1 步：两个子进程都只能在 CPU 1 上运行
    expected allowed=1, got allowed=0,1
```

在 `env/lab shell ch19/1` 里还可以看 `grep Cpus_allowed_list /proc/self/status`，或用 `taskset` 包着任意命令。

---

## 第 2 步　nice 和份额

**做什么**：给子进程设上指定的 nice 值。

**为什么**：验证第 19 章的权重表。nice 0 对 5 应当是 1024 : 335。

**动手**：`TODO(2)`，`set_nice()`，一个系统调用：`setpriority()`。跑之前先手算 `cpushare 3 -5 0` 会输出什么。

**你应该看到**：`✓ 第 2 步：CPU 份额符合 nice 的权重`，以及上面“目标”里那四行。测试接受 67%–83%，模拟器上实测和理论值相差不到一个百分点。没做时两边都是 50% 左右。

<details><summary>提示</summary>

负的 nice 需要特权（虚拟机里你是 root）。在自己机器上试会得到 `Permission denied`。

</details>

---

## 第 3 步　per-CPU 计数器

**做什么**：模块在每个 CPU 上起若干内核线程，每个线程调 5000 次 `count_one()`。你给每个 CPU 一个计数器，并能读出和清零。

**为什么**：每个 CPU 各记各的，不需要锁，也不会让缓存行在 CPU 之间来回跑。

**动手**：`my/pcpulab.c` 的 `TODO(3)`：`DEFINE_PER_CPU()` 声明；`count_one()` 里对**本 CPU** 那一份调 `slow_increment()`（先用最直接的 `raw_cpu_ptr()`）；`reset_counts()` 和 `read_count()` 用 `for_each_possible_cpu` 和 `per_cpu()`。

`slow_increment()` 代表任何“读出、算一会儿、写回”的更新。

**你应该看到**：

```
✓ 第 3 步：per-CPU 计数器：每个 CPU 记自己的账
    cpu0 5000
    cpu1 5000
    total 10000
    expected 10000
```

这时每个 CPU 只有一个线程。接着看第 4 步怎么翻车。

---

## 第 4 步　谁在同一个 CPU 上改

**做什么**：测试改成每个 CPU **两个**线程。先照上一步的写法跑，看结果，再修 `count_one()`。

**为什么**：per-CPU 只挡住了别的 CPU，挡不住本 CPU 上的另一个任务。

**动手**：`TODO(4)`。没修时是这样的（每次丢多少不固定）：

```
✗ 第 4 步：同一个 CPU 上两个线程也不丢计数
    two threads per CPU: increments were lost
    cpu0 5196
    cpu1 5000
    total 10196
    expected 20000
```

想清楚：线程在 `udelay()` 里被抢占后，另一个线程读到的是什么？恢复后它写回的又是什么？然后让这段更新不能被抢占。

**你应该看到**：`✓ 第 4 步：同一个 CPU 上两个线程也不丢计数`。

<details><summary>提示</summary>

`get_cpu_ptr()` 关抢占并返回本 CPU 那一份的地址，`put_cpu_ptr()` 开抢占。中间不能睡眠。换成 `atomic_t` 全局变量也能让总数对，但那就不是 per-CPU 了；换成 mutex 则每个 CPU 多一把要管的锁。

</details>

---

## 做完了？

用调试内核再跑：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch19/1`。参考答案在 `solution/`。

## 想更进一步

- 把一个子进程的 nice 设成 19 对另一个 0，手算份额后验证。
- 用 `this_cpu_inc()` 写一个不带 `udelay` 的版本，想想它为什么不用关抢占。
- 在 `env/lab shell ch19/1` 里读忙进程的 `/proc/<pid>/sched`，对比 `se.sum_exec_runtime` 和 `se.vruntime`。

回到：[第 19 章](../../README.md)
