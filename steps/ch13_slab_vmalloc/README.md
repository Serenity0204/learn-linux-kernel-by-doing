# 第 13 章　slab、kmalloc 与 vmalloc：几十字节的内存怎么给

> **这一章你会得到**：知道伙伴系统上面为什么还要一层 slab；看懂 SLUB 的 `kmem_cache`、slab、空闲链表和每 CPU 快路径；会在 `kmalloc`、专用 cache、`vmalloc`、`kvmalloc`、mempool 之间做选择。  
> **内核源码**：`mm/{slub.c,slab.h,slab_common.c,vmalloc.c,mempool.c}`、`include/linux/{slab.h,mempool.h,vmalloc.h}`  
> **Labs**：[Lab 13/1　自己的 cache 与 mempool](labs/lab1_reqq/README.md)、[Lab 13/2　比较三种分配，写一个迷你 slab](labs/lab2_minislab/README.md)

---

## 1. 为什么需要 slab？

驱动里最常见的分配是几十到几百字节：一个请求结构体、一个链表节点。[第 12 章](../ch12_buddy/README.md)的伙伴系统最少给一页 4096 字节。给一个 64 字节的对象一整页，浪费 98%。

所以内核在伙伴系统上面加了一层：向它批发整页，切成同样大小的**对象（object）**零售。这一层叫 **slab 分配器**。它解决三件事：

| 问题 | 做法 |
|---|---|
| 小对象不能占整页 | 一页切成很多份。64 字节的对象，一页放 64 个 |
| 分配太频繁，不能每次抢全局锁 | 每个 CPU 手边留一批空闲对象 |
| 同一种对象反复创建销毁 | 每种类型单独一个池子（cache），刚释放的对象马上再用，它往往还在 CPU 缓存里 |

---

## 2. 类比：仓库批发，柜台零售

![仓库与柜台](images/ch13_counter.svg)

仓库只整箱出货。柜台为每种规格开一个货架，进一箱拆开，一件一件卖；每个店员手边还开着一箱自用。

| 店里的东西 | 内核里的东西 |
|---|---|
| 仓库 | 伙伴系统 |
| 一个货架（一种规格） | `struct kmem_cache` |
| 一箱货 | 一个 slab：一页或连续几页 |
| 一件货 | 一个对象 |
| 店员手边开着的那箱 | 每 CPU slab（`kmem_cache_cpu`） |
| 货架上开过封、还有货的箱子 | partial 链表 |
| 卖完的箱子不登记，退回一件时再找出来 | 满 slab 不在任何链表上 |
| 全空的箱子退回仓库 | 释放 slab 的页 |

和真商店不同：客人退货要自己说清退到哪个货架（`kmem_cache_free` 要给 cache），说错了账就乱了。

---

## 3. 三个角色：cache、slab、对象

Linux 6.18 里 slab 分配器只有一种实现：**SLUB**。

**`struct kmem_cache`**（`mm/slab.h`）描述一种对象：

| 字段 | 意思 |
|---|---|
| `object_size` | 你要的大小 |
| `size` | 实际占的大小：加上对齐和元数据 |
| `oo` | 一个 slab 是几页（order）、放几个对象 |
| `ctor` | 构造函数（可以没有） |
| `cpu_slab` | 每 CPU 的那一份 |
| `node[]` | 每个 node 一份 `kmem_cache_node`：partial 链表和它的锁 `list_lock` |

**`struct slab`** 描述一箱货。它不另外分配内存：就是首页的 `struct page`（[第 12 章](../ch12_buddy/README.md)）换一套字段名来读。

```c
struct slab {				/* mm/slab.h, abridged */
	memdesc_flags_t flags;
	struct kmem_cache *slab_cache;	/* which cache owns this page */
	struct list_head slab_list;	/* on the node's partial list */
	void *freelist;			/* first free object */
	unsigned inuse:16;		/* objects handed out */
	unsigned objects:15;		/* objects in total */
	unsigned frozen:1;		/* some CPU is using this slab */
	/* ... */
};
```

所以从任何一个对象地址都能找回它的 cache：地址 → 页（`virt_to_folio`）→ `slab_cache`。`kfree(p)` 不用告诉它大小和类型，靠的就是这条路。

**一个 slab 放几个？** 手算两个真实的 cache：

- `kmalloc-192`：order 0。4096 / 192 = 21.3，放 21 个，尾巴浪费 64 字节（1.6%）。
- `task_struct`（大小 4672）：一页放不下。order 3 是 32768 字节，32768 / 4672 = 7.01，放 7 个，也只浪费 64 字节。

`calculate_order()` 就在做这件事：先要求浪费不超过 1/16，挑满足条件的最小 order（一般最多 3）。

---

## 4. 空闲链表：藏在对象里面

![slab 内部](images/ch13_slab.svg)

slab 怎么记哪些对象空着？空闲对象里的内容本来就没人要，所以 SLUB 直接在**对象内部**放一个指针，指向下一个空闲对象。分配 = 取链表头；释放 = 插到链表头。后果有两个：

- **后进先出**：刚释放的对象下一个就发出去。快（缓存是热的），也让释放后使用的 bug 更危险：旧指针马上指向别人的新数据。
- **越界写很毒**：写过了自己的对象，踩到的是邻居。邻居空闲时，踩坏的就是链表指针，崩溃发生在以后某次无关的分配里。

所以有加固。开 `CONFIG_SLAB_FREELIST_HARDENED` 时，存进去的不是指针本身（`freelist_ptr_encode`）：

```c
encoded = (unsigned long)ptr ^ s->random ^ swab(ptr_addr);	/* mm/slub.c */
```

`s->random` 是每个 cache 一个随机数，`swab(ptr_addr)` 是字节颠倒过的存放地址。攻击者不知道随机数，就造不出想要的指针。它还顺手查最简单的连续两次释放（`BUG_ON(object == fp)`）。另一个选项 `CONFIG_SLAB_FREELIST_RANDOM` 打乱新 slab 里对象的发放顺序。**本书的实验内核两个都没开**，所以能看到地址按顺序排。

带 `ctor` 的 cache 例外：对象空闲时也要保持构造好的内容，指针就放在对象**后面**，每个对象多占几个字节。

---

## 5. 每 CPU 快路径和 partial 链表

![分配路径](images/ch13_paths.svg)

每个 CPU 对每个 cache 有一份 `struct kmem_cache_cpu`（`mm/slub.c`）：

| 字段 | 意思 |
|---|---|
| `slab` | 本 CPU 正在用的 slab（它被「冻结」，`frozen = 1`） |
| `freelist` | 这个 slab 里归本 CPU 的空闲对象 |
| `tid` | 事务号，每做一次操作就变 |
| `partial` | 另外几个备用的 slab（开 `CONFIG_SLUB_CPU_PARTIAL` 时） |

快路径不加锁、不关中断。难点是：读完 `freelist` 之后、写回之前，进程可能被抢占，换到别的 CPU，或者中断里又分配了一次。解决办法是让一条指令同时比较 `freelist` 和 `tid`：

```c
	c = raw_cpu_ptr(s->cpu_slab);		/* __slab_alloc_node(), mm/slub.c */
	tid = READ_ONCE(c->tid);
	barrier();
	object = c->freelist;
	slab = c->slab;
	/* ... */
		void *next_object = get_freepointer_safe(s, object);

		/* succeeds only if freelist and tid are unchanged, on this CPU */
		if (unlikely(!__update_cpu_freelist_fast(s, object, next_object, tid)))
			goto redo;
```

有人插队过，`tid` 一定变了，比较失败，从头再来。只比较指针是不够的：链表头可能被拿走又放回来，指针一样，`next` 却变了（ABA 问题）。

快路径拿不到对象时走上图的台阶（`___slab_alloc`）。本书内核没开 `SLUB_CPU_PARTIAL`（上游默认开），第 2 级只有当前这个 slab。

**释放**：对象正好属于本 CPU 当前的 slab，同样一次 `cmpxchg` 插回去。否则走 `__slab_free()`，把对象插回它自己 slab 的 `freelist`。这时可能有两件事：

- slab 原来是满的，现在有空位：放回 partial 链表。
- slab 全空了，而且 node 的 partial 链表已经够长（至少 `min_partial` 个，5 到 10）：整页还给伙伴系统。否则留着备用。

**sheaves（6.18 新增）**：每个 CPU 持有装对象指针的数组（一满一备），node 上有个交换数组的「谷仓」（barn）。要由 cache 主动打开（`sheaf_capacity`），6.18 里只有 VMA（`vm_area_struct`）和 maple tree 节点两个 cache 用。它也用来给 `kfree_rcu` 攒批。

### 5.1 老的 SLAB（面试常问）

6.8 之前还有另一个实现 **SLAB**（名字和这类分配器的统称一样）。已经删掉，但面试和书里常见：

- 每个 CPU 一个指针数组 `array_cache`，空了从每 node 的共享数组批量补，再不行从 slab 链表拿。
- 每个 node 三条链表：满、部分、空。空闲对象的下标记在单独的 freelist 数组里，不写进对象。
- **着色（colouring）**：不同 slab 的第一个对象错开几个缓存行，免得各个 slab 里同一序号的对象挤进同一组缓存行。
- 定时回收（`cache_reap`），管理数据和队列多，大机器上费内存。

SLUB 的思路是少排队：直接用 slab 自己的链表当队列。SLOB（给极小系统的第三个实现）在 6.4 删除。

---

## 6. kmalloc：一组按大小分档的 cache

`kmalloc(size, gfp)` 不是另一套分配器。开机时内核建好一组通用 cache：`kmalloc-8、16、32、64、96、128、192、256、512、1k、2k、4k、8k`。请求向上取到最近的一档。

![kmalloc 分档](images/ch13_sizes.svg)

- 超过 8 KiB（两页）直接找伙伴系统要整页；上限 4 MiB（最大阶）。
- `kmalloc(0)` 返回一个特殊的非 `NULL` 指针 `ZERO_SIZE_PTR`：可以 `kfree`，一读写就 oops。
- 大小是 2 的幂时，地址按这个大小对齐。
- `kmalloc_size_roundup(size)` 告诉你实际能用多少。想多用，先用它再分配。

同一档还按 GFP 分成几套：

| `/proc/slabinfo` 里的名字 | 什么时候用 |
|---|---|
| `kmalloc-64` | 普通分配（`GFP_KERNEL`、`GFP_ATOMIC`） |
| `kmalloc-cg-64` | `GFP_KERNEL_ACCOUNT`：记到 cgroup 账上 |
| `kmalloc-rcl-64` | `__GFP_RECLAIMABLE`：可回收的缓存类对象 |
| `dma-kmalloc-64` | `GFP_DMA`：老硬件用。新驱动用 DMA API（[第 11 章](../ch11_pci_dma/README.md)） |

**安全上的分开存放**。堆攻击常靠「让受害对象和我能控制内容的对象挨在一起」。两个选项让它变难（本书内核都没开）：

- `CONFIG_RANDOM_KMALLOC_CACHES`：普通 kmalloc 复制成 16 套，按调用处的代码地址加开机随机数挑一套。
- `CONFIG_SLAB_BUCKETS`：用户可控大小和内容的分配（如 `memdup_user`）单独一套。

---

## 7. 专用 cache：kmem_cache_create

结构体分配得很频繁，或者大小卡在两档之间很亏，就建自己的 cache：

```c
struct kmem_cache_args args = {
	.ctor = req_ctor,					/* optional */
	.useroffset = offsetof(struct lkd_req, data),	/* what copy_to_user() */
	.usersize = sizeof_field(struct lkd_req, data),	/* and friends may touch */
};
cache = kmem_cache_create("lkd_req", sizeof(struct lkd_req), &args, SLAB_HWCACHE_ALIGN);

req = kmem_cache_alloc(cache, GFP_KERNEL);	/* kmem_cache_zalloc() to zero */
kmem_cache_free(cache, req);
kmem_cache_destroy(cache);			/* every object must be back */
```

不需要 `args` 时用 `KMEM_CACHE(lkd_req, 0)` 最短。常用标志：`SLAB_HWCACHE_ALIGN`（按缓存行对齐，避免两个对象伪共享）、`SLAB_PANIC`（建不起来就 panic，只给开机代码用）、`SLAB_ACCOUNT`（记 cgroup 账）。

**构造函数不是每次分配都调。** 它在新 slab 切对象时给每个对象跑一次。以后对象被释放、再分配，内容是上一个使用者留下的。所以约定是：**还回去之前，恢复成构造好的样子**（链表节点重新 `INIT_LIST_HEAD`，锁已解开）。有 `ctor` 就不能用 `__GFP_ZERO`。

**用户拷贝区（usercopy region）**。开 `CONFIG_HARDENED_USERCOPY` 时（本书内核开了；内核自带的加固配置 `kernel/configs/hardening.config` 也开它），`copy_to_user`/`copy_from_user` 碰 slab 对象，只允许落在声明过的这一段里。驱动算错长度也漏不出对象里的函数指针。`kmalloc` 出来的整个对象都算可拷贝区；**专用 cache 默认一个字节也不算**，忘了声明，第一次拷贝就触发 `BUG()`。

**合并（merging）**。大小和标志相近、没有 `ctor`、没有用户拷贝区的 cache 默认合成一个（`CONFIG_SLAB_MERGE_DEFAULT`，上游默认开，本书内核关了）。省内存，但 `/proc/slabinfo` 里可能找不到你的名字，别人的越界也能踩到你。启动参数 `slab_nomerge` 或标志 `SLAB_NO_MERGE` 可以禁止。

---

## 8. GFP、mempool 和释放

### 8.1 GFP 在实际代码里

标志含义见[第 12 章](../ch12_buddy/README.md)。slab 上照样适用，因为缺货时它得向伙伴系统进货：

| 你在哪 | 用 |
|---|---|
| 进程上下文，没持自旋锁 | `GFP_KERNEL` |
| 中断、软中断、持自旋锁 | `GFP_ATOMIC`，并处理 `NULL` |
| 不能睡，失败了无所谓 | `GFP_NOWAIT` |
| 写回数据的 I/O 路径上 | `GFP_NOIO`（或用 `memalloc_noio_save()` 圈住整段） |

### 8.2 mempool：分配失败也要往前走

有些地方不能拿「内存不够」当答案。把脏页写到磁盘是为了**腾出**内存，写盘路径自己分配失败，就卡死了。**mempool** 事先存 `min_nr` 个对象保底：

```c
pool = mempool_create_slab_pool(4, cache);	/* 4 objects set aside now */
obj = mempool_alloc(pool, GFP_NOIO);
mempool_free(obj, pool);
```

`mempool_alloc()`（`mm/mempool.c`）先照常分配；失败了才动库存；库存也空了，能睡的调用者就**睡到有人 `mempool_free()`**，所以能睡时它不返回 `NULL`。`mempool_free()` 发现库存不满就先补库存。前提：用掉的对象迟早会还。拿着一个池里的对象，再向同一个池要第二个，可能永远等不到。

### 8.3 kfree 和 kfree_rcu

`kfree(p)` 对 `NULL` 什么也不做。传错指针（栈地址、`ERR_PTR`、对象中间、`vmalloc` 地址）会搞坏分配器。装过密钥的内存用 `kfree_sensitive()`，它先清零。

RCU 保护的对象不能直接 `kfree`（[第 21 章](../ch21_mutex_rcu/README.md)）。`kfree_rcu(p, rcu)` 把它记下来，攒一批，等宽限期过后一起释放，可能晚到几秒。`kmem_cache_destroy()` 在 6.18 会先等这些在途对象；自己写的 `call_rcu` 回调则要先 `rcu_barrier()`。

---

## 9. vmalloc：只要虚拟地址连续

![vmalloc 映射](images/ch13_vmalloc.svg)

要几 MiB 时，伙伴系统可能没有那么大的连续块（碎片）。`vmalloc(size)` 一页一页要物理页，在内核专门的一段虚拟地址（vmalloc 区）里找一段空位，现填页表把它们接起来。

- 空位用 `struct vmap_area` 记，挂在红黑树上；`struct vm_struct` 记住拿了哪些页。`/proc/vmallocinfo` 能看到每一段和是谁要的。
- 每段后面留一个不映射的**保护页（guard page）**，顺序越界当场 oops，不会悄悄踩坏别人。内核栈默认也放在这里（`CONFIG_VMAP_STACK`），栈溢出同样撞上保护页。
- `vfree()` 拆页表。刷 TLB 很贵，所以它攒够一批才刷。
- `vmalloc` 和 `vfree` 都可能睡。中断里调 `vfree` 会自动推迟执行；**持自旋锁时调 `vfree` 是 bug**。
- 物理不连续：**不能**对它 `virt_to_phys`、`virt_to_page`（用 `vmalloc_to_page`），不能 `dma_map_single`。

**`kvmalloc(size, gfp)`**：大小常在一页上下浮动、只要虚拟连续时的好选择。先试 `kmalloc`（超过一页时不为它做直接回收，也不告警），不行再 `vmalloc`。用 `kvfree()` 释放，它两种都认得。

---

## 10. 选哪个

| 你要什么 | 用 | 释放 | 物理连续 |
|---|---|---|---|
| 小对象（默认选择） | `kmalloc`、`kzalloc`、`kcalloc` | `kfree` | 是 |
| 同一类型大量分配 | `kmem_cache_*` | `kmem_cache_free` | 是 |
| 数组，可能很大 | `kvmalloc_array`、`kvcalloc` | `kvfree` | 不保证 |
| 很大的缓冲区，只有 CPU 访问 | `vmalloc`、`vzalloc` | `vfree` | 否 |
| 整页，要 `struct page` | `alloc_pages`（第 12 章） | `__free_pages` | 是 |
| 给设备 DMA | `dma_alloc_coherent`、DMA API | 对应的释放 | 由 API 处理 |
| 分配失败也必须前进 | mempool | `mempool_free` | 看底层 |

数组大小用 `kmalloc_array`/`kcalloc`，别自己写 `n * size`：乘法溢出会分到一小块，然后越界。

---

## 11. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| SLAB、SLUB、SLOB 三选一 | 只有 SLUB（SLOB 6.4 删，SLAB 6.8 删） |
| `struct page` 里直接放 slab 字段 | 独立的类型 `struct slab`（5.17 起） |
| `kmem_cache_create(name, size, align, flags, ctor)` | 仍可用；新写法传 `struct kmem_cache_args` |
| arm64 上最小的 kmalloc 是 128 字节 | 8 字节（6.5 起），DMA 时按需用中转缓冲 |
| `kfree_rcu(p)` 一个参数 | `kfree_rcu_mightsleep(p)` |
| 启动参数 `slub_debug` | `slab_debug`（旧名还认） |
| 只有每 CPU slab | 另有可选的 sheaves（6.18） |

---

## 12. 跑起来

`demo/slabdemo.c` 打印几次 `kmalloc` 实际占多少、同一个 cache 里对象在哪、`vmalloc` 背后的页框号。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/slabdemo && cp -r steps/ch13_slab_vmalloc/demo /tmp/slabdemo
make -C $LKD_WORK/build-base M=/tmp/slabdemo ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/slabdemo
```

```
/mnt # dmesg -n 1; insmod slabdemo.ko; dmesg | grep slabdemo:
... slabdemo: loading out-of-tree module taints kernel.
... slabdemo: kmalloc(     1): usable      8, from a slab cache
... slabdemo: kmalloc(   100): usable    128, from a slab cache
... slabdemo: kmalloc(   130): usable    192, from a slab cache
... slabdemo: kmalloc(  4097): usable   8192, from a slab cache
... slabdemo: kmalloc(  8192): usable   8192, from a slab cache
... slabdemo: kmalloc(  8193): usable  16384, from the page allocator
... slabdemo: kmalloc(100000): usable 131072, from the page allocator
... slabdemo: object 0 at ffff000002210000
... slabdemo: object 1 at ffff000002210060
... slabdemo: object 2 at ffff0000022100c0
... slabdemo: object 3 at ffff000002210120
... slabdemo: freed object 1, allocated again: ffff000002210060
... slabdemo: vmalloc(3 pages) at ffff800081093000: pfn 42210 42213 42212
... slabdemo: vmalloc(3 pages) at ffff8000812dc000: pfn 4220f 42205 42201
```

对象地址相差 `0x60` = 96 字节；刚释放的 1 号马上又发出来（后进先出）；第一段 `vmalloc` 的页框号顺序是乱的。地址和页框号每次运行都可能不同，页框号也可能碰巧挨着。

系统里现有的 cache（挑几行几列）：

```
/mnt # awk '/^(# name|kmalloc-(8|64|96|192|8k) |kmalloc-cg-64 |task_struct )/ {print $1, $2, $3, $4, $5, $6}' /proc/slabinfo
# name <active_objs> <num_objs> <objsize> <objperslab>
task_struct 68 70 4672 7 8
kmalloc-cg-64 64 64 64 64 1
kmalloc-8k 8 8 8192 4 8
kmalloc-64 1084 1088 64 64 1
kmalloc-8 1536 1536 8 512 1
kmalloc-192 399 399 192 21 1
kmalloc-96 1764 1764 96 42 1
```

表头的 `$1 $2` 是 `# name`，所以列名看着错开一位：数据行依次是名字、在用对象数、对象总数、对象大小、每个 slab 的对象数、每个 slab 的页数。注意 `active_objs` 把各 CPU 手里的 slab 整个算作在用，是偏大的。

每个 cache 在 `/sys/kernel/slab/` 下还有一个目录：

```
/mnt # cd /sys/kernel/slab/kmalloc-192 && grep . object_size objs_per_slab order min_partial partial cpu_slabs
object_size:192
objs_per_slab:21
order:0
min_partial:5
partial:0
cpu_slabs:2 N0=2
/sys/kernel/slab/kmalloc-192 # grep -E "^(Slab|SReclaimable|SUnreclaim|VmallocUsed)" /proc/meminfo
Slab:               6392 kB
SReclaimable:        780 kB
SUnreclaim:         5612 kB
VmallocUsed:        1268 kB
```

怀疑越界或释放后使用时，启动参数 `slab_debug=FZPU` 让 SLUB 加红区、填毒、记录分配和释放者，出错时打印出来（[第 17 章](../ch17_memory_debug/README.md)）。

---

## 13. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `kfree(p)` 之后还用 `p` | 那块内存马上发给别人，数据莫名其妙被改 | 释放前摘掉所有引用；必要时置 `NULL` |
| 同一指针释放两次 | 同一对象发给两个使用者；加固内核可能当场 BUG | 明确谁负责释放 |
| 写过对象末尾 | 踩坏邻居或空闲链表，很久以后在别处崩 | 用 `struct_size()`；KASAN、`slab_debug` 查 |
| `kmalloc` 当成清零的 | 拿到上一个使用者的数据；野指针、信息泄露 | `kzalloc`，尤其是要拷给用户时 |
| `kvmalloc` 的内存用 `kfree` | 落到 `vmalloc` 时把分配器搞坏 | `kvfree` |
| 原子上下文 `GFP_KERNEL` 或 `vmalloc` | `sleeping function called from invalid context` | `GFP_ATOMIC`，或提前分好 |
| 专用 cache 没声明用户拷贝区，就对对象 `copy_to_user` | `usercopy: Kernel memory exposure attempt detected`，进程被杀 | 填 `useroffset`、`usersize` |
| 带 `ctor` 的对象脏着归还 | 下一个使用者拿到坏的链表节点、锁 | 归还前复原 |
| 模块卸载时还有对象没还 | `Slab cache still has objects`，cache 销毁不掉 | 先清空所有队列，再 `kmem_cache_destroy` |

---

## 14. Labs

| Lab | 内容 |
|---|---|
| [13/1](labs/lab1_reqq/README.md) | 给一个消息队列驱动建 cache 和构造函数，卸载不漏，分配失败时靠 mempool 继续收消息 |
| [13/2](labs/lab2_minislab/README.md) | 量出三种分配的区别，再在整页上写自己的 slab：空闲链表、partial、锁、每 CPU 快路径 |

<!-- labs -->

---

## 15. 面试常见问题

<details><summary>有了伙伴系统，为什么还要 slab？</summary>

伙伴系统最小给一页，小对象直接用它浪费太大。slab 向它批发页，切成同样大小的对象，每个 CPU 手边缓存一批，分配通常不加全局锁。同类型对象集中存放，刚释放的马上复用，对缓存友好。

</details>

<details><summary>kmalloc 和 vmalloc 的区别？什么时候用哪个？</summary>

`kmalloc` 返回线性映射里的地址，物理连续，快，可以在原子上下文用，大小受限（最大 4 MiB，大块还怕碎片）。`vmalloc` 只保证虚拟连续，要改页表，较慢，能睡才能调，不能直接给 DMA。默认用 `kmalloc`；大缓冲区且只有 CPU 访问时用 `vmalloc` 或 `kvmalloc`。

</details>

<details><summary>kmalloc(100) 实际发生了什么？</summary>

向上取到 `kmalloc-128` 这个 cache。先看本 CPU 的 freelist，有就用一次 `cmpxchg` 取走链表头；没有就换 slab：本 CPU 备用的、node 的 partial 链表，最后向伙伴系统要新页切开。

</details>

<details><summary>SLUB 的快路径为什么不用锁也安全？</summary>

每 CPU 的 `freelist` 和事务号 `tid` 放在一起，用一条本地的双字 `cmpxchg` 更新。中途被抢占、换 CPU 或被中断插队，`tid` 会变，比较失败就重试。只比指针会有 ABA 问题。

</details>

<details><summary>SLAB 和 SLUB 有什么不同？</summary>

SLAB 给每个 CPU、每个 node 维护对象指针数组和满、部分、空三条链表，还做缓存着色。SLUB 去掉了大部分队列：每 CPU 直接用一个 slab 自带的链表，node 只留 partial。元数据少、调试功能强。6.8 起只剩 SLUB。

</details>

<details><summary>mempool 解决什么问题？和 slab 是什么关系？</summary>

它保证关键路径（如写回、块层）在内存紧张时还能前进。它自己不是分配器：平时用底层（常是一个 slab cache）分配，另存 `min_nr` 个保底；库存用完时能睡的调用者等别人归还。

</details>

<details><summary>中断处理函数里要分配内存，怎么办？</summary>

`GFP_ATOMIC` 的 `kmalloc` 或 cache 分配，检查 `NULL`，失败要有丢弃或重试的办法。更好的是在 `probe` 或进程上下文提前分好。`vmalloc` 不能用。

</details>

---

## 16. 练习

1. 一个结构体 700 字节，分配 10000 个。用 `kmalloc` 和专用 cache（不对齐到缓存行，大小 704）各占多少页？假设两者的 slab 都是 order 3（`kmalloc-1k` 本机是 order 2，算法相同）。

<details><summary>答案</summary>

`kmalloc-1k`：每个占 1024。32768 / 1024 = 32 个一 slab，10000 / 32 向上取整 = 313 个 slab，2504 页。专用 cache：32768 / 704 = 46 个一 slab，218 个 slab，1744 页。省约 30%。

</details>

2. 下面的代码有什么问题？`spin_lock(&l); p = kmalloc(n * sizeof(*p), GFP_KERNEL); ...`

<details><summary>答案</summary>

持自旋锁时用了能睡的标志；`n * sizeof(*p)` 可能溢出；没看到检查返回值。改为锁外 `kmalloc_array(n, sizeof(*p), GFP_KERNEL)` 或锁内用 `GFP_ATOMIC`。

</details>

3. 一个带 `ctor` 的对象释放时只做了 `list_del()`。下一个拿到它的人 `list_empty()` 得到什么？

<details><summary>答案</summary>

假。`list_del` 在节点里写了毒值指针，而构造函数不会再跑。要用 `list_del_init`，或归还前 `INIT_LIST_HEAD`。

</details>

---

## 本章小结

- slab 分配器向伙伴系统批发页，切成同样大小的对象；一种对象一个 `kmem_cache`。
- 空闲链表藏在空闲对象里：省内存、后进先出；越界写会毁掉它。
- SLUB 常走的路只碰本 CPU 的数据；partial 链表和新页是后备。
- `kmalloc` 是按大小分档的一组 cache，超过 8 KiB 直接要整页。
- 构造函数只在新 slab 上跑，对象要按构造好的样子归还。
- `vmalloc` 虚拟连续、物理零散，能睡才能用；拿不准就看第 10 节的表。
- 必须前进的路径用 mempool。

---

上一章：[第 12 章](../ch12_buddy/README.md)　｜　下一章：[第 14 章](../ch14_vma_mmap/README.md)
