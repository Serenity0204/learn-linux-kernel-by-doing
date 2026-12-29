# Lab 17/1　KASAN 与 slub_debug

> **你会做出**：从内核报告里找出六个内存错误，回答问题，逐个修好；再去掉 KASAN，看 `slab_debug` 能抓到哪几个。  
> **难度**：★★★  
> **需要先会**：[第 17 章](../../README.md) 第 4、5 节，[第 13 章](../../../ch13_slab_vmalloc/README.md)

---

## 目标

`my/memhunt.ko` 有六小段代码（`part1.c` 到 `part6.c`），**每个文件恰好一个错**。`my/harness.c` 调用它们并检查结果，不用改。完成后：

```
✓ 第 1 步：标签：写越界
✓ 第 2 步：采样：读越界
✓ 第 3 步：请求：释放后使用
✓ 第 4 步：传输：重复释放
✓ 第 5 步：限值：栈越界
✓ 第 6 步：通道：未初始化
✓ 第 7 步：不用 KASAN，slub_debug 看得见哪些
```

## 准备

需要 **debug 内核**（开了 KASAN）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh debug
env/lab test ch17/1          # everything fails at first
env/lab test ch17/1 1        # up to step 1
```

两个启动参数写在 `vm.conf` 里：`kasan_multi_shot`（默认 KASAN 一次开机只报第一个错）和 `slab_debug=P,kmalloc-128`（给一个缓存填毒，让第 6 步每次结果一样）。

每一步要过两关：`answers.txt` 里本题的答案对，且修过的代码在 KASAN 下不出报告、结果正确。每个部分的完整日志在 `$LKD_WORK/labs/debug/ch17-1-my/part<N>.log`。想自己动手：`env/lab shell ch17/1`，里面 `cd /mnt; insmod memhunt.ko part=1; dmesg`。

**先填 `answers.txt`，再改代码**：改完报告就没了（可以用 `--starter` 再看原始模块：`env/lab test ch17/1 --starter`，日志在 `ch17-1-starter/`）。

---

## 第 1 步　标签：写越界

**做什么**：读第 1 份报告，填 `q1_*`，修 `part1.c`。

**为什么**：最常见的越界就是忘了字符串结尾的 `\0`。多写的这一个字节落在 `kmalloc` 向上取整多出来的地方，不开工具时什么事都不发生。

**动手**：`env/lab test ch17/1 1`。报告第一行给出错误类型和函数，`Write of size 1` 说明读还是写，末尾的 `allocated 20-byte region` 是申请的大小。`Allocated by task` 下面的栈是这块内存的出生地。

**你应该看到**（修之前，节选）：

```
BUG: KASAN: slab-out-of-bounds in label_dup+0x80/0x90 [memhunt]
Write of size 1 at addr ffff000005e0cc14 by task insmod/103
...
 which belongs to the cache kmalloc-32 of size 32
The buggy address is located 0 bytes to the right of
 allocated 20-byte region [ffff000005e0cc00, ffff000005e0cc14)
...
>ffff000005e0cc00: 00 00 04 fc fc fc fc fc fc fc fc fc fc fc fc fc
                         ^
```

最后一行是影子内存：两个 `00`（16 字节全可用）、一个 `04`（这 8 字节里只有前 4 个可用），加起来 20 字节。插入符指着出事的那个格子。

---

## 第 2 步　采样：读越界

**做什么**：填 `q2_*`，修 `part2.c`。

**为什么**：读越界不改任何数据，程序只是偶尔算错，还可能把别人的数据读出来。

**动手**：找 `Read of size`，再看越界位置离对象起点多远。`slab_debug` 这类工具完全看不见读，第 7 步会验证。

**你应该看到**（修之前，节选）：

```
BUG: KASAN: slab-out-of-bounds in samples_sum+0xa8/0xb8 [memhunt]
✗ 第 2 步：采样：读越界
```

---

## 第 3 步　请求：释放后使用

**做什么**：填 `q3_*`，修 `part3.c`。

**为什么**：典型场景：请求被取消并释放了，设备的应答晚到一步。

**动手**：这份报告有三段栈：出事的访问、`Allocated by`、`Freed by`。第三段告诉你谁提前释放了它。想一想：释放后应该让谁再也找不到它？一个错可能引出多条报告，先看第一条。

**你应该看到**（修之前，节选）：

```
BUG: KASAN: slab-use-after-free in req_complete+0xa8/0xb8 [memhunt]
Write of size 4 at addr ffff000008475334 by task insmod/190
...
Allocated by task 190:
 req_submit+0x48/0xb0 [memhunt]
...
Freed by task 190:
 kfree+0x31c/0x568
 req_cancel+0x20/0x40 [memhunt]
...
The buggy address is located 52 bytes inside of
 freed 64-byte region [ffff000008475300, ffff000008475340)
...
>ffff000008475300: fa fb fb fb fb fb fb fb fc fc fc fc fc fc fc fc
```

`fa`、`fb` 是「已释放」。紧接着还会有一条 `double-free`：它和第一条是同一个原因。

<details><summary>提示</summary>

`req_cancel()` 之后，`pending` 还指着那块内存。

</details>

---

## 第 4 步　传输：重复释放

**做什么**：填 `q4_*`，修 `part4.c`。

**为什么**：出错路径上「谁负责释放」没约定清楚，是 double free 的主要来源。

**动手**：`double-free` 报告里的 `Freed by` 是**第一次**释放的位置，最上面的调用栈是第二次。修的时候只让一方负责。

**你应该看到**（修之前，节选）：

```
BUG: KASAN: double-free in xfer_run+0x84/0xa8 [memhunt]
...
Freed by task 223:
 kfree+0x31c/0x568
 xfer_setup+0xb0/0xe8 [memhunt]
```

<details><summary>提示</summary>

内核常见约定：分配的人（或它的调用者）释放。`xfer_run()` 本来就要释放。

</details>

---

## 第 5 步　限值：栈越界

**做什么**：填 `q5_*`，修 `part5.c`。

**为什么**：解析字符串时多写一个元素。`slab_debug` 只管 slab 对象，栈上的错它看不见。

**动手**：栈越界的报告不是「分配在哪」，而是「这个栈帧里有哪些变量」。

**你应该看到**（修之前，节选）：

```
BUG: KASAN: stack-out-of-bounds in parse_list.constprop.0+0x180/0x1b0 [memhunt]
Write of size 4 at addr ffff800083ed75e0 by task insmod/90
...
This frame has 1 object:
 [32, 48) 'limits'
```

`[32, 48)` 是 `limits` 在栈帧里的范围（16 字节 = 4 个 `u32`），出事位置是偏移 48，紧挨在它后面。

---

## 第 6 步　通道：未初始化

**做什么**：填 `q6_*`，修 `part6.c`。

**为什么**：`kmalloc()` 不清零。没初始化的字段里是上一个使用者留下的东西，也可能恰好是 0，测试就通过了。

**动手**：这一步**没有任何内核报告**。看测试给出的数值，在第 17 章第 5 节找出这个字节的含义。arm64 上 KASAN 不查「读了没写过的内存」，专查它的 KMSAN 目前只有 x86-64 和 s390 支持，arm64 没有。

**你应该看到**（修之前）：

```
✗ 第 6 步：通道：未初始化
    no report, but the result is wrong
      first error counted as 0x6b6b6b6c
```

<details><summary>提示</summary>

`0x6b6b6b6c` 是 `0x6b6b6b6b + 1`。用 `kzalloc()`。

</details>

---

## 第 7 步　不用 KASAN，slub_debug 看得见哪些

**做什么**：在**普通内核**上用 `slab_debug` 跑原始模块，填 `q7_reported`：哪几个部分出现了 SLUB 自己的报告（`BUG kmalloc-...`）。

**为什么**：生产机器很少能换成 KASAN 内核，但加一个启动参数就能开 `slab_debug`。要知道它漏掉什么。

**动手**：

```bash
rm -rf /tmp/memhunt && cp -r steps/ch17_memory_debug/labs/lab1_memhunt/starter /tmp/memhunt
make -C $LKD_WORK/build-base M=/tmp/memhunt ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
KARGS=slab_debug=FZPU env/vm shell /tmp/memhunt
# inside:
dmesg -n 1
for i in 1 2 3 4 5 6; do dmesg -c >/dev/null; insmod memhunt.ko part=$i; rmmod memhunt
  echo "== $i"; dmesg | grep -E 'BUG kmalloc|overwritten|memhunt:'; done
```

`F` 做一致性检查，`Z` 加红区，`P` 填毒，`U` 记分配和释放者。退出用 `poweroff -f`。

再不带 `KARGS` 跑一遍做对照，这次把循环改成 `for i in 1 2 5 6`。第 3、4 部分会把同一个对象释放两次，弄坏分配器的空闲链表；普通内核往往随后在**无关的函数**里 oops 或卡住（想亲眼看就单独试，卡死时先按 `Ctrl-A`，再按 `X`）。

**你应该看到**（第 1 部分，节选）：

```
[kmalloc Redzone overwritten] 0xffff0000027005d4-0xffff0000027005d4 @offset=1492. First byte 0x0 instead of 0xcc
BUG kmalloc-32 (Tainted: G           O       ): Object corrupt
Allocated in label_dup+0x2c/0x60 [memhunt] age=0 cpu=1 pid=68
```

注意三点：它在 `kfree()` 时才发现，调用栈不是出错的那一行；第 3 部分里「毒被改了」要到下一次分配同一个对象时才查出来；`Freed in` 可能是这个位置很早以前的使用者留下的旧记录。

---

## 做完了？

对照 `solution/`。给每个错写一句「哪种工具能抓、抓到时离现场多远」。对照表：

| 部分 | KASAN | `slab_debug=FZPU` | 什么都不开 |
|---|---|---|---|
| 1 写越界 | 当场 | `kfree` 时 | 静默 |
| 2 读越界 | 当场 | 看不见 | 结果错 |
| 3 释放后写 | 当场 | 下次分配时 | 结果错 |
| 4 重复释放 | 当场 | 当场 | 静默或以后崩 |
| 5 栈越界 | 当场 | 看不见 | 静默 |
| 6 未初始化 | 看不见 | 只靠毒值猜 | 常常静默 |

「结果错」来自 `harness.c` 的检查；实际驱动里往往没人查。

## 想更进一步

- 在普通内核上去掉 `slab_debug` 跑第 6 部分：它通过了。为什么通过不代表没错？
- 读 `mm/kasan/generic.c` 里的 `kasan_cache_create()`：隔离区用的链表指针（free meta）常常就放在已释放对象的开头。如果旧指针写的正是开头几个字节，KASAN 照样报告，但它自己的链表会怎样？

回到：[第 17 章](../../README.md)
