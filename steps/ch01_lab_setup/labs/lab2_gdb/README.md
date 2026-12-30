# Lab 01/2　用 GDB 看内核启动

> **你会做出**：一个 GDB 脚本 `boot.gdb`。它把内核停在启动路上，读出里面的数据，最后回答一个只有运行中的内核才知道的问题。  
> **难度**：★★☆  
> **需要先会**：[第 01 章](../../README.md)的环境；C 的指针和结构体

---

## 目标

```
✓ step 1: stop at start_kernel
✓ step 2: show the backtrace
✓ step 3: print linux_banner
✓ step 4: stop before /init runs
✓ step 5: read task_structs
✓ step 6: detective question
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch01/2 1     # fails for now: the script never stops anywhere
```

你改 `my/boot.gdb`。测试脚本会启动一个冻结的虚拟机（自己挑端口），然后以批处理模式跑：`gdb-multiarch vmlinux` → `target remote` → 你的 `boot.gdb`。所以脚本里**不要**写 `file` 和 `target remote`。GDB 的输出在 `$LKD_WORK/labs/base/ch01-2-my/out.log`。

想一条一条试命令，开两个终端：

```bash
env/vm gdb                  # terminal 1: the VM, frozen, port 1234
gdb-multiarch -iex "add-auto-load-safe-path $LKD_WORK" \
  $LKD_WORK/build-base/vmlinux -ex 'target remote :1234'     # terminal 2
```

退出 GDB 用 `quit`，退出虚拟机按 `Ctrl-A` 再按 `X`。

---

## 第 1 步　停在 start_kernel

**做什么**：设断点在 `start_kernel`，让 CPU 跑起来。

**为什么**：它是内核第一个通用的 C 函数。连上 GDB 时 CPU 还停在 `0x40000000`，那是 QEMU 放的几条引导指令，不是内核。

**动手**：`break`、`continue`。

**你应该看到**（`out.log`）：

```
Breakpoint 1 at 0xffff800080b50a28: file .../linux/init/main.c, line 884.

Thread 1 hit Breakpoint 1, start_kernel () at .../linux/init/main.c:884
```

```
✓ step 1: stop at start_kernel
```

---

## 第 2 步　谁叫它的

**做什么**：打印调用栈。

**为什么**：调用栈告诉你「怎么走到这里的」。这里能看到汇编代码把控制权交给 C 的那一刻。

**动手**：`backtrace`，缩写 `bt`。

**你应该看到**：

```
#0  start_kernel () at .../linux/init/main.c:884
#1  0xffff800080b59738 in __primary_switched () at .../linux/arch/arm64/kernel/head.S:246
Backtrace stopped: previous frame identical to this frame (corrupt stack?)
```

最后一行不是你弄坏了什么：再往上是启动汇编，没有可供 GDB 继续回溯的栈帧。打开 `head.S` 第 246 行看看。

---

## 第 3 步　从内存里读版本横幅

**做什么**：打印内核里的字符串 `linux_banner`。

**为什么**：全局变量有固定地址，任何时候都能读。这一行和启动日志第二行是同一份数据，这时它还没被打印出来。

**动手**：`print linux_banner`，或者 `x/s linux_banner`（按字符串查看内存）。

**你应该看到**：

```
0xffff800080913090 <linux_banner>:	"Linux version 6.18.71 (root@vm) (aarch64-linux-gnu-gcc ...) #1 SMP PREEMPT ...\n"
```

---

## 第 4 步　停在 /init 运行之前

**做什么**：停在内核准备执行 `/init` 的地方，打印当前进程的 PID 和名字，格式 `current: pid=<pid> comm=<name>`。

**为什么**：这是内核态和第一个用户程序的交界。此刻 PID 1 已经存在，但还在跑内核代码。

**动手**：在 `run_init_process` 设断点。当前任务可以用内核自带的 GDB 辅助函数 `$lx_current()`。打印用 GDB 的 `printf`，写法和 C 很像。

**你应该看到**：

```
Thread 1 hit Breakpoint 2, run_init_process (init_filename=0xffff800080a52e70 "/init") at .../linux/init/main.c:1366
current: pid=1 comm=swapper/0
```

PID 1 的名字竟然是 `swapper/0`：它是从 0 号任务复制出来的，名字要到 `exec` 成功才换。

<details><summary>提示</summary>

`$lx_current()` 返回一个 `struct task_struct`，成员用 `.` 取。如果 GDB 说不认识它，说明辅助脚本没加载，检查 `add-auto-load-safe-path`。不用辅助脚本也行：ARM64 内核态的 `SP_EL0` 寄存器里就是当前任务的指针。
</details>

---

## 第 5 步　读 task_struct

**做什么**：停在同一处，打印两个任务：

```
init_task: pid=0 comm=swapper/0
next task: pid=1 comm=swapper/0
```

`init_task` 是静态定义的 0 号任务。「next task」是任务链表里它的下一个。

**为什么**：内核链表的节点 `struct list_head` 嵌在结构体**中间**。`init_task.tasks.next` 指向下一个任务的 `tasks` 成员，不是那个结构体的开头。要减掉成员偏移，这就是内核里 `container_of()` 做的事。

**动手**：

1. 在 GDB 里算出 `tasks` 在 `struct task_struct` 里的偏移（和 C 里手写 `offsetof` 一样的技巧）。
2. 把 `next` 指针转成 `char *`，减去偏移，再转回 `struct task_struct *`。
3. 用 `set $name = ...` 存中间结果。

<details><summary>提示</summary>

偏移：取「地址为 0 的 `task_struct`」的 `tasks` 成员的地址，转成 `unsigned long`。先 `print` 一下结果，它应该是一个几百到一两千的数。
</details>

**你应该看到**：`env/lab test ch01/2 5` 通过，最后一行是：

```
✓ step 5: read task_structs
```

---

## 第 6 步　侦探题

**做什么**：停在 `run_init_process` 的这一刻：任务链表上一共有多少个任务（含 `init_task`）？其中多少个的父进程（`real_parent`）是 PID 2？按格式打印：

```
answer: tasks=<n> kthreadd_children=<m>
```

脚本最后必须停在这里，不要再 `continue`。

**为什么**：用户态连一条命令都还没跑，内核里已经有一大群任务了。PID 2 是 `kthreadd`，内核线程都由它创建。

**动手**：GDB 有 `while ... end` 和 `if ... end`。链表是环形的：从 `init_task.tasks.next` 走到重新回到 `&init_task.tasks` 为止。数字取决于内核配置和 CPU 个数，**不要手填**。测试脚本会在同一时刻自己数一遍来核对。

**你应该看到**（本环境实测的一次）：

```
answer: tasks=55 kthreadd_children=52
```

剩下 3 个是谁？在循环里打印 `$t->pid` 和 `$t->comm` 就知道了。

<details><summary>提示</summary>

计数器从 1 开始（`init_task` 自己）。循环体里复用第 5 步的换算。
</details>

---

## 做完了？

对照 `solution/boot.gdb`。`env/lab reset ch01/2` 可以从头再来。

## 想更进一步

- 试试 `lx-ps`、`lx-dmesg`，它们替你走了同样的链表。
- 停在 `kernel_clone`，看是谁在创建 `kthreadd`。注意它会命中很多次。
- 用 `env/vm gdb` 加 `SMP=4`，任务数怎么变？

回到：[第 01 章](../../README.md)
