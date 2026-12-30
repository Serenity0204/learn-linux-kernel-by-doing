# Lab 04/1　自己走一遍页表

> **你会做出**：内核模块 `ptwalk`。给它一个进程号和一个虚拟地址，它从根表开始逐级读描述符，告诉你走到哪一级停下、物理地址是多少。用户地址和内核地址都能走。  
> **难度**：★★★  
> **需要先会**：[第 04 章](../../README.md) 第 5、6 节，[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：把地址切成四个下标和页内偏移
✓ 第 2 步：走用户页表，结果和 pagemap 一致
✓ 第 3 步：没映射、PROT_NONE、非法地址各得其所
✓ 第 4 步：走内核页表：线性映射和内核代码
✓ 第 5 步：目标进程在变化、在退出时也安全
```

测试程序还能把一次走表打印出来。`./user/ptcheck demo`（在虚拟机里，`insmod ptwalk.ko` 之后）：

```
va 0x0000200000000123  idx 64 0 0 0  offset 0x123
  L0  0x08000000422ef403
  L1  0x08000000422d9403
  L2  0x08000000422d6403
  L3  0x00e80000480edf43
  PTW_MAPPED  pa 0x480ed123  size 4 KiB
  pagemap says frame 0x480ed
va 0x0000200000001000  idx 64 0 0 1  offset 0
  L0  0x08000000422ef403
  L1  0x08000000422d9403
  L2  0x08000000422d6403
  L3  000000000000000000
  PTW_NONE  at level 3
va 0xffff800080210000  idx 256 2 1 16  offset 0
  L0  0x1000000041204003
  L1  0x1000000041205003
  L2  0x00c0000040400781
  PTW_MAPPED  pa 0x40410000  size 2048 KiB
```

三次走表：一个写过的用户页；它旁边没碰过的页；内核代码里的一个地址（第 2 级就结束了，是 2 MiB 的块映射）。你机器上的物理地址会不同。

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch04/1 1     # fails for now
```

**你只改 `my/ptwalk.c`。** 和用户态的接口在 `my/ptwalk.h` 里：`struct ptw_req` 的 `va`、`pid` 是输入，其余由你填。`user/ptcheck.c` 是测试程序，不用改，但值得读：它拿什么当标准答案，写得很清楚。

两条规则：

- 不许用现成的走表函数：`get_user_pages*`、`follow_pfnmap_start`、`access_process_vm`、`apply_to_page_range` 等。`test.sh` 会查模块引用的符号。
- 可以用内核的「下一级在哪」辅助函数：`pgd_offset`、`p4d_offset`、`pud_offset`、`pmd_offset`、`pte_offset_kernel`，以及 `*_none`、`*_present`、`*_leaf`。

---

## 第 1 步　切地址

**做什么**：把 `req->va` 切成四个下标 `idx[0..3]`（0 级在前）和页内偏移 `offset`。

**为什么**：4 KiB 页、48 位地址时，一张表 512 项，正好用 9 位下标。先用手算对上，后面读描述符才知道自己读的是哪一项。

**动手**：`split_address()` 的 `TODO(1)`。只用移位和掩码。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：把地址切成四个下标和页内偏移
    va 0x1000: level 3 index should be 1, got 0
```

改对后是 `✓ 第 1 步：把地址切成四个下标和页内偏移`。

---

## 第 2 步　走用户页表

**做什么**：按 `pid` 找到进程的 `mm`，从 `pgd_offset(mm, va)` 走到第 3 级，记下每级的原始描述符，算出物理地址。

**为什么**：这就是硬件在 TLB 未命中时做的事。结果用 `/proc/<pid>/pagemap` 核对，它是内核自己的另一条代码路径。

**动手**：`TODO(2)`，在 `walk()` 和 `walk_user()` 里。
- 找进程：`find_get_pid()`、`get_pid_task()`、`get_task_mm()`，用完 `put_pid()`、`put_task_struct()`、`mmput()`。`mm`（`struct mm_struct`）描述一个进程的地址空间，它的 `pgd` 指向根表。网上常见的 `find_vpid()` 要在 `rcu_read_lock()` 里面用。
- 拿 `mmap_read_lock(mm)`：保护这个地址空间布局的读写锁，持有期间别人不能改掉它的映射区间。
- 本书内核编成 5 级，CPU 只用 4 级。`pgd` 这一层是「折叠」的：不要读 `*pgdp` 当作 0 级描述符，`p4d` 才是硬件的 0 级。
- 最后一级表可能被别的线程释放。内核的做法是 `pte_offset_map_lock()`，可它没有导出给模块。读一读 `mm/pgtable-generic.c` 里它的实现，用 `rcu_read_lock()`、`pte_lockptr()` 和 `pmd_same()` 自己写一遍。注意顺序：指向末级表的那个 PMD 项，要在 `rcu_read_lock()` **之后**读。RCU（[第 21 章](../../../ch21_mutex_rcu/README.md)）在这里只需知道一点：在读端临界区里读到的这张表，出临界区之前不会被真正释放。

**你应该看到**：`✓ 第 2 步：走用户页表，结果和 pagemap 一致`

<details><summary>提示</summary>

物理地址 = `pte_pfn(pte) << PAGE_SHIFT`，再加上页内偏移。取页表项用 `__ptep_get()`，描述符的值用 `pte_val()`、`pmd_val()` 等。测试里有一个 `fork` 出来的子进程：只会看 `current` 是过不了的。

</details>

---

## 第 3 步　走不下去的几种情况

**做什么**：

| 情况 | 返回 |
|---|---|
| 某一级的项是 0 | `status = PTW_NONE`，`level` 是那一级 |
| 项不是 0，但 bit 0 是 0 | `PTW_NOT_VALID` |
| 用户地址不在任何 VMA（进程的一段映射区间，[第 14 章](../../../ch14_vma_mmap/README.md)）里 | `PTW_NO_VMA`，一张表都不读 |
| 地址高 16 位既不是全 0 也不是全 1 | `-EINVAL`（起始代码已经做了） |
| 没有这个进程，或它没有用户地址空间 | `-ESRCH` |

**为什么**：「页表里没有」不是错误，是按需分页的常态。`mprotect(PROT_NONE)` 更有意思：页还在，页框号还在描述符里，只是 bit 0 清掉了，硬件看不见，Linux 仍然叫它 present。

不在 VMA 里就不走，是为了安全：`munmap` 可能正在释放那段地址下面的页表，而且它这时只拿着读锁。VMA 范围内的上层页表在你持有 `mmap_lock` 时不会被拆掉（末级表另说，见第 2 步）。

**动手**：`TODO(3)`。用 `vma_lookup()`。

**你应该看到**：`✓ 第 3 步：没映射、PROT_NONE、非法地址各得其所`

---

## 第 4 步　走内核页表

**做什么**：走 `0xffff...` 开头的地址。

**为什么**：内核的 `init_mm` 没有导出给模块。可硬件也不认识 `init_mm`，它只认 `TTBR1_EL1` 里的物理地址。你照硬件的办法做。

**动手**：`TODO(4)`：`read_sysreg(ttbr1_el1)`，去掉高 16 位（ASID）和 bit 0（CnP），得到根表的物理地址，`__va()` 变回指针，然后用 `pgd_offset_pgd()`。内核表没有进程，`mm` 传 `NULL`，不加页表锁。内核里也有 2 MiB 的块映射：`pmd_leaf()`。

我们没拿任何锁：内核的 `ptdump` 走 `init_mm` 时要拿它的 `mmap_lock`，模块拿不到。这里只看启动时就建好、不会拆的映射（线性映射、内核代码）。对 `vmalloc` 区这样做不安全。

**你应该看到**：`✓ 第 4 步：走内核页表：线性映射和内核代码`

标准答案来自三处：`/sys/kernel/debug/kernel_page_tables`（内核自己的页表打印）、`/proc/iomem`（物理内存从哪开始、内核代码放在哪）、`/proc/kallsyms`。

---

## 第 5 步　目标在变

**做什么**：保证目标进程正在退出、正在反复 `mmap`/`munmap` 时走表也安全，走完不多占引用。

**为什么**：走别人的页表，对方不会停下来等你。忘了 `mmput()`，进程死了，它的内存永远回不来。

**动手**：前面做对了，这一步直接通过。没通过就查每条返回路径上的 `mmap_read_unlock()`、`mmput()`、`rcu_read_unlock()`。

**你应该看到**：`✓ 第 5 步：目标进程在变化、在退出时也安全`

这个测试能抓住漏掉 `mmput()`，**抓不住**漏掉锁：释放和读取刚好撞上是偶然的。锁要靠读代码检查。用 debug 内核再跑一遍能多一层保险（KASAN、lockdep）：

```bash
env/build-kernel.sh debug
CONFIG=debug TIMEOUT=900 env/lab test ch04/1
```

---

## 做完了？

- 参考实现在 `solution/`。
- 本书内核没开透明大页和 hugetlb，用户地址走不到块映射；`walk()` 里处理 `pmd_leaf()` 的用户态分支**未在本环境验证**。

---

## 想更进一步

- 在打开 THP 的内核上走一个 2 MiB 的匿名页。
- `KARGS=kpti=on env/lab shell ch04/1`，看内核描述符的 nG 位（bit 11）有什么变化。

回到：[第 04 章](../../README.md)
