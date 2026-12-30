# 第 04 章　异常、MMU、页表与 TLB

> **这一章你会得到**：说得清从一条出错的指令到内核 C 函数之间发生了什么；能把一个虚拟地址手算成四级下标，读懂页表描述符的每一位；会解 ESR 和 FAR；知道改页表为什么必须清 TLB、按什么顺序清。  
> **内核源码**：`arch/arm64/kernel/{entry.S,entry-common.c,head.S}`、`arch/arm64/mm/{fault.c,proc.S,mmu.c,context.c}`、`arch/arm64/include/asm/{pgtable.h,pgtable-hwdef.h,pgtable-prot.h,memory.h,tlbflush.h}`  
> **Labs**：[Lab 04/1　自己走一遍页表](labs/lab1_page_walk/README.md)、[Lab 04/2　读懂 PTE 和异常](labs/lab2_pte_faults/README.md)

---

## 1. 为什么需要懂这些？

你迟早会看到这两行中的一行：

```
Unable to handle kernel paging request at virtual address ffff800012345678
Segmentation fault
```

前一行是内核自己访问了不该访问的地址，后一行是用户程序。两者背后是同一套硬件：CPU 里的 **MMU**（内存管理单元，memory management unit）把程序用的**虚拟地址**翻译成**物理地址**；翻译不出来，或者不许这样访问，就产生一个**异常**（exception），跳进内核。

这套机制撑起了很多东西：进程之间互不可见、按需分配（用到才给物理页）、写时复制（`fork` 后先共享，谁写谁复制）、`mmap`、内核自己的保护。面试里它也是分水岭：能不能从一个地址一直讲到 TLB。

---

## 2. 类比：按编号投递的邮局

![邮局分拣](images/ch04_post.svg)

| 邮局 | 硬件和内核 |
|---|---|
| 信封上的编号 | 虚拟地址 |
| 真正的房子 | 物理地址 |
| 四级分拣目录 | 四级页表 |
| 总册放在哪 | `TTBR0_EL1`（用户）、`TTBR1_EL1`（内核） |
| 分拣员手边的便签 | TLB |
| 查不到，按铃叫主管 | 异常，进内核 |
| 退件单上的原因和编号 | `ESR_EL1` 和 `FAR_EL1` |

两点对应很关键。第一，寄信人根本不知道房子在哪，也没法写别人家的：目录里没有的地方，编号写什么都到不了。第二，便签是抄的副本：目录改了，便签不会自己变。第 10 节的全部麻烦都从这里来。

---

## 3. 异常：硬件做什么，内核做什么

ARM64 把“打断当前指令流”统称为异常。分两大类：

- **同步异常**：由正在执行的指令引起。缺页（page fault，访问的地址还没有可用的映射）、权限错、`svc`（系统调用，[第 09 章](../ch09_syscall/README.md)）、`brk`、未定义指令。
- **异步异常**：和当前指令无关。IRQ（[第 22 章](../ch22_interrupts/README.md)）、FIQ、SError。

**异常级别**（EL）见[第 03 章](../ch03_arm64_asm/README.md)：用户程序在 EL0，本书虚拟机里内核在 EL1。

发生异常、目标是 EL1 时，硬件只做很少几件事：

| 硬件做的 | 存到哪 |
|---|---|
| 记下返回地址 | `ELR_EL1` |
| 记下原来的处理器状态 PSTATE | `SPSR_EL1` |
| 记下原因（同步异常和 SError） | `ESR_EL1` |
| 记下出错的地址（地址类异常） | `FAR_EL1` |
| 屏蔽中断（DAIF 置位），切到 EL1 和 `SP_EL1` | |
| 跳到 `VBAR_EL1` 加一个固定偏移 | |

注意硬件**不保存通用寄存器**，这是软件的事。缺页的 `ELR` 指向出错的那条指令，所以处理完返回会重做一次；`svc` 的 `ELR` 指向下一条。

偏移由“从哪来”和“哪一类”决定，一共 16 个入口，这就是**异常向量表**（exception vectors）：

![异常向量表](images/ch04_vectors.svg)

名字里的 `t` 表示异常发生时用的是 `SP_EL0`，`h` 表示用的是 `SP_ELx`。Linux 内核运行在 `EL1h`。`entry.S` 里的表就是按这个顺序写的 16 个宏。

### pt_regs：被打断时的现场

每个入口 128 字节，放不下多少指令，只做栈检查就跳走。真正保存现场的是宏 `kernel_entry`，它在内核栈上拼出一个 `struct pt_regs`：

```c
/* arch/arm64/kernel/entry.S, kernel_entry, trimmed */
	stp	x0, x1, [sp, #16 * 0]
	stp	x2, x3, [sp, #16 * 1]
	/* ... x4 to x27 ... */
	stp	x28, x29, [sp, #16 * 14]
	/* ... from EL0: clear the registers, make current ... */
	mrs	x22, elr_el1
	mrs	x23, spsr_el1
	stp	lr, x21, [sp, #S_LR]	/* x21: SP before the exception */
	/* ... */
	stp	x22, x23, [sp, #S_PC]
```

于是 `pt_regs` 里有 `regs[0..30]`、`sp`、`pc`、`pstate`。oops 里打印的寄存器、`ptrace` 改的寄存器、系统调用的参数，都是这一份。从 EL0 进来时，内核还把通用寄存器清零，免得用户给的值影响内核里的推测执行。

---

## 4. 从 el0t_64_sync 到 C 函数

汇编入口是统一生成的：`kernel_entry` 之后，把 `pt_regs` 的地址放进 `x0`，调用同名加 `_handler` 的 C 函数。这个函数读 `ESR_EL1`，按异常类别分发：

```c
/* arch/arm64/kernel/entry-common.c, trimmed */
asmlinkage void noinstr el0t_64_sync_handler(struct pt_regs *regs)
{
	unsigned long esr = read_sysreg(esr_el1);

	switch (ESR_ELx_EC(esr)) {
	case ESR_ELx_EC_SVC64:
		el0_svc(regs);
		break;
	case ESR_ELx_EC_DABT_LOW:
		el0_da(regs, esr);	/* data abort */
		break;
	case ESR_ELx_EC_IABT_LOW:
		el0_ia(regs, esr);	/* instruction abort */
		break;
	/* ... undefined instruction, brk, FP, alignment ... */
	}
}
```

`el0_da()` 读 `FAR_EL1`，重新打开中断，调用 `do_mem_abort(far, esr, regs)`。`do_mem_abort()` 用 ESR 低 6 位查 `fault_info[]` 表：翻译异常走 `do_translation_fault()`，访问标志和权限异常走 `do_page_fault()`。VMA（虚拟内存区域）是进程地址空间里一段映射区间，内核用它记录这段地址本来该是什么。找 VMA、写时复制那些事见[第 15 章](../ch15_page_fault/README.md)。

回去的路：`ret_to_user` 执行 `kernel_exit`，从 `pt_regs` 恢复寄存器，写回 `ELR_EL1`、`SPSR_EL1`，最后一条 `eret`。`eret` 一次完成两件事：跳到 `ELR`，把 PSTATE（连同异常级别）换回 `SPSR` 里的值。

第 15 节可以亲眼看到这条调用链。

---

## 5. 虚拟地址怎么切

### 两个半区

64 位地址没有全用。本书虚拟机用 48 位：

| 高 16 位 | 用哪个根表 | 谁的 |
|---|---|---|
| `0x0000` | `TTBR0_EL1` | 当前进程的用户空间，每个进程一套 |
| `0xffff` | `TTBR1_EL1` | 内核，全系统一套 |
| 其他 | 无，翻译异常 | |

切换进程只换 TTBR0，内核那一半不动。（用户指针的最高字节可以当标记用，硬件翻译时忽略它。）

本书内核的配置是 `CONFIG_ARM64_VA_BITS_52=y`、`CONFIG_PGTABLE_LEVELS=5`，但虚拟机的 Cortex-A72 只支持 48 位。内核启动时发现后退回 48 位、四级。一份内核镜像能跑在两种硬件上。

### 四级表

页大小 4 KiB，页内偏移占 12 位；物理内存也按 4 KiB 分块，一块叫一个**页框**（page frame）。一张表占一页，每项 8 字节，共 512 项，下标占 9 位。48 = 9 × 4 + 12。

![走一次页表](images/ch04_walk.svg)

硬件手册叫 0、1、2、3 级。Linux 的通用代码叫 **pgd、p4d、pud、pmd、pte**，有五个名字。级数不够时，多出来的名字要“折叠”（folded）掉：在本书内核运行时，`p4d_offset()` 只是在同一张表里挑一项，硬件的 0 级对应 `p4d`，`pgd` 这一层是空转的。写走页表的代码时照常一层层调用，别自己假设哪一层存在。

手算一个：`0x0000ffffb7f12a40`。

- 0 级下标：`(va >> 39) & 0x1ff` = 511
- 1 级：`(va >> 30) & 0x1ff` = 510
- 2 级：`(va >> 21) & 0x1ff` = 447
- 3 级：`(va >> 12) & 0x1ff` = 274
- 页内偏移：`0xa40`

---

## 6. 描述符和权限

每一项叫**描述符**（descriptor）。最低两位说明它是什么：

| 低两位 | 0、1、2 级 | 3 级 |
|---|---|---|
| `x0` | 无效 | 无效 |
| `11` | 指向下一级表 | 一页（4 KiB） |
| `01` | **块**（block）：直接映射一大段，1 级 1 GiB，2 级 2 MiB | 保留 |

（这是 4 KiB 页、48 位地址的情况；0 级没有块。）无效项的其余 63 位硬件不看，Linux 用来记“换出到了哪里”一类的事。

末级描述符长这样：

![末级描述符](images/ch04_pte.svg)

| 字段 | 位 | 意思 |
|---|---|---|
| `AP[2:1]` | 7、6 | `AP[1]`=1：EL0 可访问；`AP[2]`=1：只读 |
| `UXN` / `PXN` | 54 / 53 | EL0 / EL1 不许执行 |
| `AF` | 10 | 访问过（access flag）。为 0 时访问产生异常 |
| `nG` | 11 | 不是全局的：TLB 里这一项带 ASID |
| `SH` | 9–8 | 可共享范围，`11` 是内部共享，多核之间保持一致 |
| `AttrIndx` | 4–2 | 内存类型，见下一节 |
| `DBM` | 51 | 硬件脏位管理；Linux 同时用它记“这页允许写” |
| 软件位 | 58–55 | 硬件不看。55 是 Linux 的脏位 |

几个值得记的设计：

- **没有“可读”位。** 有效就能读。所以 `mprotect(PROT_NONE)` 的做法是把有效位清掉，同时另用一个软件约定让 `pte_present()` 仍为真。这样的页被访问时报的是**翻译**异常，不是权限异常。
- **用户页一律 PXN。** 内核不会去执行用户的页。
- **脏位靠软件。** 本书内核没开 `CONFIG_ARM64_HW_AFDBM`，Cortex-A72 也没有这个硬件功能。可写但还没写过的页，PTE 是 `AP[2]`=1（只读）而 bit 51 为 1。第一次写触发权限异常，内核置 bit 55、清 `AP[2]`。访问标志也一样由软件置。

内核里改这些位的函数就是这么写的：

```c
/* arch/arm64/include/asm/pgtable.h */
static inline pte_t pte_mkdirty(pte_t pte)
{
	pte = set_pte_bit(pte, __pgprot(PTE_DIRTY));

	if (pte_write(pte))
		pte = clear_pte_bit(pte, __pgprot(PTE_RDONLY));

	return pte;
}
```

VMA 的 `rwx`（[第 14 章](../ch14_vma_mmap/README.md)）经过 `protection_map[]` 变成这些位。私有映射即使可写，表里给的也是只读，这样第一次写才有机会复制。

下一级表的描述符也带限制位。Lab 04/1 读到的用户表项开头是 `0x0800...`（bit 59，`PXNTable`：这一支下面 EL1 都不许执行），内核表项是 `0x1000...`（bit 60，`UXNTable`）。

### 大一点的映射

- **块映射**：2 级的一项直接映射 2 MiB。省表、省 TLB。内核代码和部分线性映射这样做；用户空间的大页（THP、hugetlb）也是它，本书内核没开。
- **连续位**（contiguous，bit 52）：相邻 16 个对齐的末级项映射连续且属性相同的 64 KiB，置上这一位，TLB 可以只用一项。`kernel_page_tables` 里标 `CON`。

---

## 7. 内存类型和 MAIR

内存和设备寄存器不能一视同仁。对普通内存，CPU 可以缓存、合并、乱序、提前读；对设备寄存器，读一次可能就清掉一个状态，绝对不能提前读或合并。

描述符里放不下完整的属性，只放一个 3 位的下标，去查寄存器 `MAIR_EL1` 里的 8 个字节。Linux 启动时写好：

| 下标 | 名字 | 属性字节 | 用途 |
|---|---|---|---|
| 0 | `MT_NORMAL` | `0xff` | 普通内存，可缓存 |
| 1 | `MT_NORMAL_TAGGED` | `0xff` | 带 MTE 标签的内存；没有 MTE 时和 0 一样 |
| 2 | `MT_NORMAL_NC` | `0x44` | 普通内存，不缓存 |
| 3 | `MT_DEVICE_nGnRnE` | `0x00` | 设备，最严格 |
| 4 | `MT_DEVICE_nGnRE` | `0x04` | 设备，写可以提前得到确认；`ioremap()` 用它 |

`nG`、`nR`、`nE` 分别是不合并（Gathering）、不重排（Reordering）、不提前应答（Early ack）。这就是驱动必须用 `ioremap()` 和 `readl()` 访问寄存器的原因（[第 11 章](../ch11_pci_dma/README.md)）：拿普通内存属性去映射设备，读写次数和顺序都没有保证。缓存本身是[第 05 章](../ch05_cache_barriers/README.md)的事。

---

## 8. PAN：内核也不能随手碰用户内存

内核被骗着去读写一个用户给的指针，是一类经典漏洞。**PAN**（Privileged Access Never）让 EL1 默认不能访问用户页，只有 `copy_from_user()` 这类函数在访问前后临时放开。

PAN 是 ARMv8.1 的硬件功能，Cortex-A72 没有。本书内核用软件模拟（`CONFIG_ARM64_SW_TTBR0_PAN`）：进内核时把 TTBR0 换成一张空表，`uaccess` 函数里临时换回来。启动日志里有一行：

```
CPU features: emulated: Privileged Access Never (PAN) using TTBR0_EL1 switching
```

所以内核代码直接解引用用户指针会立刻出错，日志是 `access to user memory outside uaccess routines`。正常的 `copy_from_user()` 遇到还没映射的页，照样走缺页补页（[第 15 章](../ch15_page_fault/README.md)）。

---

## 9. 内核自己的地址：线性映射

内核要读写任意一页物理内存，不能每次现建映射。启动时它把**全部内存**按固定偏移映射进 TTBR1 半区，叫**线性映射**（linear map）。本书虚拟机里：

```
virt = 0xffff000000000000 + (phys - 0x40000000)
```

`0x40000000` 是 QEMU virt 机器内存的起点。页框 `0x480ed000` 在线性映射里就是 `0xffff0000080ed000`。`__va()`、`__pa()` 只是一次加减，不查页表。[第 12 章](../ch12_buddy/README.md)、[第 13 章](../ch13_slab_vmalloc/README.md)的 `page_address()`、`kmalloc` 返回的都是这里的地址。

`__phys_to_virt()` 的真实写法是 `((x) - PHYS_OFFSET) | PAGE_OFFSET`。52 位配置跑在 48 位硬件上时，`arm64_memblock_init()` 把 `PHYS_OFFSET`（变量 `memstart_addr`）往下调，使结果正好落在 `0xffff...` 开头。所以别硬记常数，用宏。

内核**镜像**另有一处映射，从 `0xffff800080000000` 起（本书虚拟机没开 KASLR，即内核地址随机化），代码只读可执行、数据可写不可执行。同一块物理内存因此有两个虚拟地址。对镜像里的符号取物理地址用 `__pa_symbol()`。`vmalloc` 区和模块的地址不在线性映射里，对它们用 `__pa()` 是错的。

---

## 10. TLB：记住了就得记得忘掉

走一次表要多读最多 4 次内存。CPU 把结果缓存在 **TLB**（translation lookaside buffer）里。

### ASID 和 nG

不同进程的同一个虚拟地址指向不同的页。切换进程时清空 TLB 太贵，于是给 `nG`=1 的项打上 **ASID**（地址空间标识）标签。内核的项 `nG`=0，对所有进程有效。本书虚拟机的 ASID 是 16 位，启动日志：`ASID allocator initialised with 65536 entries`。用完一轮时，内核换一代编号并清 TLB。

### 改了页表之后

硬件不会盯着页表。改完必须自己作废旧项：

```c
/* arch/arm64/include/asm/tlbflush.h, trimmed */
static inline void __flush_tlb_page_nosync(struct mm_struct *mm,
					   unsigned long uaddr)
{
	unsigned long addr;

	dsb(ishst);
	addr = __TLBI_VADDR(uaddr, ASID(mm));
	__tlbi(vale1is, addr);
	/* ... */
}
```

三步缺一不可：

1. `dsb ishst`：保证刚写的页表项对别的 CPU（包括它们的页表遍历硬件）可见。
2. `tlbi vale1is`：按地址和 ASID 作废末级项。结尾的 `is` 表示**广播给内部共享域里的所有 CPU**。
3. `dsb ish`（在 `flush_tlb_page()` 随后调用的同步函数里）：等广播的作废全部完成。改内核映射后还要 `isb`，让本 CPU 之后的指令按新映射执行。

别的 CPU 为什么必须通知到：同一进程的另一个线程正在那里跑，它的 TLB 里可能正缓存着旧项。x86 通常靠发中断让别的 CPU 自己清（TLB shootdown），ARM64 靠这条硬件广播。

漏掉作废会怎样：权限收紧（可写改只读）后，别的 CPU 还能写；页释放后，旧项还指向它，而它已经分给了别人。这类错误偶发、难查。

### break-before-make

有些改动连“改完再作废”都不够：换页框、换内存类型、换映射大小（表换成块或反过来）。新旧两项同时出现在系统里时，架构不保证结果。规则是**先拆后装**：

![break-before-make](images/ch04_bbm.svg)

写时复制就是这样：`wp_page_copy()` 先 `ptep_clear_flush()`，再装新页。只改权限不需要。内核用 `pgattr_change_is_safe()` 检查内核映射上的改动属于哪一种。

---

## 11. 读 ESR 和 FAR

`FAR_EL1` 是出错的虚拟地址。`ESR_EL1` 分三段：

| 位 | 字段 | 意思 |
|---|---|---|
| 31–26 | EC | 异常类别：`0x15` svc，`0x20`/`0x21` 取指异常（来自 EL0 / EL1），`0x24`/`0x25` 数据异常（同上） |
| 25 | IL | 指令长度 |
| 24–0 | ISS | 细节，格式随 EC 变 |

数据异常和取指异常的 ISS 低 6 位是故障状态码（DFSC / IFSC），常见的三族，末两位是级别：

| 状态码 | 类型 | 典型原因 |
|---|---|---|
| `0x04`–`0x07` | 翻译异常，0–3 级 | 那一级的项无效：还没映射、`PROT_NONE`、换出了 |
| `0x09`–`0x0b` | 访问标志异常 | `AF`=0 |
| `0x0d`–`0x0f` | 权限异常 | 写只读页、执行不可执行页 |

数据异常还有 `WnR`（bit 6）：1 是写。取指异常没有这一位。

手算：`ESR = 0x9200004f`。右移 26 位得 `0x24`，用户态数据异常。低位 `0x4f`：bit 6 为 1（写），`0x0f` 是 3 级权限异常。结论：写了一个只读页。

内核自己出错时走同一张表。`__do_kernel_fault()` 先看异常表里有没有补救（`copy_from_user` 靠它返回错误），没有就 oops，并把这些字段打印在 `Mem abort info` 下面（[第 24 章](../ch24_oops_ftrace/README.md)）。

有一处内核会“改口供”：用户态访问内核地址时，信号帧里的 ESR 被 `set_thread_esr()` 改成 0 级翻译异常。不这样的话，用户能从级别和类型推出内核映射了什么。

---

## 12. KPTI：用户态时把内核藏起来

Meltdown 类漏洞让用户程序能借推测执行读到“有映射但无权限”的内核内存。对策是 **KPTI**（内核页表隔离）：用户态运行时，TTBR1 指向一张几乎空的表（`tramp_pg_dir`），只映射进出内核必需的一小段跳板代码；进内核后再换成完整的 `swapper_pg_dir`。

代价和连带变化：

- 每次进出内核多换一次页表。
- 内核映射也要带 `nG`，每个进程分到一对 ASID，可用数目减半。

本书虚拟机默认**没有开**：Cortex-A72 在内核的安全名单里，而且我们关了 KASLR。用 `KARGS=kpti=on` 强制打开后，启动日志变成 `ASID allocator initialised with 32768 entries`，`kernel_page_tables` 里内核映射多出 `NG`。

---

## 13. 开机时怎么打开 MMU

打开 MMU 的那一刻有个难题：正在执行的代码用的是物理地址，下一条指令起地址就要经过页表翻译了。大纲（`head.S`）：

1. `__pi_create_init_idmap`：建一张**恒等映射**（identity map），虚拟地址等于物理地址。
2. `__cpu_setup`（`proc.S`）：写 `MAIR_EL1`、`TCR_EL1`（页大小、地址位数等）。
3. `__enable_mmu`：TTBR0 放恒等映射，TTBR1 放空表，置 `SCTLR_EL1.M`。因为是恒等的，下一条指令照常能取到。
4. `__pi_early_map_kernel`：把内核镜像映射到 TTBR1 半区的最终地址。
5. 跳到 `__primary_switched` 的虚拟地址，此后内核用高地址运行。线性映射稍后由 `paging_init()` 建。

---

## 14. 版本差异

| 旧说法 | 6.18 |
|---|---|
| 异常入口和分发全在 `entry.S` | 5.5 起分发逻辑在 C 文件 `entry-common.c` |
| `do_page_fault` → `__do_page_fault` → `handle_mm_fault` | 没有中间那层；`do_page_fault` 常被内联进 `do_translation_fault`，调用栈里看不到 |
| 页表三级或四级：pgd、pud、pmd、pte | 通用代码固定五个名字，中间有 `p4d` |
| 线性映射在内核半区的高端，从 `0xffff800000000000` 起 | 5.4 起翻到低端，48 位时从 `0xffff000000000000` 起 |
| 最多 48 位地址 | 支持 52 位（LPA2 等），硬件不支持时启动时退回 |
| `pte_offset_map()` 一定成功 | 6.5 起可能返回 `NULL`，要检查 |
| 缺页先拿 `mmap_sem` | 改名 `mmap_lock`；6.4 起用户缺页先试每个 VMA 的锁 |

---

## 15. 跑起来

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/vm shell
```

在虚拟机里，先看硬件特性和内核页表：

```bash
dmesg | grep -E 'PAN|ASID'
grep -E -m4 'Linear Mapping start|PTE|PMD' /sys/kernel/debug/kernel_page_tables
grep -E -A3 'vmalloc\(\) area' /sys/kernel/debug/kernel_page_tables
```

```
[    0.122720] CPU features: emulated: Privileged Access Never (PAN) using TTBR0_EL1 switching
[    0.251312] ASID allocator initialised with 65536 entries
---[ Linear Mapping start ]---
0xffff000000000000-0xffff000000200000           2M PTE       RW NX SHD AF            UXN    MEM/NORMAL-TAGGED
0xffff000000200000-0xffff000000c00000          10M PMD       ro NX SHD AF        BLK UXN    MEM/NORMAL
0xffff000000c00000-0xffff000000d30000        1216K PTE       ro NX SHD AF            UXN    MEM/NORMAL
---[ vmalloc() area ]---
0xffff800080000000-0xffff800080010000          64K PTE       ro NX SHD AF            UXN    MEM/NORMAL
0xffff800080010000-0xffff800080200000        1984K PTE       ro x  SHD AF    CON     UXN    MEM/NORMAL
0xffff800080200000-0xffff800080800000           6M PMD       ro x  SHD AF        BLK UXN    MEM/NORMAL
```

`PMD ... BLK` 是 2 MiB 块，`CON` 是连续位，`x` 是 EL1 可执行。

再看第 4 节的调用链：在 `handle_mm_fault` 上放一个探针（[第 24 章](../ch24_oops_ftrace/README.md)），打印 `cat` 缺页时的调用栈。

```bash
mount -t tracefs none /sys/kernel/tracing 2>/dev/null
cd /sys/kernel/tracing
echo 'p:pf handle_mm_fault' > kprobe_events
echo 'stacktrace:1 if comm == "cat"' > events/kprobes/pf/trigger
echo 1 > events/kprobes/pf/enable
cat /proc/version >/dev/null
echo 0 > events/kprobes/pf/enable
grep -A20 '<stack trace>' trace | grep -A6 '=> handle_mm_fault'
```

```
 => handle_mm_fault
 => do_translation_fault
 => do_mem_abort
 => el0_ia
 => el0t_64_sync_handler
 => el0t_64_sync
             cat-76      [001] d....     1.422931: pf: (handle_mm_fault+0x0/0x260)
```

自下而上读。这一次是 `el0_ia`：新进程的第一批缺页是取指令。进程号和时间每次不同。

虚拟机是 QEMU 纯软件模拟。页表格式、异常编码是忠实的；**TLB 的容量和缓存旧项的行为、缓存属性的效果、任何性能数字，都不能在这里下结论**。漏掉 `tlbi` 或违反 break-before-make 会不会出错，本书没有在本环境验证。

---

## 16. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 在内核里直接 `*user_ptr` | PAN 下立刻 oops | `copy_from_user()` 等 |
| 对 `vmalloc` 地址用 `__pa()`、`virt_to_page()` | 得到错误的页 | `vmalloc_to_page()` |
| 改了页表不作废 TLB，或只清本 CPU | 旧权限、旧页继续生效，偶发 | 用 `flush_tlb_*()`，它们广播并等待 |
| 把有效项直接改指另一个页框 | 架构不保证结果 | 先清、作废、再写 |
| 走别人的页表不拿锁 | 读到已释放的表 | `mmap_lock`、VMA 范围内、页表锁 |
| 以为 `PROT_NONE` 页“不存在” | 把数据当没有 | 用 `pte_present()` 判断，别只看有效位 |
| 驱动用普通指针访问设备寄存器 | 访问被合并、重排 | `ioremap()` + `readl()/writel()` |

---

## 17. Labs

<!-- labs -->

| Lab | 做什么 |
|---|---|
| [Lab 04/1　自己走一遍页表](labs/lab1_page_walk/README.md) | 内核模块从根表走到末级，用户和内核地址都走，和 `pagemap` 对答案 |
| [Lab 04/2　读懂 PTE 和异常](labs/lab2_pte_faults/README.md) | 解码 PTE 和 ESR，预测 `mprotect`、`fork` 后的位，按要求造异常 |

---

## 18. 面试常见问题

<details><summary>ARM64 上发生缺页，从硬件到处理函数经过什么？</summary>

硬件把返回地址、状态、原因、地址写进 ELR、SPSR、ESR、FAR，屏蔽中断，跳到 VBAR 加偏移处的向量。`kernel_entry` 在内核栈上保存通用寄存器成 `pt_regs`。C 函数按 EC 分发到数据或取指异常处理，再按状态码查表调用 `do_translation_fault` 或 `do_page_fault`。处理完恢复寄存器，`eret` 回去重做那条指令。

</details>

<details><summary>48 位虚拟地址、4 KiB 页是怎么翻译的？</summary>

高位全 0 用 TTBR0，全 1 用 TTBR1。47–12 位分成四个 9 位下标，逐级查表，最后 12 位是页内偏移。2 级或 1 级的项可以是块，提前结束，映射 2 MiB 或 1 GiB。

</details>

<details><summary>TLB 是什么？进程切换要清空它吗？</summary>

它缓存翻译结果。用户项打 ASID 标签，内核项是全局的，所以切换只换 TTBR 和 ASID，不用清空。ASID 用完一轮时才整体清。

</details>

<details><summary>什么是 break-before-make，什么时候需要？</summary>

修改一个有效映射时，先写无效项、作废 TLB 并等待完成，再写新项。换输出页框、内存类型、块大小或连续位时需要；只改权限一般不需要。目的是避免新旧两项同时被使用。

</details>

<details><summary>多核上改页表，怎么让别的核知道？</summary>

ARM64 的 `tlbi ...is` 指令在硬件上广播到内部共享域，再用 `dsb ish` 等它完成。x86 传统上靠核间中断做 TLB shootdown。无论哪种，作废完成之前都不能把旧页挪作他用。

</details>

<details><summary>线性映射是什么？`__pa()` 能用在任何内核地址上吗？</summary>

全部物理内存按固定偏移映射在内核空间，`__va`/`__pa` 是加减法。`kmalloc`、页分配器的地址在里面。`vmalloc`、模块、内核栈（开了 `VMAP_STACK` 时）不在，不能这样换算；镜像里的符号用 `__pa_symbol()`。

</details>

<details><summary>访问位和脏位由谁置？</summary>

看硬件。有 FEAT_HAFDBS 且内核开启时硬件置。否则靠异常：AF 为 0 时访问进内核置位；干净的可写页映射成只读，第一次写时内核记脏并放开写权限。本书虚拟机是后一种。

</details>

---

## 19. 练习

1. `ESR = 0x8200000f` 和 `0x92000046` 各是什么事？

<details><summary>答案</summary>

`0x8200000f`：EC `0x20`，用户态取指异常；`0x0f` 是 3 级权限异常，执行了不可执行的页。`0x92000046`：EC `0x24`，用户态数据异常；bit 6 为 1，写；`0x06` 是 2 级翻译异常，连末级表都还没有。

</details>

2. 进程连续映射了 1 GiB 匿名内存并全部写过，末级页表要多少内存？换成 2 MiB 块映射呢？

<details><summary>答案</summary>

1 GiB 是 262144 页，每张末级表管 512 页，要 512 张表，共 2 MiB（起点按 2 MiB 对齐时）。用块映射时 1 GiB 只要一张 2 级表里的 512 项，4 KiB。

</details>

3. PTE 是 `0x00e00000480edfc3`。用户能读、写、执行吗？内核改它之后第一次写会怎样？

<details><summary>答案</summary>

`0xfc3`：有效、用户可访问、`AP[2]`=1 只读；高位 55、54、53 为 1：软件脏、UXN、PXN。能读，不能写，不能执行。bit 51 为 0，说明 Linux 不许直接放开写；写会进 `do_page_fault()`，由 VMA 决定是写时复制、放开权限还是发 `SIGSEGV`。

</details>

4. 为什么打开 MMU 前要建恒等映射？

<details><summary>答案</summary>

打开的瞬间程序计数器里还是物理地址，下一次取指要翻译这个地址。只有“虚拟地址等于物理地址”的映射能让它接着执行。

</details>

---

## 本章小结

- 异常时硬件只记 ELR、SPSR、ESR、FAR 并跳向量；通用寄存器由 `kernel_entry` 存成 `pt_regs`，`eret` 返回。
- 48 位地址 = 4 个 9 位下标 + 12 位偏移；高位决定用 TTBR0 还是 TTBR1。
- 描述符的低两位说明是无效、表、块还是页；权限在 AP、UXN、PXN；AF 和脏位在本机由软件维护。
- 内存类型经 `AttrIndx` 查 MAIR；设备内存不许合并、重排。
- 线性映射让 `__va`/`__pa` 成为加减法，但只对线性映射里的地址成立。
- 改页表后要 `dsb`、`tlbi ...is`、`dsb`；换页框或换大小要先拆后装。
- ESR 的 EC 说是哪类事，状态码说是翻译、访问标志还是权限，以及在第几级。

上一章：[第 03 章](../ch03_arm64_asm/README.md)　｜　下一章：[第 05 章](../ch05_cache_barriers/README.md)
