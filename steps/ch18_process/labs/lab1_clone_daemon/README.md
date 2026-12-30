# Lab 18/1　fork、clone 和守护进程

> **你会做出**：一个小程序 `proclab`，用它一样一样试出子进程和父进程共享什么，手工做一个线程，制造并回收僵尸和孤儿，最后把自己变成守护进程。  
> **难度**：★★  
> **需要先会**：会写 C，知道 `fork` 和 `waitpid` 大概做什么；[第 18 章](../../README.md)第 4、10、11 节

---

## 目标

这个 lab 全部在用户态，不用写内核代码。做完之后：

```
✓ 第 1 步：fork：哪些复制了，哪些仍然共享
✓ 第 2 步：clone：一个标志共享一样东西
✓ 第 3 步：手工做一个线程
✓ 第 4 步：僵尸与 wait
✓ 第 5 步：孤儿与 subreaper
✓ 第 6 步：守护进程
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch18/1 1     # fails for now
```

**你只改 `my/user/proclab.c`。** 打印结果的代码和子进程要做的事已经写好。在 `env/lab shell ch18/1` 里可以单独跑一个实验，程序在 `/mnt/user/proclab`。

子进程的 `child_work()` 改五样东西：全局变量 `counter` 改成 2；从 `data_fd` 读 4 字节；关掉 `data_fd`；`chdir("/")`；给 `SIGUSR1` 装处理函数。之后父进程的 `report()` 看哪些改动传了过来。

---

## 第 1 步　fork

**做什么**：`fork`，子进程跑 `child_work()`，父进程等它。

**为什么**：先有个基准：什么都不共享时，父进程看到什么。

**动手**：`TODO(1)`。子进程用 `_exit()` 结束，不用 `exit()`：后者会把抄过来的 `stdio` 缓冲区再写一遍。跑之前先猜：`report()` 打印的 `offset` 是 0 还是 4？

**你应该看到**：测试打印 `✓ 第 1 步`。手工跑：

```
# /mnt/user/proclab fork
counter=1
fd_open=1
offset=4
cwd=/tmp
handler=0
```

内存、描述符表、当前目录、信号处理函数都是子进程自己的一份。偏移却变了：两张描述符表指向同一个打开的文件。

---

## 第 2 步　clone 和标志

**做什么**：用 `clone()` 代替 `fork`，标志由参数决定。

**为什么**：`fork` 只是 `clone` 的一种取法。一次开一个标志，看哪一行输出跟着变。

**动手**：`TODO(2)`：`run_clone()`。用 `mmap` 分一块栈，传它的**高端**；标志里加上 `SIGCHLD`，`waitpid` 才能照常等。`clone()` 一返回就读 `child_done`，再去等子进程，把读到的值返回。子进程结束前会睡 0.1 秒，所以只有父进程真的被挂起过，才会读到 1。

先填这张表（`共` 或 `独`），再跑 `proclab clone none|vm|files|fs|sighand|vfork` 核对：

| 标志 | counter | fd 还开着吗 | cwd | handler |
|---|---|---|---|---|
| 无 |  |  |  |  |
| `CLONE_VM` |  |  |  |  |
| `CLONE_FILES` |  |  |  |  |
| `CLONE_FS` |  |  |  |  |
| `CLONE_VM \| CLONE_SIGHAND` |  |  |  |  |
| `CLONE_VM \| CLONE_VFORK` |  |  |  |  |

**你应该看到**：

```
# /mnt/user/proclab clone files
counter=1
fd_open=0
cwd=/tmp
handler=0
```

<details><summary>提示</summary>

`clone(child_work, stack + STACK_SIZE, flags | SIGCHLD, NULL)`。`CLONE_SIGHAND` 单独给会得到 `EINVAL`：处理函数是地址，两个地址空间不同的任务没法合用一张表。

</details>

---

## 第 3 步　手工做一个线程

**做什么**：不用 pthread，用 `clone` 造一个和自己同一线程组的任务。

**为什么**：线程库做的就是这件事。做一遍就知道“线程”由哪些标志拼成，`pthread_join` 又靠什么。

**动手**：`TODO(3)`。标志是 `CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID`。线程不是子进程，`waitpid` 等不到它。办法是 `CLONE_CHILD_CLEARTID`：线程退出时，内核把你给的那个整数清 0，并对它做一次 futex 唤醒。所以 `clone` 的第五和第七个参数都传 `&thread_tid`。

线程里用 `syscall(SYS_exit, 0)` 结束。直接 `return`，C 库会把整个进程结束掉。这个线程和主线程共用 C 库的线程局部变量，所以里面只做几个系统调用，不要 `printf`。

**你应该看到**：

```
# /mnt/user/proclab thread
wait_fails=1
counter=2
same_pid=1
own_tid=1
```

<details><summary>提示</summary>

等待的写法：读 `thread_tid`，不为 0 就 `syscall(SYS_futex, &thread_tid, FUTEX_WAIT, v, NULL, NULL, 0)`，循环。`FUTEX_WAIT` 只在值仍等于 `v` 时才睡，所以线程抢先退出也不会漏掉唤醒。

</details>

---

## 第 4 步　僵尸

**做什么**：看一眼僵尸，回收它；再看信号杀死的进程、和不产生僵尸的设置。

**为什么**：线上排查 `<defunct>` 时要知道它从哪来、怎么消失。

**动手**：`TODO(4)`。关键是怎样**确定**子进程已经死了而又还没回收：`waitid()` 加 `WNOWAIT`。用睡眠来猜是靠运气。`state_of(pid)` 读 `/proc/PID/stat` 里的状态字母。它把 `X`（`EXIT_DEAD`）也当作没有这个进程：子进程被自动回收时，内核先标记它、放锁，然后才删掉它（`kernel/exit.c` 的 `exit_notify()`），这中间 `waitpid()` 已经返回 `ECHILD`，`/proc` 里偶尔还读得到它。

**你应该看到**：

```
# /mnt/user/proclab zombie
before_wait=Z
after_wait=-
exit_code=7
killed_by=9
ignored_wait=ECHILD
ignored_state=-
```

---

## 第 5 步　孤儿和 subreaper

**做什么**：造一个父亲已死的孙进程，问它现在的父亲是谁。

**为什么**：守护进程、容器里的 1 号进程，都靠过继规则工作。

**动手**：`TODO(5)`。难点在顺序：孙进程必须在父亲**确实死了**以后才调 `getppid()`。祖父进程先 `waitpid` 回收子进程，然后从管道告诉孙进程“可以了”。最后用 `wait(NULL)` 一直收到没有子进程为止，数一数收了几个。

**你应该看到**：

```
# /mnt/user/proclab orphan
new_parent=init
adopted=0
# /mnt/user/proclab orphan subreaper
new_parent=me
adopted=1
```

当了 subreaper，收尸的责任也归你。

---

## 第 6 步　守护进程

**做什么**：写 `daemonize()`：在守护进程里返回 0，在调用者里返回 1。

**为什么**：它把这一章的几件事串起来。现在多数服务交给 systemd 管，不必自己做，但每一步为什么存在仍是常见面试题。

**动手**：`TODO(6)`，依次：

1. `fork`，父进程回收子进程后返回 1；
2. 子进程 `setsid()`：新会话，没有控制终端；
3. 再 `fork` 一次，中间这个进程 `_exit`：剩下的不是会话首进程，以后打开终端设备也不会把它当控制终端；
4. `chdir("/")`，免得占着某个文件系统卸不掉；`umask(0)`；
5. 0、1、2 指到 `/dev/null`，关掉其他描述符。

`fork` 之前想想 `stdio` 缓冲区。

**你应该看到**：

```
✓ 第 6 步：守护进程
```

```
# /mnt/user/proclab daemon /tmp/d.pid
leftover_children=0
# ls -l /proc/$(cat /tmp/d.pid)/fd
total 0
lrwx------    1 root     0               64 Dec 29 18:17 0 -> /dev/null
lrwx------    1 root     0               64 Dec 29 18:17 1 -> /dev/null
lrwx------    1 root     0               64 Dec 29 18:17 2 -> /dev/null
```

---

## 做完了？

`env/lab test ch18/1` 全部通过即可。参考答案在 `solution/`。

## 想更进一步

- 用 `clone3()`（`syscall(SYS_clone3, &args, sizeof(args))`）加 `CLONE_PIDFD`，拿到一个能 `poll` 的进程描述符。
- 第 5 步里在 `prctl` 之前就把子进程造出来，孙进程归谁？先看 `kernel/sys.c` 里的 `PR_SET_CHILD_SUBREAPER`，再试。
- 用 `strace -f` 看一个 `pthread_create` 实际传了哪些标志（在你自己的 Linux 上）。

回到：[第 18 章](../../README.md)
