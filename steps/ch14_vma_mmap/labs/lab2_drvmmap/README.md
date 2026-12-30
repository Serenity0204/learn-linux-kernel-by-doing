# Lab 14/2　驱动 mmap

> **你会做出**：`/dev/lkdring`。驱动把 5 页内存映射给用户，内核往环形队列里生产记录，用户程序不用系统调用就能读走。  
> **难度**：★★★  
> **需要先会**：[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 14 章](../../README.md)、[第 05 章](../../../ch05_cache_barriers/README.md)的 acquire／release

---

## 目标

```
✓ 第 1 步：把页映射给用户，支持偏移
✓ 第 2 步：拒绝越界、私有、可执行和扩大
✓ 第 3 步：用 open/close 数清映射
✓ 第 4 步：内核当生产者，不信任 tail
    filled, refilled, and two bad tails refused
✓ 第 5 步：用户态消费 20 万条记录
    200000 records consumed in order, last: "record 200265"
```

布局写在 `ring.h` 里，驱动和用户程序共用：

| 页 | 内容 |
|---|---|
| 0 | `struct lkdr_hdr`：`head`（内核写）、`tail`（用户写）、`nslots`、`slot_size` |
| 1–4 | 256 个槽，每个 64 字节 |

`head` 和 `tail` 是一直增加的 32 位计数，槽下标是它对 256 取余。`head - tail` 就是没读走的条数，回绕时这个减法仍然对。

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch14/2 1     # fails for now
```

改 `my/lkdring.c`（第 1–4 步）和 `my/user/consume.h`（第 5 步）。`my/host/ringcheck.c` 是第 5 步的检查工具，不用改。页的分配、清零、设备注册和 sysfs 计数文件已经写好。

---

## 第 1 步　映射

**做什么**：`->mmap` 把用户要的那几页插进 VMA，从 `vm_pgoff` 指定的那页开始。

**为什么**：`mmap` 进来时只有一个空的 VMA，页表要你填。用户可以只映射一部分。

**动手**：`TODO(1)`。`vma_pages()`、`vm_insert_page()`，逐页插入。

**你应该看到**。起始代码：

```
✗ 第 1 步：把页映射给用户，支持偏移
    mmap of all 5 pages failed (errno: Invalid argument)
```

改对后是 `✓ 第 1 步：把页映射给用户，支持偏移`。

---

## 第 2 步　说不

**做什么**：拒绝：超出 5 页的请求、`MAP_PRIVATE`、`PROT_EXEC`。事后 `mprotect` 打开执行权限、`mremap` 扩大，也要挡住。

**为什么**：`vm_pgoff` 和长度都是用户给的。漏查范围，就是把别的内核内存交出去。

**动手**：`TODO(2)`。`vm_flags_clear()`、`vm_flags_set()`；`VM_MAYSHARE`、`VM_EXEC`、`VM_MAYEXEC`、`VM_DONTEXPAND`、`VM_DONTDUMP`。范围检查要写得不会溢出。（判断“是不是私有映射”看 `VM_MAYSHARE`：只读打开的 fd 做的 `MAP_SHARED` 映射没有 `VM_SHARED`。）

**你应该看到**：`✓ 第 2 步：拒绝越界、私有、可执行和扩大`。

<details><summary>提示</summary>

先判 `vm_pgoff >= LKDR_NPAGES`，再判 `n > LKDR_NPAGES - vm_pgoff`。检查要放在插入任何页之前。

</details>

---

## 第 3 步　数映射

**做什么**：让 `/sys/class/misc/lkdring/mappings` 始终等于“现在有几个 VMA 映射着这个环”。

**为什么**：真驱动要靠它知道能不能停 DMA、释放缓冲区。一个 VMA 可能被 `fork` 复制、被部分 `munmap` 切成两个。

**动手**：`TODO(3)`。`struct vm_operations_struct` 的 `open`、`close`，挂到 `vma->vm_ops`。注意第一次 `mmap` 时谁都不会替你调 `open`。

**你应该看到**：`✓ 第 3 步：用 open/close 数清映射`。漏掉第一次计数时，前两步的映射只减不加，测试报 `before mmap: expected 0 mappings, got -4`。

---

## 第 4 步　内核当生产者

**做什么**：`ioctl(LKDR_FILL)` 把空槽全部写满（`seq`、`square = seq * seq`、`text = "record N"`），更新 `head`，返回写了几条。`tail` 不合理时返回 `-EINVAL`。

**为什么**：共享内存里用户能写任何值。内核自己的 `head` 存一份私有的，`hdr->head` 只用来公布；读来的 `tail` 先检查再用。

**动手**：`TODO(4)`。一把 mutex（两个进程可能同时 `ioctl`）、`smp_load_acquire(&hdr->tail)`、`smp_store_release(&hdr->head, ...)`。先写记录，后公布 `head`。

**你应该看到**：

```
✓ 第 4 步：内核当生产者，不信任 tail
    filled, refilled, and two bad tails refused
```

<details><summary>提示</summary>

合法时 `head - tail <= LKDR_NSLOTS`（无符号减法）。`tail` 超过 `head` 时差值回绕成很大的数，同一个判断就能抓住。

</details>

内存序写错时，上面的测试多半照样通过。可以看一眼生成的指令：acquire 读是 `ldar`，release 写是 `stlr`（`ring_fill()` 被内联进了 `ring_ioctl()`）。

```bash
aarch64-linux-gnu-objdump -d --no-show-raw-insn $LKD_WORK/labs/base/ch14-2-my/lkdring.ko | grep -E 'ring_ioctl>:|ldar|stlr'
```

参考实现的输出：

```
00000000000000b0 <ring_ioctl>:
  f8:	ldar	w20, [x0]
 190:	stlr	w3, [x0]
```

这只说明指令在，位置对不对要自己看代码：`ldar` 读 `tail`，在写槽之前；`stlr` 写 `head`，在写槽之后。

---

## 第 5 步　用户态消费

**做什么**：写 `ring_pop()`：空则返回 0，否则取出最旧的一条，推进 `tail`。

**为什么**：这是“不用系统调用读数据”的另一半。顺序错了，会读到写了一半的记录，或让生产者覆盖你还没读完的槽。

**动手**：`my/user/consume.h` 的 `TODO(5)`。用 `__atomic_load_n(..., __ATOMIC_ACQUIRE)` 和 `__atomic_store_n(..., __ATOMIC_RELEASE)`。想清楚哪个访问和内核的哪个配对。

**你应该看到**：

```
✓ 第 5 步：用户态消费 20 万条记录
    200000 records consumed in order, last: "record 200265"
```

这一步用弱顺序写错了也可能通过：模拟器很少表现出重排。换一个不靠运气的工具查：ThreadSanitizer 在你的电脑上直接运行同一个 `consume.h`，由一个线程扮演驱动。它不等 CPU 真的重排，只要发现某条记录的读或覆盖之间缺了 release／acquire 配对就报告。

```bash
gcc -O1 -g -fsanitize=thread -pthread -Imy -Imy/user -o /tmp/ringcheck my/host/ringcheck.c && /tmp/ringcheck
```

这条命令在 lab 目录（`steps/ch14_vma_mmap/labs/lab2_drvmmap`）里运行。正确时只有一行：

```
100000 records consumed
```

把读 `head` 或写 `tail` 改成 `__ATOMIC_RELAXED` 再跑，会出现 `WARNING: ThreadSanitizer: data race`（试了各 20 次，每次都报）。如果它一启动就报 `unexpected memory mapping`，在 `/tmp/ringcheck` 前面加 `setarch -R`（这种情况未在本环境验证）。

---

## 做完了？

- 这个环只支持**一个**消费者。两个进程同时 `ring_pop()` 会怎样？
- `close(fd)` 之后映射还在，这时能 `rmmod` 吗？为什么？

## 想更进一步

- 把 `vm_insert_page()` 循环换成 `vm_map_pages()`，读读它在 `mm/memory.c` 里替你查了什么、返回什么错误码。
- 加 `->poll`（[第 08 章](../../../ch08_waiting/README.md)），让空队列时消费者能睡。

回到：[第 14 章](../../README.md)
