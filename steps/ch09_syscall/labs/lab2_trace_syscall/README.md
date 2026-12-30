# Lab 09/2　追踪系统调用，但不改调用表

> **你会做出**：不用 C 库的系统调用、一个几十行的小 strace、一个检查调用表权限的模块、一个旁观 `openat` 的模块、一个禁止建目录的沙箱。  
> **难度**：★★★  
> **需要先会**：[Lab 06/1](../../../ch06_modules/labs/lab1_stats/README.md)、[第 09 章](../../README.md)

---

## 目标

```
✓ 第 1 步：不经过 C 库发系统调用
✓ 第 2 步：自己的小 strace
✓ 第 3 步：系统调用表是只读的
✓ 第 4 步：用 tracepoint 旁观 openat
✓ 第 5 步：用 seccomp 禁止 mkdir
```

---

## 准备

用共享的 base 内核，不用重编。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch09/2 1     # fails for now
```

代码在 `my/`：三个用户程序（`user/`）和两个模块。

---

## 第 1 步　手写 svc

**做什么**：在 `user/rawsys.c` 里写 `raw_syscall3()`，再让 `my_syscall3()` 把错误变成 `-1` 和 `errno`。

**为什么**：亲手放一次寄存器，C 库就没有秘密了。

**动手**：`TODO(1)` 两处。用 `register long x8 asm("x8")` 这样的变量把值钉在寄存器上，内联汇编执行 `svc #0`（[第 03 章](../../../ch03_arm64_asm/README.md)）。`x0` 既是输入又是输出。想清楚 clobber 列表为什么要有 `"memory"`。

**你应该看到**：`✓ 第 1 步：不经过 C 库发系统调用`。在 `env/lab shell ch09/2` 里运行 `./user/rawsys`：

```
hello from svc
write returned 15
getpid matches: 1
raw close(-1): -9
wrapped close(-1): -1 errno 9
raw syscall 1000: -38
```

---

## 第 2 步　小 strace

**做什么**：补完 `user/mystrace.c`：被追踪程序的每个系统调用返回时，向 stderr 打一行 `nr=<号> ret=<返回值>`；结束时打 `exit status N`。

**为什么**：`strace` 就是用 `ptrace` 让目标在每个系统调用的进、出两处停下。

**动手**：`TODO(2)`。
- `ptrace(PTRACE_SETOPTIONS, pid, 0, PTRACE_O_TRACESYSGOOD)`：系统调用停下时的信号是 `SIGTRAP | 0x80`。
- 循环 `ptrace(PTRACE_SYSCALL, …)` 加 `waitpid()`。
- `ptrace(PTRACE_GET_SYSCALL_INFO, pid, sizeof(info), &info)`：`info.op` 区分进入（`entry.nr`）和退出（`exit.rval`）。
- 目标收到的其他信号要原样交还给它。

**你应该看到**：`✓ 第 2 步：自己的小 strace`。`./user/mystrace ./user/victim` 的最后几行：

```
nr=214 ret=263675904
nr=226 ret=0
nr=56 ret=-2
victim
nr=64 ret=7
nr=57 ret=-9
nr=173 ret=72
exit status 3
```

`exit_group`（94）没有出现：它不返回。前面的 `brk`（214）、`mprotect`（226）是 C 库启动时做的。

同样的事用 ftrace 从内核侧看（`events/raw_syscalls`）：

```
 victim-70   [001] .....   2.718618: sys_enter: NR 56 (ffffff9c, 454d98, 0, ffffc94fe6f0, da7401f014f5c59a, 4)
 victim-70   [001] .....   2.718868: sys_exit: NR 56 = -2
```

`openat` 只有 4 个参数，内核照样记下 6 个寄存器。

---

## 第 3 步　问 CPU 能不能写

**做什么**：模块 `sctab` 从参数拿到 `sys_call_table` 的地址，打印第 56 项是哪个函数，以及内核能否写这个地址、一个普通变量、一个 `const` 变量。补上判断函数。

**为什么**：用事实代替“听说它是只读的”，而且不用真的写进去。

**动手**：`sctab.c` 的 `TODO(3)`。指令 `at s1e1w, <addr>` 让硬件按“EL1 写”的权限翻译一次地址，结果在 `PAR_EL1`，最低位为 1 表示翻译失败。之后要 `isb()`。为什么要关中断？

地址怎么给：`insmod sctab.ko table=0x$(awk '$3=="sys_call_table"{print $1}' /proc/kallsyms)`。内核模块链接不到这个符号，root 只能从 `/proc/kallsyms` 抄地址。

**你应该看到**：`✓ 第 3 步：系统调用表是只读的`。`dmesg`：

```
sctab: entry 56 is __arm64_sys_openat
sctab: writable: table=0 variable=1 constant=0
```

<details><summary>提示</summary>

`asm volatile("at s1e1w, %0" : : "r" (addr));`，然后 `read_sysreg(par_el1)`。

</details>

---

## 第 4 步　支持的做法：跟踪点

**做什么**：模块 `openwatch` 挂到 `sys_enter` 跟踪点，只统计指定进程的 `openat`，记下最后一个路径，结果在 `/sys/kernel/debug/openwatch`。

**为什么**：效果就是老教程“hook 系统调用表”想要的，但有登记、有注销、卸载安全。

**动手**：`openwatch.c` 的 `TODO(4)`。
- `sys_enter` 没有导出符号，用 `for_each_kernel_tracepoint()` 按 `tp->name` 找。
- `tracepoint_probe_register()`；探针的原型是 `(void *data, struct pt_regs *regs, long id)`。
- 路径是第二个参数 `regs->regs[1]`，是用户指针：`strncpy_from_user()`。系统调用跟踪点的探针允许缺页。
- 卸载：注销之后调 `tracepoint_synchronize_unregister()`。为什么？

**你应该看到**：`✓ 第 4 步：用 tracepoint 旁观 openat`：

```
opens 3
last /etc/passwd
```

注意它只能**旁观**。你读到路径之后，另一个线程可以改掉字符串，内核再读时打开的是别的文件。拿它做访问控制就错了。

---

## 第 5 步　限制：seccomp

**做什么**：`user/sandbox.c` 装一个过滤器，让 `mkdirat` 返回 `EPERM`，其他照常，然后 `execvp` 参数里的程序。

**为什么**：“不许某个进程做某事”有现成的、无需任何内核代码的办法。

**动手**：`TODO(5)`。
- 先 `prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)`；
- 过滤器是 `struct sock_filter` 数组：读 `seccomp_data.arch`，不是 `AUDIT_ARCH_AARCH64` 就杀掉；读 `nr`，等于 `__NR_mkdirat` 返回 `SECCOMP_RET_ERRNO | EPERM`，否则 `SECCOMP_RET_ALLOW`；
- `syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog)`。

**你应该看到**：`✓ 第 5 步：用 seccomp 禁止 mkdir`。

```
# ./user/sandbox mkdir /tmp/d
mkdir: can't create directory '/tmp/d': Operation not permitted
```

<details><summary>提示</summary>

`BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr))` 装入号；`BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 值, 相等跳几条, 不等跳几条)`。

</details>

---

## 做完了？

用调试内核再跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch09/2`。参考答案在 `solution/`。

## 想更进一步

- 让 `mystrace` 打印名字而不是号，再打印 `openat` 的路径（`PTRACE_PEEKDATA` 或 `process_vm_readv`）。
- 用 kretprobe 在 `__arm64_sys_openat` 上记录返回值（[第 24 章](../../../ch24_oops_ftrace/README.md)）。
- 把过滤器改成“默认拒绝”，看看一个静态链接的程序到底需要哪些调用。

回到：[第 09 章](../../README.md)
