# 第 12 章　物理内存与伙伴系统：一页内存从哪里来

> **这一章你会得到**：知道页帧、`struct page`、node、zone 是什么；能手算伙伴系统的拆分、合并和水位线；会选 GFP 标志；看得懂 `/proc/buddyinfo`、`zoneinfo`、`pagetypeinfo`。  
> **内核源码**：`mm/{page_alloc.c,compaction.c,vmstat.c,internal.h}`、`include/linux/{mmzone.h,gfp.h,gfp_types.h,mm_types.h,page-flags.h}`  
> **Labs**：[Lab 12/1　自己写一个伙伴系统](labs/lab1_mybuddy/README.md)、[Lab 12/2　制造碎片，再收拾它](labs/lab2_fragment/README.md)

---

## 1. 为什么需要页分配器？

你的驱动要一块 64 KiB 的缓冲区。内核里没有 `malloc()` 背后那套 libc 和缺页兜底，它自己就得记住哪些物理内存空着、哪些给了谁。

管这本账的代码要快（缺页、收包每秒成千上万次），要能给出连续的内存（有些 DMA 硬件需要），借还几百万次后还得拿得出大块，还要能在中断里用。

Linux 的答案是**伙伴系统（buddy system）**。它只发整页，而且只发 1、2、4、……页。更小的对象由 slab（[第 13 章](../ch13_slab_vmalloc/README.md)）从它这里批发整页再切开。

### 1.1 页帧、PFN 和 struct page

物理内存切成同样大小的格子，叫**页帧（page frame）**。我们的配置里一格 4 KiB。格子的编号叫 **PFN**（page frame number），等于物理地址除以 4096。QEMU `virt` 机器的内存从物理地址 `0x40000000` 开始，所以第一个 PFN 是 `0x40000`。

每个页帧配一个 `struct page`（`include/linux/mm_types.h`），即它的户口卡。常碰到的三个字段：

| 字段 | 记什么 |
|---|---|
| `flags` | 状态位（锁住、脏……），还挤着这页属于哪个 zone、哪个 node |
| `_refcount` | 有几处在用；减到 0 就归还分配器 |
| `_mapcount` | 被多少个页表项映射；初值 −1 表示没有。同一块位置还可以放「页类型」，标记空闲页、slab 页等 |

户口卡本身也占内存。手算：每 4096 字节配 64 字节，64 / 4096 ≈ **1.6%**。512 MiB 有 131072 页，光 `struct page` 就要 8 MiB；64 GiB 的服务器要 1 GiB。所以它塞满了 union，很难加字段。

**folio**：很多代码要把一组连续页当成一个整体。`struct folio` 表示「2^n 个连续页、按自身大小对齐的一整组」，和第一页的 `struct page` 是同一块内存。拿到 folio 就确定不是某组中间的一页。页缓存和匿名页大多已改用 folio；驱动用 `struct page` 仍够。

---

## 2. 类比：拼桌子的餐厅

![餐厅拼桌](images/ch12_tables.svg)

一家餐厅只有一排同样的小桌。客人只能要 1、2、4、8……张拼在一起的桌子，起点编号必须是张数的整数倍。领班手里有个本子，按大小记着哪些空着。

| 餐厅里的东西 | 内核里的东西 |
|---|---|
| 一张小桌，桌号 | 页帧，PFN |
| 桌上的桌卡 | `struct page` |
| 拼在一起的 2^n 张 | 一个 order n 的块 |
| 领班的空桌本 | `free_area[]` |
| 拆桌时分出来的另一半 | 伙伴（buddy） |
| 服务员手边预留的几张单桌 | 每 CPU 页缓存（pcp） |
| 餐厅的楼层、分区 | node、zone |
| 经理盯着空桌数的几条线 | 水位（watermark） |
| 请散客挪座，腾出整排 | 内存规整（compaction） |

和真餐厅不同：没有人催客人走。忘了还桌，这桌就丢了（内存泄漏）。

---

## 3. node 和 zone：内存不是一整片

![node、zone、pageblock、page](images/ch12_map.svg)

**node**。多路服务器上，每颗 CPU 旁边插着自己的内存。访问自己的快，访问别人的慢。这叫 **NUMA**（非一致内存访问）。内核给每组内存建一个 `pg_data_t`。分配时默认优先用当前 CPU 所在的 node。手机和开发板只有一个 node（UMA），代码走同一套路。

**zone**。node 里再按硬件限制分区：

| zone | 为什么存在 |
|---|---|
| `ZONE_DMA` | 有些设备 DMA 地址位数很少。x86 上是低 16 MiB；arm64 上由固件描述决定 |
| `ZONE_DMA32` | 给只能寻址 32 位（4 GiB 以内）的设备 |
| `ZONE_NORMAL` | 没有限制的普通内存 |
| `ZONE_MOVABLE` | 只放能搬走的页，方便内存热拔和凑大页。默认是空的 |

32 位系统还有 `ZONE_HIGHMEM`（内核地址空间装不下全部内存），arm64 没有。

我们的虚拟机开机日志说得很直接：

```
Zone ranges:
  DMA      [mem 0x0000000040000000-0x000000005fffffff]
  DMA32    empty
  Normal   empty
```

512 MiB 全在 `ZONE_DMA` 里，因为这台机器上它一直盖到 4 GiB。

zone 不够时，分配可以向「限制更严」的 zone 借：要 NORMAL 的可以落到 DMA32、DMA，反过来不行。为了不让普通分配把稀缺的低端内存吃光，每个低端 zone 有一份 **lowmem_reserve**：高端 zone 的页数除以 `/proc/sys/vm/lowmem_reserve_ratio`（DMA 默认 256）。手算：假如 DMA 之上还有 262144 页的 NORMAL，本想要 NORMAL 的分配在 DMA 里必须额外留 262144 / 256 = 1024 页。我们的虚拟机只有一个 zone，`protection: (0, 0, 0, 0)`。

---

## 4. 伙伴系统：对半拆，对半拼

每个 zone 里有一个数组 `free_area[]`，第 n 项挂着所有大小为 2^n 页的空闲块。n 叫 **order**（阶）。

```c
#define MAX_PAGE_ORDER 10		/* include/linux/mmzone.h */
#define NR_PAGE_ORDERS (MAX_PAGE_ORDER + 1)
```

`MAX_PAGE_ORDER` 是**包含**在内的：order 0 到 10 共 11 档，最大 1024 页 = 4 MiB。有的架构配置可以改它（`CONFIG_ARCH_FORCE_MAX_ORDER`）。

![拆分与合并](images/ch12_split.svg)

### 4.1 拆

要 order n，就从 n 开始往上找第一个有空闲块的阶。找到的块比需要的大，就对半劈，一半挂回低一阶的链表，另一半继续劈。上图第二行：从 16 页要 1 页，劈 4 次，留下 8、4、2、1 页各一块。

### 4.2 拼

释放时只问一个问题：**我的伙伴是不是整块空闲、且同样大小？** 伙伴的位置一次异或就能算出来（`mm/internal.h`）：

```c
static inline unsigned long
__find_buddy_pfn(unsigned long page_pfn, unsigned int order)
{
	return page_pfn ^ (1 << order);
}
```

用真实的 PFN 算。后面 demo 分到一个 order 3 的块，PFN `0x42078`：伙伴是 `0x42078 ^ 8 = 0x42070`。如果两块都空，合成从 `0x42070` 开始的 16 页（两者按位与就是新起点），再算 `0x42070 ^ 16 = 0x42060`，继续向上。

注意相邻不等于伙伴。页 1 和页 2 挨着，但它们分属不同的对，永远不直接合并。这条限制换来的是速度：合并最多走 10 步，不用在链表里搜索「谁挨着我」。

### 4.3 代价：内部浪费

只发 2 的幂。要 5 页得拿 order 3（8 页），白占 3 页。伙伴系统解决不了这个**内部碎片（internal fragmentation）**。`alloc_pages_exact()` 会把尾巴上多出的页立刻还回去；几十字节的小对象交给 slab。

---

## 5. 分配路径

```c
struct page *page = alloc_pages(GFP_KERNEL, 2);	/* 4 pages */
/* ... */
__free_pages(page, 2);				/* the same order! */
```

6.18 里这一行走过的函数（我们的内核开了 `CONFIG_NUMA`）：

```
alloc_pages()
  alloc_pages_noprof()                    mm/mempolicy.c   sets refcount to 1
    alloc_frozen_pages_noprof()           picks a node by the NUMA policy
      __alloc_frozen_pages_noprof()       mm/page_alloc.c  the heart
        get_page_from_freelist()          fast path: walk zones, check watermarks
          rmqueue()
            rmqueue_pcplist()             order <= 3: per-CPU lists
            rmqueue_buddy()               otherwise: free_area, under zone->lock
              __rmqueue_smallest()        the splitting of section 4.1
        __alloc_pages_slowpath()          only if the fast path failed
```

主干很短（`__alloc_frozen_pages_noprof`）：超过 `MAX_PAGE_ORDER` 直接 `WARN` 并返回 `NULL`；先调一次 `get_page_from_freelist()`；失败才进 `__alloc_pages_slowpath()`。

**per-CPU 页缓存（pcp）**。单页分配太频繁，每次都抢 `zone->lock` 会很慢。所以每个 CPU 对每个 zone 预存一些小块（order ≤ 3，开了透明大页还包括大页那一阶），批量从伙伴系统进货、批量退货。后果：刚释放的单页可能还在 pcp 里，`buddyinfo` 看不到它。

释放走反方向：`__free_pages()` → 引用计数归零 → `__free_frozen_pages()` → 放进 pcp，或直接到 `__free_one_page()`。合并循环就在后者里：只要 `find_buddy_page_pfn()` 找得到空闲的同阶伙伴，就把它从链表摘下，`order++`；最后把整块挂回去。

---

## 6. 水位线与慢速路径

![水位线](images/ch12_tank.svg)

每个 zone 有三条线。用虚拟机（`managed` 125190 页）手算：

1. `min_free_kbytes` ≈ √(可管理的低端内存 KiB × 16)。开机时算出 2819（`calculate_min_free_kbytes`）。
2. `min` = 2819 / 4 = **704** 页（各 zone 按大小分摊，这里只有一个）。
3. 间距 = max(min / 4, managed × `watermark_scale_factor` / 10000) = max(176, 125) = 176。
4. `low` = 704 + 176 = **880**，`high` = 880 + 176 = **1056**。

和 `zoneinfo` 一致。

快速路径按 `low` 检查。不满足就进 `__alloc_pages_slowpath()`，大致顺序：

1. 唤醒 **kswapd**（每个 node 一个内核线程），让它在后台回收到 `high`。
2. 放宽到 `min` 再试。
3. 调用者能睡的话，**直接回收（direct reclaim）**：自己去丢文件缓存、换出页。
4. **内存规整**：有空闲页但不连续时，搬页凑大块。
5. 还不行，小阶分配（order ≤ 3）会触发 **OOM killer** 杀进程腾内存（[第 16 章](../ch16_reclaim_oom/README.md)）；大阶分配直接返回 `NULL`。

不能等的人可以吃保留区。`GFP_ATOMIC` 对单页能把 `min` 先减一半、再减剩下的四分之一（`__zone_watermark_ok`）：704 → 352 → **264**。保留区很小，只够应急。

---

## 7. GFP 标志：告诉分配器你能忍什么

`gfp` = get free pages。它回答三个问题：能不能睡、能从哪个 zone 拿、失败了怎么办。

| 标志 | 能睡 | 用在哪 | 说明 |
|---|---|---|---|
| `GFP_KERNEL` | 是 | 进程上下文的默认选择 | 可回收、可做 I/O 和文件系统操作 |
| `GFP_NOWAIT` | 否 | 不能睡，失败了有别的办法 | 只唤醒 kswapd；自带 `__GFP_NOWARN` |
| `GFP_ATOMIC` | 否 | 中断、软中断、持自旋锁 | 能吃一部分保留区，仍可能失败 |
| `GFP_USER` | 是 | 给用户进程、内核也要访问 | `GFP_KERNEL` 再受 cpuset 限制 |
| `GFP_HIGHUSER_MOVABLE` | 是 | 进程的匿名页、文件页 | 页以后可以搬走 |
| `GFP_NOIO` / `GFP_NOFS` | 是 | 存储驱动／文件系统内部 | 防止回收时递归进自己而死锁 |

可以叠加的修饰：

| 修饰 | 意思 |
|---|---|
| `__GFP_ZERO` | 返回清零的页。要交给用户态的页必须清零 |
| `__GFP_NORETRY` | 别硬撑，不触发 OOM。在 6.18 里，order > 3 时它连直接回收和规整都跳过 |
| `__GFP_NOWARN` | 失败时不打印 `page allocation failure`。只在你有退路时用 |
| `__GFP_RETRY_MAYFAIL` | 多试几轮，但宁可失败也不叫 OOM |
| `__GFP_NOFAIL` | 重试到成功。只用于小块、能睡的地方，能不用就不用 |

「能睡」等价于带 `__GFP_DIRECT_RECLAIM`。硬中断、软中断里（[第 22 章](../ch22_interrupts/README.md)、[第 23 章](../ch23_bottom_half/README.md)），以及持自旋锁、关中断时，不能带它。开了 `CONFIG_DEBUG_ATOMIC_SLEEP`，内核会在分配入口（`might_alloc`）当场报 `sleeping function called from invalid context`，哪怕这次其实不用睡。

---

## 8. 碎片：空闲很多，却拿不出大块

假设每隔一页有一页在用。空闲内存占一半，order 1 却一个也没有。这叫**外部碎片（external fragmentation）**。

内核的对策分两步：**不让搬不动的页到处撒**，然后**把能搬的页挪到一起**。

### 8.1 迁移类型

内存按 **pageblock** 分组，每组贴一个**迁移类型（migratetype）**。pageblock 的大小一般等于大页（arm64 4K 页上常见 2 MiB）；我们的内核没开大页，所以等于最大块：order 10，4 MiB。

| 类型 | 放什么 |
|---|---|
| `UNMOVABLE` | `GFP_KERNEL` 这类内核分配。指针直接指着它，搬不了 |
| `MOVABLE` | 用户页。改页表就能搬 |
| `RECLAIMABLE` | 可以丢掉再重建的缓存，如部分 slab |
| `HIGHATOMIC` | 给高阶原子分配预留的块 |
| `CMA` | 为驱动预留的大块连续区，平时借给可移动页（配置打开时才有） |

`free_area` 的每一阶其实按类型分成多条链表。自己那一类空了，就向别的类型借（`fallbacks[]`）：UNMOVABLE 先借 RECLAIMABLE，再借 MOVABLE。借法有两种：**认领（claim）** 整个 pageblock，改掉它的类型；认领不成再**偷（steal）** 一小块。认领优先拿最大的块，让污染集中在少数几个 pageblock 里。

### 8.2 规整

![迁移类型和规整](images/ch12_compact.svg)

**内存规整**用两个扫描器：一个从 zone 低端找能搬的页，一个从高端找空位，搬过去，改页表，两者相遇就停。它在高阶分配失败时运行，也由后台线程 `kcompactd` 做，还可以手动触发：`echo 1 > /proc/sys/vm/compact_memory`。

### 8.3 看 /proc/pagetypeinfo

虚拟机刚开机时：

```
Page block order: 10
Pages per block:  1024

Free pages count per migrate type at order       0      1      2      3      4      5      6      7      8      9     10
Node    0, zone      DMA, type    Unmovable      1      0      1      0      0      0      1      1      1      0      1
Node    0, zone      DMA, type      Movable      0      0      1      0      0      1      1      1      2      2    114
Node    0, zone      DMA, type  Reclaimable      0      0      0      0      1      0      0      1      0      1      0

Number of blocks type     Unmovable      Movable  Reclaimable   HighAtomic 
Node 0, zone      DMA            4          123            1            0
```

128 个 pageblock 里只有 4 个是 UNMOVABLE。

---

## 9. 用哪个接口

| 调用 | 返回 | 释放 |
|---|---|---|
| `alloc_pages(gfp, order)`、`alloc_page(gfp)` | `struct page *` | `__free_pages(page, order)`、`__free_page(page)` |
| `__get_free_pages(gfp, order)` | 内核虚拟地址 | `free_pages(addr, order)` |
| `alloc_pages_exact(size, gfp)` | 虚拟地址，尾部多余页已归还 | `free_pages_exact(addr, size)` |

三种「地址」之间的换算：`page_address(page)`、`virt_to_page(addr)`、`page_to_pfn(page)`、`page_to_phys(page)`。`virt_to_page` 只对线性映射的地址有效，对 `vmalloc` 的地址是错的。

| 你要什么 | 用什么 |
|---|---|
| 小于几页的对象 | `kmalloc`（[第 13 章](../ch13_slab_vmalloc/README.md)） |
| 正好几个整页、要自己管 `struct page` | `alloc_pages` |
| 很大、只要虚拟地址连续 | `vmalloc` 或 `kvmalloc`（[第 13 章](../ch13_slab_vmalloc/README.md)） |
| 给设备做 DMA | `dma_alloc_coherent`（[第 11 章](../ch11_pci_dma/README.md)），别自己拿 `alloc_pages` 凑 |

---

## 10. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| `MAX_ORDER` 是 11，循环写 `order < MAX_ORDER` | `MAX_PAGE_ORDER` 是 10，**包含**：`order <= MAX_PAGE_ORDER` |
| `__alloc_pages_nodemask()` 是核心 | `__alloc_frozen_pages_noprof()`；「frozen」指引用计数还是 0 |
| `free_area` 每阶一条链表 | 每阶按迁移类型分多条 |
| `PG_slab`、`PG_error` 标志位 | slab 改用页类型 `PGTY_slab`，`PG_error` 已删 |
| `zone->watermark[]` | `zone->_watermark[]` 加 `watermark_boost`，用 `min_wmark_pages()` 等读 |

---

## 11. 跑起来

`demo/buddydemo.c` 分配几个不同阶的块，打印它们在哪；再在分配一个 order 4 块的前、中、后读三次 `free_area`。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/buddydemo && cp -r steps/ch12_buddy/demo /tmp/buddydemo
make -C $LKD_WORK/build-base M=/tmp/buddydemo ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/buddydemo
```

```
/mnt # dmesg -n 1; insmod buddydemo.ko; dmesg | grep buddydemo:
... buddydemo: PAGE_SIZE 4096, sizeof(struct page) 64, MAX_PAGE_ORDER 10, pageblock_order 10
... buddydemo: order 0: pfn 0x4217b buddy 0x4217a phys 0x000000004217b000 node 0 zone DMA virt ffff00000217b000
... buddydemo: order 3: pfn 0x42078 buddy 0x42070 phys 0x0000000042078000 node 0 zone DMA virt ffff000002078000
... buddydemo: order 10: pfn 0x42400 buddy 0x42000 phys 0x0000000042400000 node 0 zone DMA virt ffff000002400000
... buddydemo: free blocks of zone DMA, order 0..10, around one order-4 block:
... buddydemo: before          1    2    0    2    1    2    3    1    1    4  115
... buddydemo: allocated       1    2    0    2    2    1    3    1    1    4  115
... buddydemo: freed           1    2    0    2    1    2    3    1    1    4  115
```

读最后三行：分配时 order 5 少 1 块，order 4 多 1 块，即一个 32 页的块劈两半，给我们一半。释放后合回原样。（数字因机器状态而异。）

`virt` = `0xffff000000000000` + (物理地址 − `0x40000000`)，这就是线性映射（[第 04 章](../ch04_mmu_exceptions/README.md)）。

再看系统视角：

```
/mnt # grep -E "MemTotal|MemFree|MemAvailable|Slab:" /proc/meminfo
MemTotal:         500760 kB
MemFree:          481988 kB
MemAvailable:     478084 kB
Slab:               5728 kB
/mnt # cat /proc/buddyinfo
Node 0, zone      DMA      0      1      1      2      1      1      3      1      1      4    115
```

`buddyinfo` 从左到右是 order 0 到 10。最后一列 115 块 × 4 MiB = 460 MiB，占空闲内存的绝大部分。`MemTotal` 是伙伴系统管理的总量（125190 页 × 4 kB）。`MemAvailable` 是可用内存的估计值。

`/proc/zoneinfo` 很长，挑出本章用到的行：

```
/mnt # awk '/^Node/{print} /pages free|^ +(min|low|high|spanned|present|managed) |protection|start_pfn/{print}' /proc/zoneinfo
Node 0, zone      DMA
  pages free     120697
        min      704
        low      880
        high     1056
        spanned  131072
        present  131072
        managed  125190
        protection: (0, 0, 0, 0)
  start_pfn:           262144
...
```

`spanned` 含空洞，`present` 是实际存在的页，`managed` 是交给伙伴系统的。少掉的 5882 页开机时就被内核镜像、`struct page` 数组等占住了。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 分配 order 3，释放时写 order 0 | 漏掉 7 页，或踩坏分配器 | 成对使用，order 存下来 |
| 中断或持自旋锁时用 `GFP_KERNEL` | `sleeping function called from invalid context` | `GFP_ATOMIC`／`GFP_NOWAIT`，或提前分好 |
| 不检查返回值 | 空指针 oops；原子分配尤其容易失败 | 每次判断 `NULL` |
| 运行中必须拿到大连续块 | 机器跑久了就失败 | 早点分好，或用 `vmalloc`、分成多段 |
| 有退路却不加 `__GFP_NOWARN` | 日志里一大段吓人的告警 | `__GFP_NORETRY \| __GFP_NOWARN` |
| 把没清零的页映射给用户 | 泄露内核数据 | `__GFP_ZERO` |
| 循环写 `order < MAX_PAGE_ORDER` | 漏掉最大一阶 | 用 `NR_PAGE_ORDERS` 或 `<=` |

---

## 13. Labs

| Lab | 内容 |
|---|---|
| [12/1](labs/lab1_mybuddy/README.md) | 拿内核给的 4 MiB，自己写拆分、合并、查错、加锁 |
| [12/2](labs/lab2_fragment/README.md) | 把内存打碎，量出来，看规整能救什么、救不了什么 |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>伙伴系统为什么只分 2 的幂？伙伴怎么找？</summary>

块按自身大小对齐，伙伴的 PFN 就是 `pfn ^ (1 << order)`，释放时一次计算就知道该看谁，合并最多 MAX_PAGE_ORDER 步。代价是内部浪费：要 5 页得给 8 页。更小的对象由 slab 处理。

</details>

<details><summary>free 内存很多，为什么分配 order 5 会失败？怎么查？</summary>

空闲页不连续，即外部碎片。看 `/proc/buddyinfo` 高阶是否为 0，看 `pagetypeinfo` 的类型分布，debugfs 的 `extfrag/extfrag_index` 接近 1 说明是碎片而不是缺内存。可移动页能靠规整解决；驱动里应当早分配、降阶或改用 `vmalloc`。

</details>

<details><summary>GFP_KERNEL 和 GFP_ATOMIC 的区别？</summary>

`GFP_KERNEL` 可以睡：能直接回收、规整，小阶分配几乎不会失败。`GFP_ATOMIC` 不睡，只唤醒 kswapd，但能动用一部分水位保留区，仍可能失败。中断、软中断、持自旋锁时只能用后者这类不睡的标志。

</details>

<details><summary>min、low、high 三条水位线各起什么作用？</summary>

分配的快速路径按 `low` 检查。低于它就进慢速路径，唤醒 kswapd 在后台回收，回到 `high` 以上才停。`min` 以下是保留区：普通分配要先自己做直接回收，`GFP_ATOMIC` 这类不能睡的分配可以再往下吃一部分。

</details>

<details><summary>per-CPU 页缓存（pcp）解决什么问题？有什么副作用？</summary>

单页分配和释放非常频繁，每次都抢 `zone->lock` 会让多个 CPU 排队。pcp 让每个 CPU 对每个 zone 预存一些小块，批量进货、批量退货，多数分配不用碰这把锁。副作用是缓存在 pcp 里的页不在 `free_area` 上，所以刚释放的单页在 `/proc/buddyinfo` 里可能看不到。

</details>

---

## 15. 练习

1. order 2 的块，PFN `0x4210c`。它的伙伴是谁？合并后的起点是多少？

<details><summary>答案</summary>

`0x4210c ^ 4 = 0x42108`。合并后从 `0x42108` 开始，order 3。

</details>

2. 从一个完整的 16 页块依次 `alloc(2)`、`alloc(0)`。空闲链表里各阶有几块？

<details><summary>答案</summary>

`alloc(2)` 拿走 0–3，剩 4–7（o2）、8–15（o3）。`alloc(0)` 劈 4–7：拿 4，剩 5（o0）、6–7（o1）。结果 o0、o1、o3 各一块。

</details>

---

## 本章小结

- 物理内存按页帧管理，每帧一个 64 字节的 `struct page`。
- node 表示远近，zone 表示硬件限制；分配可以向限制更严的 zone 借，但有 lowmem_reserve 挡着。
- 伙伴系统按 2^order 发块：大了对半拆，还时和 `pfn ^ (1 << order)` 合并。order 0–10。
- 小阶走 per-CPU 缓存；快速路径过不了水位才进慢速路径：kswapd、直接回收、规整、OOM。
- GFP 标志首先回答「能不能睡」。
- 外部碎片靠迁移类型预防、靠规整补救；内核自己的页搬不动。

---

上一章：[第 11 章](../ch11_pci_dma/README.md)　｜　下一章：[第 13 章](../ch13_slab_vmalloc/README.md)
