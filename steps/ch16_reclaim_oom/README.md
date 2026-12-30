# 第 16 章　内存不够时：folio、LRU、回收、OOM

> **这一章你会得到**：知道内核内存紧张时收走哪些页、按什么顺序、由谁来收；看得懂 `memory.stat`、`/proc/vmstat`、PSI 和 OOM 日志；会调水位，会写 shrinker。  
> **内核源码**：`mm/{vmscan.c,workingset.c,swap.c,rmap.c,oom_kill.c,shrinker.c,memcontrol.c,page_alloc.c}`、`include/linux/shrinker.h`  
> **Labs**：[Lab 16/1　逼内核回收内存，看它先拿走什么](labs/lab1_reclaim/README.md)、[Lab 16/2　读懂 OOM 日志、调水位、写 shrinker](labs/lab2_oom_shrinker/README.md)

---

## 1. 为什么需要回收？

一台刚开机的服务器有很多空闲内存。跑几天后，`free` 那一栏往往只剩一点点，机器却很正常。

这是故意的。读过的文件留在内存里，下次就不用读盘（页缓存）。空着的内存没有任何用处。所以内核的做法是：**先尽量用满，不够时再收回来**。

于是有三个问题：

1. 收哪些页？收错了，马上又要读回来。
2. 什么时候收、谁来收？让申请内存的进程现场收，它就会卡住。
3. 实在收不出来呢？杀进程（OOM）。

这一章按这个顺序讲。页从哪里分出来见[第 12 章](../ch12_buddy/README.md)，缺页时怎样拿到页见[第 15 章](../ch15_page_fault/README.md)。

---

## 2. 类比：一张书桌

![一张书桌](images/ch16_desk.svg)

你在一张不大的书桌上工作。桌上有两类东西：从书架借来的书，和自己写的笔记。桌子满了要腾地方。

| 书桌上的事 | 内核里的东西 |
|---|---|
| 桌面 | 物理内存 |
| 借来的书（书架上有原件） | 文件页：页缓存 |
| 自己的笔记（没有原件） | 匿名页：堆、栈 |
| 抽屉 | swap |
| 在书上写了批注，还书前要抄回去 | 脏页要先回写 |
| “常翻的”和“很久没翻的”两摞 | 活跃、不活跃链表 |
| 图书管理员，桌子快满了就来收 | kswapd |
| 实在没空位，你停下手里的活自己收 | 直接回收 |
| 收走后马上又去书架借同一本 | refault |
| 收无可收，请一个人离开自习室 | OOM killer |

---

## 3. 能收的页有哪几种

| 页 | 收的办法 | 代价 |
|---|---|---|
| 干净的文件页 | 直接丢掉，以后从文件重读 | 最低 |
| 脏的文件页 | 回写线程写回磁盘后，才能丢 | 一次写 |
| 匿名页 | 写到 swap，页表项记下换到了哪里 | 一次写，以后一次读 |
| tmpfs / 共享内存 | 和匿名页一样走 swap | 同上 |
| slab 里的缓存（dentry、inode……） | 通过 shrinker 释放对象 | 以后重建 |
| 内核栈、页表、多数 slab、`mlock` 或 pin 住的页 | 收不走 | — |

两个容易错的地方。第一，没有 swap 时匿名页一页也收不走。第二，tmpfs 里的文件看着是文件，内存紧张时却只能进 swap，它记在 `anon` 一侧的链表上。

`/proc/meminfo` 里的 `MemAvailable` 就是按这张表估的“还能腾出多少”（`si_mem_available()`）。看一台机器缺不缺内存，看它，不看 `MemFree`。

### 3.1 folio

[第 12 章](../ch12_buddy/README.md)说过：`struct folio` 表示“2^n 个连续页组成的一整组”。回收、页缓存、记账现在都以 folio 为单位。好处是：

- 拿到 folio 就一定是整组的头，不用再问“这是不是某个大页中间的一页”。
- 一组 16 页只占链表上的一个节点，扫描和加锁都少很多。

下文说“页”时，代码里通常是 folio。我们的实验内核里文件页和匿名页基本都是单页 folio。

---

## 4. 反向映射：先找到谁在用

页表回答“这个虚拟地址在哪一页”。回收要问的是反过来的问题：**这一页被谁映射了？** 不把那些页表项全改掉，页帧就不能给别人用。这叫反向映射（reverse mapping，rmap）。

![反向映射](images/ch16_rmap.svg)

内核不为每一页保存一张“使用者名单”，那太费内存。它只在 folio 里留两个线索：

- `folio->mapping`：文件页指向 `address_space`；匿名页指向 `anon_vma`，并把最低位置 1 来区分（`FOLIO_MAPPING_ANON`）。
- `folio->index`：这一页在文件（或那段映射）里的第几页。

顺着 `mapping` 找到所有相关的 VMA，再用 `index` 算出每个 VMA 里的虚拟地址，走页表就到了 PTE。`rmap_walk()` 做的就是这件事。回收时用它做两件事：`folio_referenced()` 收集并清掉访问位，`try_to_unmap()` 拆掉映射。匿名页拆掉后，PTE 里放的是 swap 条目，下次访问进 `do_swap_page()`。

---

## 5. LRU：收最久没用的

理想做法是收“最近最少使用”（LRU）的页。可是 CPU 访问内存不会通知内核，内核最多能看到 PTE 里的访问位（[第 04 章](../ch04_mmu_exceptions/README.md)）。所以它只做近似。

### 5.1 两级链表和第二次机会

经典实现给匿名页、文件页各两条链表：活跃（active）和不活跃（inactive）。

![两级 LRU](images/ch16_lru.svg)

规则：

1. 新页进不活跃链表。
2. `read()` 读到的文件页，第二次访问时由 `folio_mark_accessed()` 晋升到活跃链表。
3. 经 `mmap` 访问的页，回收扫到它时才检查访问位：第一次发现置位，记个标记、放回去（第二次机会）；再次发现置位，晋升。可执行的文件页一次就晋升。
4. 活跃链表相对太长时，从尾部降级（`inactive_is_low()`）。
5. 回收只从不活跃链表尾部拿。

为什么分两级？设想只有一条链表：备份程序把 100 GB 文件读一遍，数据库的热数据就全被挤出去了。两级之后，只读一次的数据在不活跃链表里走一圈就出去了。

`folio_check_references()`（`mm/vmscan.c`）里就是第 3 条：

```c
	referenced_folio = folio_test_clear_referenced(folio);

	if (referenced_ptes) {
		/* ... */
		folio_set_referenced(folio);

		if (referenced_folio || referenced_ptes > 1)
			return FOLIOREF_ACTIVATE;

		/*
		 * Activate file-backed executable folios after first usage.
		 */
		if ((vm_flags & VM_EXEC) && folio_is_file_lru(folio))
			return FOLIOREF_ACTIVATE;

		return FOLIOREF_KEEP;
	}
```

### 5.2 refault：收错了吗

回收一个文件页时，内核在页缓存的原位置留一个很小的**影子条目**，记下当时的“时刻”（到那时为止回收、晋升过多少页）。以后这页又被读进来，两个时刻一减，就知道它离开了多久，这叫 refault 距离。

距离不超过工作集大小，说明多一点内存它本来不用走：直接放进活跃链表。`memory.stat` 和 `/proc/vmstat` 里的 `workingset_refault_*` 就是这种“读回来”的次数。**它持续快速增长，说明内存装不下正在用的数据**。匿名页换入也有对应的计数。

手算一个最坏情况。限额 12 MiB，循环读 20 MiB（5120 页）。每页在下次用到之前都刚好被挤掉，于是第二遍起每遍 refault 约 5120 次。Lab 16/1 第 4 步会量到这个数。

### 5.3 MGLRU

两级链表分得太粗，而且靠 rmap 一页页查访问位很费 CPU。6.1 起多了**多代 LRU**（multi-gen LRU，MGLRU）：

- 页按“多久前用过”分成最多 4 代，回收总从最老的一代拿。
- 在 CPU 能自己置访问位的机器上，老化时可以直接沿进程页表批量扫访问位，不必对每页做反向查找。
- 经 `read()` 访问的页另按访问次数分档（tier）。高档的页是否受保护，看它们被丢掉后读回来（refault）的比例；还没有这种记录时并不保护。Lab 16/1 末尾能看到一个例子：打开 MGLRU 后，读过 4 遍的页反而先被收走。

6.18 里两套并存，由 `CONFIG_LRU_GEN_ENABLED` 决定开机时用哪套。我们的实验内核编进了 MGLRU 但没打开：`/sys/kernel/mm/lru_gen/enabled` 读出 `0x0000`。写 `y` 可以打开。你自己的电脑上是开是关，读这个文件就知道。面试仍常问两级链表。

---

## 6. 匿名页还是文件页：swappiness

两类页都能收时，各扫多少？`/proc/sys/vm/swappiness`（默认 60，范围 0–200）表示换匿名页相对于丢文件页“有多便宜”：100 表示两种 IO 代价一样，swap 在 zram 这类很快的设备上时可以设到 100 以上。内核还会按近期两边的实际回收代价修正。

`get_scan_count()` 里有几个优先于比例的规则：

| 情况 | 结果 |
|---|---|
| 没有 swap，或不许换出 | 只扫文件页 |
| cgroup 回收且 `swappiness=0` | 只扫文件页 |
| 快要 OOM（`priority` 到 0）且 `swappiness` 非 0 | 两边一样扫 |
| 文件页已经少得可怜 | 只扫匿名页 |
| 不活跃的文件页很多 | 只扫文件页 |

所以 `swappiness=0` 不等于“关掉 swap”：整机回收在快没文件页时照样换出。

cgroup v2 还给了主动回收接口 `memory.reclaim`：`echo "8M swappiness=0" > memory.reclaim`。Lab 16/1 第 3 步用它做对照实验。

---

## 7. 谁来收：kswapd 与直接回收

[第 12 章](../ch12_buddy/README.md)算过每个 zone 的 `min`、`low`、`high` 三条水位线。回收就挂在这三条线上。

![空闲页起落](images/ch16_timeline.svg)

- 空闲页跌破 `low`：唤醒 **kswapd**。它在后台回收，直到回到 `high`。申请者不用等。
- 分配快过回收、跌破 `min`：能睡的分配者进入**直接回收**，自己动手收够了才走。延迟毛刺常常来自这里。
- 连续多次（`MAX_RECLAIM_RETRIES`，16）没有进展：考虑 OOM。

两者走同一套代码（`shrink_node()`），区别只在谁付时间。计数上分开记：`pgsteal_kswapd`、`pgsteal_direct`，另有 `allocstall_*` 数进入直接回收的次数。

回收按 `priority` 从 12 开始，每轮扫链表长度的 `1/2^priority`。收不够就把 `priority` 减 1，扫得更狠。

### 7.1 调哪两个旋钮

| 旋钮 | 效果 | 代价 |
|---|---|---|
| `vm.min_free_kbytes` | 抬高 `min`，`low`、`high` 跟着抬 | 保留的内存变多 |
| `vm.watermark_scale_factor` | 单位万分之一，拉开三线间距：kswapd 更早醒、收得更多 | 能用的缓存变少 |

直接回收多、有突发分配的机器，通常先加大第二个。Lab 16/2 第 4 步手算它的效果。另外你可能在日志里看到 `boost`：出现碎片迹象时内核临时把水位抬高一些。

### 7.2 cgroup 里的回收

容器超出自己的限额时，和整机空闲多少无关：

| 文件 | 超过时 |
|---|---|
| `memory.high` | 分配者回收，还压不下来就让它睡一会儿（限速）。**不触发 OOM** |
| `memory.max` | 分配者回收，收不出来就在这个 cgroup 里 OOM |
| `memory.low` / `memory.min` | 反过来是保护：低于它时尽量（`low`）或绝不（`min`）回收 |

这种回收由撞限额的进程自己做，记在 `pgsteal_direct`，不惊动 kswapd。

---

## 8. 脏页与回写

回收**不负责把普通文件页写回磁盘**。6.18 的 `pageout()` 只写 swap 缓存和 shmem 的页；扫到其他脏文件页就跳过，让回写线程（flusher）去写。这样磁盘收到的是按文件顺序排好的大块写，而不是按 LRU 顺序的零散小写。

为了不让脏页堆满内存，写得太快的进程会在 `balance_dirty_pages()` 里被限速。默认脏页超过可用内存的 10%（`dirty_background_ratio`）开始后台回写；过了两者中点（约 15%）写入者开始被限速，逼近 20%（`dirty_ratio`）时限得很死。

---

## 9. swap、zram、zswap

- **swap 分区或文件**：匿名页的去处。换出后 PTE 里是 swap 条目；换入前先查 swap 缓存。
- **zram**：一块压缩的内存盘，当 swap 用时“换出”就是压缩。手机和很多小内存设备这么做。
- **zswap**：放在真正 swap 设备**前面**的压缩缓存，装不下的老页再写到设备上。我们的实验内核没有打开它。

没有 swap 的服务器，匿名页全部钉在内存里，压力全压到文件页上：程序的代码页被反复丢掉又读回，机器可能在 OOM 之前长时间卡顿。

内存有空闲、却凑不出连续大块时，靠的是规整而不是回收，见[第 12 章](../ch12_buddy/README.md)。

---

## 10. shrinker：回收内核自己的缓存

LRU 链表上只有用户页和页缓存。内核自己缓存的对象（dentry、inode、各种驱动缓存）要靠 **shrinker**：缓存的主人提供两个回调。

| 回调 | 要做什么 |
|---|---|
| `count_objects` | 快速估计现在能释放几个；没有就返回 `SHRINK_EMPTY` |
| `scan_objects` | 最多查看 `sc->nr_to_scan` 个，释放能释放的，返回个数；做不了返回 `SHRINK_STOP` |

注册三步：`shrinker_alloc()`、填回调、`shrinker_register()`；注销用 `shrinker_free()`。

回收并不一次要光。`do_shrink_slab()`（`mm/shrinker.c`）按压力大小决定扫多少：

```c
	freeable = shrinker->count_objects(shrinker, shrinkctl);
	if (freeable == 0 || freeable == SHRINK_EMPTY)
		return freeable;
	/* ... */
		delta = freeable >> priority;
		delta *= 4;
		do_div(delta, shrinker->seeks);
```

手算：2 万个对象，`seeks` 默认 2。`priority=12` 时 20000 >> 12 = 4，乘 4 除以 2 得 8 个；不足一批（128）就先攒着。`priority=2` 时是 1 万个。轻微压力几乎不动你的缓存，越紧张拿得越多。

写回调时记住：它运行在**别人的内存分配里**。如果你的缓存持锁时用 `GFP_KERNEL` 分配，`scan_objects` 又去等同一把锁，就死锁了。

debugfs 的 `/sys/kernel/debug/shrinker/<名字>-<编号>/` 可以直接查看和触发每个 shrinker。

---

## 11. PSI：压力有多大

计数器说的是“回收了多少页”，应用关心的是“我被耽误了多久”。PSI（pressure stall information）直接量时间：

```
some avg10=3.63 avg60=1.27 avg300=0.30 total=1087086
full avg10=3.63 avg60=1.27 avg300=0.30 total=1087086
```

`some`：至少一个任务因内存而停顿的时间占比。`full`：所有非空闲任务同时停顿的占比。`avg10` 是最近 10 秒的百分数，`total` 是累计微秒。整机看 `/proc/pressure/memory`，单个容器看它的 `memory.pressure`。用户态的 OOM 守护进程（如 systemd-oomd）就靠它提前动手。

---

## 12. OOM killer

回收没有进展、这次分配又不能失败时，`out_of_memory()` 挑一个进程杀掉。

### 12.1 怎么打分

`oom_badness()`（`mm/oom_kill.c`），分数单位是页：

```c
	points = get_mm_rss_sum(p->mm) + get_mm_counter_sum(p->mm, MM_SWAPENTS) +
		mm_pgtables_bytes(p->mm) / PAGE_SIZE;
	task_unlock(p);

	/* Normalize to oom_score_adj units */
	adj *= totalpages / 1000;
	points += adj;
```

就是“杀掉它能拿回多少”，再加人为偏移。`oom_score_adj` 从 −1000 到 1000，每一格值 `totalpages/1000` 页；−1000 表示不许杀。子进程继承父进程的值。cgroup OOM 时只在该 cgroup 里挑，`totalpages` 是它的限额。

手算：`totalpages` 是 60452 页，一格就是 60 页。一个 7781 页、adj 500 的进程得 7781 + 30000 = 37781 分，胜过一个 22735 页、adj 0 的进程。

整个 cgroup 要一起杀时设 `memory.oom.group=1`。

### 12.2 杀完之后

发 `SIGKILL` 不等于内存马上回来：受害者可能卡在不可中断睡眠里，或者等着某把锁。**OOM reaper** 是一个内核线程，在发信号约 2 秒后不等它退出，直接拆掉它的私有映射。

### 12.3 读 OOM 报告

![OOM 报告的结构](images/ch16_oomlog.svg)

看三件事：

1. **是全局还是 cgroup**：`Memory cgroup out of memory` 和 `constraint=CONSTRAINT_MEMCG` 表示容器撞了自己的限额，整机可能很空。
2. **内存去哪了**：匿名页、`shmem`、`slab_unreclaimable`、页表，哪个大得不正常；swap 还剩多少。
3. **任务表**：单位是页。被杀的常常不是泄漏的那个。

---

## 13. 服务器内存告急时看什么

| 想知道 | 看哪里 |
|---|---|
| 还能腾出多少 | `/proc/meminfo` 的 `MemAvailable` |
| 应用被拖慢了吗 | `/proc/pressure/memory`、cgroup 的 `memory.pressure` |
| 在换页吗 | `vmstat 1` 的 `si`、`so` |
| 进程在替内核回收吗 | `/proc/vmstat` 的 `allocstall_*`、`pgsteal_direct` |
| 内存是不是真的不够 | `workingset_refault_*` 增长速度 |
| 谁占的 | 进程的 `VmRSS`、`VmSwap`；`AnonPages`、`Shmem`、`SReclaimable`、`SUnreclaim`；`slabtop` |
| 杀过谁 | `dmesg`、cgroup 的 `memory.events` |

看计数器要看一段时间里的增量，单个累计值说明不了什么。

---

## 14. 版本差异

| 书和老文章里 | 6.18 |
|---|---|
| 一切以 `struct page` 为单位 | 回收、页缓存以 folio 为单位 |
| 只有 active/inactive 链表 | 另有 MGLRU，编译和运行时可选 |
| kswapd 回收时也会调 `->writepage` 写脏文件页 | 回收不写普通文件页，交给回写线程 |
| `register_shrinker(&my_shrinker)`，静态结构体 | `shrinker_alloc()` + `shrinker_register()`，`shrinker_free()`（6.7 起） |
| `swappiness` 最大 100 | 最大 200 |
| 匿名页新分配时放活跃链表 | 放不活跃链表 |
| OOM 分数看运行时间、nice 值 | 只看内存占用和 `oom_score_adj` |

---

## 15. 跑起来

在仓库根目录运行 `env/vm shell`（[第 01 章](../ch01_lab_setup/README.md)），在虚拟机里：

```bash
cat /sys/kernel/mm/lru_gen/enabled /proc/sys/vm/swappiness /proc/sys/vm/min_free_kbytes
echo 128M > /sys/block/zram0/disksize; mkswap /dev/zram0; swapon /dev/zram0
mount -t cgroup2 none /sys/fs/cgroup; echo +memory > /sys/fs/cgroup/cgroup.subtree_control
mkdir /sys/fs/cgroup/demo; echo 32M > /sys/fs/cgroup/demo/memory.max
sh -c 'echo $$ > /sys/fs/cgroup/demo/cgroup.procs; exec dd if=/dev/urandom of=/tmp/big bs=1M count=64'
grep -E '^(shmem|pswpout|pgsteal_direct) ' /sys/fs/cgroup/demo/memory.stat
cat /sys/fs/cgroup/demo/memory.pressure
cat /proc/swaps
```

限额 32 MiB，却往 tmpfs（`/tmp`）写 64 MiB：

```
0x0000
60
2813
Setting up swapspace version 1, size = 134213632 bytes
UUID=d3b8e124-5768-44a5-a209-c299b6d4e8fe
64+0 records in
64+0 records out
shmem 32256000
pswpout 8509
pgsteal_direct 8510
some avg10=3.63 avg60=1.27 avg300=0.30 total=1087086
full avg10=3.63 avg60=1.27 avg300=0.30 total=1087086
Filename				Type		Size		Used		Priority
/dev/zram0                              partition	131068		34036		-2
```

`dd` 成功了：超出的部分被换了出去。8509 页 × 4 = 34036 KiB，和 `/proc/swaps` 的 `Used` 对得上。这些页是 `dd` 进程自己回收的（`pgsteal_direct`），它为此停顿了约 1 秒。

---

## 16. 常见错误

| 写法或想法 | 会怎样 | 正确做法 |
|---|---|---|
| 看到 `MemFree` 很小就报警 | 页缓存本来就该占着内存 | 看 `MemAvailable` 和 PSI |
| 定时 `echo 3 > drop_caches`“释放内存” | 热数据要重新读盘 | 只在做实验、排查时用 |
| 以为 `swappiness=0` 就不会换出 | 整机回收在紧要关头仍会换 | 不想换出就不配 swap，或用 cgroup 的 `memory.swap.max` |
| `scan_objects` 里 `mutex_lock` 一把持锁分配过内存的锁 | 死锁 | `mutex_trylock`，失败返回 `SHRINK_STOP` |
| `scan_objects` 把返回值当“查看了几个” | 统计错乱 | 返回实际释放数，查看数写 `sc->nr_scanned` |
| 先释放缓存对象，再注销 shrinker | 回调访问已释放的内存 | 先 `shrinker_free()` |
| 把关键进程设成 −1000 就放心了 | 它自己泄漏时，别的进程被一个个杀掉 | 同时给它限额和监控 |

---

## 17. Labs

<!-- labs -->

| Lab | 做什么 |
|---|---|
| [16/1　逼内核回收内存](labs/lab1_reclaim/README.md) | zram swap、cgroup 限额、看先回收谁、refault、kswapd |
| [16/2　OOM、水位、shrinker](labs/lab2_oom_shrinker/README.md) | 读报告、控制杀谁、手算水位、写一个 shrinker |

---

## 18. 面试常见问题

<details><summary>内存回收时，文件页和匿名页有什么不同？</summary>

干净的文件页直接丢掉，以后从文件重读；脏的要先回写。匿名页没有后备文件，只能写进 swap，没有 swap 就收不走。两者各有自己的 LRU 链表，扫描比例受 `swappiness` 影响。

</details>

<details><summary>为什么 LRU 要分 active 和 inactive 两个链表？</summary>

为了不让只访问一次的大量数据把常用页挤出去。新页进 inactive，再次被访问才晋升到 active，回收只从 inactive 尾部拿。回收时发现访问位置位的页会得到第二次机会。6.18 还有按“代”划分的 MGLRU。

</details>

<details><summary>kswapd 和直接回收有什么区别？</summary>

空闲页低于 `low` 时唤醒 kswapd，后台回收到 `high`，分配者不等。分配快过回收、低于 `min` 时，分配者自己同步回收，延迟会明显增加。`pgsteal_direct`、`allocstall` 持续增长时，可考虑调大 `watermark_scale_factor`。

</details>

<details><summary>OOM killer 怎样选进程？</summary>

分数是 RSS、swap 占用和页表页数之和，再加 `oom_score_adj × totalpages/1000`，取最高者。−1000 的和内核线程、init 不参与。cgroup OOM 只在该 cgroup 内选。触发 OOM 的进程不一定是被杀的进程。

</details>

<details><summary>什么是反向映射？为什么回收需要它？</summary>

从物理页找到所有映射它的页表项。回收要读访问位、拆映射，必须找到全部 PTE。内核用 `folio->mapping`（`anon_vma` 或 `address_space`）找到相关 VMA，再用 `index` 算地址。

</details>

<details><summary>容器被 OOM 杀了，宿主机内存还很多，为什么？</summary>

容器撞的是自己的 `memory.max`。页缓存、tmpfs、部分内核内存也记在它名下。看日志里的 `CONSTRAINT_MEMCG`、`memory.events` 和 `memory.stat`，分清是匿名内存泄漏还是收不走的 shmem。

</details>

<details><summary>shrinker 是什么？写的时候要注意什么？</summary>

让内核缓存在内存压力下交还内存的回调接口：`count_objects` 估计、`scan_objects` 分批释放。它在别人的分配路径里执行，不能去等可能在持锁分配的锁，通常用 trylock。注销要在释放数据之前。

</details>

---

## 19. 练习

1. 一台机器没有 swap，`MemTotal` 8 GiB，其中匿名内存 6 GiB、tmpfs 文件 1.5 GiB。能靠回收腾出多少？

<details><summary>答案</summary>

几乎腾不出：匿名页和 tmpfs 页都要靠 swap。剩下约 0.5 GiB 里还有内核自身和正在用的文件页。再要内存就是 OOM。

</details>

2. `totalpages` 为 2000000 页。进程 A 占 500000 页、adj 0；进程 B 占 100000 页、adj 300。杀谁？

<details><summary>答案</summary>

一格 2000 页。B 得 100000 + 300 × 2000 = 700000 分，高于 A 的 500000，杀 B。

</details>

3. 循环读一个 1 GiB 的文件，cgroup 限额 800 MiB。第二遍比第一遍快很多吗？

<details><summary>答案</summary>

经典 LRU 下几乎不会：每页在下次读到之前就被挤掉，refault 很多。Lab 16/1 的小实验里打开 MGLRU 也是如此；换一种访问模式结果可能不同，要量。

</details>

4. 为什么常让 `memory.high` 略低于 `memory.max`，而不是设成一样？

<details><summary>答案</summary>

相等时进程一撞线就可能 OOM。`high` 低一些，先回收和限速，给监控留出反应时间。

</details>

---

## 本章小结

- 内存本来就该用满；看 `MemAvailable` 和 PSI，不看 `MemFree`。
- 干净文件页最便宜；匿名页和 tmpfs 页要靠 swap；被钉住的页收不走。
- 经典 LRU 是两级链表加第二次机会；6.18 还可选 MGLRU。
- refault 高说明收走的页马上又要用：内存装不下工作集。
- 低于 `low` 时 kswapd 在后台收；低于 `min` 时分配者自己收，会变慢。
- 内核缓存用 shrinker 交还内存；回调要当心锁。
- OOM 分数是占用加 `oom_score_adj`；读日志先分清全局还是 cgroup。

---

上一章：[第 15 章](../ch15_page_fault/README.md)　｜　下一章：[第 17 章](../ch17_memory_debug/README.md)
