# Lab 08/3　内核线程和 completion

> **你会做出**：一个内核线程 `lkd_worker` 处理请求，每个请求用一个 completion 通知结果；能超时、能被信号打断，线程能随时停止和重启。  
> **难度**：★★★  
> **需要先会**：[Lab 08/1](../lab1_pipe/README.md)、[第 08 章](../../README.md)第 4 节和第 8 节

## 目标

很多驱动是这个结构：用户提交一个任务，另一个执行者（内核线程、硬件中断）做完后通知他。这里执行者是线程，“任务”是算一个平方，但要花指定的时间。难的不是算，是这些时刻：提交者不想等了、线程要停了、模块要卸载了。

做完之后：

```
# insmod worker_drv.ko
# ps | grep "[l]kd_worker"
   63 root     [lkd_worker]
```

```
✓ 第 1 步：内核线程：启动、睡眠、kthread_stop
✓ 第 2 步：每个请求一个 completion
✓ 第 3 步：超时、信号和请求的生命周期
✓ 第 4 步：停止和重新启动线程，卸载时还有请求
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch08/3 1     # fails for now
```

**你只改 `my/worker_drv.c`。** `worker.h` 定义了 4 个 ioctl，测试程序也用它：

| ioctl | 含义 |
|---|---|
| `WORK_SUBMIT` | 给出 `input`、`work_ms`（任务耗时）、`timeout_ms`（最多等多久，0 为不限），返回 `result = input * input` |
| `WORK_STOP` / `WORK_START` | 停掉、重新启动线程 |
| `WORK_STAT` | `queued`（排队中）、`busy`（线程手上有没有任务）、`live`（分配了还没释放的请求数） |

起始代码里 `WORK_STAT` 已经写好，它读的 `queued`、`busy`、`live` 由你维护。测试靠它们知道“现在线程正忙”，而不是靠睡一会儿碰运气。

---

## 第 1 步　启动和停止一个线程

**做什么**：模块加载时启动名为 `lkd_worker` 的线程，没事做时睡着；卸载时停掉它。

**为什么**：内核线程不会自己消失。模块卸载了线程还在，它接下来执行的就是已经释放的代码。

**动手**：

- `kthread_run(fn, data, "lkd_worker")` 创建并叫醒线程，失败时返回错误指针。要在 `misc_register()` 之前：设备一出现就可能有人用。
- 线程函数是一个循环：`while (!kthread_should_stop())`。里面用 `wait_event_idle()` 睡在一个等待队列上（它让任务进 `TASK_IDLE`：不理信号，`ps` 显示 I，也不算进系统负载，见第 3 节的表），条件是“该停了，或有活干”（现在还没有活）。
- `kthread_stop(t)` 做三件事：设置停止标志、叫醒线程、等它退出。
- **条件里一定要有 `kthread_should_stop()`。** 这样停止和睡觉不会错开：`wait_event` 先登记到队列、设好状态，再检查条件（第 4.1 节）。自己写“检查标志，然后 `schedule()`”，停止的叫醒可能正好落在两者之间。
- 线程函数只在 `kthread_should_stop()` 为真后返回。线程自己提前退出后再对它 `kthread_stop()`，可能访问到已经释放的 `task_struct`。

**你应该看到**：

```
✓ 第 1 步：内核线程：启动、睡眠、kthread_stop
```

---

## 第 2 步　提交请求，等它完成

**做什么**：实现 `WORK_SUBMIT`（先不管 `timeout_ms`）：分配一个请求，挂到队列上，叫醒线程，等它做完；线程按顺序一个个处理。

**为什么**：每个提交者要等的是**自己那一个**请求。给每个请求放一个 completion，线程 `complete()` 谁，谁醒，不会一叫叫醒一群。

**动手**：

- `struct request` 里加 `struct completion done`，用 `init_completion()` 初始化（动态分配的对象不能用 `DECLARE_COMPLETION_ONSTACK`）。
- 队列用链表加锁。取请求时拿锁摘下第一个，放锁后再干活。
- 线程里“干活”这样写：`wait_event_idle_timeout(wq, kthread_should_stop(), msecs_to_jiffies(req->work_ms))`。不要用 `msleep()`，原因第 4 步会看到。
- 干完：写 `result`、`status`，然后 `complete(&req->done)`。`complete()` 之后提交者随时可能释放请求，**线程不能再碰它**。
- 提交者用 `wait_for_completion()` 等，拿走结果后释放请求。
- 维护 `queued`、`busy`、`live`。

**你应该看到**：

```
✓ 第 2 步：每个请求一个 completion
```

---

## 第 3 步　不想等了

**做什么**：`timeout_ms` 不为 0 时最多等这么久，超时返回 `-ETIMEDOUT`；收到信号时返回 `-ERESTARTSYS`。

**为什么**：提交者提前走了，请求却还在队列里或线程手上。这时谁释放它？提交者释放，线程之后就写进了已释放的内存；谁都不释放，就是内存泄漏。

**答案是引用计数**：请求有两个持有者，提交者和队列（后来是线程）。各拿一个引用，各自用完各自放，最后放手的那个释放内存。内核现成的类型是 `struct kref`：

| 调用 | 作用 |
|---|---|
| `kref_init(&r->ref)` | 计数设为 1（提交者的） |
| `kref_get(&r->ref)` | 加 1（入队前，给队列的） |
| `kref_put(&r->ref, release)` | 减 1；减到 0 时调用 `release(ref)`，在那里 `kfree` |

**动手**：

- `wait_for_completion_interruptible_timeout()` 返回值有三种：负数是被信号打断，0 是超时，正数是等到了。**两种失败都不要读 `result`。**
- 不限时用 `wait_for_completion_interruptible()`，返回 0 或负的错误码。
- 超时后不要转成“死等到做完”：提交者要马上返回。

**你应该看到**：

```
✓ 第 3 步：超时、信号和请求的生命周期
```

测试用几秒长的任务占住线程，让后面的请求超时、被 `SIGUSR1` 打断、被 `SIGKILL` 杀掉，最后检查 `live` 回到 0。

<details><summary>提示：被信号打断后重新提交</summary>

返回 `-ERESTARTSYS` 时，如果信号处理函数带 `SA_RESTART`，内核会重新执行这次 `ioctl`，也就是**再提交一个新请求**。对“算平方”无所谓；对“发一次货”就不行了，那种驱动要记住请求已经提交，或者返回 `-EINTR` 让用户决定。

</details>

---

## 第 4 步　停止、重启和卸载

**做什么**：实现 `WORK_STOP` 和 `WORK_START`。停止时，正在做的和排队的请求都让提交者拿到 `-ESHUTDOWN`；停着的时候提交，立刻返回 `-ESHUTDOWN`。

**为什么**：`kthread_stop()` 只停线程，不管队列。排队的提交者在等一个永远不会来的 `complete()`。

停止分三步，顺序不能换：

1. **关门**：在队列锁里设 `accepting = false`。提交时在同一把锁里检查它再入队，这样不会有请求在清理之后才溜进来。
2. **停线程**：`kthread_stop()`。它返回时线程已经不在。
3. **清队列**：剩下的请求逐个设 `status`、`complete()`、放掉队列的引用。放在调用者这边做：线程可能还没运行过就被停掉，它的函数一次都不会执行。

**动手**：

- 两个 ioctl 可能同时来，用另一把 `mutex` 保护“启动和停止”。`WORK_STOP` 两次、`WORK_START` 两次都要没事。
- 线程干活时被停止，把那个请求的状态设成 `-ESHUTDOWN`。这里就看出为什么用带条件的超时等待：`kthread_stop()` 叫醒线程后条件为真，立刻结束；`msleep()` 被叫醒后会接着睡满。
- `module_exit` 里也走同一个停止函数。超时走掉的提交者留下的请求，在这里释放。
- 卸载时会不会还有人睡在 `ioctl` 里？不会：设备还开着时，`.owner = THIS_MODULE` 让 `rmmod` 失败。

**你应该看到**：

```
✓ 第 4 步：停止和重新启动线程，卸载时还有请求
```

建议再用 debug 内核跑一遍（先 `env/build-kernel.sh debug`，再 `CONFIG=debug env/lab test ch08/3`），释放后使用会由 KASAN 报出来。

<details><summary>提示：这几种失败是什么意思</summary>

- `WORK_STOP took … ms`：线程睡着时 `kthread_stop()` 叫不动它，多半用了 `msleep()`。
- `超过 60 秒没结束`：有提交者没人叫醒。清队列了吗？停着时提交是否还入了队？
- `requests were never freed`：某条路径少了一次 `kref_put()`。

</details>

---

## 做完了？

`env/lab test ch08/3` 四行全是 `✓`。对照 `solution/worker_drv.c`，数一数 `request_put()` 在哪几处被调用，每处放的是谁的引用。

## 想更进一步

- 超时的请求如果还没被线程拿走，让提交者自己把它从队列摘掉。摘和取之间的竞争怎么解决？
- 开两个工作线程。`busy` 和停止流程要改哪里？
- 内核里现成的“排队交给线程做”是 workqueue（[第 23 章](../../../ch23_bottom_half/README.md)）。想想它帮你省掉了本 lab 的哪些代码，哪些仍然要自己写。

回到：[第 08 章](../../README.md)
