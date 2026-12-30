# 第 18 章　进程的一生

> **这一章你会得到**：说得清一个进程怎么出生、换上新程序、睡眠、收信号、被切换、死掉、被收尸；分得清 fork、vfork、clone，进程和线程，僵尸和孤儿；能写内核线程，能在内核里正确地遍历所有进程。  
> **内核源码**：`include/linux/sched.h`、`kernel/{fork.c,exit.c,signal.c,kthread.c}`、`fs/exec.c`、`arch/arm64/kernel/{entry.S,process.c}`  
> **Labs**：[Lab 18/1　fork、clone 和守护进程](labs/lab1_clone_daemon/README.md)、[Lab 18/2　内核线程和内核里的 ps](labs/lab2_ps/README.md)

---

## 1. 为什么需要进程？

一台机器上同时跑着几百个程序，CPU 只有几个。要让每个程序都以为自己独占机器，内核得给每一个记一本账：它的内存在哪、打开了哪些文件、停在哪条指令、谁在等它。一个“正在运行的程序”加上这本账，就是**进程（process）**。

线上常见的几个问题，答案都在这本账里：

- `ps` 里一堆 `<defunct>`，`kill -9` 也杀不掉。它们是什么？
- 某个进程卡在 `D` 状态，`kill -9` 没反应。为什么？
- 一个 8 线程的服务，`fork` 出来的子进程里只剩 1 个线程。
- 启动脚本拉起的守护进程，终端一关就死了。

本章按一生的顺序讲：出生（`fork`/`clone`）、换装（`execve`）、睡和醒、收信号、让出 CPU、退出、收尸。调度器**挑谁**运行是[第 19 章](../ch19_scheduler/README.md)的事，namespace 和 cgroup 是[第 29 章](../ch29_containers_virt/README.md)的事。

---

## 2. 类比：开分店和招员工

![开分店和招员工](images/ch18_shop.svg)

把一个进程想成一家店。店里干活的人是线程。多招一个人，货架、钥匙柜、值班规则都合用，只有手和记事本是他自己的。开分店（`fork`）则样样另有一套。

| 店里的东西 | 内核里的东西 |
|---|---|
| 一个员工的档案 | `task_struct`，每个线程一份 |
| 一家店 | 进程，也叫线程组（thread group） |
| 店号 | `tgid`，就是 `getpid()` 返回的数 |
| 工号 | `pid`，就是 `gettid()` 返回的数 |
| 货架 | 地址空间 `mm` |
| 钥匙柜 | 文件描述符表 `files` |
| 员工手上和记事本里的东西 | 寄存器、内核栈、状态 |
| 离职了，离职单还没人签 | 僵尸（zombie） |
| 店长走了，伙计或分店改由别人管 | 过继（reparent） |

和真的店不同：内核里没有“店”这个对象。只有一份份员工档案，档案里写着“我和谁合用什么”。

---

## 3. task_struct 和 current

内核用 `struct task_struct`（`include/linux/sched.h`）描述一个可以被调度的东西。它很大，有几千字节，从专门的 slab cache 分配（[第 13 章](../ch13_slab_vmalloc/README.md)）。常看的字段：

| 字段 | 内容 |
|---|---|
| `__state`、`exit_state` | 在睡还是在跑；死到哪一步 |
| `pid`、`tgid`、`comm` | 线程号、进程号、15 个字符以内的名字 |
| `real_parent`、`children`、`sibling` | 家谱 |
| `tasks` | 全系统进程链表上的节点 |
| `mm`、`files`、`fs`、`sighand`、`signal` | 指向可以共享的资源 |
| `stack` | 内核栈 |
| `thread.cpu_context` | 被换下 CPU 时保存的寄存器 |

每个任务还有一个自己的**内核栈**，arm64 上是 16 KiB（开 KASAN 时 32 KiB）。系统调用和异常都在这个栈上跑。栈顶放着 `pt_regs`：进内核那一刻的用户寄存器。

内核代码里的 `current` 是“正在这个 CPU 上运行的任务”。arm64 的实现只有一条指令（`arch/arm64/include/asm/current.h`；`mrs` 和内联汇编见[第 03 章](../ch03_arm64_asm/README.md)第 6、8 节）：

```c
static __always_inline struct task_struct *get_current(void)
{
	unsigned long sp_el0;

	asm ("mrs %0, sp_el0" : "=r" (sp_el0));

	return (struct task_struct *)sp_el0;
}
```

`SP_EL0` 本来是用户态的栈指针。进了内核（EL1）它空着，内核就把当前任务的指针放在里面：进内核时先存好用户的值，再装上指针。

`current` 只在**进程上下文**里有意义：中断处理函数里它是碰巧被打断的那个任务（[第 22 章](../ch22_interrupts/README.md)）。

---

## 4. 进程和线程：共享多少

Linux 里进程和线程都是 `task_struct`，走同一条创建路径。区别是创建时传的 `CLONE_*` 标志：

| 标志 | 子任务和父任务合用 |
|---|---|
| `CLONE_VM` | 地址空间 |
| `CLONE_FILES` | 文件描述符表 |
| `CLONE_FS` | 根目录、当前目录、umask |
| `CLONE_SIGHAND` | 信号处理函数表（必须同时有 `CLONE_VM`） |
| `CLONE_THREAD` | 同一个线程组（必须同时有 `CLONE_SIGHAND`） |
| `CLONE_VFORK` | 不共享东西：父进程睡到子进程 `exec` 或退出 |

![两种创建方式](images/ch18_share.svg)

三个用户接口只是标志不同（`kernel/fork.c`）：

| 调用 | 标志 | 一句话 |
|---|---|---|
| `fork` | 只有 `SIGCHLD` | 各一份，内存写时复制 |
| `vfork` | `CLONE_VFORK \| CLONE_VM \| SIGCHLD` | 借父进程的内存，父进程挂起 |
| `clone`/`clone3` | 自己挑 | 线程库用它建线程 |

标志的最低一个字节是子进程退出时发给父进程的信号，`fork` 是 `SIGCHLD`。arm64 没有 `fork` 和 `vfork` 这两个系统调用号（`include/uapi/asm-generic/unistd.h` 里只有 `clone` 和 `clone3`），C 库的 `fork()` 实际调的是 `clone`。

**pid 和 tgid**。内核的“pid”是每个任务一个；用户说的“进程号”在内核里叫 `tgid`。主线程两者相等，它是**线程组长**。`getpid()` 返回 `tgid`，`gettid()` 返回 `pid`。

**复制不等于隔离**。`fork` 复制的是描述符表，表里指向的 `struct file` 仍是同一个，所以父子**共用文件偏移**：子进程读 4 字节，父进程接着从第 4 字节读。内存则用写时复制做到互不影响（[第 15 章](../ch15_page_fault/README.md)第 9、10 节，那里也量了 `fork` 和 `vfork` 的时间）。

**多线程程序里 fork**：子进程里只有调用 `fork` 的那一个线程。别的线程持着的用户态锁原样抄了过去，却没人会放。所以子进程里通常只应该马上 `exec`。

**N 次 fork 有几个进程**。循环 `fork()` 3 次：每一轮现有的进程各生一个，1 → 2 → 4 → **8**，一般是 2ⁿ。带短路运算的要逐个画：

```c
fork() && fork() || fork();
```

第一个 `fork`：子进程 A 拿到 0，`&&` 短路，去做第三个 `fork`（多出 1 个）。原进程拿到非 0，做第二个 `fork`，生出 B：原进程两边都非 0，`||` 短路；B 拿到 0，去做第三个 `fork`（多出 1 个）。连原进程一共 **5** 个。第 16 节的程序会数给你看。

---

## 5. kernel_clone：一个进程怎么造出来

`fork`、`vfork`、`clone`、内核线程，最后都进 `kernel_clone()`（`kernel/fork.c`）。删节后：

```c
p = copy_process(NULL, trace, NUMA_NO_NODE, args);
/* ... */
if (clone_flags & CLONE_VFORK) {
	p->vfork_done = &vfork;
	init_completion(&vfork);
	get_task_struct(p);
}
/* ... */
wake_up_new_task(p);
/* ... */
if (clone_flags & CLONE_VFORK) {
	if (!wait_for_vfork_done(p, &vfork))
		ptrace_event_pid(PTRACE_EVENT_VFORK_DONE, pid);
}
```

造人的活在 `copy_process()` 里，按顺序：

1. **检查标志组合**。例如要 `CLONE_THREAD` 却没给 `CLONE_SIGHAND`，返回 `-EINVAL`。
2. **`dup_task_struct()`**：分配新的 `task_struct` 和内核栈，把父进程的整个抄过来，再改掉不该一样的部分。
3. **`copy_creds()` 和配额**：超过 `RLIMIT_NPROC` 或系统的线程上限就返回 `-EAGAIN`。
4. **`sched_fork()`**：初始化调度字段，状态设为 `TASK_NEW`，还不能被唤醒。
5. **一串 `copy_*`**：`copy_files`、`copy_fs`、`copy_sighand`、`copy_signal`、`copy_mm`、`copy_namespaces`、`copy_io`。每个都看对应标志：共享就加引用计数，否则复制一份。
6. **`copy_thread()`**：架构相关，摆好子进程醒来时的现场。
7. **分配 PID**，拿 `tasklist_lock`，挂到父进程的 `children`、全局进程链表（线程则挂到线程组），从这一刻起别人能看见它。

任何一步失败，沿 `goto bad_fork_*` 倒着清理。`copy_mm()` 把第 5 步的思路写得最清楚：

```c
if (clone_flags & CLONE_VM) {
	mmget(oldmm);
	mm = oldmm;
} else {
	mm = dup_mm(tsk, current->mm);
	if (!mm)
		return -ENOMEM;
}
```

`dup_mm()` 复制 VMA 和页表，不复制数据页。内存很大的进程 `fork` 慢，慢就慢在这里。

---

## 6. 子进程从哪里开始跑

![fork 返回两次](images/ch18_birth.svg)

子进程从没调用过 `fork`，却要“从 `fork` 返回”。`copy_thread()`（`arch/arm64/kernel/process.c`）为它伪造现场：

```c
if (likely(!args->fn)) {
	*childregs = *current_pt_regs();
	childregs->regs[0] = 0;
	/* ... 设置 TLS、用户栈指针 ... */
} else {
	/* 内核线程：要运行的函数和参数 */
	p->thread.cpu_context.x19 = (unsigned long)args->fn;
	p->thread.cpu_context.x20 = (unsigned long)args->fn_arg;
}
p->thread.cpu_context.pc = (unsigned long)ret_from_fork;
p->thread.cpu_context.sp = (unsigned long)childregs;
```

`x0` 是返回值寄存器，改成 0 就是“子进程里 `fork` 返回 0”。子进程第一次被换上 CPU 时，从 `ret_from_fork`（`entry.S`）开始：

```asm
SYM_CODE_START(ret_from_fork)
	bl	schedule_tail
	cbz	x19, 1f				// not a kernel thread
	mov	x0, x20
	blr	x19
1:	get_current_task tsk
	mov	x0, sp
	bl	asm_exit_to_user_mode
	b	ret_to_user
SYM_CODE_END(ret_from_fork)
```

`schedule_tail()` 补做“切换之后”的收尾。`x19` 非 0 表示内核线程，调用它的函数；否则走返回用户态的路。

---

## 7. execve：同一个进程换一套内容

`fork` 出来的是一份拷贝。要运行别的程序，再调 `execve()`。它不建新进程：PID 不变，里面的东西换掉（`fs/exec.c`）。

1. 打开文件，新建一个空的 `mm`，把参数和环境变量放进新栈。
2. `search_binary_handler()` 按文件开头认格式：ELF、`#!` 脚本等。脚本则换成解释器再认一次。
3. `begin_new_exec()`：**不可回头的点**。`de_thread()` 杀掉线程组里其他线程；关掉标了 `O_CLOEXEC` 的描述符；`exec_mmap()` 换上新的 `mm`；信号处理函数恢复默认（忽略的保持忽略）。
4. 改 `comm`，把返回现场的 `pc` 设成程序（或动态链接器）入口。

保留的有：PID、父子关系、没标 `O_CLOEXEC` 的描述符、当前目录。服务端代码里 `open` 和 `socket` 带上 `O_CLOEXEC`，就是怕描述符漏给别的程序。

---

## 8. 进程的状态

![任务状态](images/ch18_states.svg)

`__state` 是位掩码。常见的几个（`include/linux/sched.h`）：

```c
#define TASK_RUNNING			0x00000000
#define TASK_INTERRUPTIBLE		0x00000001
#define TASK_UNINTERRUPTIBLE		0x00000002
/* ... */
#define TASK_KILLABLE			(TASK_WAKEKILL | TASK_UNINTERRUPTIBLE)
#define TASK_IDLE			(TASK_UNINTERRUPTIBLE | TASK_NOLOAD)
```

怎么睡、怎么唤醒在[第 08 章](../ch08_waiting/README.md)。这里只说两个组合状态：

- **`TASK_KILLABLE`**：有些地方不能被普通信号打断（代码没法半路返回），但进程既然要死，就没必要再等。它睡得像 `D`，`SIGKILL` 能叫醒。`vfork` 的父进程就这样等（`wait_for_vfork_done()`），第 16 节可以亲眼看到。
- **`TASK_IDLE`**：内核线程闲着等活。用 `D` 会被算进 load average，还会让 hung task 检测器报警；加上 `TASK_NOLOAD` 就都不会。

`kill -9` 只是记下一个信号并尝试唤醒。信号要等目标自己回到能处理它的地方才生效。睡在纯 `D` 里的进程叫不醒，只能等它等的事情发生（常见是磁盘或网络文件系统的 I/O）。

---

## 9. 信号

信号（signal）是内核递给进程的一张小纸条：几号事件发生了。要分清两个时刻。

**发送只是记账**。`kill()` 等最后走到 `send_signal_locked()`（`kernel/signal.c`）：在待处理集合里置一位，挑一个线程叫醒，就返回了（被忽略的信号在这里就丢掉；会杀死整个进程的信号，则当场给每个线程挂上 `SIGKILL` 并全部叫醒）。集合有两个：

- `signal->shared_pending`：发给**进程**的（`kill`），哪个没屏蔽它的线程取走都行；
- `task->pending`：发给**某个线程**的（`tgkill`、`pthread_kill`，以及自己踩出的 `SIGSEGV`）。

1–31 号标准信号同一个号只记一位，已经挂着时再发就丢掉（`legacy_queue()`）。`SIGRTMIN` 起的实时信号每次排一项，发几次收几次。队列长度受 `RLIMIT_SIGPENDING` 限制，超限时 `sigqueue()` 返回 `EAGAIN`（`kill()` 仍返回成功，但多出的次数会合并掉）。

**递送发生在返回用户态的路上**。任务从系统调用、中断或异常回用户态之前，`exit_to_user_mode_loop()` 检查 `TIF_SIGPENDING`：

```text
exit_to_user_mode_loop()                kernel/entry/common.c
  arch_do_signal_or_restart(regs)       arch/arm64/kernel/signal.c
    get_signal()                        kernel/signal.c：取一个信号，默认动作在这里做掉
    handle_signal() → setup_rt_frame()  有处理函数：布置用户栈
```

处理函数是用户代码，内核不能直接调它。`setup_rt_frame()` 在**用户栈**上放一个 `rt_sigframe`（`siginfo` 加上被打断时的全部寄存器），再改 `pt_regs`：

```c
regs->regs[0] = usig;
/* ... */
regs->sp = (unsigned long)user->sigframe;
/* ... */
regs->regs[30] = (unsigned long)sigtramp;
regs->pc = (unsigned long)ksig->ka.sa.sa_handler;
```

于是“返回用户态”落在处理函数的第一行。处理函数 `ret` 时跳到 `x30` 指的一小段代码（默认在 vDSO 里），它调 `rt_sigreturn`，内核从栈上的帧恢复原来的寄存器。

**叫醒睡着的任务**。可中断睡眠会被信号叫醒，驱动返回 `-ERESTARTSYS`（[第 08 章](../ch08_waiting/README.md)）；是让系统调用返回 `EINTR` 还是重做，就在 `arch_do_signal_or_restart()` 里按 `SA_RESTART` 决定。

**三种不听话的情况**：

- `SIGKILL` 和 `SIGSTOP` 不能捕获、屏蔽、忽略：`sigaction()` 对它们返回 `-EINVAL`。系统总得有办法停掉一个进程。
- `D` 状态不反应：`SIGKILL` 的唤醒只找 `TASK_WAKEKILL` 和可中断的睡眠者，纯 `TASK_UNINTERRUPTIBLE` 不在其中。何况递送要等它走到返回用户态那一步。
- PID 1 带着 `SIGNAL_UNKILLABLE`：没装处理函数的信号直接丢掉，免得误杀它带垮整个系统。容器里的 1 号进程也受这层保护，但宿主机上发的 `SIGKILL`、`SIGSTOP` 照样生效。

**SIGCHLD**。子进程退出时内核发给父进程，默认动作是什么也不做，僵尸仍要 `wait`（Lab 18/1 第 4 步）。它是标准信号，几个子进程同时退出可能只收到一次，所以处理函数里要循环：`while (waitpid(-1, NULL, WNOHANG) > 0)`。

**异步信号安全**。处理函数能插在任意两条指令之间。如果主程序正在 `printf` 里（拿着 stdio 的锁、缓冲区写了一半），处理函数再调 `printf`，可能死锁或输出错乱；`malloc` 同理。处理函数里只调 `man 7 signal-safety` 列出的函数（如 `write`、`_exit`），或者只置一个 `volatile sig_atomic_t` 标志，回主循环再处理。

---

## 10. 退出、僵尸和 wait

进程可以自己 `exit`（C 库的 `exit` 调 `exit_group`，结束整个线程组），也可以被信号杀死。两条路都进 `do_exit()`（`kernel/exit.c`），它把东西一样样交还：

```c
exit_signals(tsk);	/* 置 PF_EXITING */
/* ... */
exit_mm();
/* ... */
exit_sem(tsk);
exit_shm(tsk);
/* ... */
exit_files(tsk);
exit_fs(tsk);
/* ... */
exit_notify(tsk, group_dead);
/* ... */
do_task_dead();		/* 最后一次切换，不再返回 */
```

内存和文件都还了，可是退出码还得有地方放。`exit_notify()` 把 `exit_state` 设为 `EXIT_ZOMBIE`，给父进程发 `SIGCHLD`。这时剩下的主要是 `task_struct` 和它占着的 PID，这就是**僵尸**。父进程 `wait()` 取走退出码后，`release_task()` 才把它从各个链表摘掉。

- 僵尸杀不掉：它已经死了。办法是让父进程去 `wait`，或者杀掉父进程。
- 大量僵尸的害处是占 PID，占满了就 `fork` 不出来。
- 父进程把 `SIGCHLD` 设成 `SIG_IGN`，或者加 `SA_NOCLDWAIT`，子进程退出时直接回收，不留僵尸（`do_notify_parent()`）。

最后还有个难题：任务没法在自己的栈上释放自己的栈。`do_task_dead()` 只置 `TASK_DEAD` 然后切走；**下一个**任务在 `finish_task_switch()` 里替它释放栈。`task_struct` 本身还要再过一个 RCU 宽限期才释放（[第 21 章](../ch21_mutex_rcu/README.md)），第 14 节用得上。

---

## 11. 孤儿和收养

父进程先死，活着的子进程成了**孤儿（orphan）**。每个任务都得有个父亲来收尸，所以 `do_exit` 里的 `forget_original_parent()` 给它们另找一个。`find_new_reaper()` 按这个顺序找：

1. 父进程同一线程组里还活着的线程；
2. 最近的祖先里用 `prctl(PR_SET_CHILD_SUBREAPER)` 声明过自己是 **subreaper** 的进程；
3. 本 PID namespace 的 **init**（PID 1）。

容器运行时和服务管理器常把自己设成 subreaper，好接住自己拉起的服务留下的孤儿。

| | 僵尸 | 孤儿 |
|---|---|---|
| 谁死了 | 自己死了 | 父进程死了 |
| 还在跑吗 | 不跑 | 正常跑 |
| 是问题吗 | 堆积是父进程的 bug | 本身无害，有人接手 |

**守护进程（daemon）**就是故意把自己变成孤儿：`fork` 两次、中间 `setsid()`，和启动它的终端断干净。Lab 18/1 的最后一步让你写出来。

---

## 12. init 和内核线程

内核启动到最后（`rest_init()`），先后造出两个任务：

- **PID 1**：先在内核里做完初始化，再 `execve` `/sbin/init`。它收养孤儿；没装处理函数的信号对它无效；它退出则内核 panic（`Attempted to kill init!`）。
- **PID 2 `kthreadd`**：所有内核线程的父亲。

**内核线程**是没有用户地址空间的任务（`mm == NULL`，`flags` 带 `PF_KTHREAD`），`ps` 用 `[名字]` 显示，例如 `[kswapd0]`。它照常被调度，只在内核态跑。

`kthread_run()` 并不直接 `fork` 调用者。它把请求挂到队列上，唤醒 `kthreadd`，由 `kthreadd` 调 `kernel_thread()` 来造，调用者等一个 completion。这样不管谁发起，新线程继承的环境都一样干净。启动、停止的写法在 [Lab 08/3](../ch08_waiting/labs/lab3_worker/README.md) 练过，这里只记两点：内核线程默认忽略信号；停它用 `kthread_stop()`，它要自己检查 `kthread_should_stop()` 然后返回。

---

## 13. 上下文切换

![切换任务](images/ch18_switch.svg)

调度器挑好下一个任务后，`context_switch()`（`kernel/sched/core.c`）做两件事。

**第一，换地址空间**：`switch_mm_irqs_off()`。（本段关于 ASID 和 lazy TLB 的说法来自读源码，未在本环境验证。）arm64 上是把新进程的页表基址和它的 **ASID** 装进 TTBR 寄存器。ASID 是 TLB 项上的“进程标签”：有了它，切换时不用清空 TLB，不同进程的同一个虚拟地址各认各的。ASID 号用完一轮时才整体作废重发（`arch/arm64/mm/context.c`）。同一进程的线程之间切换不用换页表。切到内核线程也不换：它借用上一个任务的 `active_mm`（lazy TLB），反正只访问内核地址。

**第二，换寄存器和栈**：`switch_to()` 进 `__switch_to()`，先处理浮点寄存器、TLS 指针等，再到汇编 `cpu_switch_to(prev, next)`。删节后：

```asm
stp	x19, x20, [x8], #16	// x8 指向 prev 的 cpu_context
/* ... x21–x28 ... */
stp	x29, x9, [x8], #16	// fp 和 sp
str	lr, [x8]
add	x8, x1, x10		// 换成 next 的
ldp	x19, x20, [x8], #16
/* ... */
ldp	x29, x9, [x8], #16
ldr	lr, [x8]
mov	sp, x9
msr	sp_el0, x1		// current 从此是 next
/* ... */
ret				// 返回到 next 的 lr
```

只存 13 个寄存器就够，因为 `cpu_switch_to` 对编译器来说是一次普通函数调用。按 AArch64 的调用约定，`x19`–`x28`、`fp`、`sp` 由被调用者保存；其余寄存器要是有用，调用者早已自己放到栈上。用户态的寄存器更早，在进内核时就存进了 `pt_regs`。

切换的直接开销不大，间接开销常常更大：换上来的任务要重新把缓存和 TLB 填热。

---

## 14. 在内核里遍历进程

所有进程（线程组长）用 `tasks` 串成一个环，从 `init_task` 开始；每个进程的线程挂在 `signal->thread_head` 上。

```c
rcu_read_lock();
for_each_process(p) {
	for_each_thread(p, t) {
		/* 只能读，不能睡 */
	}
}
rcu_read_unlock();
```

进程随时在生、在死。这条链表由 RCU 保护：读者在 `rcu_read_lock()` 里走，删除者摘下节点后等宽限期过了才释放（[第 21 章](../ch21_mutex_rcu/README.md)）。由此有三条规矩：

1. **读侧里不能睡**。要拿 mutex、读用户内存，都不行。
2. **要在锁外继续用某个任务**，先 `get_task_struct(p)`，用完 `put_task_struct(p)`。它保证 `task_struct` 这块内存还在，**不保证任务还活着**。
3. **不能释放锁后接着从 `p` 往下走**。引用保住了 `p`，保不住它的 `next` 指向的节点。

字段本身还各有各的保护：`p->mm` 会在任务退出时变成 `NULL`，读它要 `task_lock(p)`；要在锁外用 `mm`，用 `get_task_mm()` 拿引用、`mmput()` 归还。进程名用 `get_task_comm()` 抄出来；6.18 里它只是一次带补零的字符串复制，不拿锁。

---

## 15. 版本差异

| 书和老文章的写法 | 6.18 |
|---|---|
| `do_fork()`、`_do_fork()` | `kernel_clone()`（5.10 起） |
| `p->state` | `p->__state`，用 `READ_ONCE()` 或 `task_state_to_char()` 读 |
| `thread_info` 放在内核栈底，从 `sp` 算出 `current` | arm64 把 `thread_info` 放在 `task_struct` 开头，`current` 读 `sp_el0` |
| 线程挂在 `task_struct.thread_group` 上，用 `while_each_thread` | 没有这个字段了；用 `for_each_thread`（`signal->thread_head`） |
| `get_task_comm()` 会拿 `task_lock` | 不拿锁 |
| `vfork` 的父进程不可打断地睡 | `TASK_KILLABLE` |
| 模块里用 `kernel_thread()`、`daemonize()` | 用 `kthread_run()`；`kernel_thread` 没有导出，`daemonize` 早已删除 |
| arm64 返回用户态时调 `do_signal()` | 通用入口代码调 `arch_do_signal_or_restart()` |
| “Linux 用 LWP 模拟线程” | 线程就是共享资源的 `task_struct`，由 `tgid` 归成进程 |

---

## 16. 跑起来

`demo/lifedemo.c` 有五个子命令。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/lifedemo && cp -r steps/ch18_process/demo /tmp/lifedemo
aarch64-linux-gnu-gcc -static -O2 -Wall -o /tmp/lifedemo/lifedemo /tmp/lifedemo/lifedemo.c
env/vm shell /tmp/lifedemo
```

数进程；缓冲区里没写出去的字也被 `fork` 复制了一份：

```
/mnt # ./lifedemo count
for (i = 0; i < 3; i++) fork();  8 processes
fork() && fork() || fork();      5 processes
/mnt # ./lifedemo buffer | cat
before fork; before fork; 
```

`execve` 前后 PID 不变，名字变了，带 `O_CLOEXEC` 的描述符没了：

```
/mnt # ./lifedemo exec
pid=67
Name:	lifedemo
after execve: pid=67
Name:	sh
fd 100: /dev/null
fd 101: closed
```

`vfork` 的父进程显示为 `D`，却能被杀死，这就是 `TASK_KILLABLE`：

```
/mnt # ./lifedemo killable
State:	D (disk sleep)
parent was killed by signal 9
```

信号先屏蔽、各发三次、再放开。`ShdPnd` 里的 `0x200` 是第 10 号（`SIGUSR1`，发给进程），`SigPnd` 里的那一位是第 34 号（glibc 的 `SIGRTMIN`，发给线程）：

```
/mnt # ./lifedemo signal
SigPnd:	0000000200000000
ShdPnd:	0000000000000200
sent 3 SIGUSR1, handled 1
sent 3 SIGRTMIN, handled 3
```

你的 PID 会不同。用 ftrace（[第 24 章](../ch24_oops_ftrace/README.md)）看一个命令的一生。下面在 `/sys/kernel/tracing` 里打开 `events/sched/` 下的 `sched_process_{fork,exec,exit,free}`，运行 `/bin/sh -c "/bin/true; exit 3"`，从 `trace` 里截取有关的行：

```
              sh-65      [000] .....     1.711350: sched_process_fork: comm=sh pid=65 child_comm=sh child_pid=70
              sh-70      [000] .....     1.717965: sched_process_exec: filename=/bin/sh pid=70 old_pid=70
              sh-70      [000] .....     1.728401: sched_process_fork: comm=sh pid=70 child_comm=sh child_pid=71
            true-71      [000] .....     1.744458: sched_process_exec: filename=/bin/true pid=71 old_pid=71
            true-71      [000] .....     1.749024: sched_process_exit: comm=true pid=71 prio=120 group_dead=true
              sh-70      [000] .....     1.755274: sched_process_exit: comm=sh pid=70 prio=120 group_dead=true
          <idle>-0       [001] ..s1.     1.766787: sched_process_free: comm=true pid=71 prio=120
          <idle>-0       [000] ..s1.     1.774781: sched_process_free: comm=sh pid=70 prio=120
```

`free` 晚于 `exit`，而且发生在软中断里（这次恰好打断的是空闲任务）：那是 RCU 回调。再打开 `events/syscalls/sys_enter_clone`，跑 `./lifedemo killable`，能看到 C 库传的标志：`fork` 是 `clone_flags: 0x1200011`（`SIGCHLD` 加两个记录 TID 的标志），`vfork` 是 `0x4111`（`CLONE_VM | CLONE_VFORK | SIGCHLD`）。

---

## 17. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `fork` 后父进程从不 `wait` | 僵尸堆积，PID 耗尽 | `waitpid`，或忽略 `SIGCHLD` |
| `fork` 前 `printf` 不换行或输出到管道 | 同一段文字输出两次 | 先 `fflush`；子进程用 `_exit` |
| 守护进程只 `fork` 一次 | 仍可能是会话首进程，能再拿到终端 | `setsid` 后再 `fork` 一次 |
| 在 `rcu_read_lock()` 里调会睡的函数 | 调试内核报 `sleeping function called from invalid context` | 先拿引用，出了读侧再做 |
| 直接读别人的 `p->mm` | 它正在退出：空指针或释放后使用 | `task_lock` 或 `get_task_mm` |
| 存下 `task_struct` 指针以后再用，不加引用 | 释放后使用 | `get_task_struct`，或存 `struct pid` |
| 内核线程闲时用 `TASK_UNINTERRUPTIBLE` 睡 | load 虚高，hung task 报警 | `TASK_IDLE` 或可中断睡眠 |
| 信号处理函数里 `printf`、`malloc` | 偶发死锁、输出错乱 | 只置标志，或只用 `write` |
| 以为 `kill -9` 立刻见效 | `D` 状态的进程没反应 | 查它在等什么：`/proc/PID/stack` |

---

## 18. Labs

| Lab | 做什么 | 难度 |
|---|---|---|
| [Lab 18/1　fork、clone 和守护进程](labs/lab1_clone_daemon/README.md) | 一个标志一个标志地试出共享了什么，手工做线程、僵尸、孤儿和守护进程 | ★★ |
| [Lab 18/2　内核线程和内核里的 ps](labs/lab2_ps/README.md) | 三种睡眠状态的内核线程；正确地遍历任务链表，经 `seq_file` 输出 | ★★★ |

<!-- labs -->

---

## 19. 面试常见问题

<details><summary>进程和线程有什么区别？Linux 里呢？</summary>

概念上，进程是资源的单位，线程是执行的单位，同一进程的线程共享地址空间和文件。Linux 里两者都是 `task_struct`，走同一个 `copy_process()`，差别只是 `CLONE_VM`、`CLONE_FILES`、`CLONE_THREAD` 等标志。同一进程的线程 `tgid` 相同，`pid` 各异。线程间切换不用换页表，但寄存器和栈照样要换。
</details>

<details><summary>fork、vfork、clone 有什么区别？</summary>

三者都进 `kernel_clone()`。`fork` 复制地址空间（写时复制）和描述符表等；`vfork` 带 `CLONE_VM | CLONE_VFORK`，子进程借用父进程的内存，父进程睡到它 `exec` 或退出；`clone` 由调用者逐项选择共享什么，线程库用它建线程。有了写时复制，`vfork` 省下的是复制页表的时间。
</details>

<details><summary>僵尸进程和孤儿进程有什么区别？怎么清掉僵尸？</summary>

僵尸是死了但父进程还没 `wait` 的进程，只剩 `task_struct` 和 PID。孤儿是父进程先死了、自己还活着的进程，会过继给同线程组的线程、subreaper 或 init。僵尸杀不掉，只能让父进程 `wait`；杀掉父进程后它变成孤儿，由新父亲回收。
</details>

<details><summary>为什么 kill -9 有时杀不掉进程？</summary>

常见两种：它已经是僵尸；或者它睡在 `TASK_UNINTERRUPTIBLE`（`D`）里，信号已记下，要等它醒来返回时才处理。内核里很多等待改用了 `TASK_KILLABLE`，同样显示 `D`，但能被致命信号叫醒。另外，init 不接收没装处理函数的信号。
</details>

<details><summary>上下文切换保存哪些东西？为什么线程切换比进程切换便宜？</summary>

arm64 的 `cpu_switch_to` 存 `x19`–`x28`、`fp`、`sp`、`lr`，因为它对编译器是一次函数调用；用户寄存器早在进内核时存进了 `pt_regs`，浮点寄存器另行处理。进程间还要换页表和 ASID；线程间地址空间相同，省掉这一步，TLB 和缓存里的内容也更可能还用得上。
</details>

<details><summary>current 在 ARM64 上怎么实现？</summary>

内核运行时用 `SP_EL1` 作栈指针，`SP_EL0` 空闲，里面放当前任务的 `task_struct` 指针，`current` 就是一条 `mrs`。异常从用户态进来时保存用户的 `SP_EL0` 并装上指针，返回时恢复。`cpu_switch_to` 切换任务时改写它。
</details>

<details><summary>子进程的 fork 为什么返回 0？</summary>

`copy_thread()` 把父进程进内核时的寄存器（`pt_regs`）复制到子进程的内核栈，并把其中的 `x0` 改成 0。子进程首次运行从 `ret_from_fork` 走到返回用户态，恢复出来的返回值就是 0。父进程则从 `kernel_clone()` 正常返回子进程的 PID。
</details>

<details><summary>连续调用 N 次 fork，一共有多少个进程？</summary>

没有短路和条件时是 2ⁿ 个（含原来那个），新生 2ⁿ−1 个：每次 `fork` 让现有进程数翻倍。带 `&&`、`||` 或 `if (pid == 0)` 时不能套公式，要逐个进程画出它接下来执行什么；`fork() && fork() || fork()` 是 5 个。
</details>

<details><summary>信号在什么时候处理？为什么处理函数里不能 printf？</summary>

发送只把信号记进 `pending` 并叫醒目标；目标下一次返回用户态前，在 `get_signal()` 里取出，在用户栈上布置帧后跳进处理函数，结束时经 `rt_sigreturn` 恢复。处理函数可能打断正持有 stdio 锁的 `printf`，再调一次就可能死锁或弄乱缓冲区，所以只能用异步信号安全的函数。
</details>

---

## 20. 练习

1. 下面的程序一共打印几行？`for (i = 0; i < 2; i++) { fork(); printf("x\n"); }`（输出到终端）

<details><summary>答案</summary>

第一轮后 2 个进程各打印 1 行，第二轮后 4 个各打印 1 行，共 6 行。输出到管道时 `stdio` 整块缓冲，缓冲区跟着 `fork` 复制，4 个进程退出时各写出 2 行，共 8 行（本书虚拟机里 `./a.out | wc -l` 得到 8）。
</details>

2. 主线程调 `pthread_exit()`，另外两个线程继续跑。`/proc/PID/status` 里的状态是什么？这个进程的内存还在吗？

<details><summary>答案</summary>

显示 `Z`：组长已经退出成僵尸，但要等全组线程都退出才能通知父进程。内存还在，另两个线程持有 `mm`；组长自己的 `p->mm` 已经是 `NULL`。Lab 18/2 第 3 步就是这个场景。
</details>

3. 一个驱动在 `open` 里存下 `current`，之后在中断处理函数里给它发信号。哪里不对？怎么改？

<details><summary>答案</summary>

那个任务可能已经退出，`task_struct` 被释放。应该 `get_task_struct()` 持有引用并在 `release` 里归还，或者用 `get_pid(task_pid(current))` 存 `struct pid`，用时 `get_pid_task()` 查。
</details>

---

## 本章小结

- 一个 `task_struct` 是一个可调度的任务；进程是 `tgid` 相同的一组，arm64 的 `current` 读 `sp_el0`。
- 进程和线程的差别是 `CLONE_*` 标志；`fork` 复制账本和页表，数据页写时复制。
- `copy_process()`：复制 `task_struct` 和栈，逐项共享或复制资源，`copy_thread` 摆好现场，挂上链表，唤醒。
- 子进程从 `ret_from_fork` 起步；`execve` 换内容不换 PID。
- 信号先记账，返回用户态时才递送；`SIGKILL` 叫不醒纯 `D`，处理函数里只能用异步信号安全的函数。
- 退出分两步：`do_exit` 交还资源成僵尸，父进程 `wait` 后才回收；孤儿过继给别人。
- 上下文切换：换页表（带 ASID），再存取被调用者保存的寄存器和栈指针。
- 遍历任务链表靠 RCU：读侧不睡，带出去要拿引用。

上一章：[第 17 章](../ch17_memory_debug/README.md)　｜　下一章：[第 19 章](../ch19_scheduler/README.md)
