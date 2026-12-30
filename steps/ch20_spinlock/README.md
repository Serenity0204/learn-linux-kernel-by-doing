# 第 20 章　原子操作与自旋锁：从 i++ 到 qspinlock

> **这一章你会得到**：知道 `i++` 为什么会丢更新；会用 `atomic_t` 和自旋锁；看懂内核自旋锁三十年的四次改进；能读 lockdep 报告。  
> **内核源码**：`include/linux/spinlock.h`、`include/asm-generic/{ticket_spinlock.h,qspinlock.h,qspinlock_types.h}`、`kernel/locking/{qspinlock.c,mcs_spinlock.h,osq_lock.c}`、`arch/arm64/include/asm/{atomic_ll_sc.h,atomic_lse.h}`  
> **Labs**：[Lab 20/1　自己写三代自旋锁](labs/lab1_mylock/README.md)、[Lab 20/2　让 lockdep 说出死锁](labs/lab2_lockdep/README.md)、[Lab 20/3　找出并修好四个 race](labs/lab3_races/README.md)

---

## 1. 为什么需要原子操作和锁？

你的驱动里有一个计数器，每收到一个包就 `packets++`。单独测试永远正确，上了多核板子，数字总是比实际少一点。

原因是 `packets++` 不是一步。编译器把它变成三条指令：

```
ldr	w0, [x1]	// read the variable into a register
add	w0, w0, #1	// add in the register
str	w0, [x1]	// write it back
```

两个 CPU 同时做这三步，可以这样交错（开始时 i = 5）：

![i++ 的交错](images/ch20_race.svg)

| 步 | CPU 0 | CPU 1 | 内存中的 i |
|---|---|---|---|
| 1 | 读到 5 | | 5 |
| 2 | | 读到 5 | 5 |
| 3 | 寄存器变 6 | | 5 |
| 4 | 写 6 | | 6 |
| 5 | | 寄存器变 6 | 6 |
| 6 | | 写 6 | **6**（应该是 7） |

这叫**竞争（race condition）**。访问共享数据、不能被别人插进来的那段代码叫**临界区（critical section）**。

内核里能「插进来」的不只是别的 CPU：

| 来源 | 单核上会发生吗 | 说明 |
|---|---|---|
| 其他 CPU | 否 | 多核上随时同时执行 |
| 硬中断 | 会 | 打断进程和软中断 |
| 软中断、tasklet、定时器回调 | 会 | 常在硬中断返回时运行，打断进程 |
| 抢占 | 会 | `CONFIG_PREEMPT` 下，内核代码走到一半可以换别的任务 |

写驱动时先问一句：**这份数据还有谁碰？** 保护的是数据，不是某段代码。

---

## 2. 类比：只有一个窗口的办事处

![一个窗口，四种等法](images/ch20_window.svg)

| 办事处里的东西 | 内核里的东西 |
|---|---|
| 办事窗口 | 临界区 |
| 正在办事的人 | 持锁的 CPU |
| 门口的人一直推门 | test-and-set 锁 |
| 取号机和叫号屏 | ticket 锁的 `next` 和 `owner` |
| 排队，只看前面那个人 | MCS 锁 |
| 门边的一个候补位 | qspinlock 的 pending 位 |
| 抬头看屏的动作 | 读锁所在的缓存行（cache line） |

和现实不同的是，等的人**不会坐下睡觉**，一直盯着。自旋锁（spinlock）就是「忙等的锁」。所以窗口里的事必须办得快。

---

## 3. 原子变量 atomic_t

只保护一个整数时，不需要锁。`atomic_t` 是一个套了结构体的 `int`，套一层是为了让你没法不小心写 `v++`。

| 一族 | 例子 | 返回 | 顺序保证 |
|---|---|---|---|
| 只读、只写 | `atomic_read`、`atomic_set` | 值／无 | 无 |
| 读改写，不返回值 | `atomic_inc`、`atomic_add`、`atomic_or` | 无 | 无 |
| 返回新值 | `atomic_inc_return`、`atomic_dec_and_test` | 新值／是否为 0 | 全序 |
| 返回旧值 | `atomic_fetch_add`、`atomic_xchg` | 旧值 | 全序 |
| 比较并交换 | `atomic_cmpxchg`、`atomic_try_cmpxchg` | 旧值／是否成功 | 成功时全序 |

规则来自 `Documentation/atomic_t.txt`。两个常见误会：

- `atomic_set(&v, atomic_read(&v) + 1)` **不是**原子的，中间照样能插进人。
- 引用计数不要用裸 `atomic_t`，用 `refcount_t` 或 `kref`，它们能发现溢出和释放后再加。

### 3.1 cmpxchg：自己拼出任何原子操作

`atomic_try_cmpxchg(v, &old, new)` 的意思是：如果 `*v` 还等于 `old`，写入 `new` 并返回 true；否则把现在的值放进 `old`，返回 false。「原子地加一，但最大到 10」这样写：

```c
int old = atomic_read(&v);

do {
	if (old >= 10)
		break;
} while (!atomic_try_cmpxchg(&v, &old, old + 1));
```

手算一遍：CPU0、CPU1 都读到 `old = 8`。CPU0 先换成功（8→9）。CPU1 比较时发现是 9 不是 8，失败，`old` 被改成 9；再试一次，9→10。没有更新丢失，代价是 CPU1 多转了一圈。

### 3.2 ARM64 上是什么指令

ARM64 有两套做法：ARMv8.0 的一对**独占访问**指令，和 ARMv8.1 加的 LSE 指令。内核把两套都编进去。下面是 demo 模块里只做一次 `atomic_inc` 的函数 `add_atomic` 的真实反汇编（节选；指令和内联汇编的写法见[第 03 章](../ch03_arm64_asm/README.md)第 9 节）：

```
  10:	14000006 	b	28		// no LSE: go to the LL/SC code
  20:	b821001f 	stadd	w1, [x0]	// LSE: one instruction
  24:	d65f03c0 	ret
  ...
  34:	885f7c01 	ldxr	w1, [x0]	// load and mark the address
  38:	11000421 	add	w1, w1, #0x1
  3c:	88027c01 	stxr	w2, w1, [x0]	// store only if still marked
  40:	35ffffa2 	cbnz	w2, 34		// somebody else wrote: retry
```

`ldxr`/`stxr` 之间要是别的 CPU 写过这个地址，`stxr` 失败（w2 非 0），从头再来。

**LSE** 指令（`stadd`、`ldadd`、`cas`、`swp`）一条完成读改写，竞争激烈时更好。内核开机和装模块时检测 CPU，有 LSE 就把开头那条 `b` 改成 `nop`（`arch/arm64/include/asm/lse.h`，过程见第 03 章 9.2 节）。QEMU 默认给本教程的 CPU 是 `cortex-a72`，没有 LSE（`/proc/cpuinfo` 的 `Features` 里没有 `atomics`），所以实验里跑的是 `ldxr`/`stxr` 那一套。

### 3.3 顺序：锁为什么要 acquire 和 release

CPU 和编译器可以打乱不相关的内存访问。锁必须保证临界区里的读写不「漏」到锁外面：

- 拿锁用 **acquire**：后面的访问不能提到它前面。
- 放锁用 **release**：前面的访问不能拖到它后面。

这样，下一个持锁者一定能看到上一个写的全部内容。`atomic_inc` 不带任何顺序保证，拿它当「数据准备好了」的标志是错的。细节见[第 05 章](../ch05_cache_barriers/README.md)。

---

## 4. 自旋锁的四代

原子变量管一个整数。临界区是一组动作（摘下链表节点、改计数、挂到别处）时，需要锁。

### 4.1 test-and-set：谁手快谁进

```c
while (atomic_xchg_acquire(&lock, 1))	/* old value 1: taken */
	cpu_relax();
/* critical section */
atomic_set_release(&lock, 0);
```

手算，三个 CPU：CPU0 换到旧值 0，进去了。CPU1、CPU2 反复换到 1。CPU0 放锁后，谁的下一次 `xchg` 先到谁赢。CPU2 等得再久也可能一直输，这叫**不公平**，严重时是**饿死（starvation）**。

代价：`xchg` 是写操作。每写一次，这个缓存行就要搬到自己手里，别人的副本作废。三个人一起写，缓存行在 CPU 之间来回搬，叫**缓存行颠簸（cache line bouncing）**，连持锁者放锁那一下都要抢。改进一步：先用普通读等它变 0，再去 `xchg`（test-and-test-and-set）。

### 4.2 ticket：取号

一个 32 位整数切两半：`next`（下一个发出的号）和 `owner`（现在叫到的号）。6.18 里通用实现还在（`include/asm-generic/ticket_spinlock.h`，`ticket_spin_lock`）：

```c
u32 val = atomic_fetch_add(1<<16, &lock->val);	/* take a ticket */
u16 ticket = val >> 16;

if (ticket == (u16)val)		/* already our turn */
	return;
atomic_cond_read_acquire(&lock->val, ticket == (u16)VAL);
smp_mb();
```

放锁就是 `owner + 1`。手算：

| 事件 | next | owner | 谁在里面 | 谁在等（号） |
|---|---|---|---|---|
| 开始 | 0 | 0 | | |
| CPU0 来 | 1 | 0 | CPU0 | |
| CPU2 来 | 2 | 0 | CPU0 | CPU2(1) |
| CPU1 来 | 3 | 0 | CPU0 | CPU2(1)、CPU1(2) |
| CPU0 放 | 3 | 1 | CPU2 | CPU1(2) |
| CPU2 放 | 3 | 2 | CPU1 | |

公平了：先到先得。但所有等待者读的是同一个字。`owner` 一变，N 个等待者的缓存行全部作废、全部重读，其中 N−1 个读完发现没轮到自己。

### 4.3 MCS：每人盯自己的节点

每个等待者准备一个节点，锁本身只是「队尾指针」（`kernel/locking/mcs_spinlock.h`，有删节）：

```c
node->locked = 0;
node->next   = NULL;
prev = xchg(lock, node);		/* I am the tail now */
if (likely(prev == NULL))
	return;				/* queue was empty */
WRITE_ONCE(prev->next, node);		/* tell the one ahead */
arch_mcs_spin_lock_contended(&node->locked);	/* spin on my own */
```

放锁时，有 `next` 就写 `next->locked = 1`；没有就用 `cmpxchg` 把队尾从自己改回 `NULL`。`cmpxchg` 失败说明有人刚换走队尾、还没来得及挂上来，等他挂好再交给他。

手算：CPU0、CPU1、CPU2 依次到达。

| 事件 | 队尾 | 链 | 各自盯着 |
|---|---|---|---|
| CPU0 来 | n0 | | CPU0 直接进入 |
| CPU1 来 | n1 | n0→n1 | CPU1 盯 `n1.locked` |
| CPU2 来 | n2 | n0→n1→n2 | CPU2 盯 `n2.locked` |
| CPU0 放 | n2 | | 只写 `n1.locked`，CPU2 完全没感觉 |

![交接时惊动几个 CPU](images/ch20_bounce.svg)

代价从「N 个缓存行副本作废」变成「1 个」。缺点：锁结构里要放指针，节点要另外准备；而内核里成千上万的结构体嵌着自旋锁，希望它只占 4 字节。MCS 的变体 **OSQ**（`kernel/locking/osq_lock.c`）用在 mutex 和读写信号量的「睡前先自旋一会儿」里。

### 4.4 qspinlock：4 字节的 MCS

**qspinlock**（queued spinlock）把队尾压缩成「CPU 号 + 嵌套层」，塞进 4 字节。它在 4.2 进入主线，arm64 从 4.19 起使用，6.18 仍是。

![qspinlock 的三个时刻](images/ch20_word.svg)

| 位 | 域 | 含义 |
|---|---|---|
| 0–7 | locked | 1：有人持有 |
| 8–15 | pending | 1：有一个「头号候补」 |
| 16–17 | tail_idx | 队尾用的是那个 CPU 的第几个节点 |
| 18–31 | tail_cpu | 队尾 CPU 号 + 1（0 表示没有队） |

快速路径只有一次比较交换（`include/asm-generic/qspinlock.h`）：

```c
static __always_inline void queued_spin_lock(struct qspinlock *lock)
{
	int val = 0;

	if (likely(atomic_try_cmpxchg_acquire(&lock->val, &val, _Q_LOCKED_VAL)))
		return;

	queued_spin_lock_slowpath(lock, val);
}

static __always_inline void queued_spin_unlock(struct qspinlock *lock)
{
	smp_store_release(&lock->locked, 0);
}
```

慢速路径（`kernel/locking/qspinlock.c`）按人数分三种。下面的三元组是（tail, pending, locked）：

1. **只有 CPU0**：(0,0,0) → (0,0,1)。慢速路径根本不进。
2. **CPU1 也来**：没有队、没有候补，它置 pending，(0,1,1)，然后只等 locked 字节变 0。CPU0 放锁后 (0,1,0)，CPU1 一步改成 (0,0,1)。不碰任何节点。
3. **CPU2 也来**：pending 已被占，它拿出自己的 per-CPU 节点，用 `xchg_tail` 把队尾换成自己：(CPU2,1,1)。它是队头，等 pending 和 locked **都**变 0。CPU0 放锁、CPU1 接手再放锁后，CPU2 拿锁并清掉队尾：(0,0,1)。

再来 CPU3：它排在 CPU2 后面，只盯自己节点的 `locked`，和 MCS 一样。CPU2 拿到锁时顺手把「队头」身份交给它。所以无论多少人等，盯着锁这个字的最多两个：候补和队头。

每个 CPU 备了 4 个节点（`_Q_MAX_NODES`），因为拿锁拿到一半可能被软中断、硬中断、NMI 打断，它们也要拿别的锁。

**公平锁在虚拟机里的坑**。公平锁要求「轮到谁就是谁」。如果那个虚拟 CPU 刚好被宿主机换下去，后面所有人一起干等。跑 Lab 20/1 时在一台忙碌的宿主机上实测（4 个虚拟 CPU，每线程 1 万次）：

```
lock     threads  counter expected     ms   streak
tas            4    40000    40000    171     5326
ticket         4    40000    40000   5643       39
mcs            4    40000    40000   8677      612
```

不公平的 tas 快几十倍（谁正在运行谁拿，看 `streak`：同一个 CPU 连续拿了几千次）。宿主机空闲时三者都在 100 ms 左右。绝对数字没有意义，结论是：没有一种锁在任何环境都最好。

---

## 5. 正确使用自旋锁

```c
static DEFINE_SPINLOCK(lock);		/* or spin_lock_init(&dev->lock) */

spin_lock(&lock);
/* touch the shared data */
spin_unlock(&lock);
```

`spin_lock` 做两件事：关抢占，拿锁（`include/linux/spinlock_api_smp.h`，`__raw_spin_lock`）。关抢占是因为持锁者一旦被换下，别人只能空转；如果换上来的任务也要这把锁，单核上就永远等下去。

### 5.1 选哪个变体

关抢占挡不住中断。假设进程持锁时，本 CPU 来了一个中断，中断处理函数也要这把锁：它等持锁者，持锁者被它压在下面，**死锁**。

| 除了你，还有谁碰这份数据 | 进程上下文里用 | 做了什么 |
|---|---|---|
| 只有进程、内核线程、workqueue | `spin_lock` | 关抢占 |
| 还有软中断、tasklet、定时器回调 | `spin_lock_bh` | 再挡住本 CPU 的下半部 |
| 还有硬中断处理函数 | `spin_lock_irqsave` | 再关本 CPU 中断，保存原状态 |

只需要关**本** CPU：别的 CPU 上的中断转几圈，持锁者还在运行，很快就放。`spin_lock_irq` 在解锁时无条件开中断，只有确定进来时中断是开着的才能用；不确定就用 `irqsave`。在中断处理函数内部，若没有更高级别的上下文碰这份数据，用 `spin_lock` 即可。

### 5.2 拿着自旋锁不能睡

睡眠会切换任务，而锁还在你手里，等锁的 CPU 要一直转。常见的「会睡」：

| 会睡 | 换成 |
|---|---|
| `kmalloc(..., GFP_KERNEL)` | 锁外先分配；实在不行 `GFP_ATOMIC`（会失败，要处理） |
| `copy_to_user`、`copy_from_user` | 锁内拷到内核缓冲区，锁外再拷给用户 |
| `mutex_lock`、`msleep`、`wait_event` | 重新设计，或整段改用 mutex |

临界区要短：只放必须原子的几步，不打印大段日志，不 `udelay` 等硬件几毫秒。

### 5.3 spinlock、raw_spinlock、mutex

| 锁 | 等的时候 | 能在硬中断里用 | 开了 PREEMPT_RT 以后 |
|---|---|---|---|
| `raw_spinlock_t` | 自旋 | 能 | 还是自旋 |
| `spinlock_t` | 自旋 | 能 | 变成可睡眠的锁（基于 rtmutex） |
| `mutex` | 睡眠 | 不能 | 睡眠 |

**PREEMPT_RT** 是实时内核配置，6.18 主线自带。它让大部分中断处理跑在线程里，`spinlock_t` 的临界区可以被抢占。驱动照常用 `spinlock_t`；只有调度器、中断控制器这类最底层代码才用 `raw_spinlock_t`。一个例外：在 RT 上不会被线程化的硬中断处理函数（例如自己写了硬部分、又带 `IRQF_ONESHOT`）里只能用 `raw_spinlock_t`，见[第 22 章](../ch22_interrupts/README.md)。

自旋锁还是 mutex？临界区只有几十条指令、或在中断里：自旋锁。临界区里要睡、或很长：mutex（[第 21 章](../ch21_mutex_rcu/README.md)）。

---

## 6. 死锁与 lockdep

三种最常见的死锁：

- **递归**：同一把锁拿两次。自旋锁和 mutex 都不能递归。
- **中断对进程**：上一节的情形。
- **AB-BA**：一条路径先 A 后 B，另一条先 B 后 A。

![AB-BA 与依赖图](images/ch20_abba.svg)

这些都靠时机，测试很难撞上。**lockdep**（`CONFIG_PROVE_LOCKING`）换了个思路：不等死锁发生，而是记录规矩。

- 它按**锁类（lock class）**记账。一个 `DEFINE_SPINLOCK`，或一处 `spin_lock_init()`，就是一个类。一万个设备结构体里的同一把锁算同一类。
- 每当「拿着 A 又拿 B」，记一条边 A→B。新边让图里出现环，就报警。
- 它还记每个类在什么上下文里用过：软中断里拿过，又在开着软中断时拿过，就报警。

所以两条路径只要**先后各走一次**就够了。下面是 Lab 20/2 第 2 个场景的真实报告（有删节）：

```
WARNING: possible circular locking dependency detected
complete/66 is trying to acquire lock:
ffff80007afe2138 (free_lock){+.+.}-{3:3}, at: job_complete+0x34/0x60 [deadlocks]

but task is already holding lock:
ffff80007afe2198 (busy_lock){+.+.}-{3:3}, at: job_complete+0x2c/0x60 [deadlocks]

which lock already depends on the new lock.

the existing dependency chain (in reverse order) is:

-> #1 (busy_lock){+.+.}-{3:3}:
       _raw_spin_lock+0xac/0xe0
       job_submit+0x34/0x60 [deadlocks]
...
 Possible unsafe locking scenario:

       CPU0                    CPU1
       ----                    ----
  lock(busy_lock);
                               lock(free_lock);
                               lock(busy_lock);
  lock(free_lock);

 *** DEADLOCK ***
```

逐段读：

| 报告里的行 | 意思 |
|---|---|
| 第一行 | 哪一类问题 |
| `complete/66 is trying to acquire` | 进程名/PID，正要拿 `free_lock`，在 `job_complete` 里偏移 0x34 处 |
| `already holding` | 手里已经有 `busy_lock`。新边是 busy→free |
| `{+.+.}-{3:3}` | 用过的上下文记号和等待类型，这里可以先略过 |
| `dependency chain` | 以前记下的反向边：`job_submit` 里拿着 `free_lock` 拿了 `busy_lock` |
| `Possible unsafe locking scenario` | lockdep 替你画好的交错时间线 |

读法固定：先看类型，再找两个锁名和两个「函数+偏移」，最后决定哪条路径改顺序。lockdep 报过第一次就自己关掉，修好后要**重启**再查下一个。它很慢，只在调试内核上开。

lockdep 只检查锁的用法，没加锁的共享数据它看不见。另一个工具 **KCSAN**（Kernel Concurrency Sanitizer，`CONFIG_KCSAN`）抽样观察内存访问，抓两个上下文同时碰同一地址、至少一个在写的情况（data race）。它也有盲区：每次访问都是原子的、只是几步拼错了顺序，它不报。所以最后还得靠读代码：列出每份数据被谁、在什么上下文访问。[Lab 20/3](labs/lab3_races/README.md) 练的就是这个方法。

---

## 7. 版本差异

| 旧写法或旧说法 | 6.18 |
|---|---|
| spinlock 是简单整数（2.6.25 前），或 ticket 锁 | arm64、x86 是 qspinlock；ticket 实现留给别的架构 |
| PREEMPT_RT 要打外部补丁 | 已在主线 |
| `del_timer_sync()` | `timer_delete_sync()` |
| `hrtimer_init()` 后手工设 `.function` | `hrtimer_setup()` |
| 「要做死锁检查得开 `DEBUG_LOCKDEP`」 | 开 `PROVE_LOCKING`；`DEBUG_LOCKDEP` 是调试 lockdep 自己的 |

---

## 8. 跑起来

[`demo/count.c`](demo/count.c)：每个 CPU 一个内核线程，各加 100 万次，分别加到普通 `int`、`atomic_t`、自旋锁保护的 `int` 上。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/ch20 && cp -r steps/ch20_spinlock/demo /tmp/ch20
make -C $LKD_WORK/build-base M=/tmp/ch20 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
SMP=4 env/vm shell /tmp/ch20
```

在虚拟机的 `/mnt` 里：

```bash
insmod count.ko
dmesg | grep count:
```

```
count: 4 CPUs, 1000000 increments each
count: plain    expected 4000000  got 1487667  lost 2512333  137 ms
count: atomic_t expected 4000000  got 4000000  lost 0  591 ms
count: spinlock expected 4000000  got 4000000  lost 0  1565 ms
```

普通 `int` 丢了六成多。每次跑丢的数目不一样，碰巧一次不丢也可能（线程没有真正重叠）。时间是 QEMU 模拟出来的，只能比大小；宿主机忙时，自旋锁那一行可能慢十倍以上（4.4 节的原因）。

想知道一个内核线程持锁太久或死锁时的样子：不开 lockdep 时，递归加锁的 CPU 会一直在 `queued_spin_lock_slowpath` 里转，约 20 秒后内核打印 `rcu: INFO: rcu_preempt self-detected stall on CPU`。

---

## 9. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 共享的计数器直接 `++` | 多核上丢更新 | `atomic_inc` 或加锁 |
| 写加锁，读不加锁 | 读到改了一半的数据 | 读写两边都按同一规则 |
| 中断也用的锁，进程里用 `spin_lock` | 偶发死锁 | `spin_lock_irqsave` |
| 持锁 `kmalloc(GFP_KERNEL)`、`copy_to_user` | `sleeping function called from invalid context`，或卡死 | 挪到锁外 |
| `spin_lock_irqsave` 后用 `spin_unlock` | 中断一直关着 | 成对使用 |
| 出错分支直接 `return` | 锁永远不放 | `goto` 到解锁处 |
| 持锁调用又拿同一把锁的函数 | 自己等自己 | 拆出 `_locked` 版本，用 `lockdep_assert_held` 标明 |
| 用 `atomic_set` + `atomic_read` 拼「加一」 | 照样竞争 | 读改写操作或 `try_cmpxchg` |

---

## 10. Labs

| Lab | 内容 |
|---|---|
| [20/1](labs/lab1_mylock/README.md) | 自己写 test-and-set、ticket、MCS 和 trylock |
| [20/2](labs/lab2_lockdep/README.md) | 用 lockdep 找出并修好四种加锁错误 |
| [20/3](labs/lab3_races/README.md) | 没有提示地找出四种竞争，修好并证明 |

<!-- labs -->

---

## 11. 面试常见问题

<details><summary>自旋锁的临界区里为什么不能睡眠？</summary>

拿锁时关了抢占，睡眠会在原子上下文里调度，内核会报错。锁还没放，其他 CPU 一直空转；换上来的任务如果也要这把锁，可能永远拿不到。需要睡眠就用 mutex。

</details>

<details><summary>spin_lock_irqsave 为什么只关本 CPU 的中断就够了？</summary>

危险的是中断打断了本 CPU 的持锁者，它再也无法继续放锁。别的 CPU 上的中断抢同一把锁时，持锁者仍在运行，对方只是短暂自旋。`irqsave` 保存原来的中断状态，避免解锁时误开中断。

</details>

<details><summary>ticket 锁解决了什么，没解决什么？</summary>

解决了公平：按到达顺序拿锁。没解决缓存行颠簸：所有等待者读同一个字，每次放锁全部作废重读。MCS 让每人盯自己的节点来解决它。

</details>

<details><summary>qspinlock 为什么要有 pending 位？</summary>

只有两个 CPU 争用是很常见的情况。第二个人置 pending、直接盯锁字等待，不用碰 per-CPU 节点，少几次缓存访问。第三个人起才进 MCS 队列。

</details>

<details><summary>lockdep 为什么没死锁也能报死锁？</summary>

它按锁类记录「持有 A 时拿 B」的依赖边，并记录每个类在中断上下文里的用法。新的记录让依赖图出现环或出现矛盾就报告，不需要两条路径真的撞在一起。

</details>

---

## 12. 练习

1. ticket 锁的 `next` 和 `owner` 各 16 位。最多支持多少个 CPU 同时排队？`owner` 从 65535 加到 0 会出问题吗？

<details><summary>答案</summary>

少于 65536 个。判断用「相等」，回绕不影响，只要同时在等的人数不超过号的总数。

</details>

2. qspinlock 的 `val` 是 `0x00100001`，谁在等？

<details><summary>答案</summary>

locked = 1，pending = 0，tail_idx = 0，tail_cpu+1 = 0x100000 >> 18 = 4，即队尾是 CPU3，它用的是第 0 个节点。

</details>

3. 一份数据被 `write()`、一个硬中断处理函数和一个定时器回调使用。三处各用什么加锁函数？

<details><summary>答案</summary>

`write()` 和定时器回调用 `spin_lock_irqsave`（要挡硬中断；定时器回调是软中断，也会被硬中断打断）。硬中断处理函数用 `spin_lock`。

</details>

---

## 本章小结

- `i++` 是读、改、写三步；并发来自别的 CPU、中断、软中断和抢占。
- 单个整数用 `atomic_t`；不返回值的原子操作不带顺序保证。
- ARM64 用 `ldxr`/`stxr` 循环，有 LSE 时用单条指令。
- test-and-set 不公平；ticket 公平但大家盯一个字；MCS 各盯各的；qspinlock 把它塞进 4 字节。
- 按「还有谁碰数据」选 `spin_lock`、`_bh`、`_irqsave`。
- 持锁不睡眠，临界区要短。
- lockdep 按锁类记依赖，没撞上的死锁也能发现。

---

上一章：[第 19 章](../ch19_scheduler/README.md)　｜　下一章：[第 21 章](../ch21_mutex_rcu/README.md)
