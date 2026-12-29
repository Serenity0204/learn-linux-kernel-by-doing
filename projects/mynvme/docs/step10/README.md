# mynvme 第 10 步　fio、ext4、故障注入与收尾

> **你会做出**：用 fio 边写边校验、在带日志的 ext4 上跑、在 20 个故障场景里都有明确结局的驱动；一张自己量出来的性能表；一份讲得清的项目总结。

上一步：[第 9 步](../step09/README.md)。相关背景：[第 27 章](../../../../steps/ch27_vfs_block/README.md)（ext4 日志、页缓存）、[第 11 章](../../../../steps/ch11_pci_dma/README.md)（swiotlb、DMA 映射）。

---

## 背景

### 日志要靠 flush 和 FUA

ext4 的日志保证掉电后文件系统结构不乱，办法是讲究顺序：先把改动记进日志，**确认落盘**，再写提交记录，提交记录也要落盘，然后才改原位置。盘有易失写缓存时，“确认落盘”靠两样东西：

- **flush**（第 6 步做过）：把缓存里已经完成的写全部落盘；
- **FUA**（Force Unit Access）：单单这一个写，完成时就已经在盘上。

我们一直没声明 `BLK_FEAT_FUA`，块层就用“写完再 flush”来代替，多一条命令。NVMe 的读写命令里有现成的一位（`NVME_RW_FUA`），这一步接上它：`queue_limits.features` 加 `BLK_FEAT_FUA`，`queue_rq` 里看 `rq->cmd_flags & REQ_FUA`。对裸盘做 `O_DIRECT` 加 `O_DSYNC` 写，就会带上 `REQ_FUA`（`block/fops.c` 的 `dio_bio_write_op()`）。

### 把发生过的事数出来

恢复成功的系统看起来和什么都没发生一样。线上排查要靠计数器：超时几次、其中几次只是中断丢了、发过几次 Abort、重置几次、重发和失败了多少请求。测试也靠它核对：注入一次丢命令，计数必须恰好是 1 次超时、1 次 Abort、1 次重置、1 个重发。

### 故障注入

![故障注入的位置](images/faults.svg)

内核自带两种，本项目的内核都打开了：

```bash
f=/sys/kernel/debug/fail_io_timeout          # also: fail_make_request
echo 0 > $f/verbose; echo 100 > $f/probability; echo 1 > $f/times
echo 1 > /sys/block/mynvme0n1/io-timeout-fail   # or make-it-fail
```

`fail_io_timeout` 让你在完成路径上调用的 `blk_should_fake_timeout()`（第 6 步）返回真，于是这个完成项被扔掉。`fail_make_request` 在 `submit_bio_noacct()` 里就把请求拒掉，**驱动根本看不到**，所以它测不了驱动，只是让你知道有这么个工具。

---

## 动手

这一步的测试在主机上多要两样东西：静态编译的 fio（下面第一行，只需一次），和 `mkfs.ext4`（Ubuntu 自带的 `e2fsprogs` 软件包）。

```bash
env/make-fio.sh                  # once: a static arm64 fio, about half a minute
env/project start mynvme 10
```

给你新版 `mynvme.h`（多了 `struct mynvme_stats`）和 `debugfs.c`（多了 `stats` 文件）。按 `TODO(10)`：

- `io.c`、`reset.c`：在该数的地方 `atomic_inc()`。`timeouts` 只数状态为 LIVE 时进来的超时；`resets` 只数成功的；`requeued`、`failed` 在 `mynvme_reclaim_one()` 里数。
- `io.c`：FUA 两处。

---

## 测试

```bash
env/project test mynvme 10
```

除前 9 步外：

- `queue/fua` 是 1，`O_DSYNC` 写的命令带 `control=0x4000`；
- `noirq`、`drop` 之后 `stats` 的六个数逐一对得上；`fail_io_timeout`、`fail_make_request`；
- fio：4 个任务、队列深度 32、随机写后按 CRC32C 读回校验，中途丢命令、重置；中断队列和轮询队列各一遍；
- ext4：`vm.conf` 在你的机器上用 `mkfs.ext4` 做一个带日志的 32 MiB 映像，整个写到盘上再挂载。丢命令时写文件，重新加载驱动后内容不变；然后在**挂载着**的时候让控制器被放弃，`umount` 和 `rmmod` 都要成功，早先 `sync` 过的文件还在。

之后**虚拟机再启动一次**，内核参数带 `swiotlb=force`：每次 DMA 都经过中转缓冲区，重跑读写、重置和 fio。这一遍守着一个真实出现过的错误：`max_hw_sectors` 忘了和 `dma_max_mapping_size()` 取小时，一个物理连续的 256 KiB 请求永远映射不成功，`queue_rq` 一直返回 `BLK_STS_RESOURCE`，进程永远等下去（`tests/user/contig.c` 专门凑出这样的缓冲区）。

debug 内核上也要全过。这里用的是 `blkdebug` 那一套配置，没编过的话先编它（和[第 6 步](../step06/README.md)是同一个）：

```bash
env/build-kernel.sh blkdebug
CONFIG=debug env/project test mynvme 10     # ten minutes or more
```

---

## 你应该看到

还没写时：

```
✗ 第 10 步：fio 校验、ext4、故障注入
    queue/fua：应为 1，实际 0
```

写对之后：

```
✓ 第 10 步：fio 校验、ext4、故障注入
--- 再启动一次虚拟机，带内核参数 swiotlb=force
✓ 第 10 步：swiotlb=force：经中转缓冲区的 DMA
```

`env/project shell mynvme 10` 里，一次丢命令之后：

```
# cat /sys/kernel/debug/mynvme/0000:00:05.0/stats
timeouts    1
found_in_cq 0
aborts      1
resets      1
requeued    1
failed      0
```

---

## 量一量

```bash
projects/mynvme/bench.sh                  # your code; --solution: the reference
```

它用 fio 量 4 KiB 随机读写，队列深度 1 和 32、1 和 4 个任务，每组三轮取中位数；对照组是内核自带的 `nvme` 驱动（脚本把它单独编成模块，不改内核）。

**这些数字来自 QEMU 的纯软件模拟（TCG，没有 KVM），控制器、CPU、磁盘全是假的。** 只能在同一张表里互相比较，不能说明任何真实硬件。

![轮询、单队列和多队列的 IOPS](images/bench.svg)

4 KiB、IOPS、三轮中位数（2026-12-29，4 核宿主机，测量期间机器上还有别的工作）。`nvme` 是内核自带驱动。

| 负载 | 深度 x 任务 | 本驱动 4 中断队列 | 本驱动 2 轮询队列 | 本驱动 1 队列 | nvme 中断 | nvme 轮询 |
|---|---|---|---|---|---|---|
| randread | 1 x 1 | 842 | 1805 | 767 | 899 | 1560 |
| randread | 1 x 4 | 1446 | 2224 | 2034 | 1499 | 2166 |
| randread | 32 x 1 | 1292 | 2420 | 1229 | 1337 | 2323 |
| randread | 32 x 4 | 4207 | 8983 | 6716 | 5379 | 8240 |
| randwrite | 1 x 1 | 923 | 1472 | 725 | 899 | 1429 |
| randwrite | 1 x 4 | 1472 | 1972 | 2171 | 1413 | 1869 |
| randwrite | 32 x 1 | 1309 | 2306 | 1141 | 1266 | 2243 |
| randwrite | 32 x 4 | 4033 | 8902 | 6043 | 5951 | 9107 |

能从里面读出什么：

- **轮询**：深度 1 时平均完成延迟从 720 微秒降到 238 微秒（随机读；随机写 653 到 285），深度 32 单任务时 IOPS 接近两倍（随机读 1.9 倍、随机写 1.8 倍），中断次数是 0。
- **和内核驱动比**：16 组对照里中位数互有高低，多数组三轮的范围互相重叠。不重叠的有两组，方向相反：深度 32、4 任务的中断随机读，本驱动三轮都低于内核驱动（中位数 4207 对 5379）；深度 1 的轮询随机读，本驱动三轮都高（1805 对 1560）。原因没有查。这点数据不能说明哪个驱动更快。
- **4 个中断队列没有比 1 个快**：4 个任务时单队列的中位数反而更高（深度 32 随机读 6716 对 4207，三轮的范围不重叠；随机写 6043 对 4033，范围重叠）。原因没有隔离验证。看得到的差别有两个：深度 32、4 任务时，单队列每 100 次 I/O 约 10 次中断，4 队列约 30 次；单队列时块层默认用 `mq-deadline` 调度器，多队列默认不用。它们各起多大作用、是否还有别的因素，没有量过。这个结果不能推到真机。
- 单次测量之间相差的中位数是两成，最大七成。

---

## 收尾：这个驱动由什么组成

| 文件 | 内容 | 步 |
|---|---|---|
| `pci.c`、`ctrl.c` | probe/remove、启停控制器 | 1、2 |
| `queue.c`、`admin.c`、`identify.c` | 环、admin 命令、Identify | 3、4 |
| `ioq.c`、`prp.c` | I/O 队列、向量、PRP | 5、7、9 |
| `io.c` | blk-mq、中断、超时、轮询 | 6–10 |
| `reset.c` | 状态机与重置 | 8 |
| `mynvme_trace.h`、`debugfs.c` | 观察与注入 | 9、10 |

架构图见[项目首页](../../README.zh.md)。

### 局限

只支持 QEMU 的控制器和 1 号 namespace；没有 shutdown 通知、挂起恢复、PCI 错误恢复（AER）和 FLR 回调、热插拔、异步事件、SGL、元数据、discard。重置时队列个数不能变。Abort 成功的分支在 QEMU 上跑不到。控制器报 fatal（`CSTS.CFS`）时不会主动重置，要等命令超时。驱动在用时做一次 FLR（sysfs 的 `reset`），随后的超时会让驱动放弃控制器，要重新加载。

## 面试常见问题

<details><summary>PRP 和 SGL 有什么区别？</summary>

PRP 是一串页地址：除第一项外必须页对齐，除最后一段外必须填满整页，所以驱动要设 `virt_boundary_mask`。SGL 是“地址 + 长度”的列表，段的大小和对齐自由，NVMe 里是可选特性。小而整齐的请求 PRP 更省，碎片多或很大的请求 SGL 更省。
</details>

<details><summary>完成队列为什么要 phase 位？</summary>

CQ 在主机内存里，控制器写、驱动读，没有“写指针”可读（读设备寄存器很慢）。控制器每绕一圈把写入的 phase 翻转一次，驱动看下一项的 phase 是否等于期望值，就知道它是不是新的。
</details>

<details><summary>敲门铃前为什么需要写屏障？</summary>

SQ 项在普通内存里，门铃是 MMIO。弱序的 CPU 可能让设备先看到门铃、后看到命令内容。`writel()` 自带需要的屏障；读完成项时则要在查过 phase 之后 `dma_rmb()`，再读其余字段。
</details>

<details><summary>blk-mq 的 tag 和 NVMe 的 command ID 是什么关系？tag 用完了会怎样？</summary>

我们直接拿 tag 当 command ID：在一个队列里，在途请求的 tag 互不相同。用完时分配请求的任务在块层睡眠，`queue_rq` 不会被调用，SQ 因此也不会溢出。
</details>

<details><summary>`blk_mq_complete_request()` 和 `blk_mq_end_request()` 有什么区别？</summary>

前者表示“硬件做完了”，让 `.complete` 回调在合适的 CPU 上运行；后者把结果交还给上层，之后 request 不再归驱动。
</details>

<details><summary>超时之后为什么不能马上释放缓冲区？</summary>

设备可能还会对它做 DMA。要先拿到确定的回答：Abort 成功并收到完成项，或者控制器已经停用（停不下来就关掉 bus master）。
</details>

<details><summary>你怎么保证每个请求只结束一次？</summary>

正常路径只在持有 `cq_lock` 时从 CQ 取项。重置路径先 quiesce、停超时处理、停控制器、收完 CQ，之后只有它一个在动请求；遍历时跳过已经 complete 的。超时处理函数在状态不是 LIVE 时什么都不做。
</details>

<details><summary>重置期间新来的 I/O 去哪了？</summary>

队列被 quiesce，请求留在块层；重置完成后 unquiesce，它们照常下发。
</details>

<details><summary>MSI-X 比 INTx 好在哪里？</summary>

中断是一次带顺序保证的内存写，不共享，所以处理函数不必读设备寄存器认领；向量多，可以每个队列一个，并绑到提交它的 CPU 上。
</details>

<details><summary>什么时候该用轮询？</summary>

设备延迟和中断开销同一个量级、队列深度低、CPU 有富余时。它用一个忙等的 CPU 换掉中断和唤醒的延迟；慢盘或 CPU 紧张时得不偿失。
</details>

<details><summary>flush 和 FUA 各解决什么问题？</summary>

设备有易失写缓存时，写完成不等于落盘。flush 把之前完成的写都落盘；FUA 只保证当前这一个写完成时已落盘。文件系统日志的提交记录两者都用。
</details>

## 延伸题

1. **shutdown 通知**：加 `.shutdown`，关机前把 `CC.SHN` 置为正常关闭，等 `CSTS.SHST`。
2. **看到 fatal 或已停用就直接重置**：超时处理函数先读 `CSTS`，`CFS` 置位或 `RDY` 为 0 时跳过 Abort（现在 Abort 发过去只会超时，直接判死）。再想：没有 I/O 时谁来发现？
3. **FLR 和 PCI 错误**：实现 `pci_error_handlers` 的 `reset_prepare`、`reset_done`，复用 `reset_work` 的两半。
4. **防迟到的完成**：像内核驱动那样在 command ID 的高位放一个代数计数。
5. **discard**：用 Dataset Management 命令接 `REQ_OP_DISCARD`。
6. **`.queue_rqs`**：批量提交，一次门铃送多条命令，用第 10 步的脚本量差别。

---

## 对照内核源码

`drivers/nvme/host/core.c` 的 `nvme_setup_rw()`（FUA 在这里置位）、`nvme_disable_ctrl()`（带 shutdown 参数）；`drivers/nvme/host/pci.c` 的 `nvme_shutdown()`、`nvme_reset_prepare()`；`block/blk-timeout.c`（`fail_io_timeout`）。
