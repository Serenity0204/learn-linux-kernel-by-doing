# 第 03 章　ARM64 汇编：看得懂反汇编，写得出内联汇编

> **这一章你会得到**：认得 ARM64 的寄存器和常用指令；知道函数调用时谁保存什么、调用栈是怎么走出来的；能把 `objdump -dS` 的输出和 C 代码对上；能写约束正确的内联汇编；知道 LL/SC 和 LSE 两种原子操作。  
> **内核源码**：`arch/arm64/include/asm/{current.h,sysreg.h,atomic_ll_sc.h,atomic_lse.h,lse.h,alternative-macros.h}`、`arch/arm64/kernel/{entry.S,stacktrace.c,alternative.c}`  
> **Labs**：[Lab 03/1　汇编找最大值，C 与汇编互调](labs/lab1_asm_and_c/README.md)、[Lab 03/2　用内联汇编写原子加](labs/lab2_atomic_add/README.md)

---

## 1. 为什么需要汇编？

内核崩了，日志里是这样的行：

```
 asmdemo_outer.constprop.0+0x14/0x20 [asmdemo]
```

意思是「函数开头往后 `0x14` 字节处，整个函数长 `0x20` 字节」。要知道那是哪一句 C，你得读反汇编。另外，读系统寄存器、原子操作、内存屏障，C 语言表达不出来，内核里用汇编写。

你不需要会用汇编写大程序。需要的是两样本事：**读得懂**编译器生成的代码，**写得对**几行内联汇编。

只会 C 也可以读这一章。你的电脑多半是 x86-64，需要的地方会对比一句。

---

## 2. 类比：灶台和仓库

![灶台和仓库](images/ch03_kitchen.svg)

| 厨房里的东西 | CPU 里的东西 |
|---|---|
| 灶台上的 31 个小碗 | 通用寄存器 x0–x30 |
| 厨师 | 执行单元 |
| 仓库 | 内存 |
| 端上来、放回去 | `ldr`（load）、`str`（store） |
| 菜谱上的第几行 | pc（程序计数器） |
| 墙上一叠纸条，记着做到哪了 | 栈，sp 指着最上面那张 |
| 交接班规则：哪些碗用完要复原 | 调用约定 AAPCS64 |

ARM64 是 **load/store 架构**：加减、比较这些运算只能在寄存器之间做，读写内存有专门的指令。x86-64 可以用一条指令直接改内存里的数，ARM64 要「读、改、写」三步。第 9 节会看到这三步带来的麻烦。

和真厨房不同的是：小碗没有「空」这个状态。没写过的寄存器里是上一个人留下的值。

---

## 3. 异常级别和寄存器

**异常级别（Exception Level，EL）** 是 CPU 的特权级。EL0 跑用户程序，EL1 跑内核，EL2 给虚拟机管理器，EL3 给安全固件；数字越大权力越大。系统调用和中断让 CPU 从低级别进到高级别，`eret` 指令回去（细节在[第 04 章](../ch04_mmu_exceptions/README.md)）。x86 的对应物是 ring 3 和 ring 0。我们的虚拟机里内核跑在 EL1。较新的硬件带 VHE（虚拟化主机扩展）时，Linux 可以直接跑在 EL2。

![寄存器分工](images/ch03_regs.svg)

每个通用寄存器 64 位，名字是 `x0`–`x30`。同一个寄存器写成 `w0`–`w30` 时，只用低 32 位。规则要记住：**写 w 寄存器会把高 32 位清零**。

```
mov  x0, #-1     // x0 = 0xffffffffffffffff
mov  w0, w0      // x0 = 0x00000000ffffffff
```

所以 C 的 `int` 在反汇编里是 `w`，指针和 `long` 是 `x`。

还有几个不在编号里的：

- **sp**：栈指针。指令编码里它和「零寄存器」共用 31 号，读零寄存器 `xzr`/`wzr` 永远得 0，写它等于丢掉。
- **pc**：当前指令地址。不能像普通寄存器那样 `mov` 它，只能靠跳转改变。
- **PSTATE**：处理器状态。这一章只关心 4 个条件标志：N（负）、Z（零）、C（进位）、V（溢出）。

---

## 4. 常用指令

指令固定 4 字节长，目的操作数写在最左边：`add x0, x1, x2` 是 `x0 = x1 + x2`。`#` 开头的是立即数（写死在指令里的常数）。

### 4.1 读写内存

![寻址方式](images/ch03_address.svg)

| 指令 | 意思 |
|---|---|
| `ldr x0, [x1]` / `ldr w0, [x1]` | 读 8 / 4 字节 |
| `ldrb`、`ldrh` | 读 1、2 字节，高位补 0 |
| `ldrsb`、`ldrsh`、`ldrsw` | 读 1、2、4 字节，符号扩展（高位补符号位，负数还是那个负数） |
| `str`、`strb`、`strh` | 写 |
| `ldp x29, x30, [sp]` / `stp` | 一次读 / 写两个寄存器（pair） |
| `ldr x0, [x1, x2, lsl #3]` | 地址 = x1 + x2 × 8，即 `long` 数组的 `a[i]` |

方括号的写法还能顺便改基址寄存器（图里第 2、3 行）：`[x1, #8]!` 是**前变址**，先让 x1 加 8 再读；`[x1], #8` 是**后变址**，先按 x1 读，再让它加 8。后面的 `stp …, [sp, #-32]!` 和 `ldp …, [sp], #32` 就是这两种。

读一个结构体和数组的函数：

```c
struct s { int a; char b; short c; long d; int arr[8]; };
long load(struct s *p, long i) { return p->a + p->b + p->c + p->d + p->arr[i]; }
```

GCC 13 `-O2` 编出来的读内存部分（顺序被编译器打乱过）：

```
ldr    w4, [x0]                  // p->a，偏移 0
ldrb   w2, [x0, #4]              // p->b：arm64 的 char 默认无符号
ldr    x3, [x0, #8]              // p->d，偏移 8
ldrsh  w4, [x0, #6]              // p->c：short，符号扩展
ldrsw  x1, [x0, x1, lsl #2]      // p->arr[i]（x1 已经先加了 4，即偏移 16 字节）
```

**偏移量就是结构体成员的位置**。读 oops 时看到 `[x0, #8]` 出错而 x0 是 0，就知道访问的是空指针上偏移 8 的成员。

### 4.2 运算、比较、分支

| 指令 | 意思 |
|---|---|
| `add`、`sub`、`mul`、`and`、`orr`、`eor` | 加、减、乘、与、或、异或 |
| `lsl`、`lsr`、`asr` | 左移、逻辑右移、算术右移 |
| `cmp x0, x1` | 算 x0 − x1，只留下标志位 |
| `subs x1, x1, #1` | 减法并更新标志位（后缀 `s`） |
| `b label` | 跳转 |
| `b.eq`、`b.ne`、`b.gt`、`b.lt`、`b.hi`、`b.lo` | 按标志位跳；`gt/lt` 是有符号比较，`hi/lo` 是无符号 |
| `cbz x0, label`、`cbnz` | x0 为零 / 非零就跳 |
| `tbz x0, #3, label`、`tbnz` | 第 3 位是 0 / 1 就跳 |
| `bl func` | 调用：把下一条指令地址存进 x30，再跳 |
| `blr x2`、`br x2` | 目标地址在 x2 里：`blr` 是调用（通过函数指针），`br` 只跳不记返回地址 |
| `ret` | 跳到 x30 |
| `mov x0, x1`、`nop` | 复制寄存器（或装入常数）；什么都不做 |
| `csel x0, x1, x2, gt` | 条件选择：`x0 = gt ? x1 : x2`，不用跳转 |

立即数装不下很大的数。`add` 只能带 12 位（可再左移 12 位），所以 `*p += 1000000` 被拆成两条：

```
add  w1, w1, #0xf4, lsl #12      // 0xf4000 = 999424
add  w1, w1, #0x240              // 576，合计 1000000
```

### 4.3 拿全局变量的地址：adrp + add

指令只有 4 字节，放不下 64 位地址。编译器分两步：`adrp` 算出目标所在的 **4 KiB 页**（相对 pc，范围 ±4 GiB），再加页内偏移。

```
adrp  x0, glob                   // x0 = glob 所在页的起始地址
ldr   w0, [x0, :lo12:glob]       // 再加低 12 位
```

在还没链接的 `.o`、`.ko` 里，这两个数先填 0，`objdump -dr` 在旁边列出重定位项，告诉你指的是哪个符号。x86-64 用一条 `mov eax, [rip+glob]` 就够了。

---

## 5. 函数调用：AAPCS64

**AAPCS64** 是 ARM64 的过程调用标准：不同人编译出来的函数能互相调用，靠大家守同一套规则。

1. 前 8 个整数或指针参数放 x0–x7，返回值放 x0。多出来的放栈上。
2. x19–x28 是**被调用者保存（callee-saved）**：函数要用，必须先存起来，返回前还原。
3. x0–x18 是**调用者保存（caller-saved）**：`bl` 之后别指望它们还在。想留住的值，放进 x19–x28 或栈里。
4. 调用时 sp 必须是 16 的倍数。Linux 在真实硬件上打开了对齐检查，用没对齐的 sp 访问内存会出错；本环境的 QEMU 实测不检查。
5. x29 指向当前的**帧记录（frame record）**：两个 8 字节，前面是调用者的 x29，后面是返回地址 x30。

x86-64 的不同：返回地址由 `call` 压在栈上；ARM64 的 `bl` 只写进 x30，函数自己决定存不存。

典型的函数开头和结尾（序言、尾声）：

```
stp  x29, x30, [sp, #-32]!    // sp -= 32，同时在最低处放帧记录
mov  x29, sp
str  x19, [sp, #16]           // 要用 x19，先存
...
ldr  x19, [sp, #16]
ldp  x29, x30, [sp], #32      // 还原，sp += 32
ret
```

不调用别人的**叶子函数（leaf function）** 通常什么都不存。

![帧记录链](images/ch03_stack.svg)

这条链让调试工具不需要任何额外信息就能列出调用栈。内核配置里的 `CONFIG_FRAME_POINTER` 让编译器保证维护它。内核自己走链的代码在 `arch/arm64/kernel/stacktrace.c`：

```c
/* kunwind_next_frame_record() */
	if (fp & 0x7)
		return -EINVAL;

	info = unwind_find_stack(&state->common, fp, sizeof(*record));
	if (!info)
		return -EINVAL;

	record = (struct frame_record *)fp;
	new_fp = READ_ONCE(record->fp);
	new_pc = READ_ONCE(record->lr);
```

它比你在 Lab 里写的版本多两道检查：`fp` 要对齐，要落在某个已知的栈里。崩溃时 x29 可能是垃圾，不能盲目解引用。

走到异常入口时，链上有一个特殊记录（两个值都是 0），内核从保存的现场里取出 pc 和 x29 继续走。

内核栈很小（4 KiB 页、不开 KASAN 时每个线程 16 KiB），大数组别放栈上。

---

## 6. 系统寄存器：mrs 和 msr

控制 CPU 的东西放在**系统寄存器**里，有专门两条指令：`mrs x0, 寄存器`（读到通用寄存器），`msr 寄存器, x0`（写）。内核包了一层（`sysreg.h`）：

```c
#define read_sysreg(r) ({					\
	u64 __val;						\
	asm volatile("mrs %0, " __stringify(r) : "=r" (__val));	\
	__val;							\
})
```

两个马上用得到的例子：

- **CurrentEL**：第 2、3 位是当前异常级别。读出 `0x4` 表示 EL1。
- **sp_el0**：EL0 的栈指针。内核运行时用的是自己的 sp（`SP_EL1`），`sp_el0` 空着也是空着，内核就拿它存当前进程的 `task_struct` 指针。

这就是 `current` 的全部实现（`asm/current.h`）：

```c
static __always_inline struct task_struct *get_current(void)
{
	unsigned long sp_el0;

	asm ("mrs %0, sp_el0" : "=r" (sp_el0));

	return (struct task_struct *)sp_el0;
}

#define current get_current()
```

这里故意没写 `volatile`：同一个函数里 `current` 不会变，让编译器读一次就复用。从用户态进内核时，`entry.S` 先把用户的 sp_el0 存起来，再 `msr sp_el0, tsk`；返回时换回去。切换进程时 `cpu_switch_to` 也改它（[第 18 章](../ch18_process/README.md)）。x86-64 做同样的事用的是每 CPU 变量加 `gs` 段寄存器。

---

## 7. 读反汇编

两个常用命令：

```bash
aarch64-linux-gnu-objdump -d  file.o     # 只反汇编
aarch64-linux-gnu-objdump -dS file.ko    # 夹带 C 源码，需要编译时带 -g
```

第 11 节的 demo 里有这样一个函数：

```c
static noinline int asmdemo_outer(int x)
{
	return asmdemo_inner(x * 2) + 100;
}
```

`objdump -dS` 给出（节选，第二列是机器码）：

```
0000000000000078 <asmdemo_outer.constprop.0>:
...
  78:	d503201f 	nop
  7c:	d503201f 	nop
  80:	a9bf7bfd 	stp	x29, x30, [sp, #-16]!
  84:	910003fd 	mov	x29, sp
{
	return asmdemo_inner(x * 2) + 100;
  88:	97ffffe0 	bl	8 <asmdemo_inner.constprop.0>
}
  8c:	11019000 	add	w0, w0, #0x64
  90:	a8c17bfd 	ldp	x29, x30, [sp], #16
  94:	d65f03c0 	ret
```

读法：

- 开头两个 `nop` 是内核给 ftrace（函数跟踪器）预留的位置（[第 24 章](../ch24_oops_ftrace/README.md)）。
- `80`、`84` 建帧记录。
- `x * 2` 不见了。名字里的 `.constprop.0` 说明编译器发现调用者永远传 20，做了专门版本：被调函数里直接把结果 41 写进 w0。
- 第 1 节的 `+0x14`：`0x78 + 0x14 = 0x8c`，正是 `bl` 的**下一条**。调用栈里记的是返回地址，出事的调用在它前一条。

对不上是常事：内联、指令重排、变量只活在寄存器里。抓住几个锚点最有用：`bl` 后面的函数名、常数、结构体偏移、分支形状。

---

## 8. 内联汇编

GCC 让你在 C 里嵌汇编。编译器**不读**模板字符串里的指令，它只看你声明的接口，按这个接口分配寄存器、排列周围代码。声明错了，编译照样通过，结果错。

```c
asm volatile(
	"模板"
	: 输出操作数
	: 输入操作数
	: clobber 列表);
```

看一个完整例子：把 `*v` 里 `i` 指定的那些位置 1，而且要原子（按位或），写法和内核一样。里面三条指令先认个大概，第 9 节细讲：`ldxr` 读内存；`stxr` 尝试写回，成功与否记在一个状态寄存器里（0 成功）；`cbnz` 发现没成功就跳回去重来。

```c
int old, new;
unsigned int failed;

asm volatile(
"1:	ldxr	%w[old], %[v]\n"
"	orr	%w[new], %w[old], %w[i]\n"
"	stxr	%w[failed], %w[new], %[v]\n"
"	cbnz	%w[failed], 1b\n"
: [old] "=&r" (old), [new] "=&r" (new), [failed] "=&r" (failed),
  [v] "+Q" (*v)
: [i] "r" (i));
```

`%w[i]` 表示「把操作数 i 写成 w 寄存器」，`%x[i]` 是 x 寄存器；`%[v]` 对内存操作数展开成 `[x3]` 这样。`1:` 是局部标号，`1b` 是往回找（backward）最近的 `1:`。

### 8.1 约束

| 约束 | 意思 |
|---|---|
| `r` | 放进一个通用寄存器 |
| `=` / `+` | 只写的输出 / 又读又写 |
| `&` | early-clobber：这个输出在输入用完**之前**就被写，不许和输入共用寄存器 |
| `m` | 内存操作数，任何寻址方式 |
| `Q` | 只用一个基址寄存器、没有偏移的内存操作数；`ldxr`、`ldadd` 只认这种 |
| `I` | 能直接放进 `add` 的立即数。内核写 `"Ir"`：能当立即数就当，否则用寄存器 |
| `Z` 配 `%x` | 常数 0 用 `xzr`，如 `write_sysreg` 的 `"rZ"` |

### 8.2 clobber

clobber 列出「除了输出之外，我还弄坏了什么」：寄存器名；`cc` 表示改了标志位；`memory` 表示读写了操作数里没写明的内存，编译器就不能把内存值缓存在寄存器里跨过这段汇编。

`volatile` 表示「别删、别合并这段汇编」。有输出而结果没人用时，没有 `volatile` 的 asm 可以被整段删掉。

**asm goto** 允许汇编直接跳到 C 的标号。内核用它做开机后改指令的分支（下一节），只需认得：

```c
	asm goto(
	ALTERNATIVE_CB("b	%l[l_no]", %[cpucap], alt_cb_patch_nops)
	: : [cpucap] "i" (cpucap) : : l_no);

	return true;
l_no:
	return false;
```

### 8.3 两个真实的翻车现场

下面两段实测用 `aarch64-linux-gnu-gcc -O2`。第一个：把上面例子里的 `orr` 换成 `add`，再把 `"=&r"` 都写成 `"=r"`，包进函数 `void add(int i, int *v)` 单独编译。调用 `add(5, &v)`，v 原来是 100。生成的循环是（省掉末尾的 `cbnz`）：

```
ldxr  w0, [x1]          // old 放 w0
add   w2, w0, w0        // i 也放在 w0，已经被 old 盖掉
stxr  w3, w2, [x1]
```

结果 v = 200。编译器以为输出是在输入都用完后才写的。

第二个：改用地址当输入，模板里写 `[%[p]]`，操作数只有 `[p] "r" (v)`，没有任何地方声明 `*v` 被改。

```c
*v = 10; a = *v; add(1, v); return *v - a;
```

编译器认为汇编没碰内存，直接返回常数 0，而内存里其实已经是 11。修法是加 `"+Q" (*v)`（精确）或 `"memory"`（粗放但有效）。

---

## 9. 原子操作：LL/SC 和 LSE

`ldr`、`add`、`str` 三条之间，别的 CPU 或中断可能插进来改同一个数，你的 `str` 把它的结果盖掉。这叫**丢失更新**。Lab 03/2 里 4 个线程各加 20 万次，普通版本实测丢了 20 万到 46 万次，每次不同。

### 9.1 LL/SC：做记号，写时检查

`ldxr`（load exclusive）读数并让 CPU 盯住这个地址。`stxr`（store exclusive）只有在盯住之后没人动过时才写入，并在一个状态寄存器里报告：0 成功，1 失败。失败就从头再来。

![两个 CPU 抢](images/ch03_llsc.svg)

`stxr` 也可能在没人改数据时失败（比如中间发生了异常），所以循环是必须的，循环里也不要放别的内存访问。`ldaxr`/`stlxr` 是带顺序保证的版本，顺序问题在[第 05 章](../ch05_cache_barriers/README.md)。

### 9.2 LSE：让硬件一步做完

ARMv8.1 加了 **LSE（Large System Extensions）** 原子指令：`ldadd w1, w0, [x2]` 把 w1 加到内存里，旧值放 w0；不要旧值就用 `stadd`。CPU 很多时它比 LL/SC 扩展得好，因为不用反复重试。x86-64 早就有类似的 `lock add`、`lock xadd`。

一份内核镜像要在两种 CPU 上跑。办法是**两套代码都编进去，开机时改指令**（alternatives）。实验内核打开了 `CONFIG_ARM64_USE_LSE_ATOMICS`。下面是一个模块里只调用 `atomic_add(i, v)` 的函数，对 `.ko` 文件做 `objdump -d` 得到（节选）：

```
10:	14000003 	b	1c		// 没有 LSE：跳到下面的 LL/SC
14:	b820003f 	stadd	w0, [x1]	// LSE 版本
18:	d65f03c0 	ret
1c:	f9800031 	prfm	pstl1strm, [x1]	// 预取，准备写
20:	885f7c22 	ldxr	w2, [x1]	// LL/SC 版本
24:	0b000042 	add	w2, w2, w0
28:	88037c22 	stxr	w3, w2, [x1]
2c:	35ffffa3 	cbnz	w3, 20
30:	d65f03c0 	ret
```

内核开机时（模块则在装载时）检查 CPU，有 LSE 就把偏移 `10` 处的 `b` 改成 `nop`，于是往下走到 `stadd`（`arch/arm64/kernel/alternative.c`）。之后每次调用没有任何判断开销。在本书环境里让模块打印出这个函数在内存里的指令字：默认的 `cortex-a72`（没有 LSE）上，这一条仍是 `14000003`；QEMU 换成 `-cpu max` 后是 `d503201f`，即 `nop`，启动日志里还多一行 `CPU features: detected: LSE atomic instructions`。

需要原子操作时，内核代码用 `atomic_t` 的接口（[第 20 章](../ch20_spinlock/README.md)），不要自己写汇编。自己写一遍是为了看懂它。

---

## 10. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| ARM 汇编：`r0`–`r15`、`push {r4, lr}`、条件执行 `addeq` | 那是 32 位 ARM。A64 用 `x0`–`x30`、`stp`，条件靠 `b.cond`、`csel` |
| `current` 从内核栈底的 `thread_info` 算出 | 直接读 `sp_el0`；`thread_info` 嵌在 `task_struct` 里 |
| 原子操作就是 `ldxr`/`stxr` 循环 | LL/SC 和 LSE 两套，开机选 |
| 走栈用 `unwind_frame()` | `stacktrace.c` 的 `kunwind_next_frame_record()` 等 |

---

## 11. 跑起来

先看编译器怎么翻译一个求最小值的循环（在仓库根目录）：

```bash
aarch64-linux-gnu-gcc -O2 -c steps/ch03_arm64_asm/demo/min.c -o /tmp/min.o
aarch64-linux-gnu-objdump -d /tmp/min.o
```

```
0000000000000000 <min_array>:
   0:	b4000141 	cbz	x1, 28 <min_array+0x28>
   4:	aa0003e2 	mov	x2, x0
   8:	92f00000 	mov	x0, #0x7fffffffffffffff    	// #9223372036854775807
   c:	8b010c43 	add	x3, x2, x1, lsl #3
  10:	f8408441 	ldr	x1, [x2], #8
  14:	eb01001f 	cmp	x0, x1
  18:	9a81d000 	csel	x0, x0, x1, le
  1c:	eb03005f 	cmp	x2, x3
  20:	54ffff81 	b.ne	10 <min_array+0x10>  // b.any
  24:	d65f03c0 	ret
  28:	92f00000 	mov	x0, #0x7fffffffffffffff    	// #9223372036854775807
  2c:	d65f03c0 	ret
```

中间那列是指令的机器码。编译器没有用下标 `i`，而是先算出数组末尾 `x3`，让指针 `x2` 走到那里为止。`csel` 代替了 `if`，循环里只剩一个分支。

再用一个模块读系统寄存器、手工走调用栈：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/asmdemo && cp -r steps/ch03_arm64_asm/demo /tmp/asmdemo
make -C $LKD_WORK/build-base M=/tmp/asmdemo ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/asmdemo
```

```
/mnt # dmesg -n 1; insmod asmdemo.ko; dmesg | sed -n '/asmdemo/,$p'
... asmdemo: CurrentEL = 0x4, so EL1
... asmdemo: sp_el0 = ffff00000204b6c0, current = ffff00000204b6c0 (pid 67, insmod)
... asmdemo: sp     = ffff800081343af0, task stack = ffff800081340000
... asmdemo: frame 0: x29 ffff800081343ab0  saved lr asmdemo_outer.constprop.0+0x14/0x20 [asmdemo]
... asmdemo: frame 1: x29 ffff800081343ae0  saved lr asmdemo_init+0x64/0xff8 [asmdemo]
... asmdemo: frame 2: x29 ffff800081343af0  saved lr do_one_initcall+0x48/0x258
...
... Call trace:
...  show_stack+0x1c/0x30 (C)
...  dump_stack_lvl+0xb0/0xc0
...  dump_stack+0x14/0x20
...  asmdemo_inner.constprop.0+0x50/0x70 [asmdemo]
...  asmdemo_outer.constprop.0+0x14/0x20 [asmdemo]
...  asmdemo_init+0x64/0xff8 [asmdemo]
...  do_one_initcall+0x48/0x258
...
... asmdemo: asmdemo_outer(20) = 141
```

手工走出来的三层和 `dump_stack()` 的结果一致。`sp_el0` 就是 `current`。地址和 pid 每台机器不同。看第 7 节的反汇编：

```bash
aarch64-linux-gnu-objdump -dS --disassemble=asmdemo_outer.constprop.0 /tmp/asmdemo/asmdemo.ko
```

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 汇编函数里用 x19 不保存 | 调用者的变量莫名被改，离出事点很远 | 序言里存，尾声里还原 |
| 有 `bl` 的函数不存 x30 | `ret` 跳回错误的地方，常见是死循环 | `stp x29, x30` |
| `bl` 之后继续用 x1–x18 里的值 | 有时对有时错，看被调函数用了什么 | 放进 x19–x28 或栈 |
| 只挪 sp 8 字节 | 违反 16 字节对齐 | 凑成 16 的倍数 |
| 输出漏写 `&` | 和输入共用寄存器，结果错 | 早写的输出一律 `=&r` |
| 改了内存却没声明 | 编译器用旧值 | `+Q`/`+m` 或 `memory` |
| `cmp`、`subs` 后不写 `cc` | 编译器以为标志位没变，可能沿用旧的结果去分支 | 写上 |
| `int` 参数用 `%0` | 生成 x 寄存器形式，读写 8 字节 | `%w0` |
| 有符号数用 `b.hi`、`csel …, hi` | 负数被当成巨大的正数 | `gt`、`lt` |

---

## 13. Labs

| Lab | 内容 |
|---|---|
| [03/1](labs/lab1_asm_and_c/README.md) | 汇编找最大值；汇编调用 C；自己顺着 x29 走调用栈 |
| [03/2](labs/lab2_atomic_add/README.md) | 内联汇编写原子加：先错的，再 LL/SC，再 LSE |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>ARM64 上函数参数和返回值怎么传？哪些寄存器要被调用者保存？</summary>

前 8 个整数和指针参数在 x0–x7，返回值在 x0。x19–x28、x29 和 sp 必须原样带回；x0–x18 调用后可能被改。x30 是返回地址，函数如果还要调用别人，就得先把它存到栈上。

</details>

<details><summary>内核是怎么打印出调用栈的？什么时候会不准？</summary>

每个建了帧记录的函数在栈上放「调用者的 x29、返回地址」，从当前 x29 出发顺链走。内联掉的函数和尾调用（用 `b` 代替 `bl`）不出现在链上。在没建帧记录的叶子函数里出事时，它的直接调用者可能漏掉。栈被写坏时链也会断。

</details>

<details><summary>arm64 上 current 是怎么实现的？</summary>

读系统寄存器 `sp_el0`。内核态用的是 `SP_EL1`，`sp_el0` 闲着，进内核时和进程切换时写入当前 `task_struct` 指针。读它只要一条 `mrs`。

</details>

<details><summary>内联汇编里 "=&r" 的 & 是干什么的？漏了会怎样？</summary>

告诉编译器：这个输出在所有输入用完之前就会被写。不写的话，编译器可以让它和某个输入共用寄存器，输入被提前盖掉。编译不报错，结果错，而且换个优化级别现象可能消失。

</details>

<details><summary>LL/SC 和 LSE 有什么区别？内核怎么同时支持？</summary>

LL/SC 用 `ldxr`/`stxr` 循环，被抢就重试；LSE 用一条 `ldadd` 之类的指令完成，竞争激烈时扩展性更好，需要 ARMv8.1。内核把两套代码都编进去，开机按 CPU 能力改写跳转指令（alternatives），运行时没有判断开销。

</details>

<details><summary>给一个 oops 里的 func+0x14/0x20，怎么找到出错的 C 代码？</summary>

对带调试信息的目标文件做 `objdump -dS`，找到 `func`，起始地址加 `0x14`。如果它来自调用栈（返回地址），出事的调用是前一条 `bl`；如果是出错时的 pc，就是这条指令本身。也可以用 `scripts/faddr2line`。

</details>

---

## 15. 练习

1. `cmp w0, w1` 后接 `csinc w0, w0, w1, lt`（`csinc`：条件成立取第一个源，否则取第二个源加 1）。写出对应的 C。

<details><summary>答案</summary>

`return a < b ? a : b + 1;`

</details>

2. 一个函数要调用两次别的函数，期间需要保住两个值。序言至少要给栈分配多少字节？

<details><summary>答案</summary>

帧记录 16 字节，加上保存 x19、x20 的 16 字节，共 32 字节。

</details>

3. 为什么 `current` 的内联汇编不加 `volatile` 也正确，而 `read_sysreg` 要加？

<details><summary>答案</summary>

`current` 在一个进程自己看来永远是同一个值，编译器合并多次读取没有问题。有些系统寄存器每次读值不同（如计数器），`read_sysreg` 是通用的，必须每次真的读。

</details>

---

## 本章小结

- ARM64 是 load/store 架构：运算只在寄存器之间，`w` 是低 32 位且写它清高位。
- x0–x7 传参；x19–x28 被调用者保存；`bl` 把返回地址放进 x30。
- 帧记录 `{x29, x30}` 串成链，调用栈就是这样走出来的。
- `mrs`/`msr` 访问系统寄存器；内核的 `current` 是 `sp_el0`。
- `func+0x14/0x20`：用 `objdump -dS` 对地址；返回地址指向 `bl` 的下一条。
- 内联汇编的约束是和编译器的合同，写错了编译照过、结果错。
- 原子加有 LL/SC 和 LSE 两种，内核开机时改指令来选。

---

上一章：[第 02 章](../ch02_toolbox/README.md)　｜　下一章：[第 04 章](../ch04_mmu_exceptions/README.md)
