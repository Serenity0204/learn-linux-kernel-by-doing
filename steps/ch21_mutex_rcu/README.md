# 第 21 章　mutex、rwsem 与 RCU

> **这一章你会得到**：知道什么时候该让等锁的人睡觉；看懂 mutex 的快路径、乐观自旋和睡眠队列；会用读写信号量和 RCU；能认出 RCU 的几种典型误用。  
> **内核源码**：`kernel/locking/{mutex.c,mutex.h,rwsem.c,semaphore.c,rtmutex.c}`、`include/linux/{mutex.h,rwsem.h,seqlock.h,rcupdate.h,rculist.h,srcu.h}`、`kernel/rcu/{tree.c,tree.h,tree_plugin.h}`、`mm/mmap_lock.c`  
> **Labs**：[Lab 21/1　自己写一个会睡的 mutex](labs/lab1_mutex/README.md)、[Lab 21/2　RCU 路由表与找出误用](labs/lab2_rcu/README.md)

---

## 1. 为什么需要会睡的锁？

[第 20 章](../ch20_spinlock/README.md)的自旋锁有一条铁律：拿着它不能睡。可是驱动里常有这样的临界区：

- 要 `copy_from_user()`，用户的页可能得从磁盘读回来。
- 要给硬件发命令，再等几毫秒。
- 要 `kmalloc(GFP_KERNEL)`，内存紧张时会先回收。

这些都会睡。就算不睡，只要临界区长，别人空转就很亏。算一笔账：持锁 2 ms，另有 3 个 CPU 在等，自旋锁白白烧掉 6 ms 的 CPU 时间；换成会睡的锁，这 6 ms 可以跑别的任务，代价是睡下和叫醒各有一次任务切换（微秒级）。

所以粗略的分界是：**临界区比两次任务切换还短，自旋合算；比它长，或者里面要睡，就该睡。** 中断处理函数里不能睡，只能用自旋锁。

还有一类需求是「读很多，改很少」：路由表、模块列表、配置。让每个读者都去写同一个锁字，锁字所在的缓存行会在 CPU 之间来回搬，读者越多越慢。这就引出本章后半的 RCU。

---

## 2. 类比：办公楼

![办公楼里的三种共享办法](images/ch21_scene.svg)

| 办公楼里 | 内核里 |
|---|---|
| 单人会议室的钥匙 | `struct mutex` |
| 门外坐着睡的人 | 睡眠中的等待者（`wait_list`） |
| 门口站着等的那一个 | 乐观自旋者 |
| 阅览室 | `struct rw_semaphore` |
| 公告栏上的公告 | RCU 保护的数据 |
| 等所有「先来的人」看完 | 宽限期（grace period） |

---

## 3. mutex

### 3.1 怎么用

```c
static DEFINE_MUTEX(lock);		/* or mutex_init(&dev->lock) */

if (mutex_lock_interruptible(&lock))	/* a signal ended the wait */
	return -ERESTARTSYS;
/* touch the data; sleeping is fine */
mutex_unlock(&lock);
```

| 函数 | 等的时候 | 返回 |
|---|---|---|
| `mutex_lock` | 不理任何信号 | 无 |
| `mutex_lock_interruptible` | 任何信号都能打断 | 0 或 `-EINTR` |
| `mutex_lock_killable` | 只有致命信号能打断 | 0 或 `-EINTR` |
| `mutex_trylock` | 不等 | 1 拿到，0 没拿到 |

能被用户等上很久的地方用可中断版本，否则 `kill` 不掉那个进程。

规则比自旋锁严（`include/linux/mutex_types.h` 里列得很全）：只能由持锁的任务解锁；不能递归；不能在硬中断、软中断里用；带锁不能退出；锁所在的内存不能在解锁返回前释放。开 `CONFIG_DEBUG_MUTEXES` 和 lockdep 会检查其中大部分。

### 3.2 一个字记下所有状态

![mutex 的锁字和三条路径](images/ch21_owner.svg)

`struct mutex` 里最关键的是 `atomic_long_t owner`：0 表示空闲，否则是持锁者的 `task_struct` 指针，最低 3 位兼作标志。其余是一把保护队列的 `raw_spinlock_t wait_lock`、等待链表 `wait_list`，和自旋排队用的 `osq`。

快路径只有一条比较交换（`kernel/locking/mutex.c`）：

```c
static __always_inline bool __mutex_trylock_fast(struct mutex *lock)
{
	unsigned long curr = (unsigned long)current;
	unsigned long zero = 0UL;
	/* ... */
	if (atomic_long_try_cmpxchg_acquire(&lock->owner, &zero, curr))
		return true;

	return false;
}

void __sched mutex_lock(struct mutex *lock)
{
	might_sleep();

	if (!__mutex_trylock_fast(lock))
		__mutex_lock_slowpath(lock);
}
```

解锁是反过来的一次 `cmpxchg_release`：当 `owner` 恰好等于自己（没有任何标志）时换成 0。有人在排队时 `WAITERS` 位是 1，比较失败，走解锁慢路径去叫人。

手算一下。任务 A 的 `task_struct` 在 `0xffff000012345000`。空闲时 `owner = 0`；A 加锁后是 `…5000`；B 来了睡进队列，置 `WAITERS`，变成 `…5001`；A 解锁时快路径比较 `…5001 != …5000`，于是走慢路径：清掉指针、保留标志（`owner = 0x1`），再唤醒 B。

### 3.3 乐观自旋：先别急着睡

睡下再叫醒要两次任务切换。如果持锁者**正在另一个 CPU 上运行**，它很可能马上解锁，这时站着等一下更快。`mutex_optimistic_spin()` 就做这件事，条件是持锁者在运行，且自己没有被要求让出 CPU（`need_resched()`）。持锁者一旦睡了，立刻放弃。

如果十个任务都盯着 `owner`，又回到缓存行颠簸的老问题。所以新来的自旋者先排一个 **OSQ** 队（一种 MCS 队列锁，见第 20 章；`kernel/locking/osq_lock.c`），只有队首盯着锁字。睡眠队列的队首被唤醒后也可以再自旋，它不用排这个队。

### 3.4 睡眠：别丢唤醒

自旋不成才进慢路径。`__mutex_lock_common()` 的骨架（有删节）：

```c
raw_spin_lock_irqsave(&lock->wait_lock, flags);
/* ... one more trylock ... */
__mutex_add_waiter(lock, &waiter, &lock->wait_list);	/* FIFO */
set_current_state(state);
for (;;) {
	if (__mutex_trylock(lock))
		goto acquired;
	if (signal_pending_state(state, current))
		goto err;
	raw_spin_unlock_irqrestore_wake(&lock->wait_lock, flags, &wake_q);
	schedule_preempt_disabled();
	/* ... */
	set_current_state(state);
	if (__mutex_trylock_or_handoff(lock, first))
		break;
	/* ... */
}
```

顺序和[第 08 章](../ch08_waiting/README.md)的等待队列一模一样：**先进队列、设状态，再看条件，最后睡**。解锁者先清 `owner`，再拿 `wait_lock` 唤醒队首。注意检查信号之前先试着拿锁：被唤醒后若直接因信号退出，这一次唤醒就白白丢掉了。

### 3.5 HANDOFF：不让队首一直挨饿

被唤醒的队首要过一会儿才真正运行，这期间新来的任务走快路径就能把锁抢走。抢多了，队首会**饿死**。解决办法：队首醒来却没抢到，就置 `HANDOFF` 位。解锁者看到它，不清 `owner`，而是直接写成队首的指针并置 `PICKUP`，别人的比较交换全部失败。平时允许插队（吞吐量高），被插了一次才启用交接。

在实时内核（`PREEMPT_RT`）上，`struct mutex` 换成基于 rtmutex 的实现，上面的细节不适用。

---

## 4. 信号量

信号量（semaphore）是一个计数器：`down()` 减一，减到 0 再 `down()` 就睡；`up()` 加一并叫醒一个。初值为 N 表示最多 N 个同时进入。

```c
struct semaphore {
	raw_spinlock_t		lock;
	unsigned int		count;
	struct list_head	wait_list;
	/* ... */
};
```

它**没有主人**：谁都可以 `up()`，中断处理函数里也可以。这正是它和 mutex 的区别。没有主人，lockdep 查不了递归和解锁错误，内核也没法对持有者乐观自旋。所以：

- 互斥用 `mutex`，不要用初值 1 的信号量。
- 「等某件事做完」用 `completion`（[第 08 章](../ch08_waiting/README.md)）。
- 真的需要「最多 N 个」时才用信号量，例如限制同时下发给固件的命令数。

注意返回值方向：`down_trylock()` 返回 **0 表示拿到**，和 `mutex_trylock()` 相反。`down()` 不可中断，源码注释建议用 `down_interruptible()` 或 `down_killable()`。

---

## 5. 读写信号量 rwsem

```c
static DECLARE_RWSEM(sem);

down_read(&sem);  /* many readers at once */  up_read(&sem);
down_write(&sem); /* one writer, alone    */  up_write(&sem);
```

它的状态在一个 `count` 里（64 位，`kernel/locking/rwsem.c`）：位 0 是写者持锁，位 1 是有人排队，位 2 是交接请求，位 8 起是读者个数。读者的快路径就是给 `count` 加 256。

设计上要回答一个问题：读者接连不断时，写者会不会永远进不去？答案是不会。写者排进队列会置「有人排队」位；此时还有别的读者持锁，新来的读者就得排在写者后面。队首等太久（约 4 ms）还会置交接位，禁止别人偷锁。和 mutex 一样，写者在持锁者运行时也会乐观自旋。

读写锁不是免费的：读者每次仍要对同一个 `count` 做原子加减。读临界区很短时，它可能比 mutex 还慢。`down_read` 适合「读者多、临界区长、里面会睡」。

### 一个真实的例子：mmap_lock 和 per-VMA 锁

每个进程的地址空间有一把 `mmap_lock`，就是一个 rwsem：`mmap`、`munmap` 拿写锁，缺页处理要读。线程很多的程序里，大家缺页时都在改这把锁的 `count`，一次 `mmap` 还会挡住所有缺页。

现在缺页先走另一条路（`lock_vma_under_rcu()`，`mm/mmap_lock.c`）：

1. 在 RCU 读临界区里，从树上找到这次访问的那个 VMA（一段地址区间）。
2. 只给这个 VMA 加一个「读者引用」（`vma->vm_refcnt` 加一）。它不是 rwsem，是引用计数加序号。
3. 要改 VMA 的写者先拿 `mmap_lock` 写锁，再用 `vma_start_write()` 标记并等这个 VMA 的读者走完。
4. 任何一步失败就退回老路：拿 `mmap_lock` 读锁。

不同 VMA 上的缺页从此互不打扰。这里同时用到了本章的 RCU、rwsem 和下面的顺序计数。细节见第 14、15 章。

---

## 6. 优先级反转与 rtmutex

三个任务：低优先级 L、中 M、高 H。L 拿着锁，H 来等；这时 M 就绪，它优先级高于 L，把 L 抢下来跑很久。结果 H 在等 L，L 在等 M：**高优先级任务被中优先级任务挡住了**，而 M 跟这把锁毫无关系。这叫**优先级反转（priority inversion）**。

解法是**优先级继承（priority inheritance）**：H 等锁时，持锁的 L 临时升到 H 的优先级，放锁后降回。`rt_mutex`（`kernel/locking/rtmutex.c`）实现了它：等待者按优先级排在红黑树里，锁链（L 又在等另一把锁）也会一路传上去。普通内核的 `mutex` **没有**优先级继承；`PREEMPT_RT` 内核里 `mutex` 和 `spinlock_t` 都基于 rtmutex。用户态对应的是 `PTHREAD_PRIO_INHERIT` 的 pthread mutex。

---

## 7. 顺序锁 seqlock

读者极多、写者很少、数据是几个小数值时，可以让读者「先读，再检查读的时候有没有人改」：

```c
do {
	seq = read_seqbegin(&sl);	/* odd means a writer is busy */
	a = shared_a;
	b = shared_b;
} while (read_seqretry(&sl, seq));	/* changed: read again */

write_seqlock(&sl);			/* spinlock + counter++ */
shared_a = x;
shared_b = y;
write_sequnlock(&sl);			/* counter++ again */
```

读者不写任何共享内存，也从不挡住写者。手算：计数器开始是 4。写者进来变 5，写完变 6。读者若开始时读到 4、结束时读到 6，就重来；开始时读到 5（奇数），`read_seqbegin` 会等它变偶。

限制：读到一半的值可能是错的，只能先抄到局部变量，检查通过才能用；**数据里不能有会被释放的指针**，因为读者可能顺着一个刚被释放的指针走下去。内核取时间（`ktime_get()` 一族）用的就是这种结构。指针结构要用 RCU。

---

## 8. RCU 的想法

rwlock 的读者虽然能并行，每次进出仍要写锁字。**RCU（Read-Copy-Update）** 让读者几乎什么都不做：

```c
rcu_read_lock();
p = rcu_dereference(gp);	/* read the published pointer */
if (p)
	use(p->a, p->b);	/* p stays valid ... */
rcu_read_unlock();		/* ... until here */
```

写者则不在原地修改，而是「复制、改副本、换指针」：

```c
new = kmalloc(sizeof(*new), GFP_KERNEL);
mutex_lock(&update_lock);	/* writers still need a lock */
old = rcu_dereference_protected(gp, lockdep_is_held(&update_lock));
*new = *old;
new->b = 42;			/* 1. prepare in private */
rcu_assign_pointer(gp, new);	/* 2. publish */
mutex_unlock(&update_lock);
synchronize_rcu();		/* 3. wait for old readers */
kfree(old);			/* 4. reclaim */
```

三个概念撑起全部：

**发布和订阅**。`rcu_assign_pointer()` 是带 release 顺序的写：保证别人看到新指针时，`new` 里的字段已经写好。直接写 `gp = new`，编译器或 ARM64 CPU 可能让指针先可见，读者读到半成品。`rcu_dereference()` 是对应的读：只读一次指针，并保证之后经由它的访问不会跑到它前面。

**宽限期（grace period）**。换指针后，先进来的读者可能还拿着旧对象。`synchronize_rcu()` 睡到所有**在它之前开始**的读临界区都结束。

![宽限期](images/ch21_grace.svg)

**静止状态（quiescent state）**。内核并不登记每个读者。它主要观察 CPU：发生了上下文切换、进了空闲、回到了用户态，说明这个 CPU 上此前没有还在运行的读临界区了（读临界区里不许主动睡）。唯一的例外是读者中途被抢占：这时内核把这个任务记下来（见第 10 节）。所有 CPU 都经过一次静止状态，记下的读者也都退出了，宽限期就完了。读端因此几乎零开销。

### 链表版本

同样的想法用在链表上，`include/linux/rculist.h` 提供了配套的函数：

![复制并替换一个节点](images/ch21_replace.svg)

```c
/* reader */
rcu_read_lock();
list_for_each_entry_rcu(r, &routes, node)
	if (r->key == key) { hop = r->hop; break; }
rcu_read_unlock();

/* writer, holding the writers' lock */
list_add_rcu(&new->node, &routes);
list_replace_rcu(&old->node, &new->node);
list_del_rcu(&old->node);		/* then wait before kfree */
```

`list_del_rcu()` 故意**不改**被摘节点的 `next`：正停在它上面的读者还要靠它走下去。普通的 `list_del()` 会把指针写成毒值，读者一走就崩。

读者看到的可能是**稍旧的数据**：一个读临界区和一次更新重叠时，拿到旧的或新的都合法。能接受这一点的数据才适合 RCU。

---

## 9. RCU 的接口和规矩

### 等宽限期的四种办法

| 接口 | 做什么 | 用在 |
|---|---|---|
| `synchronize_rcu()` | 睡到宽限期结束（通常毫秒级以上） | 进程上下文，不在乎慢 |
| `call_rcu(&obj->rcu, fn)` | 立刻返回；宽限期后在软中断里调 `fn` | 持自旋锁、在中断里、不想等 |
| `kfree_rcu(obj, rcu)` | 同上，回调就是「释放」，内核攒一批一起做 | 回调只做 `kfree` 时 |
| `rcu_barrier()` | 等**已经排队的回调全部执行完** | 模块卸载前、销毁缓存前 |

`rcu` 是结构体里的 `struct rcu_head` 成员。`rcu_barrier()` 和 `synchronize_rcu()` 不是一回事：宽限期结束不代表回调已经跑过。模块用 `call_rcu()` 挂了自己的回调函数，卸载时就必须 `rcu_barrier()`，否则回调触发时函数所在的内存已经没了。只用 `kfree_rcu()` 不需要，回调代码在内核本体里。

急着要结果可以用 `synchronize_rcu_expedited()`，它向各 CPU 发中断催促，快但打扰别人。

### 五条规矩

1. 取指针用 `rcu_dereference()`，而且要在 `rcu_read_lock()` 里面。
2. 指针只在这个读临界区内有效。要带出去，先复制内容，或在临界区内用 `refcount_inc_not_zero()` 拿引用。
3. 读临界区里**不能睡**：不能 `mutex_lock`、`msleep`、`kmalloc(GFP_KERNEL)`。
4. 对象先填好，再发布。
5. 先从结构里摘掉，再等宽限期，最后释放。写者之间另用锁。

本书实验用的内核开了 `CONFIG_PREEMPT`，因此是**可抢占 RCU**：读者可以被抢占（`rcu_read_lock()` 只是给当前任务的嵌套计数加一），但仍然不许主动睡。不开抢占的内核里，它只是关抢占的等价物。可睡眠的读者请用下一节的 SRCU。

`CONFIG_PROVE_RCU`（随 `PROVE_LOCKING` 打开）会在读临界区外调用 `rcu_dereference()` 时打印 `suspicious RCU usage`。更新端持锁读指针应写 `rcu_dereference_protected(gp, lockdep_is_held(&lock))`，把理由告诉检查器。

---

## 10. 里面怎么做的：一棵树

几十上百个 CPU 报静止状态，如果全改同一个位图，锁会成瓶颈。`TREE_RCU` 把 CPU 分组：

![rcu_node 树](images/ch21_tree.svg)

- 每个 CPU 有一个 `rcu_data`；每个叶子 `rcu_node` 默认管 16 个 CPU，往上每层默认 64 个孩子。本书的虚拟机只有 2 个 CPU，树就只有根一个节点。
- 内核线程 `rcu_preempt` 开始一个宽限期时把各节点的 `qsmask` 置满，CPU 经过静止状态后清自己的位；叶子清零才动父节点。
- 可抢占 RCU 里，读临界区中被抢占的任务会挂到叶子节点上，它退出临界区前宽限期不能结束。
- `call_rcu()` 把回调挂到本 CPU 的链表上，链表按「等到了哪个宽限期」分成几段（已到期、等当前这个、等下一个、还没分配）。到期的回调在软中断里分批执行（`rcu_do_batch()`），避免一次占住 CPU 太久。

一个读临界区太长，宽限期就结束不了，回调堆积、内存涨。超过 21 秒（本书内核的默认值），内核打印 **RCU stall** 警告，并给出是哪个 CPU 或任务没报到。

### SRCU：读者可以睡

`srcu`（Sleepable RCU）的读者能睡，代价是每个用途要自己定义一个域，读端也要多做内存屏障：

```c
DEFINE_STATIC_SRCU(my_srcu);

idx = srcu_read_lock(&my_srcu);
/* may sleep */
srcu_read_unlock(&my_srcu, idx);

synchronize_srcu(&my_srcu);	/* waits for readers of my_srcu only */
```

一个域里的读者睡很久，只拖慢这个域自己的宽限期。KVM 用它保护内存槽（`kvm->srcu`，见 `include/linux/kvm_host.h` 的 `__kvm_memslots()`），可睡眠的通知链（`SRCU_NOTIFIER_HEAD`）也用它。

---

## 11. 该选哪把锁

| 情况 | 用什么 |
|---|---|
| 只是一个计数、一个标志 | `atomic_t`、`refcount_t` |
| 临界区很短；或中断里要用 | 自旋锁（按第 20 章选 `_irqsave`、`_bh`） |
| 临界区会睡或很长，只在进程上下文 | `mutex`（默认选它） |
| 读者多、读临界区长且会睡 | `rw_semaphore` |
| 读者极多、写很少、读的是指针结构 | RCU |
| 同上但读者要睡 | SRCU |
| 读极多、读几个小数值 | `seqlock_t` |
| 最多 N 个同时进 | `semaphore` |
| 等某件事完成 | `completion` |

拿不准就先用 `mutex` 或自旋锁，量出瓶颈再换。

---

## 12. 版本差异

| 旧写法或旧说法 | 6.18 |
|---|---|
| mutex 是计数器加单独的 `owner` 字段 | 只有 `atomic_long_t owner`，指针兼标志 |
| 缺页一定拿 `mmap_sem` 读锁 | 改名 `mmap_lock`，缺页先试 per-VMA 锁 |
| per-VMA 锁是一个 rwsem | 现在是 `vm_refcnt` 引用计数加序号 |
| `rcu_read_lock_sched/bh` 要配专门的 `call_rcu_sched/bh` | 合并了：`synchronize_rcu`、`call_rcu` 同时等关抢占、关软中断的区域 |
| 单参数 `kfree_rcu(p)` | 要写 `kfree_rcu_mightsleep(p)`，名字提醒你它可能睡 |
| 手写 `lock` / `goto unlock` | 也可用 `guard(mutex)(&lock);`、`guard(rcu)();`，离开作用域自动解锁 |

---

## 13. 跑起来

[`demo/share.c`](demo/share.c) 做两件事：看宽限期等谁；比较 4 个读者用 mutex 和 rwsem 的耗时（每人 20 次，每次持锁睡 5 ms）。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/ch21 && cp -r steps/ch21_mutex_rcu/demo /tmp/ch21
make -C $LKD_WORK/build-base M=/tmp/ch21 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm run -d /tmp/ch21 'insmod share.ko; dmesg | grep share:; rmmod share'
```

```
[    1.441127] share: loading out-of-tree module taints kernel.
[    1.459365] share: new reader sees version 2
[    1.656536] share: old reader still sees version 1
[    1.657284] share: synchronize_rcu() took 197 ms
[    2.157111] share: 4 readers x 20 rounds with mutex: 494 ms
[    2.280061] share: 4 readers x 20 rounds with rwsem: 122 ms
```

新读者在旧读者还没走时就看到了版本 2；`synchronize_rcu()` 要等旧读者忙完那 200 ms。mutex 把 4×20 次持锁排成一列，至少 400 ms；rwsem 让 4 个读者并行，约四分之一。时间来自 QEMU 模拟，只看量级。

---

## 14. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 拿着自旋锁 `mutex_lock` | `sleeping function called from invalid context` | 先拿 mutex，或改设计 |
| 在中断里 `mutex_lock` | 同上，可能卡死 | 自旋锁，或交给 workqueue |
| A 加锁，让 B 解锁 | 违反 mutex 规则 | 用 `completion` |
| `down_read` 里想升级成写锁 | 自己等自己 | 先 `up_read`，拿写锁后**重新检查** |
| 读临界区里 `GFP_KERNEL` | 睡眠报错 | `GFP_ATOMIC`，或挪到外面 |
| `rcu_read_unlock()` 后还用指针 | 释放后使用 | 复制内容或拿引用 |
| 先发布，再填字段 | 读者看到半成品 | 填完再 `rcu_assign_pointer` |
| 换下旧对象直接 `kfree` | 释放后使用 | `synchronize_rcu` 或 `kfree_rcu` |
| RCU 链表用 `list_del` | 读者踩到毒指针 | `list_del_rcu` |
| 模块 `call_rcu` 后不 `rcu_barrier` | 卸载后崩溃 | exit 里加 `rcu_barrier()` |
| 原地改读者正在看的字段 | 读到新旧混合 | 复制再替换 |

---

## 15. Labs

| Lab | 内容 |
|---|---|
| [21/1](labs/lab1_mutex/README.md) | 用一个原子字和一条等待链表写 mutex，再和 rwsem 对比 |
| [21/2](labs/lab2_rcu/README.md) | 用 RCU 做一个路由表，再找出五段代码里的误用 |

<!-- labs -->

---

## 16. 面试常见问题

<details><summary>mutex 和自旋锁怎么选？</summary>

看两点：能不能睡，临界区多长。中断上下文只能用自旋锁。临界区里要睡，或明显长于两次任务切换，用 mutex。mutex 在持锁者正运行时会先自旋一会儿，所以短临界区上它也不差。

</details>

<details><summary>mutex 和二值信号量有什么区别？</summary>

mutex 有主人，只能由持锁者解锁，因此内核可以检查误用、对持有者乐观自旋。信号量只是计数器，任何人都能 `up()`，包括中断。互斥一律用 mutex。

</details>

<details><summary>什么是优先级反转？内核怎么处理？</summary>

高优先级任务等低优先级任务持有的锁，而低优先级任务又被无关的中优先级任务抢占。解法是优先级继承，由 rtmutex 实现。普通内核的 mutex 没有继承，PREEMPT_RT 内核的 mutex 基于 rtmutex。

</details>

<details><summary>RCU 的读端为什么这么便宜？写端付出了什么？</summary>

读者不写任何共享数据，只标记临界区（可抢占 RCU 里是给本任务的计数加一）。代价在写端：要复制对象、写者之间另加锁、等一个宽限期才能回收，内存暂时多占。读者还可能看到稍旧的数据。

</details>

<details><summary>宽限期怎么知道读者走完了？</summary>

内核平时不追踪单个读者，而是看每个 CPU 是否经过静止状态：上下文切换、空闲、用户态。临界区里不许主动睡，所以不开抢占时，经过静止状态就说明此前的临界区已结束。可抢占 RCU 里还有一种情况：读者被抢占而离开了 CPU，内核把它记在叶子 rcu_node 上，宽限期也要等它退出。

</details>

<details><summary>synchronize_rcu 和 rcu_barrier 有什么不同？</summary>

前者等一个宽限期：之前开始的读临界区都结束。后者等此前用 `call_rcu` 排队的回调全部执行完。模块有自己的回调时，卸载要用后者。

</details>

---

## 17. 练习

1. `owner = 0xffff000012345003`。这个 mutex 现在什么状态？解锁者会怎么做？

<details><summary>答案</summary>

持锁者是 `0xffff000012345000`，`WAITERS`（位 0）和 `HANDOFF`（位 1）置位。解锁者不清 `owner`，而是把锁直接交给队首：写成队首指针加 `PICKUP`，保留 `WAITERS`，再唤醒它。

</details>

2. 下面的代码哪里错了？`rcu_read_lock(); p = rcu_dereference(gp); mutex_lock(&p->lock); rcu_read_unlock();`

<details><summary>答案</summary>

`mutex_lock` 可能睡眠，不能在 RCU 读临界区里。应先在临界区内用 `refcount_inc_not_zero()` 拿引用，`rcu_read_unlock()` 之后再 `mutex_lock`。

</details>

3. 一张表每秒查一百万次、改一次，条目会增删。用 rwsem、seqlock 还是 RCU？

<details><summary>答案</summary>

RCU。rwsem 的每个读者都要原子修改同一个计数；seqlock 不能保护会被释放的节点。

</details>

---

## 本章小结

- 临界区会睡或很长，用会睡的锁；中断里只能自旋。
- mutex 的状态在一个字里：持锁者指针加三个标志。
- 加锁三条路径：快路径、乐观自旋（OSQ 排队）、睡眠；HANDOFF 防饿死。
- 信号量没有主人；rwsem 让读者并行，排队的写者不会被新读者饿死。
- 优先级继承只在 rtmutex（以及 RT 内核的锁）里。
- RCU：发布用 `rcu_assign_pointer`，读用 `rcu_dereference`，回收前等宽限期。
- 读临界区不能睡、指针不能带出去；模块卸载记得 `rcu_barrier`。

---

上一章：[第 20 章](../ch20_spinlock/README.md)　｜　下一章：[第 22 章](../ch22_interrupts/README.md)
