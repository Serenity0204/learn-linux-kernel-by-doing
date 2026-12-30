# 第 09 章　系统调用

> **这一章你会得到**：能说清一次 `write()` 从 C 库到内核再回来经过了什么；会给内核添加一个设计得当的系统调用；知道为什么不该从模块里改系统调用表，以及该用什么代替。  
> **内核源码**：`arch/arm64/kernel/{entry.S,entry-common.c,syscall.c}`、`arch/arm64/include/asm/syscall_wrapper.h`、`scripts/syscall.tbl`、`include/linux/uaccess.h`、`Documentation/process/adding-syscalls.rst`  
> **Labs**：[Lab 09/1　添加一个系统调用](labs/lab1_new_syscall/README.md)、[Lab 09/2　追踪系统调用，但不改调用表](labs/lab2_trace_syscall/README.md)

---

## 1. 为什么需要系统调用？

你的程序要往屏幕写一行字。屏幕、磁盘、网卡都归内核管，用户态的代码连它们的寄存器都碰不到（[第 04 章](../ch04_mmu_exceptions/README.md)）。那就只能请内核代劳。

“请”的方式不能是直接调用内核函数：那样程序可以跳到函数中间，绕过权限检查。所以 CPU 只给了一个受控的入口：一条专门的指令，执行后特权级升高，同时跳到**内核事先规定好**的地址。你只能说“我要办几号业务、参数是这些”。这就是**系统调用（system call）**。

---

## 2. 类比：银行柜台

![银行柜台](images/ch09_window.svg)

| 银行里的东西 | 内核里的东西 |
|---|---|
| 大厅里的客户 | 用户态程序（EL0） |
| 业务单：业务号和几个空格 | 寄存器：`x8` 放系统调用号，`x0`–`x5` 放参数 |
| 递单口 | `svc #0` 指令 |
| 业务目录 | `sys_call_table` |
| 办事员核对证件和材料 | 权限检查、参数检查 |
| 把客户的材料复印进柜台再看 | `copy_from_user()` |
| 回执 | 返回值：结果，或负的错误码 |

和真银行不同的一点：办事的不是另一个人。还是你这个进程、还是这颗 CPU，只是换到了内核栈上、以更高的特权级接着执行。`current` 没有变。

---

## 3. 寄存器约定

C 库里的 `write(1, buf, 15)` 做的事很少：把号和参数放进寄存器，执行一条指令，再看返回值。

| | ARM64 | x86-64 |
|---|---|---|
| 指令 | `svc #0` | `syscall` |
| 系统调用号 | `x8` | `rax` |
| 参数 1–6 | `x0 x1 x2 x3 x4 x5` | `rdi rsi rdx r10 r8 r9` |
| 返回值 | `x0` | `rax` |
| `write` 的号 | 64 | 1 |

两点要记：

- **号是按架构分的**。同一个 `write`，ARM64 是 64，x86-64 是 1。
- x86-64 的第 4 个参数用 `r10`，而不是函数调用约定里的 `rcx`：`syscall` 指令自己要用 `rcx` 存返回地址。
- 最多 6 个参数。更多的参数放进结构体，传指针。

自己写一遍就是这样（Lab 09/2 第 1 步）：

```c
register long x8 asm("x8") = SYS_write;
register long x0 asm("x0") = 1;			/* fd */
register long x1 asm("x1") = (long)msg;
register long x2 asm("x2") = len;

asm volatile("svc #0" : "+r" (x0) : "r" (x8), "r" (x1), "r" (x2) : "memory", "cc");
/* x0: bytes written, or -errno */
```

### 3.1 错误怎么返回

内核只用 `x0` 一个寄存器。出错时返回**负的错误码**，比如 `-9`（`EBADF`）。C 库看到返回值落在 `-4095` 到 `-1` 之间，就把它取反存进 `errno`，函数返回 `-1`。所以：

- 内核代码里写 `return -EINVAL;`，没有 `errno` 这个东西；
- `errno` 是 C 库的变量，每个线程一份；成功时不会清零，只在返回 `-1` 之后看。

---

## 4. 一次往返

![往返路径](images/ch09_path.svg)

`svc` 是一种同步异常，走[第 04 章](../ch04_mmu_exceptions/README.md)讲过的异常向量 `el0t_64_sync`。汇编把全部通用寄存器存到内核栈上的 `struct pt_regs`，C 代码读 `ESR_EL1` 发现原因是 SVC：

```c
/* arch/arm64/kernel/entry-common.c */
static void noinstr el0_svc(struct pt_regs *regs)
{
	arm64_enter_from_user_mode(regs);
	cortex_a76_erratum_1463225_svc_handler();
	fpsimd_syscall_enter();
	local_daif_restore(DAIF_PROCCTX);	/* interrupts on again */
	do_el0_svc(regs);
	arm64_exit_to_user_mode(regs);
	fpsimd_syscall_exit();
}
```

所以系统调用里开着中断，可以睡眠，是进程上下文。

`do_el0_svc()` 从 `regs->regs[8]` 取号，再到 `invoke_syscall()`：

```c
/* arch/arm64/kernel/syscall.c, invoke_syscall() */
	add_random_kstack_offset();

	if (likely(scno < sc_nr)) {
		syscall_fn_t syscall_fn;
		syscall_fn = syscall_table[array_index_nospec(scno, sc_nr)];
		ret = __invoke_syscall(regs, syscall_fn);
	} else {
		ret = do_ni_syscall(regs, scno);	/* -ENOSYS */
	}

	syscall_set_return_value(current, regs, 0, ret);	/* into x0 */
```

在查表之前，`el0_svc_common()` 还看一眼线程标志：有没有 `ptrace`、seccomp、系统调用跟踪点或审计要处理（`_TIF_SYSCALL_WORK`）。没有就直接查表，这是常见的快路径。

### 4.1 表里的函数只收一个参数

表里放的是 `__arm64_sys_write(const struct pt_regs *regs)`，不是 `sys_write(fd, buf, count)`。`SYSCALL_DEFINE3(write, ...)` 这个宏展开成三层（`arch/arm64/include/asm/syscall_wrapper.h`）：

```c
__arm64_sys_write(regs)		/* takes x0, x1, x2 out of pt_regs */
  -> __se_sys_write(long, long, long)	/* cuts each one to its real type */
    -> __do_sys_write(unsigned int fd, const char __user *buf, size_t count)
					/* the body you write */
```

为什么绕这么一圈？

- 参数从保存下来的 `pt_regs` 里取，用户放在其他寄存器里的任意值不会顺着调用链流进内核；
- 用户可以在 `int` 参数的寄存器高 32 位里塞垃圾，`__se_` 这层把它截断或符号扩展成声明的类型。历史上少做这一步出过安全问题。

Lab 09/2 里会看到：跟踪点打印出的是全部 6 个寄存器，`close(-1)` 后面那 5 个是上次剩下的值。

### 4.2 回去之前

返回用户态之前，`exit_to_user_mode_loop()`（`kernel/entry/common.c`）处理欠下的事：

```c
	while (ti_work & EXIT_TO_USER_MODE_WORK) {
		/* ... interrupts on ... */
		if (ti_work & (_TIF_NEED_RESCHED | _TIF_NEED_RESCHED_LAZY))
			schedule();
		/* ... */
		if (ti_work & (_TIF_SIGPENDING | _TIF_NOTIFY_SIGNAL))
			arch_do_signal_or_restart(regs);
		/* ... */
	}
```

该让出 CPU 就在这里让（[第 19 章](../ch19_scheduler/README.md)）；有信号就在这里递送（[第 18 章](../ch18_process/README.md)）。

**系统调用重启**也在这里。睡眠中的系统调用被信号打断时，返回内部错误码 `-ERESTARTSYS`（[第 08 章](../ch08_waiting/README.md)）。`arch_do_signal_or_restart()` 决定用户看到什么：

- 处理函数带 `SA_RESTART`，或者根本没有处理函数要运行：把 `x0` 恢复成原来的值，`pc` 退回 4 字节，`svc` 再执行一次，用户毫无察觉；
- 否则用户看到 `-1`，`errno == EINTR`。

`nanosleep` 这类带超时的调用不能原样重来（会睡得更久），它返回 `-ERESTART_RESTARTBLOCK`：要运行处理函数时，即使带了 `SA_RESTART`，用户也看到 `EINTR`；没有处理函数要运行时，内核改为发起 `restart_syscall`，按记下的到期时间接着睡。

---

## 5. 用户给的指针

系统调用的参数全部来自用户，一个也不能信。指针尤其如此：它可能是空的、指向没映射的地方，或者**指向内核内存**。

```c
if (copy_from_user(&req, ubuf, sizeof(req)))	/* returns the bytes NOT copied */
	return -EFAULT;
```

- `copy_from_user()` / `copy_to_user()` 先确认地址在用户空间范围，再复制；中途缺页能处理的就处理，处理不了就返回没复制成功的字节数，而不是让内核崩溃。复制失败的目标尾部会被清零。
- ARM64 的 PAN 让内核平时直接解引用用户指针会出错，上面两个函数会临时放行（[第 04 章](../ch04_mmu_exceptions/README.md)）。
- `__user` 是给静态检查工具 sparse 看的记号（`make C=1`），表示“这个地址属于用户，不能直接 `*p`”。编译器本身不检查它。
- 只传一个整数时用 `get_user()` / `put_user()`。

### 5.1 只读一次（TOCTOU）

![double fetch](images/ch09_fetch.svg)

检查时间和使用时间之间有空隙（time of check to time of use）。同一进程的另一个线程随时能改用户内存：

```c
/* wrong: two fetches */
if (get_user(len, &req->len) || len > sizeof(buf))
	return -EINVAL;
if (copy_from_user(&hdr, req, sizeof(hdr)) ||
    copy_from_user(buf, hdr.data, hdr.len))	/* hdr.len may differ from len */
```

规则：整个请求**复制一次**到内核，之后检查和使用都用这份副本。这类错误有个名字：double fetch。

### 5.2 Spectre v1 和 array_index_nospec

```c
if (idx >= ARRAY_SIZE(tbl))
	return -EINVAL;
idx = array_index_nospec(idx, ARRAY_SIZE(tbl));
return tbl[idx];
```

已经检查过范围，为什么还要一行？CPU 会**推测执行**：在比较结果出来之前就猜“没越界”，先把 `tbl[idx]` 读进缓存。猜错了结果会丢掉，缓存里的痕迹却能被测量出来。`array_index_nospec()` 用算术生成掩码，让越界下标在推测执行时也只能变成 0。来自用户的值要当数组下标时加上它，`invoke_syscall()` 就是例子。

---

## 6. 不进内核的“系统调用”：vDSO

![vDSO](images/ch09_vdso.svg)

有些事只读不写，又调用得非常频繁，读时钟就是典型。内核把一小段代码（**vDSO**）映射进每个进程，让它在用户态读计数器 `CNTVCT_EL0`，再用内核维护的只读数据页换算成时间。C 库的 `clock_gettime()` 默认走这里。

ARM64 的 vDSO 导出 `__kernel_clock_gettime`、`__kernel_gettimeofday`、`__kernel_clock_getres`、`__kernel_getrandom` 和信号返回用的 `__kernel_rt_sigreturn`（`arch/arm64/kernel/vdso/vdso.lds.S`）。计数器不可用时，这些函数自己退回去执行 `svc`。

在本书的虚拟机里量一下（`demo/cost.c`）：

```
clock_gettime, vDSO       123 ns
clock_gettime, syscall  43657 ns
getppid, syscall        22178 ns
syscall / vDSO = 354.9
```

**只看比例，不要记这些纳秒数。** 虚拟机是纯软件模拟的，进出特权级在模拟器里格外贵。真机上的数字和倍数都小得多（未在本环境验证）。结论方向不变：系统调用有固定开销，高频路径要少进内核、一次多做事。

`strace` 看不到走 vDSO 的调用：根本没有发生系统调用。

---

## 7. 设计一个新的系统调用

系统调用是 **ABI**：一旦发布，就要永远支持。动手之前先读 `Documentation/process/adding-syscalls.rst`，它的要点：

| 规则 | 原因 |
|---|---|
| 带 `flags`，不认识的位返回 `-EINVAL` | 否则程序可能一直传着垃圾，这个位以后就不能用了 |
| 参数多就放进结构体，带上大小 | 以后能加字段 |
| 用 **fd** 指代内核对象（进程用 pidfd），不用 pid 之类的号 | pid 会被回收重用，你操作到的可能是另一个进程 |
| 返回新 fd 时支持 close-on-exec | 避免 `fork`+`execve` 的竞争漏出描述符 |
| 结构体里指针用 `__aligned_u64` | 32 位和 64 位程序看到同样的布局 |
| 要特权就检查合适的 capability；操作别的进程用 `ptrace_may_access()` | 别让它变成提权入口 |

历史上 `dup2`→`dup3`、`pipe`→`pipe2`、`renameat`→`renameat2` 都是因为第一版没留 `flags`，只好再加一个号。

### 7.1 带大小的结构体

![结构体扩展](images/ch09_struct.svg)

`copy_struct_from_user()`（`include/linux/uaccess.h`）把图里的规则写好了：

```c
	size_t size = min(ksize, usize);
	size_t rest = max(ksize, usize) - size;
	/* ... */
	if (usize < ksize) {
		memset(dst + size, 0, rest);		/* old program */
	} else if (usize > ksize) {
		int ret = check_zeroed_user(src + size, rest);	/* new program */
		if (ret <= 0)
			return ret ?: -E2BIG;
	}
	if (copy_from_user(dst, src, size))
		return -EFAULT;
```

`openat2`、`clone3`、`sched_setattr` 都是这个模式。调用者还要自己拒绝小于第一版的 `usize`。

### 7.2 也许不需要系统调用

| 你要做的事 | 更合适的接口 |
|---|---|
| 操作某个设备或驱动 | 字符设备 + `ioctl`（[第 07 章](../ch07_chardev/README.md)）：模块里就能做，不占全局的号 |
| 看或改一个属性值 | sysfs：一个文件一个值（[第 07 章](../ch07_chardev/README.md)） |
| 内核主动通知、消息格式会扩展、多方订阅（网络配置等） | netlink |
| 围绕一个文件或进程的小开关 | `fcntl`、`prctl` |
| 在内核里按用户给的逻辑处理事件 | eBPF（[第 25 章](../ch25_perf_ebpf/README.md)） |
| 大量 I/O，嫌每次一个系统调用太贵 | io_uring |

**io_uring 的轮廓**：用户和内核共享两个环形队列。用户往**提交环**里放请求，内核往**完成环**里放结果。放 100 个请求只要一次 `io_uring_enter`；开了 `SQPOLL` 时有内核线程轮询提交环，忙的时候可以一次系统调用都不用。注意：这些操作不经过系统调用表，按系统调用过滤的工具（seccomp、`strace`）看不到环里的每个请求。

### 7.3 32 位兼容（compat）

64 位内核跑 32 位 ARM 程序时（`CONFIG_COMPAT`），走另一套入口和另一张表：号在 `r7`，查 `compat_sys_call_table`，指针只有 32 位。参数里含 `long`、指针或对齐敏感的结构体时，就需要 `COMPAT_SYSCALL_DEFINE` 做转换。上表的“用 `__aligned_u64`”正是为了免掉这件事。本书的内核没开 compat，这一段未在本环境验证。

---

## 8. 为什么不该从模块里改系统调用表

老教程常让模块找到 `sys_call_table`，把某一项换成自己的函数。在 6.18 上这条路是有意堵死的，即使绕过去也会出事。

**堵死了什么**：

- 符号没有导出。模块直接引用它，链接阶段就失败：

  ```
  ERROR: modpost: "sys_call_table" [bad.ko] undefined!
  ```

- 表声明为 `const`，落在 `.rodata`。启动时 `mark_rodata_ro()` 把这一段映射成只读，写进去会 oops。Lab 09/2 第 3 步让你只“问”CPU 能不能写，不真的写。
- `kallsyms_lookup_name()` 从 5.7 起不再导出。
- x86-64 从 6.9 起（部分稳定版内核也移植了这个改动）分发系统调用**根本不查这张表**，而是一个编译出来的 `switch`（`arch/x86/entry/syscall_64.c`，源码注释写着表只留给跟踪代码用）。改了也没有效果。ARM64 目前仍然查表。

**绕过只读之后还会坏什么**：

- 卸载模块时，可能还有进程睡在你的替换函数里，醒来跳进已经释放的内存；没有任何锁或计数能保护你。
- 两个模块先后替换同一项，按错误顺序卸载，表里就留下悬空指针。
- 漏网：compat 程序走另一张表，io_uring 不走表，vDSO 不进内核。用它做“安全监控”是假的。

**支持的做法**：

| 目的 | 用什么 |
|---|---|
| 观察系统调用 | `strace`（ptrace）、跟踪点、perf、eBPF |
| 观察或修改某个内核函数 | kprobe（[第 24 章](../ch24_oops_ftrace/README.md)）、livepatch |
| 限制一个进程能调什么 | seccomp |
| 全系统的安全策略 | LSM（含 BPF LSM） |

### 8.1 seccomp 的轮廓

进程给自己装一段过滤程序（经典 BPF 指令），之后每个系统调用进来，内核先跑过滤器：允许、返回指定错误、杀掉进程，或者通知另一个进程来裁决。过滤器会被子进程继承，装上就拿不掉。它只看得到系统调用号、架构和 6 个参数**值**，不能解引用指针：就算能读到路径字符串，别的线程也能在检查之后改掉它（又是 TOCTOU）。容器运行时和浏览器沙箱都用它。

---

## 9. 版本差异

| 书和网上的旧写法 | 6.18 的情况 |
|---|---|
| `int 0x80`、`sysenter`（32 位 x86）；`swi`（ARM32） | ARM64 用 `svc #0`，x86-64 用 `syscall` |
| 内核函数叫 `sys_write` | 表里是 `__arm64_sys_write` / `__x64_sys_write`，参数是 `pt_regs`；在内核里调用要用 `ksys_write()` 这类辅助函数 |
| ARM64 加系统调用改 `include/uapi/asm-generic/unistd.h` | 6.11 起改 `scripts/syscall.tbl`（`arch/arm64/tools/syscall_64.tbl` 是指向它的符号链接） |
| `set_fs(KERNEL_DS)` 后用内核指针调系统调用 | `set_fs()` 已删除（5.10 起逐步去掉） |
| `access_ok(VERIFY_READ, p, n)` | 5.0 起只有两个参数 |
| 模块里用 `kallsyms_lookup_name` 找表、清 CR0 写保护位 | 不再导出；x86 的 `native_write_cr0()` 会把写保护位改回来并告警；分发也不查表了 |

---

## 10. 跑起来

编译 `demo/` 里的两样东西，在虚拟机里运行。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
d=$(mktemp -d); cp steps/ch09_syscall/demo/* "$d/"
aarch64-linux-gnu-gcc -static -O2 -o "$d/cost" "$d/cost.c"
env/vm run -d "$d" './cost; sh trace.sh'
```

`cost` 的输出见第 6 节。`trace.sh` 用 function_graph 画出一次 `write()` 在内核里的调用树（开头部分）：

```
 1)               |  __arm64_sys_write() {
 1)               |    ksys_write() {
 1) ! 141.056 us  |      fdget_pos();
 1)               |      vfs_write() {
 1)               |        rw_verify_area() {
 1) + 10.192 us   |          security_file_permission();
 1) + 24.768 us   |        }
 1)               |        __might_sleep() {
 1)   1.312 us    |          __might_resched();
 1)   4.384 us    |        }
```

`ksys_write`、`vfs_write`、`rw_verify_area` 这条主干在 `fs/read_write.c` 里。跟踪期间来了中断的话，中断处理的函数会夹在中间，你看到的不一定和上面一模一样。时间同样只看比例。

---

## 11. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 直接 `*uptr` 或对用户指针 `memcpy` | PAN 下 oops；能用时就是安全漏洞 | `copy_from_user` / `get_user` |
| `ret = copy_from_user(...); return ret;` | 返回“剩余字节数”这个正数，用户以为成功 | `return -EFAULT` |
| 同一字段从用户内存读两次 | double fetch | 复制一次，用副本 |
| 不检查未知 `flags` | 这些位以后无法启用 | `if (flags & ~KNOWN) return -EINVAL;` |
| 用户给的长度直接 `kmalloc(len)`、`len * n` | 耗尽内存、整数溢出 | 先设上限，再算 |
| 返回内核结构体时有填充字节没清 | 泄漏内核栈内容 | 先 `memset`，或结构体不留空洞 |
| 用 `syscall(470, ...)` 却不处理 `ENOSYS` | 老内核上莫名失败 | 检查 `ENOSYS` 并退回旧办法 |

---

## 12. Labs

| Lab | 做什么 |
|---|---|
| [09/1 添加一个系统调用](labs/lab1_new_syscall/README.md) | 在自己的一份内核树里加 `lkd_echo`：登记号、检查参数、可扩展结构体 |
| [09/2 追踪系统调用，但不改调用表](labs/lab2_trace_syscall/README.md) | 手写 `svc`、小 strace、验证表只读、跟踪点、seccomp |

<!-- labs -->

---

## 13. 面试常见问题

<details><summary>从用户程序调用 write() 到内核函数执行，经过了什么？（ARM64）</summary>

C 库把号 64 放进 `x8`、参数放进 `x0`–`x2`，执行 `svc #0`。CPU 升到 EL1，跳到异常向量，汇编把寄存器存成 `pt_regs`。C 代码从 `ESR_EL1` 认出 SVC，开中断，处理跟踪和 seccomp，按号查 `sys_call_table`，调用 `__arm64_sys_write(regs)`。返回值写回 `regs` 的 `x0`，返回前处理调度和信号，最后 `eret`。

</details>

<details><summary>系统调用和普通函数调用有什么区别？为什么贵？</summary>

函数调用在同一特权级内跳转；系统调用经异常进入更高特权级，入口地址由内核规定。开销来自保存和恢复全部寄存器、安全缓解措施、进出时的各种检查，以及缓存和分支预测的扰动。所以高频的读时钟走 vDSO，大批 I/O 用批量接口或 io_uring。

</details>

<details><summary>内核为什么不能直接解引用用户指针？copy_from_user 做了什么？</summary>

指针可能无效，也可能指向内核内存；页还可能没换入。`copy_from_user` 检查地址范围，临时允许访问用户页，缺页时走异常表修复，失败返回未复制的字节数。直接解引用在开了 PAN 的 ARM64 上会立刻出错。

</details>

<details><summary>什么是 TOCTOU / double fetch？怎么避免？</summary>

内核对同一块用户内存读两次，两次之间另一个线程改了它，于是检查过的值和实际使用的值不同。避免办法是只复制一次，之后只用内核副本。

</details>

<details><summary>设计一个新系统调用要考虑什么？</summary>

先问能否用 ioctl、sysfs、netlink 等现有机制。要做就考虑扩展性（`flags`，带大小的结构体）、未知值一律拒绝、用 fd 指代对象、权限检查、32 位兼容，并提供手册页和自测。ABI 发布后不能改坏。

</details>

<details><summary>为什么不应该在模块里 hook 系统调用表？用什么代替？</summary>

表是只读且未导出的；x86-64 新内核分发时已不查表；替换函数在卸载时可能还有人在里面执行；compat、io_uring 等路径绕得过去。观察用跟踪点或 eBPF，改某个函数用 kprobe 或 livepatch，限制权限用 seccomp 或 LSM。

</details>

---

## 14. 练习

1. `read()` 返回 `-1`，`errno` 是 `EFAULT`。内核函数返回的值是多少？
<details><summary>答案</summary>

`-14`（`-EFAULT`），在 `x0` 里。C 库把它换成 `-1` 和 `errno = 14`。

</details>

2. 内核认识 32 字节的结构体。程序传 `usize = 48`，第 33 字节是 5。返回什么？如果内核升级到认识 40 字节、第 33–40 字节是新字段呢？
<details><summary>答案</summary>

旧内核返回 `-E2BIG`。新内核把这 8 字节当新字段处理；再后面的 8 字节必须全 0。

</details>

3. seccomp 过滤器为什么要先检查 `arch`？
<details><summary>答案</summary>

系统调用号按架构不同。支持 compat 的内核上，32 位入口的同一个号可能是另一个调用；只看号会被绕过。

</details>

---

## 本章小结

- 系统调用是用户态进内核的受控入口。ARM64：号在 `x8`，参数在 `x0`–`x5`，指令 `svc #0`，结果在 `x0`。
- 错误用负数返回，`errno` 是 C 库做的转换。
- 路径：异常向量 → `el0_svc` → `invoke_syscall` → `__arm64_sys_*`；返回前处理调度、信号和重启。
- 用户的一切都不可信：`copy_from_user`、只复制一次、下标用 `array_index_nospec`。
- vDSO 让读时钟这类调用不进内核。
- 新系统调用要能扩展：未知 `flags` 拒绝，结构体带大小。多数需求其实用现有接口就够。
- 不改系统调用表；用跟踪点、kprobe、seccomp、LSM。

---

上一章：[第 08 章　等待](../ch08_waiting/README.md)　｜　下一章：[第 10 章　设备模型](../ch10_device_model/README.md)
