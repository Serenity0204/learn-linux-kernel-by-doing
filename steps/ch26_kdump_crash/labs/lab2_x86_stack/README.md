# Lab 26/2　手工恢复 x86_64 的调用栈

> **你会做出**：拿到一份没有 `Call Trace` 的崩溃报告和一段原始栈内存，靠反汇编把调用链和两个参数找回来。  
> **难度**：★★★  
> **需要先会**：[第 26 章](../../README.md) 第 8、9 节

---

## 目标

```
✓ 第 1 步：栈上哪些字像返回地址
✓ 第 2 步：真正的调用链
✓ 第 3 步：栈里保存的值
```

内核走哪条路、每个数是多少，都在加载模块时随机决定，所以答案只对你这一份现场成立。`case/lkdx.c` 查完再看。

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
steps/ch26_kdump_crash/labs/lab2_x86_stack/kernel/build.sh   # 小型 x86_64 内核：约 150 MB，3 个编译任务约 2 分钟
env/lab test ch26/2 1
```

需要内核源码（`env/build-kernel.sh` 第一次运行时下载）、`qemu-system-x86_64`（`sudo apt install qemu-system-x86`）、`cpio`，以及 x86_64 的编译器：x86 电脑用自带的 gcc，并装 `libelf-dev`；arm64 电脑装 `gcc-x86-64-linux-gnu`（这种情况未在本环境验证）。

测试启动一台 x86_64 虚拟机（没有 shell，加载模块就崩溃），把现场放在 `$LKD_WORK/labs/base/ch26-2-my.case/`：

| 文件 | 内容 |
|---|---|
| `report.txt` | oops（`Call Trace` 已删掉）、模块函数地址表、从 RSP 到栈顶的原始内容 |
| `System.map` | 内核自身的函数地址（本内核没开地址随机化） |
| `lkdx.ko`、`vmlinux` | 用来反汇编 |

现场一直保留，想换一条路径：`NEW_DUMP=1 env/lab test ch26/2 1`。答案写在 `my/answers.txt`。想自动化的话，另写 `my/unwind.py`（参数是现场目录，打印 `key=value`），测试发现有它就用它。

---

## 第 1 步　哪些字像返回地址

**做什么**：数出栈里有几个 8 字节值指向代码：内核的 `_stext` 到 `_etext`，或模块某个函数的内部。填 `candidates`。

**为什么**：没有帧指针时，这是最原始的办法，内核日志里带 `?` 的行就是这么扫出来的。先看清它会多报多少。

**动手**：模块函数的范围看 `lkdx map:` 行（`函数名+0x0/长度`），内核范围查 `System.map`。每行 `lkdx stack:` 有两个字。

**你应该看到**：

```
✓ 第 1 步：栈上哪些字像返回地址
```

---

## 第 2 步　只留下真的

**做什么**：从出错的函数一直走到 `do_one_initcall`。填 `chain`（函数名）和 `ret_slots`（每个返回地址放在栈的哪个地址上）。

**为什么**：这就是 `crash` 里 `bt` 替你做的事。它做错或做不了的时候，只能手算。

**动手**：反汇编模块：`x86_64-linux-gnu-objdump -d --no-show-raw-insn lkdx.ko`（x86 电脑直接用 `objdump`）。对当前函数看序言：几个 `push`、`sub` 了多少。返回地址就在 `RSP + 这些字节数` 处。然后 RSP 加 8，换成调用者，重复。模块入口在反汇编里叫 `init_module`，答案里写 `lkdx_init`。

**核对**：第 1 步数出来、但没进调用链的值，在 `do_one_initcall` 以下的那些（地址更低），每一个都要说得出为什么不是（第 26 章第 9 节的三条理由）。更高处的是 `do_one_initcall` 的调用者和更老的残留，这一步不用管。

**你应该看到**：

```
✓ 第 2 步：真正的调用链
```

<details><summary>提示</summary>

第一步：`lkdx_submit` 只 `push %rbx`，所以它的返回地址在 `RSP+8`。只算函数开头、第一个 `call` 或跳转之前的指令。
</details>

---

## 第 3 步　找回两个值

**做什么**：填 `req_id`（`lkdx_request` 的第一个参数）和 `sector`（`lkdx_read` 或 `lkdx_write` 算出、当第一个参数传给下一层的值）。

**为什么**：x86_64 的参数在寄存器里，崩溃时早被覆盖了。但跨调用还要用的值，会放在“被调用者保存”的寄存器里，下一个想用这个寄存器的函数会先把旧值 `push` 到栈上。

**动手**：看 `lkdx_request` 开头把 `%rdi` 搬到了哪个寄存器。再往出错方向找第一个 `push` 这个寄存器的函数，按 push 的顺序算出那一格：第 1 个 push 在返回地址下面 8 字节，第 2 个下面 16 字节。一直没人 push，它就还在寄存器里。`sector` 同理：看调用之前哪个寄存器和 `%rdi` 是同一个值。

**你应该看到**：

```
✓ 第 3 步：栈里保存的值
```

<details><summary>提示</summary>

小心被调用函数里的寄存器：它收到参数后可能接着拿这个寄存器做加法。要找的是调用者那一份的备份。
</details>

---

## 做完了？

打开 `$LKD_WORK/labs/base/ch26-2-my.case/serial.log`，里面有内核用 ORC 解出的 `Call Trace`，对一对。数一数带 `?` 的行。

## 想更进一步

- 写 `unwind.py`，换十份现场都能解对（参考答案在 `solution/unwind.py`，自己写完再看）。
- 删掉 `case/Kbuild` 里的 `-fno-ipa-ra`，再看反汇编：参数躲到了哪里？（开了 ftrace 的生产内核编译时没有这种优化。做完记得改回来。）

回到：[第 26 章](../../README.md)
