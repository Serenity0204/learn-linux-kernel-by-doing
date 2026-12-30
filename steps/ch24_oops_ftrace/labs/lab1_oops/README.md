# Lab 24/1　五份事故报告

> **你会做出**：从五份真实的 oops 里定位出错的函数、行、指针和成员，再把驱动修好。  
> **难度**：★★★  
> **需要先会**：[第 24 章](../../README.md) 第 4、5 节

---

## 目标

`my/faulty.c` 是一个传感器驱动，命令写给 `/proc/faulty`。它有五个错误，你只知道现象。全部做完：

```
✓ 第 1 步：案件 1
✓ 第 2 步：案件 2
✓ 第 3 步：案件 3
✓ 第 4 步：案件 4
✓ 第 5 步：案件 5
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch24/1 1          # 案件 1：生成报告，批改答案，检验修复
env/lab test ch24/1            # 全部
```

要用 base 内核和 `gdb-multiarch`。每个案件启动两台全新的虚拟机：

1. 用**原始的** `starter/faulty.c` 现场编译一份，触发崩溃，报告存成 `reportN.log`。地址来自你自己的编译。
2. 用**你改过的** `my/faulty.c` 再跑一遍，检查修好了没有。

跑完测试会打印报告路径。那个目录是 `$LKD_WORK/labs/base/ch24-1-my/`，原始模块在里面的 `evidence/faulty.ko`，分析工具都对着它用。没有 `env/lab shell`；想手动复现：

```bash
env/vm shell $LKD_WORK/labs/base/ch24-1-my     # inside: insmod /mnt/evidence/faulty.ko
```

每一步都分两半：先在 `my/answers.txt` 里填答案（行号按 `starter/faulty.c`），再改代码。两半都对才打 `✓`。不要靠读源码猜：从报告推出来，再用源码验证。

工具（在上面那个目录里执行，`L=$LKD_WORK/linux`，先 `export CROSS_COMPILE=aarch64-linux-gnu-`）：

```bash
$L/scripts/faddr2line evidence/faulty.ko 函数+0x偏移/0x长度
gdb-multiarch evidence/faulty.ko          # list *(函数+0x偏移)，ptype /o struct channel
grep Code: report1.log | $L/scripts/decodecode
```

---

## 第 1 步　读状态就死

**做什么**：现象是“`echo "status 7" > /proc/faulty`，shell 被杀掉”。回答出错函数、行、装着坏指针的寄存器、要访问的成员；然后让它返回错误。

**为什么**：最常见的 oops 是空指针加成员偏移。练“寄存器 + 立即数 = 出错地址”。

**动手**：`env/lab test ch24/1 1`。反汇编出错指令，方括号里第一个就是基址寄存器。成员偏移用 `ptype /o` 查。修复时想清楚：通道不存在应该返回什么错误码。

**你应该看到**（修之前）：

```
✗ 第 1 步：案件 1（报告：.../ch24-1-my/report1.log）
```

上面几行列出哪些答案不对，以及修复检查的结果。

<details><summary>提示</summary>

出错地址不一定等于你直觉里“第一个被读的成员”。以指令里的立即数为准。
</details>

---

## 第 2 步　死在库函数里

**做什么**：现象是“改名命令崩在一个内核库函数里”。回答是 `faulty.c` 里**哪个函数**的**哪一行**发起了调用，库函数拿到的坏参数是多少；然后修好。

**为什么**：`pc` 所在的函数常常是无辜的。要沿调用关系找到给错参数的人。

**动手**：看 `pc`，再看调用链。调用链第二行是谁？和 `lr` 对得上吗？返回地址指向调用指令的**下一条**，换算行号时减 4。

**你应该看到**：修之前，修复检查打印 `rename 7 still crashes` 或相应的内核日志行。

<details><summary>提示</summary>

汇编写的叶子函数不建栈帧，它的直接调用者只能从 `lr` 找。
</details>

---

## 第 3 步　奇怪的地址

**做什么**：现象是“关闭会话时，崩在一个很怪的地址上”。回答函数、行、坏指针寄存器的值（16 位十六进制）、这个指针是从哪个成员读出来的；然后修好。

**为什么**：释放后使用（use-after-free）不一定当场死。认出填毒值，就能省掉半天。

**动手**：比较“报告标题里的地址”和“寄存器里的值”，它们的最高字节一样吗？对象是哪个 `kmem_cache` 分出来的、用了什么标志？修好后审计日志仍要打印。

**你应该看到**：

```
    wrong or missing: q3_function(empty) q3_line(empty) q3_value(empty) q3_member(empty)
```

<details><summary>提示</summary>

SLUB 填毒时整个对象是 `0x6b`，最后一个字节是 `0xa5`。小端机器上，最后一个字节是指针的最高位。arm64 的用户和内核地址判断会忽略最高字节。
</details>

---

## 第 4 步　清空队列

**做什么**：现象是“flush 命令崩溃”。回答函数、行、出错地址；然后修好，并且能连续 flush 两次；节点照样要释放，测试会再 flush 1000 次，看内存有没有漏。

**为什么**：边遍历边删除链表节点是经典错误，而 `list_del()` 故意填的毒值让它立刻暴露（[第 02 章](../../../ch02_toolbox/README.md)）。

**动手**：地址的高位是什么？减去什么偏移能得到一个整齐的值？去 `include/linux/poison.h` 对一下。

**你应该看到**（修之前，节选）：

```
    flush failed
    ... Unable to handle kernel paging request at virtual address dead000000000114
```

---

## 第 5 步　卡住的 cat

**做什么**：现象是“一次校准失败之后，`cat /proc/faulty` 再也不返回”。回答崩溃的函数、行、没被释放的锁的名字、卡住的 `cat` 的状态字母；然后修好。

**为什么**：oops 只杀进程，不解锁。真正被用户发现的常常是后面的“卡死”，而原因在几分钟前的日志里。

**动手**：找到 `[#1]` 报告，看它死在加锁和解锁之间的哪里。虚拟机里可以看 `cat /proc/<pid>/status` 和 `/proc/<pid>/stack`。

**你应该看到**（修之前，节选）：

```
    calib 2 still crashes
```

<details><summary>提示</summary>

修复时每一条提前返回的路径都要解锁。内核里常用 `goto` 或 `guard(mutex)`。
</details>

---

## 做完了？

五步全 `✓` 就完成了。回想一下：哪几个案件里，`pc` 所在的函数不是该改的地方？

## 想更进一步

- 用 `CONFIG=debug` 手动跑原始模块的案件 3，看 KASAN 能多告诉你什么（它给自己的 `kmem_cache` 也做检查）。
- `echo 1 > /proc/sys/kernel/panic_on_oops` 后再触发一次，对比结果。
- 用 `decode_stacktrace.sh` 一次处理整份报告。

回到：[第 24 章](../../README.md)
