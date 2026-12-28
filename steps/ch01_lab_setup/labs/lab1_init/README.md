# Lab 01/1　自己写第一个进程 /init

> **你会做出**：一个不靠任何 shell 的 `/init`。内核启动后运行的第一个程序就是它，它挂载文件系统、启动别的程序、回收孤儿，最后关机。  
> **难度**：★★☆  
> **需要先会**：C 的 `printf`、`fork`／`wait` 的基本概念、[第 01 章](../../README.md)的环境已经搭好

---

## 目标

做完之后，全部测试是这样的：

```
✓ step 1: print a line and stay alive
✓ step 2: mount proc and sysfs
✓ step 3: run a second program and wait for it
✓ step 4: reap adopted orphans
✓ step 5: power off cleanly
```

虚拟机的串口上是这样的（本环境实测；PID 号和孙进程的顺序每次可能不同）：

```
init: hello from pid 1
init: kernel: Linux version 6.18.71 (root@vm) (aarch64-linux-gnu-gcc ...) #2 SMP PREEMPT ...
init: cpus online: 0-1
child: pid=48 ppid=1
grandchild: pid=51 new ppid=1
grandchild: pid=49 new ppid=1
grandchild: pid=50 new ppid=1
init: child 48 exited with status 7
init: reaped pid 49 status 1
init: reaped pid 50 status 2
init: reaped pid 51 status 3
init: no children left
[    0.618443] reboot: Power down
```

这台虚拟机里**没有 busybox**，只有你编出来的两个程序。

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch01/1 1     # fails for now: your init exits at once
```

第一次运行会把 `starter/` 复制到 `my/`。你改 `my/init.c` 和 `my/child.c`。

测试脚本 `host-test.sh` 在你的电脑上做四件事：用 `aarch64-linux-gnu-gcc -static` 编译两个文件；打包成 cpio；用 QEMU 启动实验内核；检查串口输出。完整输出在 `$LKD_WORK/labs/base/ch01-1-my/out.log`，失败时先看它。测试脚本要求输出格式**一字不差**。

---

## 第 1 步　说一句话，然后活着

**做什么**：打印 `init: hello from pid 1`（PID 用 `getpid()` 取），之后永远不退出。

**为什么**：内核不允许 PID 1 退出。starter 的 `main` 直接 `return 0`，所以你现在看到的是：

```
✗ step 1: print a line and stay alive
    expected the line: init: hello from pid 1
--- serial console (last 15 lines, full log: .../ch01-1-starter/out.log)
[    0.572090] Kernel panic - not syncing: Attempted to kill init! exitcode=0x00000000
```

**动手**：在 `TODO(1)` 处打印，然后进一个不占 CPU 的死循环。可能用到：`pause()`。

**你应该看到**：

```
✓ step 1: print a line and stay alive
```

<details><summary>提示</summary>

`for (;;)` 里放一个会让进程睡着的调用。空循环也能过，但会白白烧掉一个 CPU。
</details>

---

## 第 2 步　挂载 proc 和 sysfs

**做什么**：挂载 `/proc`、`/sys`，然后打印两行：

- `init: kernel: ` 加 `/proc/version` 的第一行
- `init: cpus online: ` 加 `/sys/devices/system/cpu/online` 的第一行

**为什么**：`/proc` 和 `/sys` 是内核现场生成的虚拟文件系统，不挂载就什么都读不到。`ps`、`lsmod`、`mount` 这些工具都靠它们。挂载点目录测试脚本已经在 cpio 里建好了。

**动手**：`mount(source, target, fstype, flags, data)`；虚拟文件系统没有真正的 source，习惯写类型名。返回非 0 时用 `perror()`。读文件用 `fopen()`、`fgets()`。`fgets()` 会保留换行符。

**你应该看到**：

```
✓ step 1: print a line and stay alive
✓ step 2: mount proc and sysfs
```

<details><summary>提示</summary>

先写一个函数 `show(path, label)`：读一行、去掉换行、按格式打印。用两次。
</details>

---

## 第 3 步　启动第二个程序并等它

**做什么**：`init` 用 `fork` 和 `exec` 运行 `/child`，再等它结束。

- `child.c`：打印 `child: pid=<pid> ppid=<ppid>`，以状态 7 退出。
- `init.c`：打印 `init: child <pid> exited with status 7`。

**为什么**：这是所有 init 系统和 shell 启动程序的办法：先复制自己，子进程再把自己换成另一个程序。

**动手**：`fork()`、`execl()`、`wait()`，宏 `WEXITSTATUS()`。子进程里 `exec` 失败时用 `_exit()`，不要让它继续往下跑 init 的代码。`fork` 之前 `fflush(stdout)`，避免缓冲区被复制两份。

**你应该看到**：

```
✓ step 1: print a line and stay alive
✓ step 2: mount proc and sysfs
✓ step 3: run a second program and wait for it
```

<details><summary>提示</summary>

`exec` 的路径是 `"/child"`，因为 initramfs 的根目录里就放着它。状态码不能直接打印 `wait` 给的整数。
</details>

---

## 第 4 步　回收孤儿

**做什么**：

- `child.c`：退出之前 `fork` 三个孙进程。每个孙进程等到自己的父进程变成 1，打印 `grandchild: pid=<pid> new ppid=1`，再分别以 1、2、3 退出。
- `init.c`：循环回收**所有**子进程。对不是 `/child` 的打印 `init: reaped pid <pid> status <n>`。一个都不剩时打印 `init: no children left`。

**为什么**：父进程先死，子进程就成了**孤儿（orphan）**，内核把它过继给 PID 1（如果途中有进程声明过 child subreaper，就过继给它）。进程退出后，要等父进程 `wait` 过才真正消失，在那之前是**僵尸（zombie）**。PID 1 不回收，僵尸就越积越多。

**动手**：孙进程里反复查 `getppid()`，中间 `usleep()` 一下。init 里想清楚：`wait()` 返回 -1、`errno` 是 `ECHILD` 代表什么？

**你应该看到**：

```
✓ step 1: print a line and stay alive
✓ step 2: mount proc and sysfs
✓ step 3: run a second program and wait for it
✓ step 4: reap adopted orphans
```

<details><summary>提示</summary>

第 3 步的「等一个」改成「一直等到没有」。用返回的 PID 区分是 `/child` 还是被过继来的。
</details>

---

## 第 5 步　干净地关机

**做什么**：回收完之后关掉虚拟机。

**为什么**：PID 1 不能 `return`，但可以请内核关机。真实系统在这之前还要结束所有进程、卸载磁盘。

**动手**：先 `fflush()` 和 `sync()`，再调用 `reboot(RB_POWER_OFF)`（`<sys/reboot.h>`）。它失败时打印原因，然后照旧睡下去。

**你应该看到**：

```
✓ step 1: print a line and stay alive
✓ step 2: mount proc and sysfs
✓ step 3: run a second program and wait for it
✓ step 4: reap adopted orphans
✓ step 5: power off cleanly
```

---

## 做完了？

对照 `solution/`。`env/lab test ch01/1 --solution` 可以看它跑出来的结果。想从头再来用 `env/lab reset ch01/1`。

## 想更进一步

- 把 `reboot(RB_POWER_OFF)` 换成 `RB_AUTOBOOT`。测试脚本给 QEMU 加了 `-no-reboot`，会发生什么？
- 在第 5 步之前让 init `return 3`，看 panic 里的 `exitcode` 是多少。为什么是 `0x00000300`？
- 读 `env/init`：它比你的多做了哪些事？

回到：[第 01 章](../../README.md)
