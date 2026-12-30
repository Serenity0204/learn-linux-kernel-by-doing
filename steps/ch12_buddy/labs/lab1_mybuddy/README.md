# Lab 12/1　自己写一个伙伴系统

> **你会做出**：一个管理 4 MiB（1024 页）的小伙伴系统：拆分、合并、拒绝错误的释放、多线程安全。  
> **难度**：★★★  
> **需要先会**：[第 07 章](../../../ch07_chardev/README.md)的模块写法、[第 12 章](../../README.md) 第 4 节、内核链表 `list_head`

---

## 目标

```
✓ 第 1 步：初始状态：整个区域是一个空闲块
✓ 第 2 步：分配：从大块上劈下来
✓ 第 3 步：释放：和伙伴合并，直到合回一整块
✓ 第 4 步：错误：耗尽、重复释放、阶数和对齐不对
✓ 第 5 步：并发：4 个线程随机分配和释放
    4 threads, 20000 operations each: no overlap, no lost page
✓ 第 6 步：buddyinfo 式的状态，和手算对照
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch12/1 1     # fails for now
```

你只改 `my/mybuddy.c`。接口在 `mybuddy.h`。`harness.c` 是给好的：它向内核要一个 order 10 的块交给你的分配器，然后检查你。

检查器**不相信你的记账**。它自己记着「哪些页发出去了还没还」，由此就能推出正确的伙伴系统此刻该有哪些空闲块（剩下的页切成尽可能大的、按大小对齐的块），再和 `mb_free_blocks()` 对比。丢页、没合并的伙伴、重叠都会露馅。

失败时，测试打印以 `buddylab:` 开头的原因。debugfs 目录 `/sys/kernel/debug/buddylab/` 里有 `test`、`cmd`、`state` 三个文件，可以在 `env/lab shell ch12/1` 里手动玩。

---

## 第 1 步　初始状态

**做什么**：`mb_init()` 把整个区域作为**一个**空闲块挂好；`mb_free_blocks()` 返回某一阶的空闲块偏移。

**为什么**：先定数据结构。每页一条记录 `meta[]`，只有块的第一页的记录有意义。偏移从区域起点算；起点按 1024 页对齐，所以 `偏移 ^ (1 << order)` 和用 PFN 算结果一致。

**动手**：`TODO(1)`。想好一页会处于哪几种状态。用 `list_add()`、`list_for_each_entry()`。

**你应该看到**：`✓ 第 1 步：初始状态：整个区域是一个空闲块`。起始代码给的是：

```
✗ 第 1 步：初始状态：整个区域是一个空闲块
    buddylab: after mb_init: order 10 has 0 free blocks, expected 1
```

---

## 第 2 步　分配与拆分

**做什么**：`mb_alloc(order)`：找最小的够大的空闲块，对半劈到合适大小。约定：**留下低地址的一半，高地址的一半挂回链表**，链表头插头取。

**为什么**：从最小的够用的块下手，大块才能留给要大块的人。

**动手**：`TODO(2)`。没有够大的块返回 `NULL`。记下这块是「已分配」和它的 order，第 3、4 步要用。

**你应该看到**：`✓ 第 2 步：分配：从大块上劈下来`

<details><summary>提示</summary>

两个循环：外层从 `order` 向上找非空链表；找到后内层把阶数一路减回 `order`，每减一次挂一个「上半块」。

</details>

---

## 第 3 步　释放与合并

**做什么**：`mb_free(page, order)`：把块还回来，能和伙伴合并就一直合。

**为什么**：只拆不合，几轮之后就只剩单页了。

**动手**：`TODO(3)`。合并的条件有两个，缺一不可。合并后新块的起点是哪个偏移？

**你应该看到**：`✓ 第 3 步：释放：和伙伴合并，直到合回一整块`

<details><summary>提示</summary>

伙伴必须是空闲块的**第一页**，并且 order 和你相同。伙伴的上半部分空闲、下半部分在用时，它不能合并。

</details>

---

## 第 4 步　拒绝错误

**做什么**：下面这些都返回 `-EINVAL`，且状态完全不变：阶数不对、不是块的第一页、没对齐、区域外（前后都有）、释放空闲块、重复释放（包括那块已被合并掉之后）。耗尽和超大 order 返回 `NULL`。

**为什么**：真内核遇到重复释放常常是过一阵才在别处崩。当场拒绝最省调试时间。

**动手**：`TODO(4)`。如果 `meta[]` 记得对，检查只需要几行。注意指针在区域**之前**时偏移会怎样。

**你应该看到**：`✓ 第 4 步：错误：耗尽、重复释放、阶数和对齐不对`

---

## 第 5 步　并发

**做什么**：让 4 个内核线程同时随机分配释放（固定种子），结束后状态仍然正确。

**为什么**：链表和状态必须一起改，中间不能插进别人。内核用 `zone->lock` 做同一件事。

**动手**：`TODO(5)`。一把 `DEFINE_SPINLOCK`。哪些函数要拿？失败路径别忘了放。

**你应该看到**：

```
✓ 第 5 步：并发：4 个线程随机分配和释放
    4 threads, 20000 operations each: no overlap, no lost page
```

把参考答案里的锁删掉再跑，实测内核立刻报链表损坏：

```
list_add corruption. prev->next should be next (ffff800078e16458), but was ffff800078e16410. (prev=ffff800078e160e0).
WARNING: CPU: 0 PID: 64 at lib/list_debug.c:32 __list_add_valid_or_report+0xd8/0x110
```

---

## 第 6 步　和手算对照

**做什么**：`mb_show()` 打印状态，格式固定：第一行 `counts:` 后跟 order 0 到区域阶数的空闲块数；然后每个非空的阶一行 `order N:`，后跟偏移，**从小到大**。

**为什么**：这就是你的 `/proc/buddyinfo`。测试把区域设成 16 页，走第 12 章[那张图](../../images/ch12_split.svg)的同一串操作（图里的 A、B、C）。

**动手**：`TODO(6)`。用 `seq_puts()`、`seq_printf()`。

**你应该看到**（每行后面的状态用 `;` 代替了换行）：

```
✓ 第 6 步：buddyinfo 式的状态，和手算对照
    reset 4    counts: 0 0 0 0 1;order 4: 0;
    alloc 0    counts: 1 1 1 1 0;order 0: 1;order 1: 2;order 2: 4;order 3: 8;
    alloc 1    counts: 1 0 1 1 0;order 0: 1;order 2: 4;order 3: 8;
    alloc 0    counts: 0 0 1 1 0;order 2: 4;order 3: 8;
    free 2 1   counts: 0 1 1 1 0;order 1: 2;order 2: 4;order 3: 8;
    free 0 0   counts: 1 1 1 1 0;order 0: 0;order 1: 2;order 2: 4;order 3: 8;
    free 1 0   counts: 0 0 0 0 1;order 4: 0;
```

---

## 做完了？

参考答案在 `solution/`。对照 `mm/page_alloc.c` 的 `__rmqueue_smallest()` 和 `__free_one_page()`：它们用什么代替了你的 `meta[]`？

## 想更进一步

- 给每一阶加一个位图或计数，让 `mb_show()` 不用遍历。
- 模仿 pcp：给 order 0 做一个每 CPU 的小缓存。此时检查器会怎么看？（会不认账：缓存里的页没有还给空闲链表，第 3 步会报某一阶的空闲块数目不对。和内核一样，pcp 里的页不算在 buddy 的空闲链表上。）

回到：[第 12 章](../../README.md)
