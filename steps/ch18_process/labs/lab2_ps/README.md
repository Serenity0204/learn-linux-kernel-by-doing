# Lab 18/2　内核线程和内核里的 ps

> **你会做出**：一个模块，起三个状态不同的内核线程，并提供 `/proc/lkd_ps`（进程列表）和 `/proc/lkd_cmd`（命令行）。  
> **难度**：★★★  
> **需要先会**：[Lab 07/2](../../../ch07_chardev/labs/lab2_seqfile/README.md)（`seq_file`）、[Lab 08/3](../../../ch08_waiting/labs/lab3_worker/README.md)（内核线程）、[第 21 章](../../../ch21_mutex_rcu/README.md)（RCU）

---

## 目标

遍历任务链表只要三行，难在每个字段在什么条件下才能碰。做完之后：

```
✓ 第 1 步：三个内核线程和它们的状态
✓ 第 2 步：/proc/lkd_ps：在 RCU 下遍历进程
✓ 第 3 步：内存一列：task_lock 和退出了的主线程
✓ 第 4 步：/proc/lkd_cmd：要睡眠时改用引用计数
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch18/2 1     # fails for now
```

**你只改 `my/ps_drv.c`。** 起始代码能编译、能加载，有两个空的 `/proc` 文件。`user/pstest.c` 是测试用的程序，不用改。

---

## 第 1 步　三个内核线程

**做什么**：起三个线程 `lkd_s`、`lkd_d`、`lkd_i`，分别睡在 `TASK_INTERRUPTIBLE`、`TASK_UNINTERRUPTIBLE`、`TASK_IDLE`，卸载模块时停掉。

**为什么**：`ps` 里的 `S`、`D`、`I` 就是这三个值。内核线程闲着时该用哪个，看完就清楚。

**动手**：`TODO(1)`。三个线程共用一个函数，状态从 `data` 传进去。循环里**先**设状态，**再**查 `kthread_should_stop()`，然后 `schedule()`；反过来写，停止请求可能正好落在两步之间而丢掉。退出循环后把状态设回 `TASK_RUNNING`。起到一半失败时，已经起来的要停掉。

**你应该看到**：`✓ 第 1 步`。在 `env/lab shell ch18/2` 里（PID 会不同）：

```
# insmod ps_drv.ko; grep lkd_ /proc/lkd_ps
   68     2 S   1       0 [lkd_s]
   69     2 D   1       0 [lkd_d]
   70     2 I   1       0 [lkd_i]
```

（上面是做完第 2 步以后的样子；只做第 1 步时看 `/proc/PID/status`。）父进程都是 2，也就是 `kthreadd`。

---

## 第 2 步　/proc/lkd_ps

**做什么**：每个进程一行：PID、父进程号、状态字母、线程数、RSS、名字。RSS 这一步先填 0。

**为什么**：这是在内核里遍历进程的标准写法。

**动手**：`TODO(2)`。`rcu_read_lock()` 加 `for_each_process()`。要用的函数：`task_pid_nr()`、`task_ppid_nr()`、`task_state_to_char()`、`get_nr_threads()`、`get_task_comm()`。名字两边要不要加 `[]` 看 `PF_KTHREAD`。读侧里能调 `seq_printf()`，它不睡。

**你应该看到**：`✓ 第 2 步`。下面是 `head -3 /proc/lkd_ps`（RSS 一列做完第 3 步才有值，这一步是 0）：

```
  PID  PPID S THR     RSS NAME
    1     0 S   1    1252 init
    2     0 S   1       0 [kthreadd]
```

<details><summary>提示</summary>

格式是 `"%5d %5d %c %3d %7lu %s%s%s\n"`。不要读 `p->state`：没有这个字段了。

</details>

---

## 第 3 步　内存一列

**做什么**：填上 RSS（KiB）。主线程已经退出、其他线程还在跑的进程也要对。

**为什么**：`p->mm` 随时可能因为任务退出变成 `NULL`。而“进程的内存”并不总挂在组长身上。

**动手**：`TODO(3)`。内核线程直接是 0。对用户进程，用 `for_each_thread()` 找到第一个 `t->mm` 不为空的线程，读和用都要在 `task_lock(t)` 里。`get_mm_rss()` 给的是页数，`<< (PAGE_SHIFT - 10)` 换成 KiB。它读的是每 CPU 计数器的近似值，和 `/proc/PID/status` 可能差几页到几十页。

**你应该看到**：`✓ 第 3 步`。只看组长的 `mm` 时是这样：

```
✗ 第 3 步：内存一列：task_lock 和退出了的主线程
    pid 540 has 8 MiB in memory and two live threads: RSS 0 KiB, expected at least 8000
```

---

## 第 4 步　/proc/lkd_cmd

**做什么**：每个进程一行 PID 和命令行；没有命令行的打印 `[名字]`。

**为什么**：命令行在那个进程的用户内存里，读它可能缺页、要拿 `mmap_lock`，会睡。第 2 步的写法在这里不能用。

**动手**：`TODO(4)`，分两遍。
1. 在 RCU 读侧里走一遍，对每个任务 `get_task_struct()`，存进数组（`kvmalloc_array()` 要在读侧**外面**分配；上限取 1024 即可）。
2. 出了读侧逐个处理，处理完 `put_task_struct()`。用 `get_task_mm()` 拿 `mm`（内核线程和已退出的得到 `NULL`），在 `mm->arg_lock` 下读 `arg_start`、`arg_end`，用 `access_process_vm()` 读出来，`mmput()`。参数之间是 `\0`，换成空格。

先别急着照做，试一次错的：在读侧里直接调 `access_process_vm()`，然后 `cat /proc/lkd_cmd; dmesg`。

```
BUG: sleeping function called from invalid context at kernel/locking/rwsem.c:1559
in_atomic(): 0, irqs_disabled(): 0, non_block: 0, pid: 70, name: cat
preempt_count: 0, expected: 0
RCU nest depth: 1, expected: 0
```

`cat` 仍然有输出。本书的内核开着 `CONFIG_DEBUG_ATOMIC_SLEEP` 才会报；很多发行版内核不开，这种 bug 就一直潜伏着。

**你应该看到**：`✓ 第 4 步`。

```
# /bin/sleep 100 &
# grep -E 'sleep|kthreadd' /proc/lkd_cmd
    2 [kthreadd]
   73 /bin/sleep 100
   74 grep -E sleep|kthreadd /proc/lkd_cmd
```

<details><summary>提示</summary>

不能在第一遍里放下 `rcu_read_lock()`、处理完再拿回来接着走 `for_each_process`：引用保住了 `task_struct`，它若已退出、从链表摘下，它的 `next` 指向的节点可能早被释放。所以先把指针全收齐。

</details>

---

## 做完了？

用调试内核（KASAN、lockdep）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch18/2`。

但要知道测试看不见什么：漏掉 `rcu_read_lock()`、`task_lock()` 或 `get_task_struct()`，测试照样全过，调试内核也一样（我们把这三处一起删掉试过）。它们只在很窄的时间窗口里出事，要自己对照第 14 节和参考答案检查。在读侧里睡眠则能查出来。

## 想更进一步

- `insmod` 之后等四分钟左右（检测器每 120 秒查一次，第一次只记账），看 `dmesg` 和 `/proc/loadavg`。hung task 检测器报了哪个线程？另外两个为什么不报？

  ```
  INFO: task lkd_d:70 blocked for more than 120 seconds.
  ```

- 加一个 `/proc/lkd_threads`，用 `for_each_process_thread()` 列出所有线程。
- 不用固定的 1024：先数一遍，分配，再走一遍。两遍之间进程变多了怎么办？

回到：[第 18 章](../../README.md)
