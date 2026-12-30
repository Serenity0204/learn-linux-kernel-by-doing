# Lab 08/2　抓出五个等待的 bug

> **你会做出**：修好一个有五个经典等待 bug 的模块 `buggy.c`。  
> **难度**：★★★  
> **需要先会**：[Lab 08/1](../lab1_pipe/README.md)

---

## 目标

`/dev/bug1` 到 `/dev/bug5` 是五个「信箱」：`write` 留下一条短消息，`read` 取走；没有消息时 `read` 应该睡着等。信箱里有消息时，再写会得到 `-EAGAIN`。

每个设备有自己的 `read` 函数（第 5 个还有 `.poll`），各藏一个 bug。修好后：

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
✓ 第 2 步：/dev/bug2：有人在读，就写不进去
✓ 第 3 步：/dev/bug3：一条消息叫回两个读者
✓ 第 4 步：/dev/bug4：按了 Ctrl-C，程序以为读完了
✓ 第 5 步：/dev/bug5：信箱空了，poll 不知道
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch08/2          # all five fail
env/lab test ch08/2 1        # up to step 1
```

改 `my/buggy.c`。文件里的 `slow_work()` 代表驱动里真实存在的慢操作，用来让竞争每次都出现。**不要删掉它**：正确的代码不在乎它要多久。`take()`、`box_write()` 和 `bug5_read()` 没有问题。规则：在原来的函数里改，每个 bug 只要动几行；整段换成别的函数就学不到东西了。

和上一个 lab 不同，这里某一步失败，后面照样测。

---

## 第 1 步　消息到了，读者照睡

**做什么**：让在 `/dev/bug1` 上等待的读者一定能被叫醒。

**为什么**：这种 bug 在真实硬件上可能几天出现一次。

**动手**：读 `bug1_read()`。在纸上画时间线：写者可能在哪两行之间跑完？

**你应该看到**（修之前）：

```
✗ 第 1 步：/dev/bug1：消息到了，读者照睡
    the message is there, but the reader sleeps on
```

<details><summary>提示</summary>

数一数：读者「看条件」和「设状态、进队列」，哪个在前？

</details>

---

## 第 2 步　有人在读，就写不进去

**做什么**：让读者等待时，写者仍然能写。

**为什么**：整个设备卡住，两个进程都停在 S，日志里什么都没有。

**动手**：分别问：读者睡着时手里有什么？写者需要什么？`cat /proc/<pid>/stack` 能看到任务停在哪里（需要内核开了 `CONFIG_STACKTRACE`，本书的实验内核开了）。

**你应该看到**（修之前）：

```
✗ 第 2 步：/dev/bug2：有人在读，就写不进去
    write() to /dev/bug2 did not return
```

<details><summary>提示</summary>

看 `bug2_read()` 里加锁和睡眠的先后。

</details>

---

## 第 3 步　一条消息叫回两个读者

**做什么**：两个读者、一条消息时，只有一个返回，另一个继续睡。

**为什么**：返回 0 的那个程序会以为数据流结束了，直接退出。

**动手**：读 `bug3_read()`。从「条件成立」到「真的拿走数据」之间，别人能做什么？

**你应该看到**（修之前）：

```
✗ 第 3 步：/dev/bug3：一条消息叫回两个读者
    read returned 0, expected the message
    one message, but the second reader returned too
```

<details><summary>提示</summary>

哪一次检查才算数？拿到锁之后如果信箱是空的，该做什么？

</details>

---

## 第 4 步　按了 Ctrl-C，程序以为读完了

**做什么**：读者被信号打断时，让用户程序知道是「被打断」。

**为什么**：`cp` 之类的程序会把它当成成功，留下一个不完整的文件。

**动手**：读 `bug4_read()` 的每个 `return`。

**你应该看到**（修之前）：

```
✗ 第 4 步：/dev/bug4：按了 Ctrl-C，程序以为读完了
    read interrupted by a signal: expected EINTR, got 0
```

<details><summary>提示</summary>

`read` 返回 0 是什么意思？见第 08 章第 4.4 节和第 5 节。

</details>

---

## 第 5 步　信箱空了，poll 不知道

**做什么**：让等 `POLLOUT` 的进程在信箱被取空时醒来。

**为什么**：事件循环里的程序会永远不再发送，而单独测 `read`、`write` 全是好的。

**动手**：读 `box_poll()`，对照 `take()` 唤醒的是哪个队列。

**你应该看到**（修之前）：

```
✗ 第 5 步：/dev/bug5：信箱空了，poll 不知道
    the box is empty again, but poll(POLLOUT) sleeps on
```

<details><summary>提示</summary>

`.poll` 要登记**所有**可能让返回值改变的队列。

</details>

---

## 做完了？

连跑几次 `env/lab test ch08/2`。然后对照 `solution/buggy.c`，为每个 bug 用一句话写下「症状、原因、规矩」。面试时能直接讲。

## 想更进一步

- 把某一个修复撤销，重跑测试，看失败信息能不能让你直接想到原因。
- 在 debug 内核上再跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch08/2`。想一想：这几个 bug 里，有哪个是 lockdep 或 KASAN 能报出来的？

回到：[第 08 章](../../README.md)
