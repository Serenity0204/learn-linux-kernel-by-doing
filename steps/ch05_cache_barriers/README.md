# 第 05 章　Cache、伪共享、内存屏障

> **这一章你会得到**：能算出一个地址落在缓存的哪一组；看着两个 CPU 的读写说出 MESI 状态；认得出伪共享并改掉它；知道代码为什么会「乱序」，会用 `smp_store_release()`／`smp_load_acquire()` 配对，会用 KCSAN 和内存模型检查自己的判断。  
> **内核源码**：`Documentation/memory-barriers.txt`、`tools/memory-model/`、`include/linux/cache.h`、`include/asm-generic/barrier.h`、`arch/{arm64,x86}/include/asm/barrier.h`、`Documentation/kernel-hacking/false-sharing.rst`  
> **Labs**：[Lab 05/1　测出伪共享](labs/lab1_false_sharing/README.md)、[Lab 05/2　无锁环形队列少了屏障](labs/lab2_ring_barrier/README.md)

---

## 1. 为什么需要关心缓存和内存顺序？

两个现象，都不会让编译器报错。

**现象一：加了一个核，反而变慢。** 两个线程各数各的计数器，没有锁，没有共享变量，每次加一却从约 5 ns 变成十几到四十几 ns。原因是两个计数器碰巧挨在一起，落在同一个缓存行里。

**现象二：「不可能」的结果。** 生产者先写数据、再写「写好了」的标志；消费者看到标志之后去读数据，读到的却是旧值。代码顺序没错，在 x86 上跑一亿次也没错，换到 ARM64 板子上偶尔出一次。

两件事的根源是同一个：CPU 看到的内存不是你想象的那一块「大数组」。每个核有自己的缓存，缓存之间要靠消息保持一致；为了不等这些消息，CPU 还会把写排队、把读提前。本章先讲缓存（第 3 到 6 节），再讲顺序（第 7 到 9 节）。

---

## 2. 类比：两个抄写员和一个档案柜

![两个抄写员，一个档案柜](images/ch05_desk.svg)

两个抄写员共用一个档案柜。走到柜子那里很慢，所以每人把常用的页复印一份放在桌上。规矩是：改某一页之前，先让别人桌上的那一页作废。改完的内容先记在便签条上，有空再誊到复印件上；收到「某页作废」的通知，也先扔进来件筐，有空再处理。

| 办公室里的东西 | 计算机里的东西 |
|---|---|
| 抄写员 | CPU 核 |
| 档案柜 | 内存（以及各核共享的末级缓存） |
| 一张复印页 | 缓存行（cache line），常见 64 字节 |
| 「改之前先让别人作废」 | 缓存一致性协议，如 MESI |
| 便签条 | store buffer |
| 来件筐 | invalidate queue |
| 「便签条上的都誊完了再继续」 | 内存屏障（memory barrier） |

复印件和作废规矩保证：**对同一页，大家最终看到一样的内容。** 便签条和来件筐让另一件事没有保证：**两个不同页上的改动，别人按什么顺序看到。**

---

## 3. 缓存：行、组、路

### 3.1 为什么按行

程序访问内存有两个习惯：刚用过的很快又会用（时间局部性），用了某个地址后多半会用旁边的（空间局部性）。所以缓存不按字节存，而是一次搬一整行。x86-64 和常见的 ARM64 核都是 64 字节；也有 128 字节的实现，写可移植代码时用内核的宏，不要写死。

### 3.2 一个地址放到哪

缓存不能让任意一行放在任意位置，那样查找时要比较几千个标记（tag）。做法是先用地址中间几位选出一**组（set）**，再在这一组的几个**路（way）**里同时比较 tag。

![地址怎样找到缓存行](images/ch05_line.svg)

手算本书实验机的 L1 数据缓存：48 KiB、12 路、行长 64 字节。

```text
行数   = 48 * 1024 / 64 = 768
组数   = 768 / 12       = 64
偏移位 = log2(64)       = 6    (bit 5..0)
组号位 = log2(64)       = 6    (bit 11..6)
tag    = the remaining high bits
```

由此也能看出一个坑：相距 4 KiB 整数倍的地址组号相同，同时用超过 12 个这样的地址，它们会互相挤出去，尽管缓存整体还很空。这叫冲突缺失（conflict miss）。

### 3.3 VIPT 和 PIPT

选组用虚拟地址还是物理地址？用虚拟地址可以和 TLB 查询同时进行，省时间（VIPT：virtually indexed, physically tagged）；用物理地址最省心（PIPT）。VIPT 的麻烦是别名：同一物理页映射在两个虚拟地址上，可能落进不同的组，出现两份副本。上面的例子里组号和偏移一共 12 位，都在 4 KiB 页内偏移里，虚拟地址和物理地址这 12 位相同，所以没有别名。AArch64 上内核按数据缓存行为等同 PIPT 来写；指令缓存允许别名（`arch/arm64/include/asm/cache.h` 的注释）。

### 3.4 写回与包含

- **写回（write-back）**：写命中时只改缓存，行被标记为「脏」，等到被换出或别人要时才写下去。普通内存基本都用它。另一种是写直达（write-through），每次都写到下一级。
- **包含（inclusive）与否**：有的设计里末级缓存一定包含各核 L1、L2 里的行，查一致性方便，但末级换出一行时上层也得丢掉；有的不包含，容量不重复计算。这由具体芯片决定，驱动代码不应当依赖。

缓存怎么分级，在 Linux 上可以直接看，见第 11 节。

---

## 4. 一致性与 MESI

多个核各有副本，硬件必须保证：同一个地址的写，所有核看到的先后顺序一致，并且最终都看得到。最基本的协议给每一行记四种状态：

| 状态 | 意思 | 本核读 | 本核写 |
|---|---|---|---|
| **M**odified 已修改 | 只有我有，和内存不一样 | 直接读 | 直接写 |
| **E**xclusive 独占 | 只有我有，和内存一样 | 直接读 | 直接写，变 M |
| **S**hared 共享 | 可能别人也有 | 直接读 | 先让别人作废，再变 M |
| **I**nvalid 无效 | 没有 | 发读请求 | 发「读并独占」请求 |

走一遍两个 CPU 读写同一个变量 x：

![同一行在两个 CPU 上的状态变化](images/ch05_mesi.svg)

两个要点。第一，**写之前必须独占整行**，不管你只改其中 1 个字节。第二，别人手里是 M 时，你读一次就要从它那里把数据要过来。

实际芯片用的多是变种：多一个 O（脏数据可以共享）或 F（指定谁来应答），状态记法不同，上面两点不变。怎样知道「谁手里有这一行」也有两类做法：**监听（snooping）**，请求广播给所有核，各自检查自己的缓存；**目录（directory）**，在某处记着每一行的持有者，只通知相关的核。核多了以后广播太贵，多用目录或带过滤器的监听。

一行在两个核之间来回搬，叫**缓存行颠簸（cache line bouncing）**。一次搬运通常是几十纳秒量级，跨插槽可能上百纳秒；L1 命中只要 1 ns 左右（这是给你建立直觉的经验数量级，随芯片变化很大，不是规格值，自己机器上的数用 Lab 05/1 量）。[第 20 章](../ch20_spinlock/README.md)里自旋锁的几次改进，主要就是在减少这种搬运；[第 03 章](../ch03_arm64_asm/README.md)的 `ldxr`/`stxr` 和 LSE 原子指令，也都要先把那一行弄到手。

---

## 5. 伪共享

两个 CPU 改的是**不同**变量，但它们在同一行，硬件只认行，于是行照样来回搬。这叫**伪共享（false sharing）**。读写组合里只要有一方在写就会发生：

| 一方 | 另一方 | 结果 |
|---|---|---|
| 写 a | 写 b（同行） | 两边都变慢 |
| 只读 a | 写 b（同行） | **读的一方也变慢**，尽管 a 从没变过 |
| 只读 a | 只读 b | 没事，大家都是 S |

[Lab 05/1](labs/lab1_false_sharing/README.md) 在主机上测前两种（模拟器没有缓存，所以不在虚拟机里做）。

内核的对策是控制结构体布局。`include/linux/cache.h` 给了对齐到缓存行的写法，6.18 的 `include/linux/netdevice.h` 里就有一个直白的例子：两个 NUMA 节点各记各的丢包数。

```c
struct numa_drop_counters {
	atomic_t	drops0 ____cacheline_aligned_in_smp;
	atomic_t	drops1 ____cacheline_aligned_in_smp;
};
```

`____cacheline_aligned_in_smp` 在单处理器内核上什么也不做，因为没有第二个核来抢。其他常见手法：

- `CACHELINE_PADDING(_pad1_)`：在结构体中间塞一段填充。`struct zone` 用它把页分配器频繁写的 `free_area` 和前面几乎只读的字段隔开（`include/linux/mmzone.h`）。
- `__cacheline_group_begin()/__cacheline_group_end()`：`struct net_device`、`struct sock` 按「发送路径只读」「接收路径只读」「常写」分组，再在构建时检查分组没被打乱。
- `alloc_percpu()`／`DEFINE_PER_CPU()`：干脆每个 CPU 一份，读总数时再加起来。
- `kmem_cache_create()` 的 `SLAB_HWCACHE_ALIGN`（[第 13 章](../ch13_slab_vmalloc/README.md)）。

对齐不是越多越好：每个字段占一行，结构体变大，缓存能装下的对象变少。**先测量，再隔开**。`Documentation/kernel-hacking/false-sharing.rst` 讲怎样用 `perf c2c` 找热点行（本章未在本环境验证 `perf c2c`）。

---

## 6. 设备不参加一致性时

MESI 只在参加协议的部件之间成立。很多 ARM SoC 上的 DMA 主设备不参加（non-coherent DMA）：CPU 写的数据还以 M 状态留在缓存里，设备从内存读到旧值；设备写进内存的数据，CPU 从缓存里读到旧副本。

所以驱动用 DMA API：`dma_map_single()` 和 `dma_sync_single_for_cpu()/for_device()` 在需要时清理或作废缓存；`dma_alloc_coherent()` 给一块不需要手工同步的内存。缓存维护按整行进行，因此 DMA 缓冲区不能和别的数据共用一行，否则作废时会丢掉邻居的改动；arm64 把 `ARCH_DMA_MINALIGN` 定成 128。细节和实验在[第 11 章](../ch11_pci_dma/README.md)。

---

## 7. 为什么会乱序

### 7.1 两个「先放着」

写一个不在自己手里的行，要等别人回应「已作废」。CPU 不等：把写放进 **store buffer**，继续往下执行。自己随后的读能看到 buffer 里的值，别人看不到。

收到作废请求时，立刻处理会耽误自己手头的事，于是先回应「收到」，把请求放进 **invalidate queue**，稍后才真正丢掉旧行。在那之前，自己还可能读到旧副本。

这两样是解释重排的经典模型。真实的核还会乱序发射、猜测执行读指令，效果类似。经典例子叫 SB（store buffering）：

![两边都读到 0](images/ch05_storebuf.svg)

另外，**编译器**同样会重排、合并、省掉内存访问，这在任何架构上都要防。

### 7.2 四个经典测试

用两三行代码问硬件「这种结果可能吗」，叫 litmus test。x、y 初值为 0，`r` 是寄存器：

| 名字 | CPU0 | CPU1（CPU2、CPU3） | 问：能否出现 | x86-64 | ARM64 |
|---|---|---|---|---|---|
| MP 传消息 | `x=1; y=1` | `r0=y; r1=x` | `r0=1, r1=0` | 否 | **能** |
| SB | `x=1; r0=y` | `y=1; r1=x` | `r0=0, r1=0` | **能** | **能** |
| LB | `r0=x; y=1` | `r1=y; x=1` | `r0=1, r1=1` | 否 | **能** |
| IRIW | `x=1`（CPU2：`y=1`） | 一个先读 x 后读 y，另一个反过来 | 两个读者看到相反的写入顺序 | 否 | **能** |

这张表是用 `herd7` 7.58 自带的 x86 和 AArch64 硬件模型算出来的：它穷举模型允许的全部执行，不是在芯片上跑。

x86-64 的模型叫 **TSO**（total store order）：除了「读可以越过自己先前的写」之外，保持程序顺序。ARM64 是**弱内存模型**：不相关的地址之间，四种组合都可以重排。所以在 x86 上测了一万遍没问题的无锁代码，换到 ARM64 可能出错。

ARM64 有一条重要保证：一个写一旦被**别的**核看到，就被所有别的核看到（other-multicopy atomicity）。所以 IRIW 的两个读者只要保证自己那两次读不乱序（比如第二次读的地址依赖第一次读的结果），就不会看到相反的顺序。

内核代码要在所有架构上都对，所以它有自己的模型（LKMM，`tools/memory-model/`），它只承诺所有受支持架构都能兑现的顺序，某一种硬件实际保证的往往更多。写代码按 LKMM 推理，不按手头的芯片推理。

---

## 8. 屏障指令和内核 API

### 8.1 ARM64 的指令

| 指令 | 作用 |
|---|---|
| `dmb` | 数据内存屏障：它前后的内存访问按指定类型和范围保持顺序 |
| `dsb` | 数据同步屏障：还要**等**前面的访问完成才执行后面的指令。改页表后的 TLB 维护要用它 |
| `isb` | 冲掉流水线：改了系统寄存器或代码之后，让后面的指令按新状态重新取 |
| `ldar` | load-acquire：读，且后面的访问不会提到它前面 |
| `stlr` | store-release：写，且前面的访问不会拖到它后面 |

`dmb ish` 里的后缀是范围和类型：`ish` 是同一内核域里的所有 CPU（inner shareable），`osh` 还包括外部设备这一层，类型里 `st` 表示只管写与写之间；`ld` 表示屏障**之前的读**排在屏障之后的读和写之前（所以它管的不只是读与读）。不写类型（`ish`）是读写全管。

### 8.2 内核接口

| 接口 | 保证（LKMM） | arm64 | x86-64 |
|---|---|---|---|
| `barrier()` | 只挡编译器 | 不生成指令 | 不生成指令 |
| `READ_ONCE`/`WRITE_ONCE` | 访问恰好一次、不拆不合并；不含 CPU 屏障 | `ldr`/`str` | `mov` |
| `smp_mb()` | 前后的读写全部有序 | `dmb ish` | 带 `lock` 前缀的加 0 |
| `smp_rmb()` | 读与读有序 | `dmb ishld` | 只挡编译器 |
| `smp_wmb()` | 写与写有序 | `dmb ishst` | 只挡编译器 |
| `smp_load_acquire()` | 这次读排在后面所有访问之前 | `ldar` | `mov`（加挡编译器） |
| `smp_store_release()` | 这次写排在前面所有访问之后 | `stlr` | `mov`（加挡编译器） |
| `mb()`/`wmb()` | 连设备访问也管 | `dsb sy`/`dsb st` | `mfence`/`sfence` |
| `dma_rmb()`/`dma_wmb()` | 和会做 DMA 的设备共享内存时的顺序 | `dmb oshld`/`dmb oshst` | 只挡编译器 |

几条用法：

- `smp_*` 只管 CPU 之间。和设备打交道用 `dma_*`（coherent 内存里的描述符）或 `wmb()` 一类。`writel()` 自带屏障：它会等本线程之前对内存的写完成；`writel_relaxed()` 不带。
- 原子操作的顺序要看种类（`Documentation/atomic_t.txt`）：有返回值的读改写（`atomic_inc_return`、`xchg`、`cmpxchg`）是全序的，但带条件的操作失败时不带顺序（比如没换成的 `cmpxchg`），`_relaxed` 等后缀版本也更弱；没有返回值的（`atomic_inc`、`set_bit`）**不带任何顺序**。需要时在旁边加 `smp_mb__before_atomic()`／`smp_mb__after_atomic()`。它们在 x86 上是空的，在 arm64 上是 `dmb ish`。
- 普通（不加标记的）访问和别的 CPU 的写同时发生，是数据竞争（data race）：编译器可以对它做任何优化。无锁代码里共享的下标、标志，用 `READ_ONCE`/`WRITE_ONCE` 或带顺序的版本。

---

## 9. 依赖与配对

### 9.1 三种依赖

有时不写屏障，指令之间的依赖关系就能保序。但保证很窄：

| 依赖 | 例子 | 能保证 | 不保证 |
|---|---|---|---|
| 地址依赖 | `p = READ_ONCE(gp); v = p->a;` | 读 `p->a` 在读 `gp` 之后 | 和其他无关访问的顺序 |
| 数据依赖 | `v = READ_ONCE(x); WRITE_ONCE(y, v);` | 写 `y` 在读 `x` 之后 | 同上 |
| 控制依赖 | `if (READ_ONCE(x)) WRITE_ONCE(y, 1);` | 条件里的读排在分支里的**写**之前 | 分支里的**读**不受约束；也不管 `if` 之后的代码 |

依赖很容易被编译器优化掉：如果它能推出 `v` 一定是某个常数，依赖就没了。地址依赖最常见的正当用途是 RCU，用 `rcu_dereference()`（[第 21 章](../ch21_mutex_rcu/README.md)）。控制依赖的经典用户是 perf 的环形缓冲区，`kernel/events/ring_buffer.c` 里有一段注释画出了整套配对。

### 9.2 屏障要成对

一边加屏障，另一边不加，等于没加。MP 模式的两种正确写法：

```c
/* producer */			/* consumer */
data = 42;			if (smp_load_acquire(&ready))
smp_store_release(&ready, 1);		use(data);

/* or */
WRITE_ONCE(data, 42);		if (READ_ONCE(ready)) {
smp_wmb();				smp_rmb();
WRITE_ONCE(ready, 1);			use(READ_ONCE(data));
				}
```

环形队列要**两对**：一对保护「数据写好了」，一对保护「槽位读完了」。

![环形队列的两对屏障](images/ch05_ring.svg)

生产者读 `tail` 之后只做写操作，而且写在 `if` 里面，控制依赖够用；改成 `smp_load_acquire()` 也对，更不容易被人改坏。写屏障时在注释里写明和谁配对，内核代码审查会要求这一点。

SB 模式在内核里也天天出现：睡眠方「写自己的状态为睡眠，再读条件」，唤醒方「写条件，再读对方状态」。两边都是先写后读，只有 `smp_mb()` 挡得住，所以 `set_current_state()` 里藏着一个，`wake_up()` 在真的唤醒了任务时也带一个（[第 08 章](../ch08_waiting/README.md)；`memory-barriers.txt` 的 SLEEP AND WAKE-UP FUNCTIONS）。

锁里已经有 acquire 和 release，用锁保护的数据不需要你另加屏障。**能用锁就用锁**，无锁代码只在量过性能之后写。

---

## 10. 版本差异

| 旧写法或旧说法 | 6.18 |
|---|---|
| `ACCESS_ONCE(x)` | 已删除，用 `READ_ONCE()`/`WRITE_ONCE()` |
| `smp_read_barrier_depends()`，「Alpha 之外不用管」 | 5.9 删除了这组接口；地址依赖由 `READ_ONCE()`、`rcu_dereference()` 隐含提供 |
| 无锁环用 `smp_wmb()`／`smp_rmb()`／`smp_mb()` | 仍然有效，`lib/kfifo.c` 还在用 `smp_wmb()`（[第 02 章](../ch02_toolbox/README.md)讨论过）；新代码按 `circular-buffers.rst` 用 acquire/release |
| 「`volatile` 能解决多核可见性」 | 从来不能解决顺序问题，见 `Documentation/process/volatile-considered-harmful.rst` |
| 靠测试证明无锁代码正确 | 用 KCSAN 抓缺屏障，用 `tools/memory-model` 穷举推理 |

---

## 11. 跑起来

下面的命令在**主机**上执行（本书的实验机：KVM 虚拟机里的 4 个 vCPU，Intel x86-64）。

看缓存的几何参数：

```bash
cd /sys/devices/system/cpu/cpu0/cache
for i in index*; do echo "$(cat $i/level) $(cat $i/type) $(cat $i/size) line=$(cat $i/coherency_line_size) ways=$(cat $i/ways_of_associativity) sets=$(cat $i/number_of_sets)"; done
```

```text
1 Data 48K line=64 ways=12 sets=64
1 Instruction 64K line=64 ways=16 sets=64
2 Unified 2048K line=64 ways=16 sets=2048
3 Unified 516096K line=64 ways=16 sets=516096
```

虚拟机里看到的末级缓存数字由虚拟化层给出，不一定是真实硬件，这里的 504 MiB 就不可信。

亲眼看 SB 重排。`demo/user/sb.c` 让两个线程同时做「先写自己的，再读对方的」，重复一百万次：

```bash
cd steps/ch05_cache_barriers/demo/user
gcc -O2 -pthread -o /tmp/sb sb.c && /tmp/sb && /tmp/sb mb
```

```text
no barrier: r0 == r1 == 0 in 906 of 1000000 rounds
with mb: r0 == r1 == 0 in 0 of 1000000 rounds
```

第一行的次数每次差别很大（本机跑过 0、1、几百次），取决于两个线程对得多齐。出现过一次就说明重排存在；一次没出现不说明它不存在。第二行加了全屏障，应当总是 0。需要两个 CPU。

反过来，**ARM64 的弱顺序在本书的虚拟机里看不到**：QEMU 在 x86 主机上用软件翻译（TCG）执行 ARM64 指令，实际的内存顺序是主机 x86 给的。所以缺屏障的代码在里面「怎么跑都对」，要靠 Lab 05/2 的工具来抓。

用内核的内存模型检查一个模式，需要 `herd7`。装法见 [Lab 05/2](labs/lab2_ring_barrier/README.md)，下面的 `$H` 是编好的 herdtools7 目录：

```bash
cd $LKD_WORK/linux/tools/memory-model
for t in MP+poonceonces MP+pooncerelease+poacquireonce; do
	herd7 -set-libdir $H/herd/libdir -conf linux-kernel.cfg litmus-tests/$t.litmus | grep Observation
done
```

```text
Observation MP+poonceonces Sometimes 1 3
Observation MP+pooncerelease+poacquireonce Never 0 3
```

`Sometimes` 表示坏结果可能出现，`Never` 表示模型保证不会。文件名里 `once` 是 `READ_ONCE`/`WRITE_ONCE`，`release`、`acquire` 如其名。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 每个 CPU 的计数器放在一个数组里：`u64 hits[NR_CPUS]` | 8 个 CPU 挤一行，颠簸 | `DEFINE_PER_CPU` |
| 热点计数器和只读配置字段挨着 | 读配置的 CPU 全被拖慢 | 分组，隔到不同的行 |
| 用 `volatile` 或 `READ_ONCE` 当屏障 | 只约束编译器和这一次访问，CPU 照样重排别的 | acquire/release 或 `smp_*mb()` |
| 只在写的一边加 `smp_wmb()` | 读的一边照样乱序 | 成对：`smp_rmb()` 或 acquire |
| 用 `smp_rmb()` 保护「先读数据，后写下标」 | `rmb` 只管读与读 | `smp_store_release()` 或 `smp_mb()` |
| `set_bit()` 之后当作别人已按序看到 | 不带顺序 | 前后加 `smp_mb__*_atomic()`，或用带返回值的版本 |
| 写完 DMA 描述符用 `smp_wmb()` 交给设备 | 单处理器内核上它只剩 `barrier()`，范围也不含设备 | `dma_wmb()`；敲门铃用 `writel()` |
| 在 x86 上压测通过就认为无锁代码没问题 | ARM64 上偶发数据错乱 | 按 LKMM 推理，开 KCSAN |

---

## 13. Labs

| Lab | 内容 | 在哪里跑 |
|---|---|---|
| [Lab 05/1　测出伪共享](labs/lab1_false_sharing/README.md) | 相邻与分开的计数器、缓存行大小、缓存层级 | 主机 |
| [Lab 05/2　无锁环形队列少了屏障](labs/lab2_ring_barrier/README.md) | 用 KCSAN 弱内存模式找到缺的屏障，再用 litmus 验证 | 虚拟机（`kcsan` 内核） |

<!-- labs -->

相关的练习：[Lab 14/2](../ch14_vma_mmap/README.md) 在内核和用户态之间共享一个环，用的就是这里的 acquire/release；[Lab 20/3](../ch20_spinlock/README.md) 讲 KCSAN 抓普通数据竞争。

---

## 14. 面试常见问题

<details><summary>什么是伪共享？怎么发现、怎么解决？</summary>

不同 CPU 访问不同变量，但它们在同一缓存行，且至少一方在写；一致性协议按行工作，行在核间来回搬。症状是加核不加速，甚至更慢。用 `perf c2c` 找热点行，再看结构体布局（`pahole`）。解决办法：按读写特征分组并按缓存行对齐，或改成 per-CPU 变量。代价是结构体变大。
</details>

<details><summary>有了缓存一致性，为什么还需要内存屏障？</summary>

一致性只保证同一地址的写最终被大家按同一顺序看到。它不管不同地址之间谁先谁后。store buffer、invalidate queue、乱序和猜测执行，以及编译器优化，都能改变别的 CPU 观察到的顺序。屏障就是对这些顺序的要求。
</details>

<details><summary>x86 和 ARM64 的内存模型有什么区别？</summary>

x86 是 TSO：只允许后面的读越过前面写到别处的写。ARM64 是弱模型：读读、读写、写读、写写都可能重排。所以 x86 上 `smp_wmb()`、`smp_rmb()` 只需挡编译器，ARM64 上要发 `dmb`。可移植的内核代码按 LKMM 写。
</details>

<details><summary>acquire/release 和 smp_mb() 有什么区别？什么时候非用 smp_mb() 不可？</summary>

acquire 和 release 是单向的：release 不让前面的访问越过自己往后，acquire 不让后面的越过自己往前。所以「先 release 写 x，再 acquire 读 y」这两步之间仍可重排。SB 模式（两边都先写后读，睡眠与唤醒就是）需要两边各一个 `smp_mb()`。
</details>

<details><summary>READ_ONCE/WRITE_ONCE 解决什么问题？</summary>

阻止编译器对这次访问做合并、拆分、重复读取或省略，例如把循环里的读提到循环外。它们不生成屏障指令，不对其他地址排序。它们也让并发访问成为「标记过的」访问，KCSAN 不把标记访问之间的并发当数据竞争。
</details>

<details><summary>非一致性 DMA 下，为什么缓冲区要按缓存行对齐？</summary>

缓存的清理和作废以整行为单位。如果缓冲区和别的变量共用一行，CPU 改了那个变量、行变脏，写回时可能覆盖设备刚写入的数据；反过来，作废这一行会丢掉变量的新值。
</details>

---

## 15. 练习

1. 某缓存 32 KiB、4 路、行长 64 字节。多少组？组号用地址的哪几位？用虚拟地址选组会有别名问题吗（页 4 KiB）？

<details><summary>答案</summary>

32768 / 64 / 4 = 128 组；偏移 6 位，组号 7 位，即 bit 12..6。bit 12 超出了页内偏移，虚拟地址和物理地址可能不同，VIPT 会有别名，需要硬件或操作系统处理。
</details>

2. CPU0 依次执行「读 a、写 a」，之后 CPU1「写 b」。a 和 b 在同一行，开始两边都是 I。写出每一步两边的状态。

<details><summary>答案</summary>

CPU0 读 a：E / I。CPU0 写 a：M / I。CPU1 写 b：CPU1 请求独占，CPU0 交出脏行后作废，结果 I / M。b 从没被 CPU0 碰过，行还是整个搬走了。
</details>

3. `P0: WRITE_ONCE(x, 1); smp_store_release(&y, 1);`　`P1: r0 = READ_ONCE(y); smp_rmb(); r1 = READ_ONCE(x);`　`r0=1, r1=0` 可能吗？把 `smp_rmb()` 删掉呢？

<details><summary>答案</summary>

不可能：release 让两个写有序，`smp_rmb()` 让两个读有序，两边成对。删掉 `smp_rmb()` 后可能：两个读之间没有任何约束（读到 `y` 的值并没有作为地址去读 `x`）。
</details>

4. 下面的代码想保证「看到 `flag` 之后再读 `data`」，错在哪？`if (READ_ONCE(flag)) r = READ_ONCE(data);`

<details><summary>答案</summary>

只有控制依赖，它能把条件里的读排在分支里的**写**之前，管不了分支里的读。用 `smp_load_acquire(&flag)`，或在两次读之间加 `smp_rmb()`；写的一边还要有配对的 release 或 `smp_wmb()`。
</details>

---

## 本章小结

- 缓存按行搬运；地址分成 tag、组号、行内偏移三段。
- 一致性协议（MESI 及变种）要求写之前独占整行，行在核间搬运很贵。
- 伪共享：不同变量同一行且有人写。靠结构体布局和 per-CPU 解决，先量再改。
- 一致性不等于顺序：store buffer、invalidate queue、乱序执行和编译器都会改变别人看到的顺序。
- x86 是 TSO，只有 SB 一类重排；ARM64 弱得多。内核代码按 LKMM 推理。
- 首选锁；无锁交接用 `smp_store_release()` 配 `smp_load_acquire()`，屏障永远成对。
- 依赖能保的顺序很窄；控制依赖只管后面的写。
- 虚拟机里看不到弱顺序，用 KCSAN 和 `herd7` 检查。

上一章：[第 04 章　异常、MMU、页表、TLB、线性映射](../ch04_mmu_exceptions/README.md)　｜　下一章：[第 06 章　内核模块与 Kbuild](../ch06_modules/README.md)
