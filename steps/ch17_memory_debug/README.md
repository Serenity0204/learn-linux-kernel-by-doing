# 第 17 章　内存诊断、内存错误与死锁检测

> **这一章你会得到**：知道一个内核内存错误或死锁该用哪个工具；能读 KASAN、SLUB、kmemleak、lockdep 的报告；会查一台运行中的机器内存为什么越用越多。  
> **内核源码**：`mm/kasan/`、`mm/slub.c`、`mm/kmemleak.c`、`mm/kfence/`、`mm/page_owner.c`、`kernel/locking/lockdep.c`、`kernel/hung_task.c`  
> **Labs**：[Lab 17/1　KASAN 与 slub_debug](labs/lab1_memhunt/README.md)、[Lab 17/2　kmemleak 与 lockdep](labs/lab2_leaklock/README.md)

---

## 1. 为什么需要检查工具？

用户程序越界，多半当场得到段错误。内核里不会。`kmalloc(20)` 拿到的是 32 字节的对象，多写一个字节什么事都没有；多写 20 个字节，踩到的是邻居，而邻居可能是另一个驱动的结构体。几秒或几天后，那个驱动在自己的代码里崩溃，oops 指着一个完全无辜的函数（[第 24 章](../ch24_oops_ftrace/README.md)）。

释放后使用更糟：`kfree()` 过的内存很快发给别人（[第 13 章](../ch13_slab_vmalloc/README.md)）。旧指针写一下，改的是别人的数据。泄漏则不会崩溃，只是一台服务器跑三个月后内存不够，OOM killer 开始杀进程（第 16 章）。死锁依赖两个 CPU 恰好交错，测试环境里跑一万次都不出现。

这些错的共同点：**出事的地方和出错的地方分开了**。工具的任务就是把两者重新接上。

---

## 2. 类比：一座仓库和五种检查员

把内核内存想成仓库里一排排货位，`kmalloc` 是领一个货位，`kfree` 是归还。

![仓库与五种检查员](images/ch17_scene.svg)

| 仓库里 | 内核里 |
|---|---|
| 货位之间的隔条，谁都不许碰 | 红区（redzone） |
| 归还的货位先扣住，不马上给别人 | 隔离区（quarantine） |
| 门口保安查每一次进出 | KASAN |
| 归还时质检封条和填充物 | `slab_debug`（毒值、红区） |
| 抽查员只严查少数几件 | KFENCE |
| 盘点员顺着单据找无主货 | kmemleak |
| 记下谁先拿哪把钥匙 | lockdep |

---

## 3. 怎么选工具

| 工具 | 抓什么 | 代价 | 什么时候用 |
|---|---|---|---|
| KASAN（通用） | 越界、释放后使用、重复释放、栈和全局变量越界 | 内存约 1/8，时间约 3 倍（`lib/Kconfig.kasan`） | 开发和测试 |
| KASAN（硬件标签，MTE） | slab、页、vmalloc 的越界和释放后使用；16 字节粒度，靠概率 | 低，约 1/32 内存 | 可上生产，需 ARMv8.5 的 MTE |
| `slab_debug` | slab 对象的越界写、释放后写、重复释放 | 中，可只开某个缓存 | 无法换内核的现场 |
| KFENCE | 越界、释放后使用，只查抽中的对象 | 几乎为零 | 生产，长期开 |
| UBSAN | 数组下标越界、移位溢出等未定义行为 | 小到中 | 测试；部分选项可上生产 |
| kmemleak | 没人指着的已分配内存 | 中，扫描时费 CPU | 测试 |
| `page_owner`、`slabinfo` | 内存花在哪、谁分配的 | 小 | 现场查增长 |
| lockdep | 死锁隐患、中断里的锁用法 | 大 | 开发和测试 |
| KCSAN | 数据竞争 | 大 | 测试 |

原则：**开发时开全套，生产环境只开便宜的**。发现问题后，再针对那个缓存或那条路径加重手段。

---

## 4. KASAN：给每 8 个字节记账

KASAN（Kernel Address Sanitizer）在内核里另划一块**影子内存（shadow memory）**，每 8 字节内存对应 1 字节影子，记这 8 字节能不能碰。编译器在每次读写前插一段检查：

![影子内存](images/ch17_shadow.svg)

手算一遍。`kmalloc(20)` 的影子是 `00 00 04`：前两个 `00` 表示 16 字节全可用，`04` 表示下一组只有前 4 个字节可用，合起来 20。访问下标 20：它落在第 2 组（从 0 数），组内偏移 4，不小于 4，越界。所以就算它还在 32 字节的对象里、在别人看来「无害」，KASAN 照样报。

影子值告诉你这块内存现在是什么：`fc` slab 红区，`fb` 已释放，`fa` 已释放且还存着释放记录，`f1`–`f4` 栈变量之间的红区，`f9` 全局变量红区（`mm/kasan/kasan.h`）。

### 4.1 读报告

报告固定几段，按这个顺序读：

| 段落 | 看什么 |
|---|---|
| `BUG: KASAN: <类型> in <函数>` | 错的种类和出错指令 |
| `Read/Write of size N at addr X` | 读还是写、几个字节、哪个进程 |
| `Call trace` | 出事时的调用栈 |
| `Allocated by task` / `Freed by task` | 这块内存的生和死 |
| `belongs to the cache kmalloc-32`、`located N bytes ...` | 哪个缓存，偏移在哪 |
| `Memory state around` | 附近的影子字节，`^` 指出事的那格 |

默认一次开机只报第一次（启动参数 `kasan_multi_shot` 改）；`kasan.fault=panic` 让报错后直接 panic。第一条之后的报告常是连锁反应，先修第一条。

### 4.2 隔离区

归还的对象如果马上发给别人，旧指针再访问就看起来合法了。KASAN 把释放的对象先放进**隔离区**排队，期间影子保持「已释放」。队列有上限（`mm/kasan/quarantine.c`：总量取物理内存的 1/32，每 CPU 攒 1 MiB 一批），满了才真正交还分配器。所以隔离区只能推迟复用，非常晚的旧访问仍可能漏掉。

![释放以后的四种内核](images/ch17_life.svg)

### 4.3 三种模式

| 模式 | 做法 | 影子/标签粒度 | 用途 |
|---|---|---|---|
| 通用（generic） | 编译器插检查 | 8 字节 | 调试 |
| 软件标签（SW_TAGS） | 指针高字节放标签，靠 arm64 的 TBI（高字节忽略），编译器插检查 | 16 字节 | 内存紧的测试设备 |
| 硬件标签（HW_TAGS） | CPU 的 MTE 自己比标签 | 16 字节 | 现场检测、安全加固 |

标签模式：分配时随机给内存和指针打同一个标签，访问时不一致就报。标签只有有限几种取值，释放后重新分配有可能撞上同一个标签，所以是**概率性**的。MTE 支持 `kasan.mode=sync`（当场报，定位准）和 `async`（开销更低，事后报）。本书虚拟机没有 MTE，标签模式**未在本环境验证**。

---

## 5. slab_debug：归还时验货

没有 KASAN 内核时，SLUB 自带一套检查，靠启动参数打开（旧名 `slub_debug`）：

| 字母 | 作用 |
|---|---|
| `F` | 一致性检查（重复释放、空闲链表坏了） |
| `Z` | 红区：对象两边和尾部余量填 `0xcc`（在用）或 `0xbb`（空闲） |
| `P` | 填毒：空闲对象填 `0x6b`，最后一个字节 `0xa5`；`0x5a` 是对象之外的填充字节 |
| `U` | 记录最后一次分配和释放的调用栈 |

`slab_debug=FZPU,kmalloc-64` 只对一个缓存开，现场常用。检查发生在分配、释放和主动校验时（`echo 1 > /sys/kernel/slab/<缓存>/validate`），不在访问时。因此：

- **读**越界和读已释放内存，它看不见；
- 写错的地方和发现的地方隔得很远，报告里的栈是发现者的；
- 只管 slab 对象，栈、全局变量、整页分配不管。

认值能省很多时间：oops 或数据里看到 `0x6b6b6b6b`，是在读释放后的对象；一个本该初始化的字段是 `0x6b` 串，说明用了没清零的内存（lab 17/1 第 6 步）。默认不开 `P` 时，`kmalloc` 给的内容就是上一个使用者的残留，可能碰巧是 0。启动参数 `init_on_alloc=1` 让分配总是清零。

---

## 6. KFENCE 与 UBSAN

**KFENCE** 为生产环境设计。它预留一小池特殊页（默认 255 个对象），每隔 `kfence.sample_interval` 毫秒把下一次 slab 分配放进池里：一个对象独占一页，左右各是不可访问的**守护页（guard page）**，释放后整页也设成不可访问。越界或释放后访问直接触发缺页异常，零插桩开销。代价是抽样：绝大多数分配根本没被保护，靠成千上万台机器、长时间累积命中。

本书 base 内核编了 KFENCE，默认关（`sample_interval=0`），启动参数打开。

**UBSAN**（Undefined Behavior Sanitizer）由编译器插检查，抓 C 语言层面的未定义行为：固定大小数组下标越界（`CONFIG_UBSAN_BOUNDS`）、移位超过类型宽度、除零等。它看得见结构体**内部**某个数组的越界，这正是 KASAN 的盲区（内存本身是合法的）。`CONFIG_UBSAN_TRAP` 只触发陷阱、不打印长报告，体积小。本书内核没开 UBSAN，**未在本环境验证**。

---

## 7. kmemleak：找没人指着的内存

C 没有垃圾回收，kmemleak 做了「只标记不回收」的版本。它记下每次 `kmalloc`、`kmem_cache_alloc`、`vmalloc` 的地址、大小和调用栈；扫描时从根出发找「值落在某对象内部」的字，找到就算可达，再扫那个对象里的字。扫完还没人指的对象是白色的，即疑似泄漏。

![kmemleak 的扫描](images/ch17_scan.svg)

```c
/* mm/kmemleak.c, kmemleak_scan()，删减 */
	/* data/bss、每 CPU 区、struct page 数组、任务栈 */
	/* ... 灰色对象逐个扫描 ... */
	scan_gray_list();
	/* 没人指着、但内容刚改过的对象：先当作灰色，下次再说 */
		if (color_white(object) && (object->flags & OBJECT_ALLOCATED)
		    && update_checksum(object) && get_object(object)) {
			object->count = object->min_count;
			list_add_tail(&object->gray_list, &gray_list);
		}
	scan_gray_list();
```

几条规矩：

- 只报**至少 5 秒大**的对象（`MSECS_MIN_AGE`），刚分配的指针可能还在寄存器里。
- 默认启动 60 秒后扫第一次，之后每 10 分钟；手动 `echo scan > /sys/kernel/debug/kmemleak`，结果 `cat` 这个文件，`echo clear` 把现有记录清掉，便于只看新的。
- 页分配器（`alloc_pages`）和 `ioremap` 的内存**不跟踪**，里面的指针也不会被扫到。
- **保守扫描**：任何看起来像地址的值都算指针，所以会漏报；把指针编码、或只存物理地址，会误报。

误报时用 `kmemleak_not_leak(p)`（不报，但仍扫描它里面的指针）或 `kmemleak_ignore(p)`（不报也不扫）。不要用它来掩盖真泄漏。

---

## 8. 服务器内存在涨，怎么查

不能换内核，从外往里剥：

1. `free`、`/proc/meminfo`。进程的匿名页涨（`AnonPages`）还是内核涨（`Slab` 的 `SUnreclaim`、`VmallocUsed`、`PageTables`、`KernelStack`）？
2. 进程涨：`/proc/<pid>/smaps_rollup` 看 `Private_Dirty`、`Pss`；`smaps` 逐段找是堆还是某个映射。
3. slab 涨：`/proc/slabinfo` 或 `slabtop`，找对象数一直在加的缓存。
4. 谁分配的：`slab_debug=U,<缓存>` 重启后读 `/sys/kernel/debug/slab/<缓存>/alloc_traces`。
5. 页涨而 slab 没涨：`page_owner=on` 启动，读 `/sys/kernel/debug/page_owner_stacks/show_stacks`，按栈汇总页数。

其中几条命令在第 12 节真实跑一遍。记住 `meminfo` 里各项不保证加起来等于总量：驱动用 `alloc_pages` 直接拿的页，不算进任何一项，只能靠 `page_owner` 找。

---

## 9. lockdep：不等死锁发生

第 20 章讲过三种死锁和读报告。这里讲它记什么、怎么标注、有什么极限。

**锁类。** 一个 `DEFINE_MUTEX` 或一处 `mutex_init()` 是一个类。lockdep 记类，不记某一把锁，所以同一缓存里一万个设备结构体的锁只占一个节点。

![锁类的状态与依赖图](images/ch17_lockstate.svg)

**状态。** 每个类记：是否在硬中断、软中断里拿过；是否在开着硬中断、软中断时拿过；读和写分开记。同一类两种都有，就可能被中断打断后自己等自己。报告里的 `{IN-HARDIRQ-W} -> {HARDIRQ-ON-W}` 就是这两格。

**链。** 「当前拿着哪些类」的组合算一条链，查过的链用哈希缓存，之后同样的组合直接放行，所以开销主要在第一次。

**标注。** 有些同类嵌套是正确的（按地址排序的两个账户锁、父子目录的锁），要告诉 lockdep：

```c
mutex_lock(&first->lock);
mutex_lock_nested(&second->lock, SINGLE_DEPTH_NESTING);
```

子类最多 8 个（`MAX_LOCKDEP_SUBCLASSES`）。另外有 `lockdep_set_class()` 把两批锁分成两类，`lockdep_assert_held()` 写明「调用时必须持有」。标注只是让 lockdep 闭嘴的话，一定要配上真正的顺序规则（lab 17/2 第 4 步）。

**等待类型。** 「拿着自旋锁、或在中断里，去拿会睡的锁」也会被报成 `Invalid wait context`。此外 `DEBUG_ATOMIC_SLEEP` 在每个可能睡眠的函数里检查 `preempt_count`，报 `sleeping function called from invalid context`。

**极限。** 只能看见**跑到过**的路径；锁类最多 8192 个，单个任务同时持锁最多 48 层；超出后打印 `BUG: MAX_LOCKDEP_... too low!` 并关掉自己。一次违规之后也关掉自己。`/proc/lockdep_stats` 里 `debug_locks:` 为 0 说明它已经停了，此后的「无报告」什么都不说明。

---

## 10. 卡住之后：hung task、lockup、KCSAN

lockdep 是事前的，下面几个是事后的。

| 检测器 | 触发条件 | 能看到什么 |
|---|---|---|
| hung task | 任务在 D 状态超过 `hung_task_timeout_secs`（默认 120） | 那个任务卡在哪 |
| soft lockup | 一个 CPU 超过 `2 × watchdog_thresh` 秒（默认 20）没让出 | 卡在循环里的调用栈 |
| hard lockup | CPU 连时钟中断都不响应 | 需要 NMI 之类的支持，本书虚拟机没开 |

这里的 `D` 是不可中断睡眠：不处理信号，`kill -9` 无效（可被杀死的 `TASK_KILLABLE` 睡眠也显示 `D`，但这个检测器跳过它）。拿到 hung task 报告后，看它等的是哪把锁，再找谁拿着。第 12 节有真实输出。

**KCSAN** 抓「两个上下文同时访问同一地址、至少一个在写、且至少一方是普通访问」。它抽样设观察点，停一小会儿看有没有别人碰。不能与 KASAN 同开。用法和盲区见第 20 章和 [Lab 20/3](../ch20_spinlock/labs/lab3_races/README.md)。

---

## 11. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| `slub_debug=` | `slab_debug=`（旧名仍认） |
| KASAN 只有通用模式 | 通用、软件标签、硬件标签（MTE）三种 |
| 只能靠 KASAN 抓现场问题 | KFENCE（5.12 起）可长期开着 |
| `page_owner` 只能读全部记录 | 另有 `page_owner_stacks` 按栈汇总 |
| `kmemcheck` 查未初始化内存 | 已删除（4.15）；现在是 KMSAN，只支持 x86-64 和 s390 |

---

## 12. 跑起来

`demo/diag.c` 在**普通内核**上做两件事：攒一批 slab 对象和页，再故意读已释放的对象 2000 次。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/diag && cp -r steps/ch17_memory_debug/demo /tmp/diag
make -C $LKD_WORK/build-base M=/tmp/diag ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
KARGS='slab_debug=U,kmalloc-192 page_owner=on' env/vm shell /tmp/diag
```

```
/mnt # dmesg -n 1
/mnt # grep -E '^(Slab|SUnreclaim)' /proc/meminfo; grep '^kmalloc-192 ' /proc/slabinfo
Slab:               6464 kB
SUnreclaim:         5664 kB
kmalloc-192          370    372    320 ...
/mnt # insmod diag.ko objects=20000 pages=2000
/mnt # grep -E '^(Slab|SUnreclaim)' /proc/meminfo; grep '^kmalloc-192 ' /proc/slabinfo
Slab:              13192 kB
SUnreclaim:        12392 kB
kmalloc-192        20372  20376    320 ...
```

slab 里多了 2 万个对象（`slab_debug=U` 要存调用栈，所以每个对象占 320 字节）。谁分配的？

```
/mnt # head -n 1 /sys/kernel/debug/slab/kmalloc-192/alloc_traces
  20000 cache_reply+0x24/0x80 [diag] age=33/63/96 pid=71 cpus=0
```

那 2000 个整页不在 `slabinfo` 里，靠 `page_owner`（输出节选）：

```
/mnt # cat /sys/kernel/debug/page_owner_stacks/show_stacks
...
 alloc_pages_noprof+0x14/0x30
 ring_grow+0x1c/0x90 [diag]
...
nr_base_pages: 2000
```

再开 KFENCE，读已释放的内存：

```
/mnt # poweroff -f
$ KARGS=kfence.sample_interval=100 env/vm shell /tmp/diag
/mnt # insmod diag.ko uaf=2000
```

```
BUG: KFENCE: use-after-free read in read_after_free.isra.0+0x3c/0x50 [diag]
Use-after-free read at 0x000000001fe1f13a (in kfence-#84):
 read_after_free.isra.0+0x3c/0x50 [diag]
 ...
kfence-#84: 0x000000001fe1f13a-0x00000000d8f50ffb, size=100, cache=kmalloc-128
allocated by task 67 on cpu 1 at 1.185979s (0.002352s ago):
...
freed by task 67 on cpu 1 at 1.185994s (0.002842s ago):
...
/mnt # grep 'total bugs' /sys/kernel/debug/kfence/stats
total bugs: 24
```

2000 次错误访问，抓到二十几次：每 100 毫秒抽一个。地址是哈希过的，次数每次不同。

最后看 hung task。用 lab 17/2 的原始模块（两个线程互相转账的死锁），在普通内核上：

```bash
rm -rf /tmp/leaklock && cp -r steps/ch17_memory_debug/labs/lab2_leaklock/starter /tmp/leaklock
make -C $LKD_WORK/build-base M=/tmp/leaklock ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/leaklock
```

```
/mnt # dmesg -n 1; echo 5 > /proc/sys/kernel/hung_task_timeout_secs
/mnt # insmod leaklock.ko part=4 mode=1 &
/mnt # sleep 14; dmesg | grep -A16 'INFO: task forward'
INFO: task forward:69 blocked for more than 5 seconds.
...
task:forward         state:D stack:0     pid:69    tgid:69    ppid:2 ...
Call trace:
 ...
 __mutex_lock.constprop.0+0x550/0xc18
 ...
 transfer+0x34/0x78 [leaklock]
 forward+0x24/0x48 [leaklock]
 kthread+0x140/0x208
...
INFO: task forward:69 is blocked on a mutex likely owned by task backward:70.
```

最后一行直接点出了拿锁的人。

---

## 13. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 看到第一条 KASAN 报告后继续看后面的 | 后面多是连锁反应 | 修第一条，重启再跑 |
| `slab_debug` 没报就认为没越界 | 读越界、栈越界它看不见 | 测试时用 KASAN |
| `kmemleak` 只扫一次就下结论 | 刚分配的对象、残留指针会干扰 | 清空、等几秒、扫两次 |
| 用 `kmemleak_not_leak` 消除报告 | 把真泄漏藏起来 | 先确认谁持有指针 |
| 锁加个 `_nested` 让 lockdep 闭嘴 | 死锁还在 | 先定义拿锁顺序，再标注 |
| lockdep 报过一次后继续测 | 它已经关掉了 | 修复后重启 |
| 用 `mutex_trylock` 绕过原子上下文报告 | 更新丢失 | 挪到工作队列里 |
| 在生产机上开通用 KASAN | 性能和内存扛不住 | KFENCE 或针对性的 `slab_debug` |

---

## 14. Labs

| Lab | 内容 |
|---|---|
| [17/1](labs/lab1_memhunt/README.md) | 六个内存错误：读 KASAN 报告，修好，再比较 `slab_debug` |
| [17/2](labs/lab2_leaklock/README.md) | kmemleak 找泄漏和误报；lockdep 找三个加锁错误 |

<!-- labs -->

---

## 15. 面试常见问题

<details><summary>KASAN 是怎么发现越界的？</summary>

通用模式用影子内存：每 8 字节对应 1 字节，记哪些能访问。编译器在每次读写前插检查，分配器在分配、释放时更新影子，对象周围设红区。释放后的对象进隔离区，推迟复用，所以释放后使用也能抓到。代价是约 1/8 内存和几倍时间。
</details>

<details><summary>线上偶发内存踩坏，不能换内核，怎么查？</summary>

先看 oops 里的地址和值像不像毒值或链表毒化。然后加启动参数 `slab_debug=FZPU`（能缩小到某个缓存更好），让写坏在下一次分配或释放时暴露；同时长期开 KFENCE 抽样抓现场。如果能复现，就在测试机上换 KASAN 内核。
</details>

<details><summary>slab_debug 和 KASAN 有什么区别？</summary>

KASAN 在每次访问时检查，能抓读和写，覆盖 slab、页、栈、全局变量，需要专门编译。`slab_debug` 只是启动参数，在分配和释放时检查红区和毒值，只管 slab，抓不到读，发现时间晚。
</details>

<details><summary>kmemleak 的原理和局限？</summary>

记录每次分配，扫描数据段、栈、每 CPU 区和 `struct page` 等，找指向各对象的值，不可达的报泄漏。它是保守扫描，会漏报；指针被编码或放在未扫描的内存会误报；不跟踪页分配；只适合测试环境。
</details>

<details><summary>lockdep 为什么没死锁也能报？</summary>

它记锁类之间的依赖和每类锁的上下文状态。两条相反的顺序只要先后各跑过一次，依赖图就有环；一把锁在硬中断里拿过、又在开中断时拿过，也直接报。代价是只能查跑到过的路径，且第一次违规后自己停掉。
</details>

<details><summary>内存一直在涨，怎么定位？</summary>

先分用户态还是内核：看 `AnonPages`、`smaps_rollup` 与 `SUnreclaim`。slab 涨看 `slabinfo` 找缓存，用 `alloc_traces` 找分配者；整页涨开 `page_owner`。能复现时用 kmemleak 确认是不是泄漏，也可能是缓存只增不减。
</details>

---

## 16. 练习

1. `kmalloc(33)` 实际在哪个缓存？影子字节会是什么样（按 64 字节的对象写）？

<details><summary>答案</summary>

`kmalloc-64`。33 = 4×8+1，所以前 4 个影子字节 `00`，第 5 个 `01`，其余 3 个是 `fc`。
</details>

2. 结构体 `struct { char name[8]; u32 flags; }` 里往 `name` 写 10 个字节，KASAN 会报吗？

<details><summary>答案</summary>

不会。写进的是同一个对象的 `flags`，影子仍是「可访问」。UBSAN 的数组边界检查可能抓到（取决于写法，未在本环境验证），`FORTIFY_SOURCE` 能抓部分 `memcpy`。
</details>

3. 模块 `kfree()` 了链表节点，但节点里还挂着一个 `kstrdup` 出来的字符串。kmemleak 报几条、多大？

<details><summary>答案</summary>

每个节点的字符串一条，大小是 `kstrdup` 请求的长度；节点本身已释放，不报。
</details>

---

## 本章小结

- 内核内存错误和死锁，难在出事地点和出错地点分开；工具负责接回来。
- KASAN 用影子内存查每次访问，加隔离区抓释放后使用；贵，只用于测试。
- `slab_debug` 靠红区和毒值事后发现；KFENCE 抽样，可长期开在生产。
- kmemleak 从根做保守扫描，会漏也会误报；页分配不在它的视野里。
- 内存在涨：分清用户态和内核，再用 `slabinfo`、`alloc_traces`、`page_owner` 找分配者。
- lockdep 按锁类记状态和依赖，没撞上也能报；报一次就停。
- hung task 和 lockup 检测器是事后手段，KCSAN 查数据竞争。

上一章：[第 16 章](../ch16_reclaim_oom/README.md)　｜　下一章：[第 18 章](../ch18_process/README.md)
