# Lab 12/2　制造碎片，再收拾它

> **你会做出**：一个能把内存打碎、量出碎片、在碎片里照样拿到大缓冲区的模块，外加一个用来对照的用户程序。  
> **难度**：★★★  
> **需要先会**：[第 12 章](../../README.md) 第 6–8 节

---

## 目标

```
✓ 第 1 步：读出水位和高阶空闲块
✓ 第 2 步：制造碎片：空闲很多，大块没有
✓ 第 3 步：要大块时不硬要：失败就退回 vmalloc
✓ 第 4 步：规整：用户页搬得动，内核页搬不动
    user pages:   19% in large blocks, after compaction 94%   (117 MiB free)
    kernel pages: 8% in large blocks, after compaction 7%   (104 MiB free)
✓ 第 5 步：原子上下文里分配
```

百分比和 MiB 每次会有几个点的出入。

---

## 准备

这台虚拟机只有 **256 MiB**（见 `vm.conf`），打碎得快。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch12/2 1     # fails for now
```

你改 `my/fraglab.c`（第 1、2、3、5 步）和 `my/user/eat.c`（第 4 步）。模块在 `/sys/kernel/debug/fraglab/` 下有 `report`、`cmd`、`result`。

下文说的「大块占比」＝ `/proc/buddyinfo` 里 order ≥ 4（16 页以上）的空闲页 ÷ `nr_free_pages`。

---

## 第 1 步　读出水位和高阶块

**做什么**：`report` 对每个非空 zone 打印一行：三条水位（单位页），和空闲链表最多能切出几个 order 4 的块。

**为什么**：判断「还分得出大块吗」的第一手数据。一个 order 6 的空闲块能切出 4 个 order 4。

**动手**：`TODO(1)`。遍历：`for_each_online_node()`、`NODE_DATA(nid)->node_zones[]`、`populated_zone()`。水位用 `min_wmark_pages()` 一类的宏；块数在 `zone->free_area[o].nr_free`。

**你应该看到**（测试和 `zoneinfo`、`buddyinfo` 核对）：

```
✓ 第 1 步：读出水位和高阶空闲块
    node 0 zone DMA min 489 low 611 high 733 chunks 3504
```

---

## 第 2 步　制造碎片

**做什么**：`fragment()` 一页一页地拿，直到只剩 `KEEP_FREE` 页；再把其中 **PFN 为偶数**的全还掉。

**为什么**：偶数页的伙伴是奇数页，它还被你拿着，所以还回去的页一个也合不起来。按「第几次分配」隔一个还一个就没有这个保证。

选偶数而不是奇数，是实测踩出来的：规整的空闲扫描器在一个 pageblock 里什么都没找到后，会改成隔 2、4、8……页看一页，从块首（偶数）起步。空位全在奇数页时它永远看不见，第 4 步会时好时坏。

**动手**：`TODO(2)`。`alloc_page(GFP_KERNEL | __GFP_NORETRY | __GFP_NOWARN)`；页可以用 `page->lru` 串在 `held` 上；剩余页数 `global_zone_page_state(NR_FREE_PAGES)`。循环里加 `cond_resched()`。

**你应该看到**：

```
✓ 第 2 步：制造碎片：空闲很多，大块没有
    free memory in blocks of 16 pages or more: 99% before, 12% after
    free: 121 MiB
    Node 0, zone      DMA  26839     35     30     14      8      7      7      4      4      3      0 
    Node 0, zone      DMA -1.000 -1.000 -1.000 -1.000 -1.000 -1.000 -1.000 -1.000 -1.000 -1.000  0.999 
```

两万多个单页，一个 4 MiB 块也没有。第二行是 `extfrag_index`：−1 表示这一阶还分得出；order 10 的 0.999 表示「分不出，原因是碎片，不是内存不够」。

---

## 第 3 步　要大块时给自己留退路

**做什么**：`buffer()` 需要 4 MiB。先试连续页，不硬撑、不刷告警；不行就 `vmalloc`。

**为什么**：缓冲区只给 CPU 用时，虚拟地址连续就够了。`kvmalloc()` 就是这个套路；这里自己写一遍。

**动手**：`TODO(3)`。哪两个 `__GFP_` 标志？两条路分别用什么释放？

**你应该看到**：

```
✓ 第 3 步：要大块时不硬要：失败就退回 vmalloc
    4 MiB while fragmented: vmalloc
    4 MiB after releasing:  pages
```

<details><summary>提示</summary>

失败信息是 `the kernel printed an allocation failure` 时，少了一个标志。`page_address()` 得到连续页的虚拟地址。

</details>

---

## 第 4 步　规整能救谁

**做什么**：在 `eat.c` 里，用 `/proc/self/pagemap` 找出 PFN 为偶数的匿名页，`madvise(MADV_DONTNEED)` 还掉。测试先用它制造碎片、触发规整；再让你的模块制造同样的碎片、触发同样的规整。

**为什么**：两边碎得一样，差别只在页能不能搬。

**动手**：`TODO(4)`。文件偏移 = 虚拟页号 × 8；第 63 位是 present，低 55 位是 PFN（要 root 才读得到）。

**你应该看到**：

```
✓ 第 4 步：规整：用户页搬得动，内核页搬不动
    user pages:   19% in large blocks, after compaction 94%   (117 MiB free)
    kernel pages: 8% in large blocks, after compaction 7%   (104 MiB free)
```

测试开头把 `compaction_proactiveness` 设成 0，免得后台规整在测量中途插手。

<details><summary>提示</summary>

`pread(fd, &entry, 8, (uintptr_t)addr / page_size * 8)`。`eat did not fragment memory` 表示页没有真的还掉。

</details>

---

## 第 5 步　原子上下文

**做什么**：`atomic_fn()` 是定时器回调（软中断上下文）。把它里面的分配标志改对。

**为什么**：定时器里不能睡。起始代码写的是 `GFP_KERNEL`，内存充足时它「碰巧能用」，这正是危险之处。

**动手**：`TODO(5)`。先原样跑一次读报告。

**你应该看到**，改之前内核报（用只有这一处错误的模块实测，有删节）：

```
BUG: sleeping function called from invalid context at include/linux/sched/mm.h:321
in_atomic(): 1, irqs_disabled(): 0, non_block: 0, pid: 0, name: swapper/1
preempt_count: 101, expected: 0
```

`preempt_count` 的 `0x100` 位表示正在软中断里。改好后：`✓ 第 5 步：原子上下文里分配`

---

## 做完了？

参考答案在 `solution/`。回答：第 4 步里，模块的页如果改用 `GFP_HIGHUSER_MOVABLE` 分配，规整能搬走它们吗？（提示：类型标签只是承诺，搬页还需要有人能改指向它的指针。）

## 想更进一步

- 在 `env/lab shell ch12/2` 里打开 `events/compaction/mm_compaction_end`，看两个扫描器在哪里相遇。
- 把偶数改回奇数，多跑几次第 4 步。

回到：[第 12 章](../../README.md)
