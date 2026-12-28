# Lab 08/1　让 /dev/pipe0 会等人

> **你会做出**：两根 64 字节的小管道 `/dev/pipe0`、`/dev/pipe1`，空了让读者睡，满了让写者睡，支持 `poll`、`epoll` 和 `SIGIO`。  
> **难度**：★★★  
> **需要先会**：[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 08 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：O_NONBLOCK：空和满都返回 EAGAIN
✓ 第 2 步：阻塞的 read：睡下、被唤醒、两个读者
✓ 第 3 步：阻塞的 write：4 个写者 4 个读者
    4 writers, 4 readers: 131072 bytes, checksum 8716288
✓ 第 4 步：信号打断睡眠：EINTR、重启、SIGKILL
✓ 第 5 步：poll 与 epoll
✓ 第 6 步：异步通知：SIGIO
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch08/1 1     # fails for now
```

**你只改 `my/pipe_drv.c`。** 起始代码是一个完整、能用、但从不等待的 FIFO：两个设备，加了锁，读写都正确。`struct pipe_dev` 里放着一个设备的全部东西。

步骤是叠加的：某一步失败，后面的就不跑了。每个测试都有超时，不会把你的终端卡死。

---

## 第 1 步　O_NONBLOCK

**做什么**：打开时带了 `O_NONBLOCK`：空的时候 `read` 返回 `-EAGAIN`，满的时候 `write` 返回 `-EAGAIN`。

**为什么**：先定好「不肯睡的人」得到什么。之后两步的睡眠，都加在这个判断的后面。

**动手**：在 `TODO(1)` 处检查 `kfifo_is_empty()` / `kfifo_is_full()` 和 `file->f_flags`。注意你这时拿着锁。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：O_NONBLOCK：空和满都返回 EAGAIN
    read of an empty pipe: expected EAGAIN, got 0
```

改对后第一行变成 ✓。

<details><summary>提示</summary>

每条返回路径都要先解锁。可以直接写成第 5 节那种 `while` 的雏形。

</details>

---

## 第 2 步　阻塞的 read

**做什么**：没带 `O_NONBLOCK` 时，空管道的读者睡下；写者放入数据后叫醒它。

**为什么**：这是本章的核心。测试还会放两个读者、只写一条消息：一个返回，另一个必须继续睡。

**动手**：

- `struct pipe_dev` 加 `wait_queue_head_t`，在 `pipe_init()` 里 `init_waitqueue_head()`，要在 `misc_register()` 之前。
- `TODO(2)`：用 `wait_event_interruptible()`。想清楚锁：睡前怎样，醒后怎样。
- 在 `write` 成功后唤醒读者。
- 需要 `<linux/wait.h>`。

**你应该看到**：

```
✓ 第 2 步：阻塞的 read：睡下、被唤醒、两个读者
```

<details><summary>提示</summary>

- `the reader ... returned instead of sleeping`：你还是返回了 0 或错误。
- `the sleeping reader was not woken up`：没唤醒，或唤醒了另一个队列。
- `timed out after 15 s`：很可能抱着锁睡了。
- 「醒后重查」写错时，这一步**不一定**抓得到，因为要看时机。对照第 5 节检查你的循环。

</details>

---

## 第 3 步　阻塞的 write

**做什么**：管道满时写者睡下，读者腾出空间后叫醒它。写进一部分也算成功（短写）。

**为什么**：读写对称。4 个写者和 4 个读者同时跑，任何丢失的唤醒或多读的空数据都会露出来。

**动手**：`TODO(3)`，再加一个队列。`read` 拿走数据后唤醒写者。做完后 `-ENOSPC` 应该不会再出现。

**你应该看到**：

```
✓ 第 3 步：阻塞的 write：4 个写者 4 个读者
    4 writers, 4 readers: 131072 bytes, checksum 8716288
```

<details><summary>提示</summary>

- `a blocking read returned 0`：醒来后没有在锁里重查。
- `stuck or wrong: ... bytes arrived`：某一边忘了唤醒另一边。

</details>

---

## 第 4 步　信号

**做什么**：睡着的读者和写者收到信号要出来。

**为什么**：测试分三种：没有 `SA_RESTART`，应得到 `EINTR`；有 `SA_RESTART`，处理完信号继续睡，之后正常拿到数据；`SIGKILL` 立刻结束进程。

**动手**：检查 `wait_event_interruptible()` 和 `mutex_lock_interruptible()` 的返回值。第 2、3 步写对了的话，这一步直接通过；那就故意把返回值改成 `return 0`，看测试怎么说。

**你应该看到**：

```
✓ 第 4 步：信号打断睡眠：EINTR、重启、SIGKILL
```

<details><summary>提示</summary>

驱动只返回一个值就够了，`EINTR` 和重启由内核决定。见第 4.4 节。

</details>

---

## 第 5 步　poll

**做什么**：实现 `.poll`。

**为什么**：测试用 `poll` 查状态、让子进程睡在 `POLLIN` 和 `POLLOUT` 上，再用 `epoll` 同时盯两个设备。

**动手**：`TODO(5)`。返回类型是 `__poll_t`；用 `poll_wait()` 和 `EPOLLIN`、`EPOLLRDNORM`、`EPOLLOUT`、`EPOLLWRNORM`。需要 `<linux/poll.h>`。

**你应该看到**：

```
✓ 第 5 步：poll 与 epoll
```

<details><summary>提示</summary>

- `expected only POLLOUT, got 0x5`：没有 `.poll` 时，内核认为永远可读可写。
- `poller waiting for POLLOUT was not woken up`：有一个队列没登记。

</details>

---

## 第 6 步　SIGIO

**做什么**：支持 `O_ASYNC`：有新数据发 `POLL_IN`，有空位发 `POLL_OUT`。

**为什么**：第三种通知方式。测试先屏蔽 `SIGIO`，再用 `sigtimedwait()` 收，结果不靠运气。

**动手**：`TODO(6)`：结构体里加 `struct fasync_struct *`，实现 `.fasync`（`fasync_helper()`），在读写成功后调 `kill_fasync()`。

**你应该看到**：

```
✓ 第 6 步：异步通知：SIGIO
```

<details><summary>提示</summary>

- `O_ASYNC did not stick`：`.fasync` 没填进 `file_operations`。内核不报错，只是什么都不发生。
- `after read: expected SIGIO with POLLOUT`：只做了一个方向。

</details>

---

## 做完了？

```bash
env/lab test ch08/1
env/lab test ch08/1       # once more: timing differs between runs
$LKD_WORK/linux/scripts/checkpatch.pl --no-tree --strict -f steps/ch08_waiting/labs/lab1_pipe/my/pipe_drv.c
```

进 `env/lab shell ch08/1` 玩一下：`cat /dev/pipe0 &`，再 `echo hi > /dev/pipe0`。然后和 `solution/` 对照。

## 想更进一步

1. 加 EOF：记录以写方式打开的文件数（`release` 里减），没有写者且空时 `read` 返回 0，`.poll` 报 `EPOLLHUP`。想清楚谁该叫醒读者。上面的测试会因此改变行为，想想为什么。
2. 把读者改成 `wait_event_interruptible_exclusive()`。读者只读走一部分数据时，会不会有人该醒没醒？
3. 用 `wake_up_interruptible_poll(&q, EPOLLIN)` 代替普通唤醒，读 `ep_poll_callback()` 看它省了什么。

回到：[第 08 章](../../README.md)
