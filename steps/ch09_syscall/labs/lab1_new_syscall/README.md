# Lab 09/1　添加一个系统调用

> **你会做出**：给 6.18 内核添加第 470 号系统调用 `lkd_echo`：按参数结构体的要求复制一段字节（可转大写、可重复），老程序和新程序都能调用。  
> **难度**：★★★  
> **需要先会**：[Lab 06/1](../../../ch06_modules/labs/lab1_stats/README.md)、[第 09 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：系统调用 470 接上了
✓ 第 2 步：结构体的大小和 flags
✓ 第 3 步：复制进来、复制出去
✓ 第 4 步：扩展结构体，老程序照常工作
```

---

## 准备

系统调用表编译在内核里，模块加不进去，所以这个 lab 要**改内核、编内核**。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch09/1       # fails for now
```

第一次运行会把 `$LKD_WORK/linux` 完整复制一份（不含 `.git`）到 `$LKD_WORK/ch09/my/linux`，这是**你自己的内核树**。改哪个文件都可以，别的 lab 用的那份源码不受影响。

时间和磁盘（本书环境，4 核，`-j3`，实测）：

| 什么时候 | 时间 | 磁盘 |
|---|---|---|
| 第一次运行：复制源码树 | 通常不到一分钟 | 源码树约 1.7 GB |
| 还没接线时的测试 | 不编内核，直接用现成的 | 不再增加 |
| 接线后第一次编译 | 约 6 分钟 | 构建目录约 1.6 GB |
| 之后只改 `lkd_echo.c` | 约 15 秒 | 不再增加 |

构建目录是从 `$LKD_WORK/build-base` 复制来的，共享的那份不会被改。即便这样，第一次仍要重编九百多个 C 文件：加一个系统调用号会改动生成的 `unistd_64.h`，几乎处处间接包含它。

做完想收回磁盘：`rm -rf "$LKD_WORK/ch09"`（想从头再来，也删它）。用 `--solution` 运行参考答案会另建一棵树，再占约 3.3 GB。

你写的两个文件在 lab 的 `my/` 里：`lkd_echo.c`（测试时复制到内核树的 `kernel/`）和 `lkd_echo.h`（复制到 `include/uapi/linux/`）。其余改动直接改内核树。编译日志在 `$LKD_WORK/ch09/my/build.log`。

---

## 第 1 步　接线

**做什么**：让内核认识 470 号。一共五处，加一个函数：

| 文件 | 加什么 |
|---|---|
| `scripts/syscall.tbl` | 表的一行：号 470，ABI `common`，名字，入口函数 |
| `init/Kconfig` | `config LKD_ECHO`，`default y` |
| `kernel/Makefile` | `obj-$(CONFIG_LKD_ECHO) += lkd_echo.o` |
| `include/linux/syscalls.h` | `sys_lkd_echo()` 的原型，前面声明 `struct lkd_echo_args;` |
| `kernel/sys_ni.c` | `COND_SYSCALL(lkd_echo);` |
| `my/lkd_echo.c` | `SYSCALL_DEFINE2(lkd_echo, ...)`，先直接 `return 0;` |

**为什么**：`syscall.tbl` 一行生成用户看的 `__NR_lkd_echo` 和内核的表项。`sys_ni.c` 那行是兜底：`CONFIG_LKD_ECHO=n` 时返回 `-ENOSYS`，内核照样链接得过。原型让编译器能核对定义。

**动手**：参数类型是 `struct lkd_echo_args __user *, uargs` 和 `size_t, usize`。对照旁边 `file_setattr` 的写法。470 是 6.18 里下一个空号；真实开发里，号归先合进主线的人。

**你应该看到**：`✓ 第 1 步：系统调用 470 接上了`。没接好时：

```
✗ 第 1 步：系统调用 470 接上了
    lkd_echo(NULL, 0): error 38 (ENOSYS): the kernel has no system call 470
```

接了线但忘了写 `SYSCALL_DEFINE2`，看到的也是它：`COND_SYSCALL` 的弱符号顶上了。测试还检查跟踪点 `syscalls:sys_enter_lkd_echo` 存在，这是 `SYSCALL_DEFINE` 顺手生成的。

---

## 第 2 步　大小和 flags

**做什么**：按这个顺序拒绝坏请求，合法请求仍返回 0：

| 情况 | 返回 |
|---|---|
| `usize` < `LKD_ECHO_ARGS_SIZE_VER0`（32） | `-EINVAL` |
| `usize` > `PAGE_SIZE` | `-E2BIG` |
| 结构体读不到 | `-EFAULT` |
| 比内核认识的大，且多出部分非 0 | `-E2BIG` |
| 不认识的 flag | `-EINVAL` |

**为什么**：今天没检查的位和字节，明天就无法赋予含义。

**动手**：`copy_struct_from_user()` 一次完成中间两行。结构体只复制这一次，之后只看内核里的副本。

**你应该看到**：`✓ 第 2 步：结构体的大小和 flags`。只会 `return 0` 时（节选）：

```
✗ 第 2 步：结构体的大小和 flags
    NULL pointer, size 32: expected error 14 (Bad address), got 0
    size 0: expected error 22 (Invalid argument), got 0
    size 31: expected error 22 (Invalid argument), got 0
    size 4097 (more than a page): expected error 7 (Argument list too long), got 0
```

<details><summary>提示</summary>

测试把结构体放在一页的末尾，后面是没映射的空洞。如果你用 `sizeof(args)` 而不是 `usize` 去读用户内存，这里会露馅。

</details>

---

## 第 3 步　干活

**做什么**：从 `src` 读 `src_len` 字节；`LKD_ECHO_UPPER` 时转大写；写到 `dst`；返回写了多少字节。

| 情况 | 返回 |
|---|---|
| `src_len` > 4096 | `-EINVAL` |
| 要写的比 `dst_len` 多 | `-ENOSPC`，`dst` 一个字节也不动 |
| `src` 或 `dst` 不可访问 | `-EFAULT` |

**为什么**：这是每个驱动和系统调用里最常见的一段：先定上限，复制进来，处理，复制出去。

**动手**：结构体里的指针是 `__aligned_u64`，用 `u64_to_user_ptr()` 转回指针。临时缓冲区用 `memdup_user()`（分配加复制，出错返回 `ERR_PTR`），别忘了 `kfree`。`toupper()` 在 `<linux/ctype.h>`。

**你应该看到**：`✓ 第 3 步：复制进来、复制出去`。测试会给它内核地址、只读页和越过映射末尾的缓冲区。

<details><summary>提示</summary>

`copy_to_user()` 返回的是没复制成功的字节数，非 0 就返回 `-EFAULT`。

</details>

---

## 第 4 步　扩展结构体

**做什么**：第二版加字段 `__aligned_u64 repeat`：输出把输入重复这么多次；0 和 1 都表示一次；大于 16 返回 `-EINVAL`。32 字节的老程序行为不变。

**为什么**：这就是带大小的结构体要换来的东西：不用新号 `lkd_echo2`。

**动手**：改 `my/lkd_echo.h`（字段加在末尾）和 `lkd_echo.c`。想一想：`copy_struct_from_user` 给老程序的 `repeat` 填了什么？乘法 `src_len * repeat` 会不会溢出？

**你应该看到**：`✓ 第 4 步：扩展结构体，老程序照常工作`。先跑测试，看看新程序遇到老内核是什么样（节选）：

```
✗ 第 4 步：扩展结构体，老程序照常工作
    repeat = 3: expected 15, got error 7 (Argument list too long)
    output with repeat = 3: expected "hellohellohello", got ""
```

`E2BIG` 就是老内核在说“你用了我不认识的东西”，程序可以据此降级。

---

## 做完了？

把你的改动看成一个补丁：

```bash
cd "$LKD_WORK/ch09/my/linux"
for f in scripts/syscall.tbl include/linux/syscalls.h kernel/sys_ni.c kernel/Makefile init/Kconfig; do
  diff -u "$LKD_WORK/linux/$f" "$f"
done
```

指针和长度算错一点，测试不一定看得出来，内存却已经越界了。用带 KASAN 的调试内核再跑一遍（在仓库根目录）：

```bash
env/build-kernel.sh debug     # skip if you already have it
CONFIG=debug env/lab test ch09/1
```

它在你的树旁边另建一个 `build-debug`，实测第一次约 8 分钟，再占约 2 GB。测试最后会检查内核日志里有没有报错。

参考答案在 `solution/`：`lkd_echo.c`、`lkd_echo.h` 和 `wiring.patch`。提交给上游还需要手册页、selftests 和 Kconfig 说明，见 `adding-syscalls.rst`。

## 想更进一步

- `env/lab shell` 不认你的内核树；用 `LKD_WORK=$LKD_WORK/ch09/my env/vm shell` 启动你编的内核，看 `/sys/kernel/tracing/events/syscalls/sys_enter_lkd_echo/format`。
- 把 `CONFIG_LKD_ECHO` 关掉重编，确认返回 `ENOSYS`。

回到：[第 09 章](../../README.md)
