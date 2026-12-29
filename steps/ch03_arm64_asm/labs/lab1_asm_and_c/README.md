# Lab 03/1　汇编找最大值，C 与汇编互调

> **你会做出**：三个汇编函数：求数组最大值、对每个元素调用一个 C 函数再求和、顺着 x29 列出调用栈。  
> **难度**：★★  
> **需要先会**：[第 03 章](../../README.md) 第 3–5 节

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：max_array：在汇编里找最大值
✓ 第 2 步：sum_map：汇编调用 C 函数
✓ 第 3 步：walk_frames：顺着 x29 走调用链
```

---

## 准备

这个 lab 是一个普通的用户态程序，不是内核模块。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch03/1 1     # fails for now
```

**你只改 `my/funcs.S`。** 函数原型和要求在 `my/lab.h`。测试程序 `main.c`（C）和 `check.S`（汇编）是给好的。`.S` 文件里 `//` 和 `/* */` 都能写注释。

想快一点调试，不开虚拟机也行。`env/lab build ch03/1` 打印出构建目录（`built in …`），进到那里：

```bash
qemu-aarch64-static ./lab1                  # runs all steps
qemu-aarch64-static -g 1234 ./lab1 -d 1     # step 1 only, waits for a debugger
gdb-multiarch lab1 -ex 'target remote :1234' -ex 'break max_array' -ex continue   # in another terminal
```

之后用 `si` 单步、`info registers` 看寄存器。

---

## 第 1 步　找最大值

**做什么**：实现 `long max_array(const long *a, size_t n)`。有符号比较；`n` 为 0 时返回 `LONG_MIN`。

**为什么**：一个循环就用到了读内存、变址、比较和条件选择。

**动手**：`TODO(1)`。进来时 x0 是 `a`，x1 是 `n`，结果留在 x0。这是叶子函数，只用 x0–x15 的话什么都不用保存。可用：`ldr` 后变址、`cmp`、`csel`、`subs`、`b.ne`、`cbz`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：max_array：在汇编里找最大值
    max_array, {3, 9, 2, -4}: expected 9, got 0
```

改对后是 `✓ 第 1 步：max_array：在汇编里找最大值`。如果看到 `got -4`，你用了无符号的条件。

<details><summary>提示</summary>

`LONG_MIN` 是 `0x8000000000000000`，可以直接 `mov x0, #0x8000000000000000`。结果要占 x0，先把指针挪到别的寄存器。

</details>

---

## 第 2 步　汇编调用 C

**做什么**：实现 `sum_map(a, n, f)`：按顺序算 `f(a[0]) + … + f(a[n-1])`。

**为什么**：一旦 `bl`/`blr`，x0–x18 和 x30 都可能被改。这一步逼你用对 AAPCS64。

**动手**：`TODO(2)`。建帧记录（`stp x29, x30, [sp, #-N]!`、`mov x29, sp`）；要跨调用保留的值放进 x19–x28，先存后用；函数指针用 `blr x寄存器` 调用；`N` 是 16 的倍数。

测试怎么抓错：`check.S` 的 `check_call` 在调用你的函数前给 x19–x28 填上记号，返回后逐个核对；传进去的 `f` 会检查 sp 对齐和你的帧记录，返回前故意把 x1–x18 全部写成 −1。

**你应该看到**：`✓ 第 2 步：sum_map：汇编调用 C 函数`。几种常见错误的样子：

```
    sum_map changed x19, which a function must preserve
    sum_map has no frame record: x29 still points to its caller's
    sum_map with n = 5: expected 470, got 49
```

第三个是把累加值放在 x9 里，被 `f` 冲掉了。如果看到以 `killed:` 开头的一行，是程序崩了（段错误等）或者转不出循环（`an endless loop?`），先查序言和尾声是否配对。

<details><summary>提示</summary>

需要保住四样：当前指针、剩下的个数、函数指针、累加和。两对 `stp`，加帧记录，一共 48 字节。

</details>

---

## 第 3 步　自己走调用栈

**做什么**：实现 `walk_frames(lr, max)`：从进来时的 x29 出发，把每个帧记录里的返回地址存进 `lr[]`，遇到 x29 为 0 或存满 `max` 个就停，返回个数。

**为什么**：这就是 `dump_stack()` 干的事。写过一遍，看 Call trace 心里就有底。

**动手**：`TODO(3)`。帧记录是 `{下一个 x29, 返回地址}`，`ldp` 一次读出两个。写数组可以用 `str x4, [x0, w2, sxtw #3]`（下标是 32 位有符号数时的寻址方式）。

**你应该看到**：`✓ 第 3 步：walk_frames：顺着 x29 走调用链`。测试先给你一条手工搭的三节链，再从 `outer → middle → inner` 里调用，核对三个返回地址一个不差。

<details><summary>提示</summary>

不要为 `walk_frames` 自己建帧记录：它是叶子函数，进来时的 x29 就是调用者的记录。

</details>

---

## 做完了？

- 把你的 `funcs.S` 和 `solution/funcs.S` 对照。再看看编译器的版本：`aarch64-linux-gnu-objdump -d lab1 | less`，找 `<middle>`。
- 读一遍 `check.S`：它怎么保存 sp，宏 `expect` 做了什么。

## 想更进一步

- 让 `max_array` 一次用 `ldp` 读两个元素。`n` 是奇数时怎么办？
- 给 `walk_frames` 加上内核那两道检查：fp 要 8 字节对齐，并且比上一个大。

回到：[第 03 章](../../README.md)
