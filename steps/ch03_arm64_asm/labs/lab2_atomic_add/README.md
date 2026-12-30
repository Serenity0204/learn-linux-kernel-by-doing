# Lab 03/2　用内联汇编写原子加

> **你会做出**：一个头文件里的几个内联函数：先是会丢数的加法，再是 LL/SC 版、LSE 版，最后按 CPU 能力二选一。  
> **难度**：★★★  
> **需要先会**：[第 03 章](../../README.md) 第 8、9 节；模块的装载和日志（[Lab 06/1](../../../ch06_modules/labs/lab1_stats/README.md)，没做过也能做：这里只改一个头文件）

---

## 目标

做完之后，全部测试是这样的（丢失的个数每次不同）：

```
✓ 第 1 步：plain_fetch_add：ldr、add、str（不是原子的）
    plain: 4 threads x 200000: counter = 602916, lost 197084
✓ 第 2 步：llsc_fetch_add：ldxr、stxr 循环
✓ 第 3 步：lse_fetch_add：一条 ldadd
✓ 第 4 步：my_add：两条路径，和内核的 atomic_add 混用
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch03/2 1     # fails for now
```

这台虚拟机用 `-cpu neoverse-n1`（默认的 cortex-a72 没有 LSE）和 4 个 CPU，见 `vm.conf`。

**你只改 `my/my_atomic.h`。** 全部用内联汇编写，不许调内核的 `atomic_*`、`cmpxchg`，也不许用 `__atomic` 内置函数；第 1 步也要写汇编，不能用 C 语句代替（`test.sh` 会查源码）。测试模块 `atomtest.c` 除了跑结果，还会读出你的函数的机器指令，看用的是不是要求的那几种。

---

## 第 1 步　不原子的版本

**做什么**：`plain_fetch_add(i, v)`：用 `ldr`、`add`、`str` 给 `*v` 加 `i`，返回旧值。

**为什么**：先把操作数和约束练对，再亲眼看到丢数。

**动手**：`TODO(1)`。模板三条指令；`old`、`new` 是输出，`*v` 是又读又写的内存操作数，`i` 是输入。哪些输出需要 `&`？

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：plain_fetch_add：ldr、add、str（不是原子的）
    100 + 5: expected return 100 and value 105, got return 0 and value 100
```

改对后打勾，并打印一行丢了多少。这个数**只展示、不判分**：丢不丢看运气。在本环境（QEMU 软件模拟，4 个虚拟 CPU）多次运行丢了 20 万到 46 万次；在别的机器上可能很少，甚至是 0。

---

## 第 2 步　LL/SC

**做什么**：`llsc_fetch_add`：用 `ldxr`/`stxr` 循环。

**为什么**：这是所有 ARMv8 CPU 都支持的原子读改写。

**动手**：`TODO(2)`。比第 1 步多一个状态寄存器（用 `w` 形式）和一个 `cbnz` 回到局部标号。内存操作数用 `+Q`。

**你应该看到**：`✓ 第 2 步：llsc_fetch_add：ldxr、stxr 循环`。测试要求 4 个线程的总数一个不差，返回的旧值加起来也要对（两次调用拿到同一个旧值就对不上）。约束写错时是这样：

```
    100 + 5: expected return 100 and value 105, got return 100 and value 200
```

（漏了 `&`，输出和输入 `i` 共用了寄存器。）

```
    C code around the asm does not see the new value: the constraints do not say that *v changes
```

（只传了地址，没声明内存被改。）

<details><summary>提示</summary>

三个输出全部用 `"=&r"`：它们都在 `i` 最后一次被读之前就写过，循环重来时 `i` 还要再用。

</details>

---

## 第 3 步　LSE

**做什么**：`cpu_has_lse()` 读 `ID_AA64ISAR0_EL1`，看 Atomic 字段（23:20 位）是否 ≥ 2；`lse_fetch_add` 用一条 `ldadd`。

**为什么**：练 `mrs`，并和 LL/SC 对比：没有循环，没有状态寄存器。

**动手**：`TODO(3)`。`read_sysreg(id_aa64isar0_el1)`。内核按 ARMv8.0 编译，汇编器不认识 `ldadd`，要在模板第一行加 `.arch_extension lse`。指令格式：`ldadd 加数, 旧值, 内存`。

**你应该看到**：`✓ 第 3 步：lse_fetch_add：一条 ldadd`。测试先检查指令再运行，因为在没有 LSE 的 CPU 上执行它是未定义指令。

---

## 第 4 步　二选一，和内核混用

**做什么**：`my_add(i, atomic_t *v)`：有 LSE 走 LSE，否则走 LL/SC，没有返回值。

**为什么**：真实内核也是两条路。测试让两个线程调你的 `my_add`，两个线程调内核的 `atomic_add`，改同一个计数器：只要大家用的都是原子指令，LL/SC 和 LSE 混在一起也不丢。

**动手**：`TODO(4)`。`atomic_t` 里就是一个 `int counter`。

**你应该看到**：`✓ 第 4 步：my_add：两条路径，和内核的 atomic_add 混用`

内核是开机时改指令，你的版本每次调用都读一次系统寄存器。后者简单但多花指令，不是内核里的写法。

---

## 做完了？

对照编译器眼里的两个版本。`env/lab build ch03/2` 打印出构建目录，在那里：

```bash
aarch64-linux-gnu-objdump -d --disassemble=w_llsc atomtest.ko
aarch64-linux-gnu-objdump -d --disassemble=worker atomtest.ko
```

`worker` 里内联着内核的 `atomic_add`，它两套指令都有：一条 `stadd`，和旁边一条 `b` 跳过去的 `prfm`、`ldxr`、`stxr`。内核装载模块时按 CPU 决定那条 `b` 留不留（[第 03 章](../../README.md) 9.2 节）。和你的循环比一比。

## 想更进一步

- 用 `"Ir"` 约束代替 `"r"`，写一个只传常数 1 的调用，看指令变成什么。
- 把 `llsc_fetch_add` 改成带 `ldaxr`/`stlxr` 的版本。测试还过吗？多了什么保证（[第 05 章](../../../ch05_cache_barriers/README.md)）？

回到：[第 03 章](../../README.md)
