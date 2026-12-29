# mynvme 第 7 步　MSI-X：每个 CPU 一对队列

> **你会做出**：4 个 CPU 各有自己的 SQ、CQ 和中断向量。哪个 CPU 发的命令，中断就回到哪个 CPU。

上一步：[第 6 步](../step06/README.md)。相关背景：[第 22 章](../../../../steps/ch22_interrupts/README.md)第 9 节（中断亲和性）。

---

## 背景

### 一个队列的问题

第 6 步里，所有 CPU 往同一个 SQ 里放命令，抢同一把锁；中断又全打在一个 CPU 上，由它收完所有完成项。盘越快、CPU 越多，这里越是瓶颈。NVMe 的回答是队列可以建很多对：让每个 CPU 用自己的。

### MSI-X：中断就是一次内存写

老式的 PCI 中断是一根电线（INTx），几个设备可能共用，收到了还得挨个问是谁。**MSI-X** 不用电线：设备向一个约定的地址写一个约定的值，中断控制器看到这次写就知道是哪个中断。设备有一张表（本项目 QEMU 给了 8 项），每项是一组“地址 + 数据”，叫一个**向量**。向量不共用，还可以分别指定投给哪个 CPU。

像收银台：不是全店一个铃、听到了去问是谁，而是每个台一个铃。

### 谁对应谁

![CPU、hctx、队列对、向量的对应](images/percpu.svg)

需要对上的有三样：

1. **向量 → CPU**：分配向量时让 PCI 核心按 CPU 分好，这叫**中断亲和性**：

   ```c
   struct irq_affinity affd = { .pre_vectors = 1 };
   nvec = pci_alloc_irq_vectors_affinity(pdev, 2, want + 1,
   				      PCI_IRQ_MSIX | PCI_IRQ_AFFINITY, &affd);
   ```

   `pre_vectors = 1`：向量 0 不参与分配，留给 admin 队列。第 `i` 个 I/O 队列（`qid = i + 1`）用向量 `i + 1`。返回值是实际给到的向量数，可能比要的少。
2. **CQ → 向量**：Create I/O CQ 的 `irq_vector` 字段。
3. **CPU → hctx**：blk-mq 要知道“CPU 2 发的请求进哪个硬件队列”，这就是 `.map_queues`：

   ```c
   blk_mq_map_hw_queues(&set->map[HCTX_TYPE_DEFAULT], &pdev->dev, 1);
   ```

   它按第 `1 + 队列号` 个向量的亲和性来填表，最后那个 `1` 就是跳过 admin 向量。旧资料里的 `blk_mq_pci_map_queues()` 在 6.18 里已经没有了。

### 建几对

取三者最小：可能的 CPU 数（`num_possible_cpus()`）、控制器愿意给的（Set Features 的回答）、拿到的向量数减 1。模块参数 `io_queues` 可以再压低，用来测“几个 CPU 共用一个队列”。

共用队列时，队列的向量亲和性是一组 CPU，例如 0–1；一个中断只投给其中一个。提交端则要靠 `q->lock`（第 3 步就加了）防止两个 CPU 同时写 SQ。

---

## 动手

这一步没有新的给定文件（`mynvme.h`、`debugfs.c`、`Kbuild` 和第 6 步相同），接着改自己第 6 步的代码即可（`env/project start mynvme 7` 什么也不添加）。要写的地方标着 `TODO(7)`：`ioq.c` 和 `io.c`。

**TODO(7) 之一：`ioq.c`**

- 模块参数：`static unsigned int io_queues;`，0 表示每 CPU 一对。
- `mynvme_setup_io_queues()`：算出 `want`，问控制器，用上面的调用分配向量（最少 2 个：admin 一个、I/O 一个），然后循环建队列、`request_irq()`。名字 `mynvme0qN`，每个队列的处理函数拿自己的 `q` 当参数。
- 中途失败：已经建好的队列要全部拆掉。`ctrl->nr_io` 边建边加，拆除函数就能直接复用。

**TODO(7) 之二：`io.c`**：加 `.map_queues`。`set->nr_hw_queues` 已经是 `ctrl->nr_io`，`.init_hctx` 也不用改。

中断处理函数一行不动：第 6 步按队列写它，现在只是多注册了几次。

---

## 测试

```bash
env/project test mynvme 7
```

- `/sys/block/mynvme0n1/mq/` 下的目录数和 `mynvme0q*` 中断数等于 CPU 数；各目录的 `cpu_list` 合起来每个 CPU 恰好一次；
- 把 `dd` 用 `taskset` 绑到每个 CPU 上读，只有对应队列的中断计数增加，并且记在这个队列的 CPU 上；
- 四个 CPU 同时写各自的区域，和 `disk.img` 比；
- 用 `io_queues=2` 再做一遍。

---

## 你应该看到

还没写时：

```
✗ 第 7 步：MSI-X：每个 CPU 一对队列
    mq 目录的个数：应为 4，实际 1
```

写对之后，在 `env/project shell mynvme 7` 里：

```
# insmod mynvme.ko
[   15.303572] mynvme 0000:00:05.0: 4 I/O queues
# grep . /sys/block/mynvme0n1/mq/*/cpu_list
/sys/block/mynvme0n1/mq/0/cpu_list:0
/sys/block/mynvme0n1/mq/1/cpu_list:1
/sys/block/mynvme0n1/mq/2/cpu_list:2
/sys/block/mynvme0n1/mq/3/cpu_list:3
# taskset 4 dd if=/dev/mynvme0n1 of=/dev/null bs=4k count=100 iflag=direct
100+0 records in
100+0 records out
# grep mynvme /proc/interrupts
 21:          0          0          0          0 ITS-PCI-MSIX-0000:00:05.0   1 Edge      mynvme0q1
 22:          0          0          0          0 ITS-PCI-MSIX-0000:00:05.0   2 Edge      mynvme0q2
 23:          0          0        101          0 ITS-PCI-MSIX-0000:00:05.0   3 Edge      mynvme0q3
 24:          0          0          0          0 ITS-PCI-MSIX-0000:00:05.0   4 Edge      mynvme0q4
```

`taskset 4` 是掩码 `0b100`，即 CPU 2。101 次里有 1 次来自加载时扫分区表。再看换成两对队列：

```
# rmmod mynvme; insmod mynvme.ko io_queues=2
[   27.384090] mynvme 0000:00:05.0: 2 I/O queues
# grep . /sys/block/mynvme0n1/mq/*/cpu_list
/sys/block/mynvme0n1/mq/0/cpu_list:0, 1
/sys/block/mynvme0n1/mq/1/cpu_list:2, 3
```

本项目不给性能数字：虚拟机全靠软件模拟 CPU，测出来的快慢说明不了真机。

---

## 出错了怎么查

逐个改坏正确代码后实测：

| 改坏了什么 | 现象 |
|---|---|
| `blk_mq_map_hw_queues()` 的偏移写 0 | `在 CPU 0 上读：mynvme0q2 的中断到了 CPU 1，它不归这个队列` |
| 漏了 `pre_vectors = 1` | 亲和性把 5 个向量分给 CPU，和队列错位：`mq 目录的个数：应为 4，实际 3` |
| 所有 CQ 的 `irq_vector` 都填 1 | 别的队列的完成没人收，加载后卡住 |
| 漏了 `.map_queues` | **测试照样通过** |

最后一行要解释，这不是测试偶然放过。默认的 `blk_mq_map_queues()`（`block/blk-mq-cpumap.c`）和中断亲和性的分配（`kernel/irq/affinity.c`）调用同一个函数 `group_cpus_evenly()` 给 CPU 分组；我们只有一组向量，传进去的组数又都是队列数，两张表必然一样。`pre_vectors` 留出的向量不参与分组，也影响不到它。所以从外面观察（`mq/*/cpu_list`、`/proc/interrupts`、debugfs）分不出有没有写这个回调，测试没法查它。

仍然要写：两张表相同依赖的是“只有一组向量”。驱动一旦把向量分成几组（内核的 `nvme` 驱动可以分读、写两组），或者总线给出的亲和性不是这样分的（`blk_mq_map_hw_queues()` 问的是总线的 `irq_get_affinity`），默认映射就对不上了。映射应当从中断亲和性取，而不是指望两边算得一样。

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`nvme_setup_irqs()`、`nvme_setup_io_queues()`、`nvme_pci_map_queues()`。内核驱动还把队列分成默认、读、轮询三类（`write_queues`、`poll_queues` 参数），用 `calc_sets` 分组算亲和性。`blk_mq_map_hw_queues()` 在 `block/blk-mq-cpumap.c`，只有十几行，值得读。

## 想一想

<details><summary>每 CPU 一个队列了，提交时的锁能不能去掉？</summary>

一般不能。队列数可能少于 CPU 数（`io_queues=2`，或控制器给得少），这时两个 CPU 共用一个 SQ。即使一一对应，任务也可能在提交途中被抢占、迁移。没有竞争时拿自旋锁很便宜。
</details>

<details><summary>中断和 INTx 相比，MSI-X 还少了什么麻烦？</summary>

共享线上的处理函数要读设备寄存器判断“是不是我的”；MSI-X 不共享，不用读。MSI 是一次普通的写，和设备之前写数据的 DMA 保持顺序，所以中断到达时 CQ 项已经在内存里。
</details>

到这里，`mynvme` 能当一块普通的盘用了。[第 8 步](../step08/README.md)处理它最大的缺口：命令超时和控制器重置。
