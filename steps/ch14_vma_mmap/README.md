# 第 14 章　进程地址空间：VMA、malloc、mmap

> **这一章你会得到**：看得懂 `/proc/PID/maps` 的每一列；知道 `mm_struct`、VMA、maple tree 和两种锁；说得清 `malloc` 什么时候用 `brk`、什么时候用 `mmap`、内存什么时候才真的到手；会在驱动里实现 `mmap`、会 pin 用户内存。  
> **内核源码**：`mm/{mmap.c,vma.c,mremap.c,mprotect.c,memory.c,gup.c,mmap_lock.c}`、`fs/proc/task_mmu.c`、`include/linux/{mm_types.h,mm.h,mmap_lock.h}`  
> **Labs**：[Lab 14/1　列出 VMA](labs/lab1_vmalist/README.md)、[Lab 14/2　驱动 mmap](labs/lab2_drvmmap/README.md)、[Lab 14/3　映射用户内存](labs/lab3_pinuser/README.md)

---

## 1. 为什么需要“地址空间”这本账？

一台 512 MiB 的机器上，程序 `malloc(64 MB)` 立刻成功，而它占的物理内存几乎没变。连着要十块 200 MB 也能成功。内存从哪来？

答案是：这时还没有给内存。内核只在这个进程的账本上记了一笔“这段地址归你用，可读可写”。物理页要等程序真的读写到那里才给。

所以内核必须回答三个问题，而且要答得快：

- 这个地址合不合法？（缺页时要查）
- 合法的话，内容从哪来：清零的页，还是某个文件的某一页？权限是什么？
- 新的映射放在哪段空地上？

记这本账的就是**地址空间（address space）**：每个进程一个 `mm_struct`，里面有很多段 **VMA**（virtual memory area，`struct vm_area_struct`）。[第 04 章](../ch04_mmu_exceptions/README.md)讲过的页表是“硬件看的实情”，VMA 是“内核记的约定”。本章讲约定怎么记、怎么改；访问时缺页、写时复制怎么兑现约定，留给第 15 章。

---

## 2. 类比：地籍处和工地

![地籍处和工地](images/ch14_registry.svg)

一座城市的地籍处发地块，发得很爽快：写一张登记卡就行。房子要等主人第一次上门才盖。

| 地籍处里的东西 | 内核里的东西 |
|---|---|
| 一个城市的全部登记簿 | `mm_struct`（一个进程一份，线程共享） |
| 一张登记卡：起止门牌、用途、图纸 | 一个 VMA：`[vm_start, vm_end)`、`vm_flags`、`vm_file` |
| 按门牌号查卡的索引柜 | maple tree（`mm->mm_mt`） |
| 工地上盖好的房子 | 页帧，页表项指向它 |
| 客户上门发现房子还没盖 | 缺页异常（第 15 章） |
| 上门的地址根本没登记 | `SIGSEGV` |
| 改索引柜时挂的“暂停查询”牌 | `mmap_lock` 写锁 |

不同之处：地籍处会把相邻、用途相同的两张卡并成一张，也会因为某一页用途变了把一张卡撕成三张。

---

## 3. mm_struct 和 vm_area_struct

`task_struct` 里有一个指针 `mm`。同一进程的线程指向**同一个** `mm_struct`。内核线程没有自己的地址空间，`mm` 是 `NULL`。

`mm_struct`（`include/linux/mm_types.h`）里本章用得到的字段：

| 字段 | 记什么 |
|---|---|
| `mm_mt` | 装全部 VMA 的 maple tree |
| `mmap_lock` | 保护地址空间布局的读写信号量 |
| `pgd` | 顶级页表 |
| `map_count` | VMA 的个数 |
| `total_vm`、`locked_vm` | 页数：总量、锁住的 |
| `start_brk`、`brk`、`start_stack`、`mmap_base` | 堆、栈、mmap 区的位置 |
| `mm_users`、`mm_count` | 两个引用计数 |

两个引用计数别混：`mm_users` 是“有多少人在用这个地址空间”，减到 0 时拆掉所有映射；`mm_count` 是“有多少人还拿着这个结构体的指针”，减到 0 才释放结构体本身。`get_task_mm()`／`mmput()` 动前者，`mmgrab()`／`mmdrop()` 动后者。

一个 VMA 是一段**属性完全相同**的连续地址：

```c
struct vm_area_struct {
	unsigned long vm_start, vm_end;	/* [start, end), page aligned */
	struct mm_struct *vm_mm;
	pgprot_t vm_page_prot;		/* PTE permission bits */
	const vm_flags_t vm_flags;	/* VM_READ, VM_WRITE, VM_SHARED, ... */
	const struct vm_operations_struct *vm_ops;
	unsigned long vm_pgoff;		/* offset in the file, in pages */
	struct file *vm_file;		/* NULL for anonymous memory */
	void *vm_private_data;
	/* ... */
};
```

`vm_flags` 是 `const`：要改必须用 `vm_flags_set()`、`vm_flags_clear()`，它们顺便检查你拿了该拿的锁。每个权限位还有一个“上限”位：`VM_MAYWRITE` 表示以后允不允许用 `mprotect` 打开写权限。只读打开文件做的共享映射就没有 `VM_MAYWRITE`。

`/proc/PID/maps` 的一行就是一个 VMA：

```
004bb000-004c0000 r--p 000ab000 00:15 772307   /mnt/vmademo
```

| 列 | 来自 |
|---|---|
| `004bb000-004c0000` | `vm_start`、`vm_end`（不含） |
| `r--p` | `vm_flags`：读、写、执行；`p` 私有、`s` 共享 |
| `000ab000` | `vm_pgoff` × 4096：映射从文件哪里开始 |
| `00:15 772307` | 文件所在设备和 inode；匿名内存全是 0 |
| 名字 | 文件路径，或 `[heap]`、`[stack]`、`[vdso]` |

手算：这段长 `0x4c0000 − 0x4bb000 = 0x5000`，即 5 页；它的第 0 页对应文件的第 `0xab = 171` 页。

---

## 4. 一个 arm64 进程长什么样

![arm64 进程布局](images/ch14_layout.svg)

arm64 用 4 KiB 页时，我们虚拟机里的用户空间是 48 位：`0` 到 `0x0000_ffff_ffff_ffff`（256 TiB）。内核编译成支持 52 位也一样：CPU 没有这个扩展，或者程序没有特意要高地址，就只用 48 位。

- 程序自己的代码和数据在低处（这个小程序是静态链接的）。现在常见的位置无关可执行文件（PIE）会被放到约 `0xaaaa_…` 处。
- 堆紧跟在程序后面（开着 ASLR 时隔一段随机距离），`brk` 往上推。
- `mmap` 区在高处，默认**从上往下**找空位：大块 `malloc`、共享库、线程栈都在这里。
- 主线程的栈在最高处，缺页时自动向下扩展。栈下面内核留着 256 页（1 MiB）的保护间隔 `stack_guard_gap`，不让别的映射贴上来。
- `[vdso]` 是内核塞进每个进程的一小段代码，`[vvar]` 是它读的数据。
- 地址 0 附近不许映射（`vm.mmap_min_addr`，本机 4096，发行版常设更大）。

**ASLR**（地址随机化）让堆、mmap 区、栈每次启动位置不同，攻击者猜不到。

---

## 5. 为什么是 maple tree

内核要在 VMA 上做三件事：按地址查、按顺序走到下一个、找一段够大的空地。

6.0 以前用两套结构：一棵红黑树（按地址查；节点里再记子树最大空隙，用来找空地）加一条按地址排序的双向链表（走下一个）。面试常问，[第 02 章](../ch02_toolbox/README.md)的红黑树、链表就用在这里。问题是：

1. 红黑树每个节点只分两叉。几百个 VMA 就有近十层，每层跳到一个不相干的地址，容易缓存未命中。
2. 两套结构要一起改，读者必须拿锁把写者挡住。

6.1 换成 **maple tree**（`lib/maple_tree.c`）：一种按区间索引的 B 树。

![maple tree](images/ch14_maple.svg)

- 一个节点放一排分界点和槽位（64 位上叶节点 16 个槽，记空隙的内部节点 10 个），树矮，节点内是连续内存。
- 键是区间。`[4096, 8192)` 上放一个指针，查其中任何地址都得到它。
- 空区间也在树里，内部节点记着子树里最大的空隙，找空地直接往下走。
- 能以 **RCU** 模式工作（[第 21 章](../ch21_mutex_rcu/README.md)）：写者换掉节点，旧节点等读者走完才释放。

代码里不直接碰树节点，用 VMA 迭代器：

```c
struct vm_area_struct *vma;
VMA_ITERATOR(vmi, mm, 0);		/* start at address 0 */

mmap_read_lock(mm);
for_each_vma(vmi, vma)			/* in address order */
	pr_info("%lx-%lx\n", vma->vm_start, vma->vm_end);
mmap_read_unlock(mm);
```

按地址查有两个长得像、含义不同的函数：

| 函数 | 返回 |
|---|---|
| `vma_lookup(mm, addr)` | **包含** `addr` 的 VMA；`addr` 在空洞里就是 `NULL` |
| `find_vma(mm, addr)` | 第一个 `vm_end > addr` 的 VMA：可能整个在 `addr` **上面** |

拿 `find_vma()` 当“包含”用是经典的 bug：还得自己检查 `addr >= vma->vm_start`。

---

## 6. 两种锁

**`mmap_lock`** 是整个地址空间的一把 rwsem。改布局（`mmap`、`munmap`、`mprotect`、`brk`、`mremap`）拿写锁；遍历 VMA 拿读锁。只要持有它（读或写），VMA 就不会在你手里消失。

问题是线程多的程序：几百个线程同时缺页，都要改这把锁的计数；一个 `mmap` 拿写锁，又把它们全挡住。

**per-VMA 锁**（6.4 起）让读者只锁一个 VMA。[第 21 章](../ch21_mutex_rcu/README.md)讲了读者怎么做：RCU 下在树里找到 VMA，给 `vm_refcnt` 加一，不行就退回 `mmap_lock`。写者这边的规矩是：

1. 先拿 `mmap_lock` 写锁；
2. 动哪个 VMA，先对它 `vma_start_write()`（等它的读者走完）；
3. 放 `mmap_lock` 写锁时，这次写过的 VMA 一起解锁（靠一个序号 `mm_lock_seq`，不用逐个记）。

| 读者（6.18） | 用什么 |
|---|---|
| 缺页异常 | 先试 per-VMA 锁 |
| 读 `/proc/PID/maps` | 先试 per-VMA 锁 |
| `smaps`、`numa_maps`、GUP 慢速路径 | `mmap_lock` 读锁 |
| 你的模块 | `mmap_read_lock()`（per-VMA 的接口没有导出给模块） |

---

## 7. malloc 到底做了什么

`malloc` 是 C 库的函数，不是系统调用。glibc 向内核批发地址，再零售给你。批发有两种方式：

- **`brk`**：把堆的顶端往上推。一个系统调用，扩大现成的 `[heap]` VMA。缺点是只能从顶端退还。
- **`mmap`**：另起一段匿名映射。`free` 时 `munmap`，整块还给内核。

glibc 默认（这里按 2.39 版的源码 `malloc/malloc.c`、`arena.c`）：请求 ≥ 128 KiB（`M_MMAP_THRESHOLD`）、而堆里没有现成空闲块放得下时走 `mmap`，其余从堆里切。这个阈值**会自己涨**：释放一块用 `mmap` 得来的大块后，阈值抬到它的大小（64 位上最多 32 MiB），之后同样大小就从堆里给，省掉反复映射和缺页的开销。

`vmademo malloc` 的真实输出：

```
start                        VmSize    996 kB   VmRSS    328 kB
malloc(64 KB)                p = 0x2b47fcb0   brk = 0x2b4a0000
malloc(64 MB)                p = 0xffff839eb010   brk = 0x2b4a0000
after malloc(64 MB)          VmSize  66536 kB   VmRSS    416 kB
after writing 16 MB          VmSize  66536 kB   VmRSS  16800 kB
after writing all 64 MB      VmSize  66536 kB   VmRSS  65952 kB
after free(64 MB)            VmSize    996 kB   VmRSS    412 kB
malloc(1 MB)                 p = 0xffff878eb010   brk = 0x2b4a0000
free it, malloc(1 MB) again  p = 0x2b48fcc0   brk = 0x2b5b0000
```

- 64 KB 从堆里切（地址在 `brk` 下面）；64 MB 在高处的 mmap 区，`brk` 不动。
- 1 MB 第一次走 `mmap`（64 MB 超过 32 MiB 上限，释放它没抬高阈值）。释放这 1 MB 之后阈值抬到约 1 MiB，第二次就从堆里给，`brk` 上移。

![VmSize 和 VmRSS](images/ch14_malloc.svg)

`VmSize` 是所有 VMA 的长度之和；`VmRSS` 是实际映射着的物理页。`malloc` 成功只涨前者。写到哪一页，缺页处理才给哪一页（第 15 章）。想提前拿到，用 `mmap` 的 `MAP_POPULATE` 或 `mlock()`。

**arena**：多个线程抢同一个堆要加锁，所以 glibc 给忙碌的线程另开 **arena**。主 arena 用 `brk`；其他 arena 先用 `mmap` 预留一大段：

```
main's   malloc(100) = 0x171cc6c0
before the thread            VmSize    996 kB   VmRSS    376 kB
thread's malloc(100) = 0xffff88000b70
ffff88000000-ffff88021000 rw-p 00000000 00:00 0 
ffff88021000-ffff8c000000 ---p 00000000 00:00 0 
after the thread             VmSize  74788 kB   VmRSS    460 kB
```

预留 64 MiB：开头一小段可读写，其余是 `---p`，用到再 `mprotect` 打开。加上 8 MiB 线程栈，`VmSize` 涨了 72 MiB 左右，`VmRSS` 几乎没动。所以多线程程序的 VSZ 很大通常不是泄漏。

`free` 后内存也不一定马上还给内核：堆中间的空块留着下次用；只有堆顶的空闲超过一定量才收缩。

---

## 8. mmap 的几种形式

```c
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
```

两个问题交叉出四种映射：内容来自哪里（匿名／文件），写了别人看不看得见（私有／共享）。

| | `MAP_PRIVATE`（写时复制） | `MAP_SHARED` |
|---|---|---|
| **匿名** | `malloc` 大块、线程栈。第一次读到零页，写时给新页 | 父子进程共享内存。背后是 shmem，maps 里显示 `/dev/zero (deleted)` |
| **文件** | 加载程序和共享库：读页缓存；写的那页复制出私有副本，文件不变 | 直接读写页缓存（[第 27 章](../ch27_vfs_block/README.md)），改动会写回文件 |

常用标志：`MAP_FIXED` 指定地址，**会默默盖掉原有映射**；想“被占了就失败”用 `MAP_FIXED_NOREPLACE`。`MAP_POPULATE` 当场把页分好。`MAP_NORESERVE` 不计入承诺量（`overcommit_memory` 为 2 时这个标志被忽略）。

`mmap` 和 `read` 比：`read` 每次系统调用，再把页缓存复制到你的缓冲区；`mmap` 省掉复制，但要付缺页和页表的代价。随机访问大文件、多进程共享时 `mmap` 划算；顺序读一遍小文件，`read` 常常更快。

---

## 9. 切开、合并、搬家

![切开和合并](images/ch14_splitmerge.svg)

一个 VMA 只能有一套 `vm_flags`、一个来源。改一部分，就得先切开；改回来，内核又试着合并。

| 调用 | 对 VMA 做什么 |
|---|---|
| `mprotect` | 按边界切开，改标志和已有页表项，再尝试和邻居合并 |
| `munmap` | 切开两端，摘掉中间的 VMA，释放页和页表，刷 TLB |
| `mremap` | 原地扩大；放不下且带 `MREMAP_MAYMOVE` 时换地址，**搬页表项，不复制数据** |

合并的条件（`is_mergeable_vma`，`mm/vma.c`，节选）：

```c
	if ((vma->vm_flags ^ vmg->vm_flags) & ~VM_IGNORE_MERGE)
		return false;
	if (vma->vm_file != vmg->file)
		return false;
```

还要地址紧挨着；文件映射的偏移要接得上；匿名部分的 `anon_vma`（第 15 章）要兼容。

VMA 个数有上限：`vm.max_map_count`，默认 65530。按页交替 `mprotect` 会很快撞上，之后 `mmap`、`mprotect` 返回 `ENOMEM`，而内存明明还很多。

---

## 10. overcommit：承诺可以超过实有

内核允许承诺的总量超过物理内存，赌大家不会全部用到。`vm.overcommit_memory` 决定赌多大：

| 值 | 规则 |
|---|---|
| 0（默认） | 凭经验：单次请求超过“物理内存 + swap”才拒绝 |
| 1 | 从不拒绝 |
| 2 | 严格记账：总承诺（`Committed_AS`）不得超过 `CommitLimit` = swap + 物理内存 × `overcommit_ratio`（默认 50%） |

虚拟机约 487 MiB 内存、没有 swap。`vmademo commit` 在模式 0 下：

```
mmap 1024 MB x  1:  0 succeeded
mmap  200 MB x 10: 10 succeeded
...
Committed_AS:    2051216 kB
```

改成模式 2 再跑：

```
mmap 1024 MB x  1:  0 succeeded
mmap  200 MB x 10:  1 succeeded
...
CommitLimit:      249480 kB
```

（控制台上还会夹着几行内核的 `__vm_enough_memory: ... not enough memory` 日志，对应失败的那几次。）

模式 0 下承诺了 2 GB。真有那么多进程去写，内存不够时由 OOM killer 杀进程（[第 16 章](../ch16_reclaim_oom/README.md)）。模式 2 让 `malloc` 当场失败，代价是很多内存空着也不给。

---

## 11. 读源码：一次 mmap

用户态 `mmap` 进内核后：

```
sys_mmap()                          arch/arm64/kernel/sys.c
  ksys_mmap_pgoff()                 mm/mmap.c    fd -> struct file
    vm_mmap_pgoff()                 mm/util.c    takes the mmap write lock
      do_mmap()                     mm/mmap.c    checks flags, picks an address
        mmap_region()               mm/vma.c
          __mmap_region()           unmap what is in the way, merge or create
```

`__mmap_region()` 的主干（`mm/vma.c`，节选）：

```c
	error = __mmap_setup(&map, uf);		/* overlaps, limits, accounting */
	if (error)
		goto abort_munmap;
	/* ... */
	/* Attempt to merge with adjacent VMAs... */
	if (map.prev || map.next) {
		VMG_MMAP_STATE(vmg, &map, /* vma = */ NULL);

		vma = vma_merge_new_range(&vmg);
	}

	/* ...but if we can't, allocate a new VMA. */
	allocated_new = !vma;
	if (allocated_new) {
		error = __mmap_new_vma(&map, &vma);
		if (error)
			goto unacct_error;
	}
```

全程没有分配任何用户页。文件映射时，`__mmap_new_vma()` 里会调用文件的 `->mmap`：这就是驱动插手的地方。

---

## 12. 驱动里的 mmap

`read`／`write` 每次都要系统调用和复制。摄像头帧、网卡队列、日志环这类高吞吐数据，让用户直接映射驱动的内存。驱动实现 `file_operations.mmap`，拿到一个还没填页表的 VMA。

| 要映射的东西 | 用什么 |
|---|---|
| 设备寄存器（MMIO） | `io_remap_pfn_range()`，并用不带缓存的页属性 |
| 一段物理连续的内存 | `remap_pfn_range()` |
| 页分配器给的一页页内存 | `vm_insert_page()`、`vm_map_pages()` |
| `vmalloc_user()` 的缓冲区 | `remap_vmalloc_range()` |
| DMA 一致性缓冲区 | `dma_mmap_coherent()`（第 11 章） |

两类接口差别很大：

- `remap_pfn_range()` 只认页帧号。它给 VMA 打上 `VM_IO | VM_PFNMAP | VM_DONTEXPAND | VM_DONTDUMP`：内核不把这些当普通页，**不加引用计数**，别人也不能 pin 它们。映射还在时你把内存释放了，用户就摸到了别人的数据。
- `vm_insert_page()` 插入正常的页，每页引用加一，解除映射时减一。页不能是 slab 的（`kmalloc` 来的不行）。

不管用哪个，`->mmap` 里要自己查：

1. **范围**：`vm_pgoff` 和 `vma_pages(vma)` 落在对象之内，用减法写，避免溢出。漏了这一步，用户能映射到对象后面的内核内存，是安全漏洞。
2. **权限**：是不是只许共享映射（看 `VM_MAYSHARE`）、能不能写、能不能执行。不允许的位连 `VM_MAYxxx` 一起清，否则 `mprotect` 能再打开。
3. **清零**：映射出去的每个字节用户都看得见。
4. **寿命**：映射持有文件引用，`close(fd)` 后映射仍有效，`->release` 要等最后一个映射消失。需要数映射个数时用 `vm_ops` 的 `open`／`close`。

`->open` 在 VMA 被**复制**出来时调用（`fork`、被切开、`mremap` 搬家），第一次 `mmap` 时不调用。Lab 14/2 让你踩一遍。

---

## 13. 反过来：内核访问用户内存（pin）

有时驱动要反方向操作：用户给一个缓冲区，内核或设备直接往里写（直接 I/O、RDMA、GPU、虚拟机直通）。`copy_to_user` 只能在当前进程上下文里复制；设备做 DMA 需要页的物理地址，而且传输期间这些页不能被换出、搬走或另作他用。

办法是把页**钉住（pin）**：

```c
n = pin_user_pages_fast(start, nr_pages, FOLL_WRITE, pages);
/* DMA, or map with vmap()/kmap, or build a scatterlist */
unpin_user_pages_dirty_lock(pages, n, true);	/* we wrote: mark dirty */
```

返回值可能**小于** `nr_pages`（后面有空洞或没权限），要处理。

**为什么不是 `get_user_pages()`？** 它只给页加一个普通引用。内存管理和文件系统分不清这个引用是“有人要改页里的数据”，于是可能在设备正写着时把页当作干净页回写完、让数据丢掉。`pin_user_pages()` 用另一种计数（小页是引用计数加 1024，大 folio 有单独的 `pincount`），`folio_maybe_dma_pinned()` 能认出来。规矩（`Documentation/core-api/pin_user_pages.rst`）：**要读写页里数据，用 `pin_*`；只操作 `struct page` 本身，用 `get_*`。**

**长期持有**（RDMA 注册内存、io_uring 固定缓冲区）另加 `FOLL_LONGTERM`，因为 pin 住几分钟几小时的页会带来麻烦：

- 它搬不动：内存规整、内存热拔、CMA 分配都被卡住。所以 `FOLL_LONGTERM` 会先把页从 `ZONE_MOVABLE`／CMA 迁走再钉（[第 12 章](../ch12_buddy/README.md)）。
- 需要脏页跟踪的文件映射（普通磁盘文件的可写共享映射）直接拒绝长期可写 pin：文件系统没法安全地回写它。
- 回收不了：要记账，受 `RLIMIT_MEMLOCK` 限制（`account_locked_vm()`），否则一个普通用户能钉光内存。
- pin 住的是**页**，不是地址。用户 `munmap` 再 `mmap` 同一地址，设备还在写旧页。

---

## 14. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| `mm->mmap` 链表加 `mm->mm_rb` 红黑树，`vma->vm_next` | 都删了（6.1）；`mm->mm_mt`，`for_each_vma()` |
| `mm->mmap_sem`，`down_read()` | `mmap_lock`，`mmap_read_lock()`（5.8） |
| 缺页一定拿 `mmap_sem` | 先试 per-VMA 锁（6.4） |
| `vma->vm_flags \|= VM_IO` | `vm_flags_set(vma, VM_IO)`（6.3） |
| `get_user_pages(current, current->mm, ...)` | 不再传 `task`、`mm`；要碰数据用 `pin_user_pages*()`（5.6） |
| 只有 `->mmap` | 多了 `->mmap_prepare`（拿到的是描述符，不是 VMA），树内代码在逐步改用；驱动用 `->mmap` 仍然有效 |

---

## 15. 跑起来

`demo/vmademo.c` 是一个普通用户程序，五个子命令对应本章的五组输出。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/vmademo && cp -r steps/ch14_vma_mmap/demo /tmp/vmademo
aarch64-linux-gnu-gcc -static -O2 -Wall -pthread -o /tmp/vmademo/vmademo /tmp/vmademo/vmademo.c
env/vm shell /tmp/vmademo
```

```
/mnt # ./vmademo layout
code  0x400e30
data  0x4c0040
bss   0x4c19a0
small 0x3c2386c0
big   0xffffa6a39010
stack 0xffffcae7eb34

00400000-004a2000 r-xp 00000000 00:15 772307                             /mnt/vmademo
004bb000-004c0000 r--p 000ab000 00:15 772307                             /mnt/vmademo
004c0000-004c2000 rw-p 000b0000 00:15 772307                             /mnt/vmademo
004c2000-004ca000 rw-p 00000000 00:00 0 
3c237000-3c259000 rw-p 00000000 00:00 0                                  [heap]
ffffa6a39000-ffffa6b3a000 rw-p 00000000 00:00 0 
ffffa6b3a000-ffffa6b3e000 r--p 00000000 00:00 0                          [vvar]
ffffa6b3e000-ffffa6b3f000 r-xp 00000000 00:00 0                          [vdso]
ffffcae5e000-ffffcae7f000 rw-p 00000000 00:00 0                          [stack]
```

对照着认：`big`（1 MiB）落在那段匿名映射里（`0xffffa6b3a000 − 0xffffa6a39000` = 1 MiB 加一页，多的一页放 glibc 的管理头）。

```
/mnt # ./vmademo split
mmap 4 pages:
10000000-10004000 rw-p 00000000 00:00 0 
mprotect page 1 read-only:
10000000-10001000 rw-p 00000000 00:00 0 
10001000-10002000 r--p 00000000 00:00 0 
10002000-10004000 rw-p 00000000 00:00 0 
mprotect it back:
10000000-10004000 rw-p 00000000 00:00 0 
munmap page 2:
10000000-10002000 rw-p 00000000 00:00 0 
10003000-10004000 rw-p 00000000 00:00 0 
```

另外三个是 `./vmademo malloc`（第 7 节）、`./vmademo thread`（第 7 节）、`./vmademo commit`（第 10 节；做完再 `echo 2 > /proc/sys/vm/overcommit_memory` 跑一次）。开着 ASLR，你看到的地址不会和这里一样。

---

## 16. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 不拿 `mmap_lock` 就走 VMA | 别的线程 `munmap`，访问到已释放的内存 | `mmap_read_lock()` 包住，出锁后不再用 `vma` 指针 |
| `find_vma()` 的结果直接当“包含 addr” | 空洞里的地址被当成合法 | 用 `vma_lookup()` |
| `->mmap` 不查 `vm_pgoff` 和长度 | 用户读写到别的内核内存 | 用减法做范围检查 |
| 只查权限位，不清 `VM_MAYWRITE`／`VM_MAYEXEC` | 先只读映射，再 `mprotect` 打开 | `vm_flags_clear()` |
| 只在 `->open` 里加计数 | 第一次 `mmap` 没数到，计数变负 | `->mmap` 末尾自己调一次 |
| pin 了忘记 unpin，或错误路径漏掉 | 页永远回收不了 | 按返回的页数 unpin |
| 写完用 `unpin_user_pages()` | 页没标脏，改动可能丢 | `unpin_user_pages_dirty_lock(..., true)` |
| 用 `put_page()` 释放 pin 来的页 | 计数错乱 | pin 和 unpin 成对 |

---

## 17. Labs

| Lab | 内容 |
|---|---|
| [14/1](labs/lab1_vmalist/README.md) | 写模块遍历另一个进程的 VMA，和 `/proc/PID/maps` 逐行对上 |
| [14/2](labs/lab2_drvmmap/README.md) | 驱动 `mmap`：检查、引用计数、和用户态共享一个环形队列 |
| [14/3](labs/lab3_pinuser/README.md) | pin 用户缓冲区，经 `vmap` 写进去，再做长期持有和记账 |

<!-- labs -->

---

## 18. 面试常见问题

<details><summary>malloc 返回成功，物理内存分配了吗？</summary>

没有。C 库最多用 `brk` 或 `mmap` 让内核记下一段 VMA，页表还是空的。第一次访问某页时缺页，内核才分页帧。所以看 `VmRSS` 而不是 `VmSize` 判断占用；`malloc` 成功后仍可能因为内存不够被 OOM killer 杀掉。

</details>

<details><summary>brk 和 mmap 分配有什么区别？glibc 怎么选？</summary>

`brk` 移动堆顶，简单便宜，但只能从顶端归还，中间的空块还不回去。`mmap` 建独立的映射，`free` 时整块归还，代价是每次系统调用和重新缺页。glibc 默认 128 KiB 以上用 `mmap`，阈值会随释放的大块上调。

</details>

<details><summary>VMA 以前怎么组织？为什么换成 maple tree？</summary>

以前是红黑树加双向链表。红黑树层数多、节点分散，缓存不友好；两套结构要一起维护，读者离不开全局锁。maple tree 是区间 B 树：节点扇出大，空隙记在树里，支持 RCU 下读，为 per-VMA 锁铺了路。

</details>

<details><summary>mmap_lock 成为瓶颈时，内核做了什么？</summary>

加了 per-VMA 锁。缺页在 RCU 下找到 VMA，只给它加读引用，不同 VMA 的缺页互不影响，`mmap` 也只挡住它真正要改的 VMA。写者仍拿 `mmap_lock` 写锁，再逐个标记要改的 VMA；读者失败时退回 `mmap_lock`。

</details>

<details><summary>驱动 mmap 里 remap_pfn_range 和 vm_insert_page 怎么选？</summary>

寄存器或没有 `struct page` 的物理区域用 `remap_pfn_range`（MMIO 用 `io_remap_pfn_range` 加不缓存属性）。普通分配来的页用 `vm_insert_page`：它管引用计数，页不会在还被映射时释放，也能被 pin。两者都要自己检查偏移、长度和权限。

</details>

<details><summary>pin_user_pages 和 get_user_pages 有什么区别？FOLL_LONGTERM 呢？</summary>

`get_user_pages` 只加普通引用，适合只操作 `struct page`。要读写页里的数据（尤其是 DMA）用 `pin_user_pages`，它留下可识别的 pin 计数，回写等路径能据此避让。长时间持有加 `FOLL_LONGTERM`：页先迁出可移动区域，部分文件映射会被拒绝，驱动还应记账到 `RLIMIT_MEMLOCK`。

</details>

<details><summary>进程的虚拟内存很大，是内存泄漏吗？</summary>

不一定。线程栈、glibc 给各 arena 预留的 64 MiB、没碰过的 `mmap` 都只占地址。看 RSS／PSS 是否持续增长，再用 `smaps` 找是哪个 VMA 在涨。

</details>

---

## 19. 练习

1. maps 里一行 `ffff9000a000-ffff9000e000 rw-s 00003000 …`。映射了几页？第一页是文件的第几页？对它 `munmap(0xffff9000b000, 0x1000)` 之后变成几行，各自的偏移列是多少？

<details><summary>答案</summary>

4 页，从文件第 3 页开始。挖掉第 2 页后剩两行：`…a000-…b000` 偏移 `00003000`，`…c000-…e000` 偏移 `00005000`。

</details>

2. 一个驱动的缓冲区 8 页。`->mmap` 里写的是 `if (vma->vm_pgoff + vma_pages(vma) > 8) return -EINVAL;`。它和本章建议的写法相比有什么隐患？

<details><summary>答案</summary>

`vm_pgoff` 由用户给，可以接近 `ULONG_MAX`，加法回绕后变得很小，检查通过。（核心的 `do_mmap` 会挡掉 `pgoff + len` 回绕，但别依赖别人替你查。）写成 `vm_pgoff >= 8 || pages > 8 - vm_pgoff` 不会溢出。

</details>

3. 模式 2 下没有 swap，内存 8 GiB，`overcommit_ratio` 为 50。所有进程最多承诺多少？

<details><summary>答案</summary>

约 4 GiB（还要扣掉给 root 和单个进程留的少量保留）。这台机器通常应该调高比例或加 swap。

</details>

---

## 本章小结

- `mm_struct` 是一个进程的账本，VMA 是一段属性相同的地址；页表是另一回事。
- VMA 装在 maple tree 里，用 `VMA_ITERATOR` 走；改布局拿 `mmap_lock` 写锁，缺页和读 maps 先试 per-VMA 锁。
- `malloc` 用 `brk` 或 `mmap` 批发地址；内存在第一次访问时才给。
- `mprotect`、`munmap` 会切开 VMA，属性一致又会合并；个数有上限。
- 内核默认允许超额承诺。
- 驱动 `mmap`：查范围、查权限、清零、管好寿命。
- 内核要碰用户页里的数据就 pin，长期持有加 `FOLL_LONGTERM` 并记账。

---

上一章：[第 13 章](../ch13_slab_vmalloc/README.md)　｜　下一章：[第 15 章](../ch15_page_fault/README.md)
