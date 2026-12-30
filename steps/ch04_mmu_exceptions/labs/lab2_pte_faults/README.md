# Lab 04/2　读懂 PTE 和异常

> **你会做出**：一个 PTE 解码器、一个 ESR 解码器，和一组故意触发的异常；还有一张你先猜、再让内核打分的表：`mprotect`、写、`fork` 之后 PTE 变成什么样。  
> **难度**：★★★  
> **需要先会**：[第 04 章](../../README.md) 第 6、7、11 节

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：读出 PTE 的每一位
✓ 第 2 步：预测 mprotect、写、fork 之后的 PTE
✓ 第 3 步：解开 ESR
✓ 第 4 步：在信号处理函数里拿到 ESR 和 FAR
✓ 第 5 步：按要求造出六种异常
```

`./user/faultlab show`（在虚拟机里，`insmod ptread.ko` 之后）的后半段：

```
T_WRITE_READONLY     esr 0x9200004f  ec 0x24  permission  L3  wnr  1  far 0x0000200000000000  SEGV_ACCERR
T_EXEC_NOEXEC        esr 0x8200000f  ec 0x20  permission  L3  wnr -1  far 0x0000200000000000  SEGV_ACCERR
T_READ_PRESENT_PAGE  esr 0x92000007  ec 0x24  translation L3  wnr  0  far 0x0000200000000000  SEGV_ACCERR
T_WRITE_NOWHERE      esr 0x92000044  ec 0x24  translation L0  wnr  1  far 0x0000208000000000  SEGV_MAPERR
T_READ_LEVEL2        esr 0x92000006  ec 0x24  translation L2  wnr  0  far 0x0000200000200000  SEGV_MAPERR
T_READ_KERNEL        esr 0x92000004  ec 0x24  translation L0  wnr  0  far 0xffff000000000000  SEGV_MAPERR
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch04/2 1     # fails for now
```

**你只改 `my/decode.c`。** 它会被 `#include` 进测试程序 `user/faultlab.c`。结构体定义在 `my/decode.h`。

模块 `ptread.c` 是给好的：输入进程号和地址，返回那一页的原始 PTE。它用了 Lab 04/1 禁止的 `apply_to_page_range()`，所以看它不会泄露上一个 lab 的做法。

---

## 第 1 步　解码 PTE

**做什么**：把 64 位描述符拆成 `struct pte_bits` 的每个字段。

**为什么**：读懂这 64 位，就能从 oops 或 `ptdump` 里直接看出一页的权限。

**动手**：`TODO(1)`。位置见第 04 章第 6 节的图。`pfn` 是 bit 12–47。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：读出 PTE 的每一位
    pte 0xe80000480edf43: valid should be 1, got 0
```

测试先用几个写死的值检查你的函数，再读三个真实的页（写过的匿名页、代码页、只读数据页）核对页框号和权限。

---

## 第 2 步　先猜再看

**做什么**：在 `predictions` 表里填 0 或 1：一个私有匿名页经过下表每个操作后，PTE 的 `write`（bit 51）、`rdonly`（AP[2]）、`dirty`（bit 55）、`af`，以及页框和上一行是否相同。

**为什么**：`mprotect`、`fork`、写时复制、访问标志，全都落在这几位上。猜错的地方就是你以前理解错的地方。

**动手**：`TODO(2)`。提示：本内核没开硬件脏位管理（`CONFIG_ARM64_HW_AFDBM` 关着，Cortex-A72 也没有这个硬件），「脏」靠写异常由软件记。`clear_refs` 写 `1` 会清掉进程所有页的访问标志。

**你应该看到**：填完运行，每个猜错的格子报一行，例如 `row 3: you say write = 0, the PTE says ...`；全对时 `✓ 第 2 步：预测 mprotect、写、fork 之后的 PTE`。

<details><summary>提示：几个容易猜错的地方</summary>

- 只读过、没写过的匿名页映射的是哪个页框？（[第 15 章](../../../ch15_page_fault/README.md)）
- `mprotect` 改回可写时，内核会不会顺手把 PTE 直接设成可写？看 `mm/mprotect.c` 的 `can_change_pte_writable()`。
- 子进程退出后父进程再写，需要复制吗？

</details>

---

## 第 3 步　解码 ESR

**做什么**：填 `struct esr_info`：`ec`、`il`、`iss`，以及指令异常和数据异常的类型、级别、读写。

**为什么**：oops 里的 `ESR = ...`、信号里的 ESR，都是这一套编码。

**动手**：`TODO(3)`。`WnR` 只对数据异常有意义，其余填 `-1`；不是翻译、访问标志、权限三类的，`type` 填 `FAULT_OTHER`，`level` 填 `-1`。

**你应该看到**：`✓ 第 3 步：解开 ESR`

---

## 第 4 步　从信号帧里取 ESR 和 FAR

**做什么**：实现 `get_fault_regs()`。

**为什么**：内核给 `SIGSEGV` 处理函数的栈帧里带着这次异常的 ESR 和出错地址。调试器和崩溃收集工具读的就是它。

**动手**：`TODO(4)`。`uc->uc_mcontext.__reserved` 里是一串记录，找 `magic == ESR_MAGIC` 的那个；地址在 `uc_mcontext.fault_address`。内核这一侧在 `arch/arm64/kernel/signal.c`。

**你应该看到**：`✓ 第 4 步：在信号处理函数里拿到 ESR 和 FAR`

---

## 第 5 步　按要求造异常

**做什么**：`trigger_fault()` 按枚举造出指定的那一种异常。`decode.h` 里每个枚举后面写着要求：数据还是指令、类型、级别、读还是写。

**为什么**：能按要求造出来，说明你知道每一种在页表里长什么样。

**动手**：`TODO(5)`。传给你的 `page` 在 `0x200000000000`，写过，可读可写。每种异常在新的子进程里做，你改它的权限不会影响下一种。

**你应该看到**：`✓ 第 5 步：按要求造出六种异常`

<details><summary>提示</summary>

- 第 2 级空项：和 `page` 同在一个 1 GiB、但不在同一个 2 MiB。第 0 级空项：离它 512 GiB 以上。
- 「pagemap 说在、硬件说没有」：你在 Lab 04/1 第 3 步见过。
- 读内核地址得到的级别是 0，不管内核页表里那里有什么：`set_thread_esr()` 改写过。

</details>

---

## 做完了？

- 参考实现在 `solution/`。
- QEMU 里能看到位的变化和异常编码。TLB 里的旧项会不会造成错误结果，这个实验看不出来，也没有测。

---

## 想更进一步

- 加一种「只有 `PROT_EXEC`」的页，然后读它。本书的 CPU 没有 EPAN，先猜结果。

回到：[第 04 章](../../README.md)
