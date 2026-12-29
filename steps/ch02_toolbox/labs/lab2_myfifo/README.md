# Lab 02/2　自己写一个 kfifo

> **你会做出**：一个单生产者、单消费者的字节环：2 的幂大小、下标自由增长、不加锁，用 acquire/release 交接，行为和内核的 `kfifo` 一致。  
> **难度**：★★★  
> **需要先会**：[第 02 章](../../README.md) 第 9 节、[Lab 02/1](../lab1_roster/README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：下标运算：长度、剩余空间、回绕
✓ 第 2 步：分两段复制进出
✓ 第 3 步：获取与释放的顺序，两个线程传 2 MiB
✓ 第 4 步：和内核 kfifo 做 20000 次随机对照
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch02/2 1     # fails for now
```

**你只改 `my/myfifo.c`，里面不许用内核的 kfifo**（`test.sh` 会查源码）。给定的有：

| 文件 | 内容 |
|---|---|
| `myfifo.h` | `struct myfifo`（`buf`、`size`、`mask`、`in`、`out`）和三个可被记录的原语 |
| `harness.c` | 四步测试，`insmod` 时运行；只有它使用内核的 kfifo 做对照 |

`fifo_memcpy()`、`fifo_load_acquire()`、`fifo_store_release()` 和 `memcpy()`、`smp_load_acquire()`、`smp_store_release()` 做同样的事，只是多记一笔「谁先谁后」。

---

## 第 1 步　下标

**做什么**：`myfifo_init` 把大小向上取整到 2 的幂（小于 2 返回 `-EINVAL`）、分配缓冲区、下标清零；写 `myfifo_len`、`myfifo_avail`。

**为什么**：这两个函数决定空和满。它们必须在下标回绕后仍然正确。

**动手**：`TODO(1)`。`roundup_pow_of_two()` 在 `linux/log2.h`。长度只用一次无符号减法，**不要**写 `if (in >= out)`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：下标运算：长度、剩余空间、回绕
    init(100) must succeed
```

改对后是 `✓ 第 1 步：下标运算：长度、剩余空间、回绕`。测试直接把 `in`、`out` 设到接近 2³² 的值上。

---

## 第 2 步　复制

**做什么**：`myfifo_in`、`myfifo_out`：能放多少放多少，返回实际字节数；到缓冲区末尾时分两段复制。

**为什么**：环在内存里是一段直线，跨过末尾要折回开头。

**动手**：`TODO(2)`。第一段长度是 `min(n, size - (in & mask))`，剩下的从 `buf[0]` 开始。`in`、`out` 存累计值，**不要**存取模后的值。这一步先用普通的 `memcpy`。

**你应该看到**：`✓ 第 2 步：分两段复制进出`。没写时是：

```
✗ 第 2 步：分两段复制进出
    in=out=0: in(5) returned 0
```

---

## 第 3 步　屏障

**做什么**：读**对方**下标用 `fifo_load_acquire()`，发布**自己**下标用 `fifo_store_release()`，复制改用 `fifo_memcpy()`。

**为什么**：第 9.1 节。生产者的 release 保证「先有数据，后有新 `in`」；消费者读 `out` 之后的 release 保证「先读完，后腾空间」。

**动手**：`TODO(3)`。自己的下标只有自己写，读它不需要任何屏障。

**你应该看到**：`✓ 第 3 步：获取与释放的顺序，两个线程传 2 MiB`。漏掉时是类似这样（字母是记录到的顺序：A 读、C 复制、R 发布）：

```
✗ 第 3 步：获取与释放的顺序，两个线程传 2 MiB
    myfifo_in: fifo_load_acquire() of the other index must come before the copy (saw CCR)
```

**这个测试的能力有限**，要清楚：它只能看出你有没有在对的位置调用这些原语。把屏障全删掉，两个线程在这台模拟的虚拟机上大概率照样传对：模拟器跑在 x86 主机上，重排很难暴露出来。没测出错，不等于对。

<details><summary>提示</summary>

`myfifo_in` 的顺序：acquire 读 `out`，算空间，复制（一次或两次），release 写 `in`。`myfifo_out` 把 `in` 和 `out` 对调。空间算好之后即使对方又前进了也没关系：可用的只会更多。

</details>

---

## 第 4 步　和内核版一致

**做什么**：写 `myfifo_peek`（读但不取走）和 `myfifo_skip`（丢掉最多 n 字节）。

**为什么**：最后和内核的 `kfifo` 做 20000 次随机操作对照，返回值、数据、长度都要一样。

**动手**：`TODO(4)`。`peek` 和 `out` 只差发不发布下标，让 `out` 调用 `peek`。

**你应该看到**：`✓ 第 4 步：和内核 kfifo 做 20000 次随机对照`。`skip` 没写时是：

```
✗ 第 4 步：和内核 kfifo 做 20000 次随机对照
    round 3: skip(6) differs
```

过了之后打开 `include/linux/kfifo.h` 和 `lib/kfifo.c`，对照你的代码回答：

| 问题 | 内核版 |
|---|---|
| 元素只能是字节吗？ | 任意类型，`esize` 记元素大小，下标按元素数 |
| 缓冲区在哪？ | `kfifo_alloc` 单独分配，或 `DECLARE_KFIFO` 嵌在结构体里 |
| 复制函数在哪里？ | `kfifo_copy_in()`、`kfifo_copy_out()`，也分两段 |
| 用什么屏障？ | `smp_wmb()`，见第 9.1 节的说明 |
| 还有什么？ | 带长度前缀的记录模式、直接和用户空间复制、DMA 散列表 |

---

## 做完了？

再用调试内核跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch02/2`。参考答案在 `solution/`。

## 想更进一步

- 让 `in` 支持多个生产者：在外面加一把自旋锁（[第 20 章](../../../ch20_spinlock/README.md)），想清楚消费者为什么不用改。
- 写 `myfifo_out_to_user()`：`copy_to_user` 中途失败时，`out` 应该前进多少？
- 同样是共享环，[Lab 14/2](../../../ch14_vma_mmap/labs/lab2_drvmmap/README.md) 的另一端在用户态，比较两边的下标约定。

回到：[第 02 章](../../README.md)
