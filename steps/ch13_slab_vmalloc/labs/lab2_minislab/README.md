# Lab 13/2　比较三种分配，写一个迷你 slab

> **你会做出**：一个对比 `kmalloc`、`vmalloc`、`alloc_pages` 的模块，和你自己的 slab 分配器（整页切对象、partial 链表、每 CPU 快路径）。  
> **难度**：★★★★  
> **需要先会**：[Lab 12/1](../../../ch12_buddy/labs/lab1_mybuddy/README.md)、[第 13 章](../../README.md)

---

## 目标

```
✓ 第 1 步：任何内核地址背后的物理地址
✓ 第 2 步：三种分配：实际占多少、最大多少、花多久
✓ 第 3 步：一页里的对象：空闲链表放在对象内部
✓ 第 4 步：多个 slab：partial 链表，空页还回去
✓ 第 5 步：多个线程同时用：加锁
✓ 第 6 步：每 CPU 快速路径：大多数时候不碰锁
    100000 allocations and 100000 frees, lock taken 10157 times
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch13/2 1     # fails for now
```

改两个文件：第 1、2 步改 `my/compare.c`，第 3–6 步改 `my/slab.c`。`harness.c` 是考官，`minislab.h` 是两边的约定，都不用改。

---

## 第 1 步　物理地址

**做什么**：写 `phys_of()`（一个内核地址背后的物理地址）和 `count_runs()`（一段缓冲区分成几段物理连续的区域）。

**为什么**：这是三种分配最本质的区别，也是「能不能给 DMA」的答案。

**动手**：`TODO(1)`。线性映射的地址用 `virt_to_phys()`。`vmalloc` 区的地址要查页表：`is_vmalloc_addr()`、`vmalloc_to_page()`、`offset_in_page()`。`count_runs()` 按页走。考官用 `vmap()` 把 8 个连续的页倒序映射，正确答案正好是 8 段。

**你应该看到**：

```
✓ 第 1 步：任何内核地址背后的物理地址
    8 pages mapped in reverse order: 8 runs, every address right
```

---

## 第 2 步　三种分配

**做什么**：写 `do_alloc()`、`do_free()`、`real_size()`（一次请求实际占多少字节）。

**为什么**：用数字记住它们的区别。测量部分已经写好。

**动手**：`TODO(2)`。三种分别用 `kmalloc`、`__vmalloc`、`__get_free_pages`，都带 `__GFP_NOWARN`，因为考官会不断加倍到失败。`real_size`：`kmalloc` 用 `ksize()`；`vmalloc` 是整页；页分配器只发 2 的幂（`get_order`）。

**你应该看到**（`ns` 是一次分配加释放的纳秒数，在模拟器里只能看大小关系，每次运行都不同）：

```
✓ 第 2 步：三种分配：实际占多少、最大多少、花多久
    runs kmalloc 1 (virt ffff0000022d0000 phys 0x00000000422d0000)
    runs vmalloc 12 (virt ffff80008130d000 phys 0x000000004224d000)
    runs alloc_pages 1 (virt ffff0000022d0000 phys 0x00000000422d0000)
    reversed phys_ok 1 runs 8
    real kmalloc 128 8192 32768 131072 max_KiB 4096
    real vmalloc 4096 8192 20480 102400 max_KiB 32768
    real alloc_pages 4096 8192 32768 131072 max_KiB 4096
    ns 64 kmalloc 428 vmalloc 8585 alloc_pages 3023
    ns 4096 kmalloc 356 vmalloc 7911 alloc_pages 1588
    ns 65536 kmalloc 19773 vmalloc 33556 alloc_pages 7511
```

`real` 行对应请求 100、5000、20000、100000 字节。读出三件事：请求 100 字节，只有 `kmalloc` 不给整页；请求 20000，只有 `vmalloc` 不向上取到 2 的幂；前两种最大 4 MiB，`vmalloc` 试到 32 MiB（测试的上限）还能成功。16 页的 `vmalloc` 缓冲区在这次运行里分成了 12 段。

---

## 第 3 步　一页里的对象

**做什么**：实现 `ms_create`、`ms_alloc`、`ms_free`、`ms_destroy`，先只管一个 slab。

**为什么**：slab 分配器的核心只有这一件事：空闲对象自己串成链表。

**动手**：`TODO(3)`。约定：一个 slab 是一页（`ms_get_page()`）；页首放你的 `struct ms_slab`（`freelist`、`inuse`、链表节点），后面全是对象；空闲对象的**前 8 字节**放下一个空闲对象的地址。对象大小向上对齐到 8。新页到手时把所有对象串起来。

**你应该看到**：`✓ 第 3 步：一页里的对象：空闲链表放在对象内部`

<details><summary>提示</summary>

释放时怎样从对象找到页首？页是按页大小对齐的：`(unsigned long)obj & PAGE_MASK`。真 SLUB 用的是 `struct page`，道理一样。

</details>

---

## 第 4 步　多个 slab

**做什么**：一页用完就要新页。维护 partial（还有空位）和 full 两条链表；空 slab 最多留一个，其余还回去；实现 `ms_shrink`（释放空 slab）；`ms_destroy` 返回没还的对象数。

**为什么**：和 SLUB 的 node partial 链表一样：优先填满开过封的页，空页别攒着。

**动手**：`TODO(4)`。想清楚一个 slab 在三种状态（满、部分、空）之间移动的时机。考官分 1000 个 64 字节对象，隔一个放一个再分回来，页数不该涨。

**你应该看到**：`✓ 第 4 步：多个 slab：partial 链表，空页还回去`

<details><summary>提示</summary>

释放前 `freelist == NULL` 说明它原来是满的，要搬回 partial。`inuse` 减到 0 时决定留还是还。

</details>

---

## 第 5 步　加锁

**做什么**：让多个线程能同时分配、释放。

**为什么**：考官起 4 个线程，还让对象在线程之间传来传去。没有锁，链表很快就乱了。

**动手**：`TODO(5)`。一个自旋锁，用 `minislab.h` 里的 `ms_lock(&cache->lock, flags)` 和 `ms_unlock()`（它数加锁次数）。为什么要关中断的版本？`ms_get_page()` 不睡，所以持锁调它是合法的。

**你应该看到**：`✓ 第 5 步：多个线程同时用：加锁`。常见的失败是 `object ... was handed out twice` 或 `was overwritten while in use`。

---

## 第 6 步　每 CPU 快速路径

**做什么**：每个 CPU 自己存一串空闲对象；分配和释放先用它，不碰锁。空了按 `MS_BATCH`（16）个从 slab 批量补；超过 `2 * MS_BATCH` 个就还一批。

**为什么**：所有 CPU 抢一把锁，核越多越慢。批量进出让大多数操作只碰本 CPU。

**动手**：`TODO(6)`。`alloc_percpu()`、`this_cpu_ptr()`、`per_cpu_ptr()`。用 `local_irq_save()` 保护本 CPU 的链表：关了中断就不会换 CPU，也不会被中断里的分配插队。注意三件事：`ms_shrink` 和 `ms_destroy` 要先把**所有 CPU** 手里的对象还回 slab；为了凑满一批去开新页不划算；每 CPU 链表上的对象在 slab 看来还是 `inuse`。

**你应该看到**：

```
✓ 第 6 步：每 CPU 快速路径：大多数时候不碰锁
    100000 allocations and 100000 frees, lock taken 10157 times
```

二十万次操作只加了一万次锁。真 SLUB 更进一步：快路径连中断都不关，用带事务号的 `cmpxchg`。

<details><summary>提示</summary>

第 3 步的测试在加了每 CPU 链表后仍要通过：`ms_free` 把对象压到本 CPU 链表头，前 8 字节指向上一个释放的对象。

</details>

---

## 做完了？

先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch13/2`。参考答案在 `solution/`。

## 想更进一步

- 照第 13 章第 4 节给空闲指针做异或加固，再加上「同一对象连续释放两次」的检查。
- 每 CPU 部分换成指针数组（SLAB、sheaves 的做法），比较哪个好写。第 3 步里对链表内容的检查会失败，想想为什么。

回到：[第 13 章](../../README.md)
