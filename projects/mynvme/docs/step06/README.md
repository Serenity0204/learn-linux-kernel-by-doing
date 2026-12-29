# mynvme 第 6 步　blk-mq：出现 /dev/mynvme0n1

> **你会做出**：一个真正的块设备。`dd`、`mkfs`、`mount` 都能用在上面，完成靠中断通知；驱动在有进程读写时被解绑，也能干净地退场。

上一步：[第 5 步](../step05/README.md)。相关背景：[第 27 章](../../../../steps/ch27_vfs_block/README.md)第 10、11 节（bio、request、blk-mq）、[第 22 章](../../../../steps/ch22_interrupts/README.md)（中断处理函数）。

---

## 背景

### 块层替你做什么

文件系统和页缓存不认识 NVMe。它们把“读写哪些扇区、数据放哪些页”交给**块层**。块层合并、拆分、排队之后，把一个个 **request** 递给驱动。驱动要登记三样东西：

| 对象 | 是什么 |
|---|---|
| `struct blk_mq_tag_set` | 有几个硬件队列、每个多深、回调函数是哪些 |
| `struct request_queue` 和 `queue_limits` | 这块盘能吃下什么样的请求 |
| `struct gendisk` | 磁盘本身：名字、容量，`/dev` 里看到的东西 |

**hctx**（hardware context）是块层眼里的一个硬件队列，这一步只有一个，对应我们的那对 I/O 队列。

### 一个请求的一生

![一个请求从 read 到返回](images/request.svg)

驱动写两个回调和一个中断处理函数：

- `.queue_rq`：拿到一个 request，映射、组命令、`blk_mq_start_request()`、提交。它返回时命令还没做完。
- 中断处理函数：读 CQ，按命令号找到 request，调 `blk_mq_complete_request()`。
- `.complete`：解除映射，`blk_mq_end_request()`，等在那里的进程被唤醒。

`blk_mq_complete_request()` 只是说“硬件做完了”，它安排 `.complete` 在合适的 CPU 上运行；`blk_mq_end_request()` 才把结果交还给上层，之后这个 request 就不归你了。

### tag：取餐号

同时在路上的请求可能有几十个，完成项只带回一个 16 位的 `command_id`。blk-mq 给每个在途请求一个 **tag**，范围是 0 到 `queue_depth - 1`，像取餐号：号没还回来之前不会发给别人。把它直接当 `command_id`，收完成项时用 `blk_mq_tag_to_rq()` 反查。

![tag 怎样把完成项对回请求](images/tags.svg)

tag 也顺便解决了第 3 步留下的问题：`queue_depth` 设成 63（队列 64 项），SQ 就永远不会满；第 64 个请求在块层等号。

### 告诉块层别给什么

`queue_limits` 是驱动和块层的合同。分配磁盘时一次填好：

| 字段 | 值 | 原因 |
|---|---|---|
| `logical_block_size` | Identify 的块大小 | 命令以逻辑块为单位 |
| `max_hw_sectors` | min(`max_bytes`, `dma_max_mapping_size()`) / 512 | MDTS；中转缓冲区一次能换的大小 |
| `max_segments` | 64 | pdu 里的 scatterlist 只有这么大 |
| `virt_boundary_mask` | `PAGE_SIZE - 1` | PRP 不能描述“半页接半页” |
| `dma_alignment` | 3 | PRP1 要求 4 字节对齐；默认是 511 |
| `features` | `vwc` 时 `BLK_FEAT_WRITE_CACHE` | 有写缓存，块层才会发 flush |

第二行里的 `dma_max_mapping_size(dev)` 平时没有上限，只有走 swiotlb 中转时才起作用（第 5 步提过它）：此时一次映射最多 252 KiB。合同里不写明这一点，块层照样发来 256 KiB 的请求，`dma_map_sg()` 每次都失败，`queue_rq` 返回 `BLK_STS_RESOURCE`，块层一遍遍重试，进程永远等下去。本项目实测：`max_hw_sectors` 只用 `max_bytes` 时，用内核参数 `swiotlb=force` 启动，一次直接写 256 KiB（缓冲区物理连续、从页内偏移 2048 开始）不返回；加上之后正常完成，`max_hw_sectors_kb` 变成 252。想这样启动虚拟机：在命令前加 `KARGS=swiotlb=force`（本步的测试期待 256，这时会在这一项报错，属于预期）。

**flush** 是一个没有数据的请求（`REQ_OP_FLUSH`），要求把写缓存落盘；`fsync` 和文件系统日志靠它。这一步没有声明 `BLK_FEAT_FUA`（第 10 步加上），需要 FUA（这一次写直接落盘）时，块层会改成“写完再 flush”。

旧教程里的 `blk_queue_logical_block_size()`、`blk_queue_max_hw_sectors()` 这类设置函数和 `BLK_MQ_F_SHOULD_MERGE`，在 6.18 里已经没有了。

### 中断从哪来

这一步用**一个** MSI-X 向量（MSI-X 是 PCI 的消息中断，第 7 步细讲）：`pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSIX)`，再 `request_irq(pci_irq_vector(pdev, 0), ...)`。建 CQ 时多给 `NVME_CQ_IRQ_ENABLED` 和 `irq_vector = 0`。admin 队列照旧轮询。

第 3 步的 `pci_intx(pdev, 0)` 保留：它管的是启用 MSI-X **之前**那段时间的 admin 命令。启用和释放 MSI-X 时，PCI 核心会自己关、开 INTx。

---

## 动手

```bash
env/project start mynvme 6
```

它给你新版的 `mynvme.h`、`debugfs.c`、`Kbuild` 和 stub `io.c`，并删掉被块层取代的 `rw.c`。要写的地方标着 `TODO(6)`：`io.c`、`ioq.c`、`pci.c`、`queue.c`。

`debugfs.c` 去掉了 `io` 和 `data`：I/O 队列从现在起归块层，不能再有第二个人往里塞命令。

**TODO(6) 之一：`queue.c`**：`mynvme_queue_alloc()` 里初始化新的 `q->cq_lock`。

**TODO(6) 之二：`io.c`**

先定义每个请求附带的数据（`set->cmd_size` 告诉 blk-mq 多大，`blk_mq_rq_to_pdu()` 取出）：映射了几段、PRP list 的两个地址、完成状态、scatterlist 数组。

- `queue_rq`：`ctrl->dead` 时返回 `BLK_STS_IOERR`。按 `req_op(rq)` 分出 flush、读、写，其他返回 `BLK_STS_NOTSUPP`。读写时 `slba` 由 `blk_rq_pos(rq)` 换算（它永远以 512 字节扇区计），长度来自 `blk_rq_bytes(rq)`。映射用 `sg_init_table()`、`blk_rq_map_sg()`、`dma_map_sg()`，再调你的 `mynvme_setup_prp()`。**所有可能失败的事都做完，才 `blk_mq_start_request()`，然后提交。** 资源不够返回 `BLK_STS_RESOURCE`，块层过一会儿重试。
- `mynvme_irq()`：拿 `cq_lock`，循环 `mynvme_poll_cqe()`。`command_id` 是设备给的，查出来的 request 要确认存在并且状态是 `MQ_RQ_IN_FLIGHT`。记下状态，然后：

  ```c
  if (!blk_should_fake_timeout(rq->q))
  	blk_mq_complete_request(rq);
  ```

  `blk_should_fake_timeout()` 现在总是假，第 10 步的故障注入靠它“丢掉”一个完成。一个 CQ 项都没读到就返回 `IRQ_NONE`。
- `.complete`：unmap、归还 PRP list、`blk_mq_end_request()`。
- `.init_hctx`：`hctx->driver_data = &ctrl->io[hctx_idx]`。
- `mynvme_disk_add()`：填 tag set，`blk_mq_alloc_tag_set()`；`blk_mq_alloc_disk(set, &lim, ctrl)`；设 `fops`（带 `.owner = THIS_MODULE`）、`disk_name`、`set_capacity()`（单位 512 字节）；最后 `device_add_disk(&pdev->dev, disk, NULL)`。它返回之前 I/O 就会到来（扫分区表），所以一切必须已经就绪。
- `mynvme_disk_remove()`：`del_gendisk()`，`put_disk()`。

**TODO(6) 之三：`ioq.c`**：分配向量；`q->vector = 0`；Create CQ 开中断；建好队列后 `request_irq()`，名字用 `mynvme0q1`。`remove` 里先删队列，再 `free_irq()`，最后 `pci_free_irq_vectors()`。这两样不归 devres 管，每条出错路径都要自己释放。

**TODO(6) 之四：`pci.c`**：用 `ida_alloc()` 给 `ctrl->instance` 编号（磁盘名和中断名里的 `0`）；`probe` 的**最后一步**是 `mynvme_disk_add()`。

### remove 的顺序

这是本步最容易被 review 挑出来的地方：

1. `mynvme_debugfs_remove()`
2. `mynvme_disk_remove()`：`del_gendisk()` 先把脏数据写回，不再接收新请求，**冻结队列**直到在途请求全部完成，然后磁盘消失。它需要控制器和中断都还活着。
3. `mynvme_remove_io_queues()`：删队列、`free_irq()`
4. `blk_mq_free_tag_set()`：中断处理函数会查 tag 表，所以放在 `free_irq()` 之后
5. 停控制器、关 bus master

不需要自己调 freeze、quiesce：`del_gendisk()` 里已经做了。仍然开着 `/dev/mynvme0n1` 的进程，之后的读写会得到错误。

---

## 测试

```bash
env/project test mynvme 6
```

除了第 5 步的全部 PRP 用例改走块设备（`tests/user/odirect.c` 能让缓冲区从页的中间开始，`dd` 做不到）以外，测试还会：

- 核对容量和各项 `queue/` 属性；
- 8 MiB 随机数据直接写入，和 `disk.img` 比，再分别绕过、经过页缓存读回；`bs=6144`（不是整页）的读写；
- 确认中断计数增加、`fsync` 产生了 flush；
- `mke2fs`、挂载、挂着时 `rmmod` 应当失败、重新加载后文件还在；
- 页缓存里留着没写回的数据时解绑驱动，数据必须到盘上；
- 四个进程正在读写时解绑驱动，重复三次。

---

## 你应该看到

还没写时：

```
- 第 5 步：这次跳过（它的用例要等 /dev/mynvme0n1 出现后经块设备重做）
✗ 第 6 步：blk-mq：/dev/mynvme0n1
    缺少块设备 /dev/mynvme0n1
```

写对之后，在 `env/project shell mynvme 6` 里（先 `insmod mynvme.ko`）：

```
# cd /sys/block/mynvme0n1/queue; grep . logical_block_size max_hw_sectors_kb max_segments virt_boundary_mask write_cache scheduler
logical_block_size:512
max_hw_sectors_kb:256
max_segments:64
virt_boundary_mask:4095
write_cache:write back
scheduler:none [mq-deadline] 
# grep mynvme /proc/interrupts
 20:          0          0          2          0 ITS-PCI-MSIX-0000:00:05.0   0 Edge      mynvme0q1
# dd if=/dev/urandom of=/tmp/a bs=1M count=8 2>/dev/null
# dd if=/tmp/a of=/dev/mynvme0n1 bs=1M oflag=direct
8+0 records in
8+0 records out
# echo 3 > /proc/sys/vm/drop_caches; cmp -n 8388608 /tmp/a /dev/mynvme0n1 && echo same
same
# grep mynvme /proc/interrupts
 20:          0          0         85          0 ITS-PCI-MSIX-0000:00:05.0   0 Edge      mynvme0q1
# mke2fs /dev/mynvme0n1 >/dev/null; mkdir /tmp/m; mount -t ext4 /dev/mynvme0n1 /tmp/m
# echo hi > /tmp/m/f; rmmod mynvme
rmmod: can't unload module 'mynvme': Resource temporarily unavailable
# umount /tmp/m; rmmod mynvme
```

记下一件事：4 个 CPU，中断**全落在同一个 CPU** 上。这是第 7 步要改的。

---

## 出错了怎么查

逐个改坏正确代码后实测：

| 改坏了什么 | 现象 |
|---|---|
| 漏了 `blk_mq_start_request()` | `completion for unknown tag 40`，`insmod` 卡住（第一个请求是扫分区表的读，永远不结束） |
| `command_id` 固定填 0 | `completion for unknown tag 0`，同样卡住 |
| 漏了 `virt_boundary_mask` | `queue/virt_boundary_mask：应为 4095，实际 0` |
| `remove` 里先删队列，后 `del_gendisk()` | `unbind 卡住了 20 秒`：回写的请求进了已经删掉的队列 |
| 漏了 `dma_set_max_seg_size()` | 普通内核没有现象；debug 内核报 `DMA-API: ... mapping sg segment longer than device claims to support` |

“卡住”是因为还没有超时处理：blk-mq 到时间（默认 30 秒）发现驱动没有 `.timeout`，只会重新计时。所以**这一步的已知局限**是：一个命令丢了，对应的进程会一直等下去。第 8 步解决。

### 为什么本项目的调试内核是另一个

`env/configs/debug.config` 打开了 `CONFIG_DEBUG_KOBJECT_RELEASE`（[第 07 章](../../../../steps/ch07_chardev/README.md)讲过：把 kobject 的释放推迟几秒，逼出过早释放内存的错误）。在 6.18.71 里，只要删一块盘，它就会让 KASAN 报 use-after-free，和是谁的驱动无关：`gendisk` 里内嵌着 `queue/` 目录的 kobject，`disk_release()`（`block/genhd.c`）对它 `kobject_put()` 后紧接着就把整个 `gendisk` 释放了，推迟释放用的定时器还挂在里面。

同一件事在[第 27 章 lab 2](../../../../steps/ch27_vfs_block/labs/lab2_raid1/README.md) 里也会遇到，用的是同一个内核。不用任何自己的模块就能复现。在 `CONFIG=debug` 的虚拟机里（例如第 07 章的环境）反复增删内核自带的 zram 盘：

```bash
for i in $(seq 1 16); do
	n=$(cat /sys/class/zram-control/hot_add)
	echo $n > /sys/class/zram-control/hot_remove
	sleep 1
done
sleep 8
dmesg | grep BUG
```

本项目得到 `BUG: KASAN: slab-use-after-free in __run_timers`（推迟的时间是随机的，一次没出现就再跑一遍）。同样的脚本在去掉这个选项的内核上没有报告。所以本项目的 `vm.conf` 在 `CONFIG=debug` 时改用 `blkdebug` 内核：KASAN、lockdep、kmemleak、DMA API 检查都在，只少这一项。用它之前先编一次：

```bash
env/build-kernel.sh blkdebug
CONFIG=debug env/project test mynvme 6
```

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`nvme_queue_rq()`、`nvme_pci_complete_rq()`、`nvme_handle_cqe()`、`nvme_irq()`。两处值得看：它在 `command_id` 的高 4 位放了一个代数计数（`nvme_find_rq()` 在 `nvme.h`），能认出“给上一个使用这个 tag 的请求的迟到完成”，我们只检查状态；它还用 `.queue_rqs` 批量提交，一次门铃送多条命令。

## 想一想

<details><summary>为什么 `blk_mq_start_request()` 要在提交之前？</summary>

提交之后，中断随时可能来。如果请求还没标记为在途，完成处理会把它当成不认识的命令；超时计时器也还没开始。
</details>

<details><summary>tag 用完时会怎样？`queue_rq` 要不要处理？</summary>

不用。分配 request 时就要先拿到 tag，拿不到的进程在块层睡眠，`queue_rq` 根本看不到它。
</details>

<details><summary>掉电时，`write()` 返回成功的数据在盘上吗？</summary>

不一定。它可能还在页缓存里；直接 I/O 写完也可能只在控制器的写缓存里。`fsync()` 返回才算：它触发回写，并让块层发 flush。
</details>

下一步：[第 7 步](../step07/README.md)，每个 CPU 一对队列。
