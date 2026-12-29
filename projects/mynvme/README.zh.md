# mynvme：从零写一个 NVMe 驱动

> 在 QEMU 里给一块 NVMe 盘写驱动：Linux 6.18（arm64），一步一测，10 步做完是一块能挂 ext4、丢了命令会自己恢复的盘。

## 你会做出什么

NVMe 是现在固态硬盘常用的接口。你要写的内核模块 `mynvme.ko` 从空骨架开始：认出控制器、把它启动起来、在内存里建队列、敲门铃发命令，之后再读写扇区、接进块层，最后在上面跑 fio、挂 ext4。

为什么值得做？

- **它把几样硬功夫串在一起**：PCI 设备探测、MMIO 寄存器、DMA 内存、环形队列、内存屏障、超时处理。后面的步骤还有 MSI-X 中断和块层多队列（blk-mq）。系统软件、固件、存储方向的面试常问这些。
- **每一步都能验证**：测试脚本在虚拟机里直接读硬件寄存器来对答案，不只看你的驱动打印了什么。
- **做完拿得出手**：代码和测试都在仓库里，面试时可以讲清楚每个取舍。

动手之前建议读完[第 07 章](../../steps/ch07_chardev/README.md)（内核模块与 debugfs）和[第 11 章](../../steps/ch11_pci_dma/README.md)（PCI、MMIO、DMA）。你需要会一点 C，不需要有真的 NVMe 盘。

## 架构

![mynvme 的架构：用户态、内核模块、主机内存里的队列、控制器](images/arch_zh.svg)

记住一条主线：命令队列（SQ）和完成队列（CQ）都在主机内存里。驱动把命令写进 SQ，敲一下门铃；控制器自己用 DMA 把命令取走，做完把结果写进 CQ。

## 10 个步骤

| 步 | 做什么 | 状态 |
|---|---|---|
| 1 | [找到 PCI 设备，映射 BAR0，读出能力寄存器](docs/step01/README.md) | 可以做 |
| 2 | [停用、建 admin 队列、启用控制器；处理报错和超时](docs/step02/README.md) | 可以做 |
| 3 | [提交队列与完成队列、门铃、phase 位，轮询完成第一条命令](docs/step03/README.md) | 可以做 |
| 4 | [用 Identify 命令问清控制器和磁盘（namespace）](docs/step04/README.md) | 可以做 |
| 5 | [建 I/O 队列，用 PRP 描述缓冲区，读写扇区](docs/step05/README.md) | 可以做 |
| 6 | [接进块层：blk-mq 和 gendisk，单个中断向量](docs/step06/README.md) | 可以做 |
| 7 | [MSI-X：每个 CPU 一对队列](docs/step07/README.md) | 可以做 |
| 8 | [命令超时、abort、重置控制器](docs/step08/README.md) | 可以做 |
| 9 | [轮询模式的 I/O，加 tracepoint](docs/step09/README.md) | 可以做 |
| 10 | [fio 校验、故障注入、ext4、性能测量、面试问答](docs/step10/README.md) | 可以做 |

做完第 7 步，系统里出现 `/dev/mynvme0n1`，能建文件系统、挂载，每个 CPU 有自己的队列和中断。第 8 到 10 步让它经得起出错：丢命令、丢中断、控制器不响应时，每个在途请求要么重发成功，要么明确报错。

## 量到了什么

数字来自 QEMU 的纯软件模拟，只能互相比较。量法见[第 10 步](docs/step10/README.md)，自己量用 `projects/mynvme/bench.sh`。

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

## 怎么开始

在 Ubuntu 上，进入仓库根目录。前四行只需要做一次（和第 01 章搭实验室相同）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # where the kernel and the builds go
env/setup.sh                                  # packages: cross compiler, QEMU, ...
env/build-kernel.sh                           # fetch and build Linux 6.18
env/make-rootfs.sh                            # a small busybox initramfs

env/project test mynvme 1                     # fails for now: nothing is written yet
```

从第 4 步起，每步开头运行一次 `env/project start mynvme N`：它在你自己的代码上叠加本步给定的文件（头文件、`debugfs.c` 等）和带 `TODO(N)` 的空文件，核心代码仍由你写。第 10 步之前再运行一次 `env/make-fio.sh`。

第一次运行 `env/project` 会把起始代码复制到 `projects/mynvme/my/`。**你只改 `my/` 里的文件**，后面的步骤接着用同一份。然后打开[第 1 步](docs/step01/README.md)照着做。

| 命令 | 作用 |
|---|---|
| `env/project test mynvme 2` | 编译你的代码，测试第 1 到 2 步 |
| `env/project shell mynvme 2` | 编译后进虚拟机（代码在 `/mnt`），手动 `insmod mynvme.ko` |
| `env/project start mynvme 4` | 保留你的代码，加上第 4 步发给你的文件 |
| `env/project reset mynvme 3` | **丢掉你的代码**，换成第 3 步开始时的版本 |
| `env/project test mynvme 3 --solution` | 跑参考答案 |

参考答案按步放在 `src/step01` 到 `src/step10`，`src/step00` 是带 `TODO` 的骨架，`src/startNN` 是第 NN 步开头发给你的文件。

## 测试查什么

- **独立读寄存器**：一个小程序从用户态映射 BAR0，核对 `CAP`、`VS`、`CC`、`CSTS`、`AQA`、`ASQ`、`ACQ`。
- **不干净的起点**：加载驱动前，测试故意让控制器处于启用且报致命错误的状态，就像有问题的固件会做的那样。不先停用它的驱动过不了。
- **故障注入**：寄存器读出全 1（设备没了）、控制器一直不就绪、队列地址没对齐、门铃丢失。驱动要能放弃并说明原因。
- **队列绕回**：32 项的队列连续发 100 条命令。
- **绕过驱动核对数据**：磁盘映像在虚拟机里看得到，驱动写的东西直接和文件比；覆盖一个 PRP、两个 PRP 和 PRP list。
- **块设备**：直接和缓冲读写、`fsync`、文件系统、读写进行中解绑驱动、页缓存里有脏数据时解绑驱动。
- **中断**：在每个 CPU 上读，只有它那个队列的中断增加。
- **故障场景 20 个**：丢命令、丢中断、控制器不响应、admin 超时撞上在途 I/O、挂载着的 ext4 下控制器死掉等（清单见[第 10 步](docs/step10/README.md)的图）。
- **fio 校验**：4 个任务、深度 32，随机写后按 CRC32C 读回，期间重置控制器。
- **`swiotlb=force`**：第 10 步会再启动一次虚拟机，让所有 DMA 经中转缓冲区。
- **debug 内核**：带 KASAN、lockdep 和 DMA API 检查的内核上再跑一遍，日志要干净。先 `env/build-kernel.sh blkdebug`，再 `CONFIG=debug env/project test mynvme 10 --solution`。这个内核比通常的调试内核少一个选项 `CONFIG_DEBUG_KOBJECT_RELEASE`，原因见[第 6 步](docs/step06/README.md)。

## 局限

- **只支持 QEMU 模拟的控制器**（`-device nvme`，PCI ID `1b36:0010`）。驱动故意不按 NVMe 设备类别匹配，装到真机上也不会抢走你的硬盘。这是学习项目，不能用于生产。
- 没在真实硬件上试过。行为是对照 Linux 自带的驱动和 QEMU 核对的，没有逐条对照 NVMe 规范。
- QEMU 的 Abort 什么也不做，所以“Abort 成功”那条分支没有跑过。
- 停用控制器后等 `CSTS.RDY` 归零这一步测不出来：QEMU 会立刻清零。
- 控制器报 fatal 时不主动重置，要等命令超时。重置时队列个数不能变。
- 没有 shutdown 通知、挂起恢复、PCI 错误恢复和 reset 回调。驱动在用时做一次功能级复位（FLR），下一条命令超时，Abort 发给一个已经停用的控制器也超时，驱动于是放弃它（实测），要重新加载。
- 有没有写 `.map_queues`，测试查不出来：只有一组向量时，块层的默认映射和它完全相同。
- 只支持 1 号 namespace，不支持元数据、SGL、discard、热插拔和异步事件。

面试问答和延伸题在[第 10 步](docs/step10/README.md)末尾。
