# mynvme 第 5 步　I/O 队列、PRP 和 DMA：读写扇区

> **你会做出**：一对 I/O 队列，和一个能把任意几个扇区读进、写出内存的函数。向 debugfs 写一行 `write 100 1`，数据就落进了虚拟机外面的磁盘文件。

上一步：[第 4 步](../step04/README.md)。相关背景：[第 11 章](../../../../steps/ch11_pci_dma/README.md)第 7、8 节（coherent 与 streaming 映射、DMA pool）。

---

## 背景

### admin 队列不管读写

读写命令走另外的 **I/O 队列**。它们和 admin 队列长得一样，但要由我们用 admin 命令向控制器申请。这就像开新账户要到柜台办，办好以后转账不用再排柜台。

![建一对 I/O 队列的命令顺序](images/queues.svg)

先用 Set Features 问能建几对。回答的格式和第 3 步的 Get Features 一样（两个“数量减 1”拼在一个 32 位里），而且**不一定等于你要的数**：要 1 对，QEMU 照样回答它最多能给的数。取两者较小值。

然后是 Create I/O CQ 和 Create I/O SQ。命令里要给队列内存的 DMA 地址（`prp1`）、大小（项数减 1）、队列号 `qid`，以及 `NVME_QUEUE_PHYS_CONTIG`（内存是物理连续的一整块）。SQ 还要指定它的完成项放进哪个 CQ。这一步的 CQ 不开中断，照第 3 步那样轮询。

### PRP：数据在哪里

读写命令要说清楚数据缓冲区在哪。缓冲区在虚拟地址上连续，物理上却是一页一页分散的。NVMe 的办法是 **PRP**（Physical Region Page）：像搬家清单，一项写一页的地址。

![PRP 的三种情况](images/prp.svg)

规则只有几条：

1. `PRP1` 是第一段数据的地址，可以从页的中间开始（地址要是 4 的倍数）。它管到这一页的末尾。
2. 剩下的数据不超过一页：`PRP2` 就是那一页的地址。
3. 剩下的超过一页：`PRP2` 是一张 **PRP list** 的地址，表里每项 8 字节，依次写各页地址。
4. 除了第一个，每个地址都必须是页首。所以中间不能有“半页”。

清单里最多几项？一张表占一页，能放 512 项，即 2 MiB；我们一条命令最多 256 KiB，一张表足够。更大的传输要把多张表链起来（表的最后一项指向下一张），这里不做。

PRP list 是又小又要频繁分配的、设备要读的内存，正是 **DMA pool** 的用途：`dma_pool_alloc()` 从预先备好的 coherent 页里切。

### 两种 DMA 映射，各管一摊

| 内存 | 怎么拿到 DMA 地址 | 为什么 |
|---|---|---|
| SQ、CQ、PRP list | coherent（`dma_alloc_coherent`、`dma_pool`） | 生命期长，双方随时读写 |
| 数据缓冲区 | streaming（`dma_map_sg` / `dma_unmap_sg`） | 缓冲区是别人的，只在传输期间借给设备 |

数据缓冲区用 **scatterlist** 描述：一个数组，每项是“哪一页、从哪里起、多长”。`dma_map_sg()` 之后，用 `sg_dma_address()`、`sg_dma_len()` 取设备看到的地址和长度。映射期间缓冲区归设备，CPU 不要碰。

probe 里还要告诉 DMA 层两件事，缺了会出很隐蔽的错：

- `dma_set_min_align_mask(dev, PAGE_SIZE - 1)`。有时 DMA 层不能让设备直接访问你的页，会换一块**中转缓冲区**（swiotlb：设备地址位数不够、某些加密虚拟机等场合）。PRP 把页内偏移当真，中转缓冲区必须保持同样的偏移，这一行就是这个要求。本项目实测：去掉它，再用内核参数 `swiotlb=force` 启动，写命令**报告成功，盘上的内容却是错的**。
- `dma_set_max_seg_size(dev, UINT_MAX)`。默认值是 64 KiB，而物理相邻的页会被合并成更大的段。PRP 对段长没有限制。第 6 步的请求会用到它。

---

## 动手

```bash
env/project start mynvme 5
```

它给你新版的 `mynvme.h`、`regs.h`、`debugfs.c`、`Kbuild`，和三个 stub：`ioq.c`、`prp.c`、`rw.c`。要写的地方标着 `TODO(5)`（`grep -rn 'TODO(5)' projects/mynvme/my` 能列出来）；你自己写过的 `pci.c`、`ctrl.c`、`admin.c` 原样保留。

给定的 debugfs 多了两个文件：

- `data`：一块内核缓冲区，`cat 文件 > data` 装入要写的内容，`cat data` 读出最近一次读到的内容。
- `io`：写 `read|write 起始块 块数 [页内偏移]`。给定代码分配一串**不相邻的页**，组成 scatterlist，然后调用你的 `mynvme_rw_sync()`。读之前页里填满 `0xee`。

**TODO(5) 之一：`ioq.c`**

- `int mynvme_setup_io_queues(struct mynvme_ctrl *ctrl)`：问数量（要 1 对）；`mynvme_queue_alloc(ctrl, &ctrl->io[0], 1, MYNVME_IOQ_DEPTH)`；`mynvme_queue_init()`；建 CQ，再建 SQ；成功后 `ctrl->nr_io = 1`。SQ 建失败要把刚建的 CQ 删掉。
- `void mynvme_remove_io_queues(struct mynvme_ctrl *ctrl)`：先删 SQ，再删 CQ。
- 命令视图是 `cmd.features`、`cmd.create_cq`、`cmd.create_sq`、`cmd.delete_queue`，都在 `<linux/nvme.h>`。

**TODO(5) 之二：`prp.c`**：`mynvme_setup_prp()`，声明在 `mynvme.h`。输入是映射好的 scatterlist 和总长度，输出填进 `cmd->common.dptr`；用到表时从 `ctrl->prp_pool` 分配（`GFP_ATOMIC`，第 6 步它在不能睡眠的地方调用），经 `list`、`list_dma` 交给调用者去还。一个段可能有好几页，别假设“一段就是一页”。

<details><summary>提示：用一个“游标”走 scatterlist</summary>

记三样东西：当前段、下一个字节的 DMA 地址、这一段还剩几个字节。写一个 `advance(n)`：地址加 n、余量减 n，减到 0 就 `sg_next()`。之后整个函数就是：填 PRP1，前进到页尾；剩下的每次前进一页。
</details>

**TODO(5) 之三：`rw.c`（连同 `ctrl.c`、`admin.c`）**：`mynvme_rw_sync()`。

1. `dma_map_sg()`，方向由读写决定（`DMA_TO_DEVICE` / `DMA_FROM_DEVICE`），返回 0 表示失败。
2. 命令：`cmd.rw.opcode` 是 `nvme_cmd_read` 或 `nvme_cmd_write`，`nsid`，`slba`（起始逻辑块），`length` 是**块数减 1**。
3. 填 PRP，编号，提交到 `ctrl->io[0]`，用 `read_poll_timeout()` 等。
4. 归还 PRP list，`dma_unmap_sg()`。传给它的 `nents` 是当初传给 map 的那个数，不是 map 的返回值。

**超时是这一步最要紧的分支。** 此时缓冲区还借给设备。先让控制器停下来，**然后**才能 unmap 和返回。第 3 步在 `admin.c` 里写过这段停控制器的代码，现在两处要用，把它搬到 `ctrl.c`，取名 `mynvme_ctrl_kill()`：置 `ctrl->dead` 和 `ctrl->admin.dead`，disable，disable 失败再 `pci_clear_master()`。

**TODO(5) 之四：`pci.c`**：上面两个 `dma_set_*`；`dmam_pool_create()` 建 `prp_pool`（一项一页）；Identify 之后 `mynvme_setup_io_queues()`；`remove` 里停控制器之前 `mynvme_remove_io_queues()`。模块参数说明里加上 `noiodb`（I/O 队列的门铃丢失，注入点在给定的 `regs.h`）。

---

## 测试

```bash
env/project test mynvme 5
```

磁盘映像 `disk.img` 就在虚拟机的 `/mnt` 里，测试可以**绕过你的驱动**直接读写它。所以它不只做“写了再读回来”（驱动两头错得一样时，这种测法看不出来），而是分开验证：

- 写：用驱动写随机数据，直接从 `disk.img` 读出来比；并检查前后相邻的扇区没有被碰。
- 读：直接往 `disk.img` 写随机数据，再用驱动读出来比。
- 长度和偏移覆盖一页、两页、要用 PRP list 三种情况，最大 256 KiB。
- 读超出容量的扇区，要得到状态 `LBA Out of Range`（0x80），之后照常工作。
- `noiodb`：I/O 超时，要求控制器已被停用。

第 6 步起 `io`、`data` 会被块设备取代，这些长度和偏移的用例改从 `/dev/mynvme0n1` 走。

---

## 你应该看到

还没写时：

```
✗ 第 5 步：I/O 队列与 PRP：读写扇区
sh: write error: Operation not supported
    写（扇区 100 起 1 个扇区，缓冲区页内偏移 0）失败
```

写对之后，在 `env/project shell mynvme 5` 里：

```
# insmod mynvme.ko
# cd /sys/kernel/debug/mynvme/0000:00:05.0
# echo 'hello nvme' > /tmp/h; head -c 512 /dev/zero | cat /tmp/h - | head -c 512 > data
# echo 'write 100 1' > io; cat io
status=0x0
# dd if=/mnt/disk.img bs=512 skip=100 count=1 2>/dev/null | head -1
hello nvme
# echo 'read 100 1 2048' > io; head -1 data
hello nvme
# echo 'read 262144 1' > io; cat io
sh: write error: Input/output error
status=0x4080
```

最后一条读的是第 262144 块，盘上只有 0–262143。`0x4080` = DNR（`0x4000`）+ LBA Out of Range（`0x80`）。

设备看到的 PRP，可以让 QEMU 打印出来：

```bash
QEMU_EXTRA='-trace pci_nvme_read -trace pci_nvme_map_addr -trace pci_nvme_map_prp' env/project shell mynvme 5
```

执行 `echo 'read 0 32 512' > io`（32 块，页内偏移 512），本项目得到：

```
pci_nvme_read cid 0 nsid 1 nlb 32 count 16384 lba 0x0
pci_nvme_map_prp trans_len 3584 len 16384 prp1 0x423e9200 prp2 0x42448000 num_prps 5
pci_nvme_map_addr addr 0x423e9200 len 3584
pci_nvme_map_addr addr 0x42446000 len 4096
pci_nvme_map_addr addr 0x42445000 len 4096
pci_nvme_map_addr addr 0x4247e000 len 4096
pci_nvme_map_addr addr 0x4244e000 len 512
```

地址每次运行都不同，长度应当一样。

---

## 出错了怎么查

逐个改坏正确代码后实测：

| 改坏了什么 | 现象 |
|---|---|
| 先建 SQ 后建 CQ | `cannot create I/O queue 1: 0x4100`（Completion Queue Invalid） |
| `length` 没有减 1 | `写（…1 个扇区…）改动了范围之外的扇区` |
| PRP1 当成总是页首（忽略页内偏移） | 带偏移的写“报告成功，disk.img 里的内容却不对” |
| PRP list 里的地址按 PRP1 往后累加 | 到第一个需要表的用例时内容不对 |
| 超过两页时也把 `PRP2` 当数据页，不建表 | 需要表的写返回 `Input/output error` |
| 漏了 `dma_unmap_sg()` | 普通内核上测试**照样通过**；debug 内核在卸载时报 `DMA-API: ... device driver has pending DMA allocations while released from device` |

最后一行说明为什么每一步都要在 debug 内核上再跑一次。先 `env/build-kernel.sh blkdebug`（本项目用的调试内核，原因见第 6 步），再 `CONFIG=debug env/project test mynvme 5`。

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`adapter_alloc_cq()`、`adapter_alloc_sq()`、`nvme_setup_io_queues()`；PRP 在 `nvme_pci_setup_data_prp()`。6.18 的内核驱动不再用 scatterlist，而是用新的 `blk_rq_dma_map_iter_start()` 一段段取地址，还支持 **SGL**（Scatter Gather List，每项带长度，没有页对齐的限制）。我们用更直观的 `dma_map_sg()` 加 PRP。

## 想一想

<details><summary>PRP 和 SGL 各有什么好处？</summary>

PRP 简单：设备只要按页走。代价是每页一项，缓冲区中间不能有半页。SGL 每项是“地址 + 长度”，一大段连续内存一项就够，也不要求页对齐；硬件和驱动都更复杂。
</details>

<details><summary>超时后能不能只 unmap、释放缓冲区，不停控制器？</summary>

不能。超时只说明驱动不等了，设备可能仍在执行这条命令。unmap 之后这些页会被别人用，迟到的 DMA 写进去，就是一次查不出来源的内存损坏。
</details>

下一步：[第 6 步](../step06/README.md)，接进块层。
