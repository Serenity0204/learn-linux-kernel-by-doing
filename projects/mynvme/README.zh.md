# mynvme：从零写一个 NVMe 驱动

> 在 QEMU 里给一块 NVMe 盘写驱动：Linux 6.18（arm64），一步一测，最后要能在上面挂文件系统。目前写好了 10 步中的前 7 步。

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
| 8 | 命令超时、abort、重置控制器 | 还没写 |
| 9 | 轮询模式的 I/O，加 tracepoint | 还没写 |
| 10 | fio 压测、故障注入、挂 ext4 | 还没写 |

做完第 7 步，系统里出现 `/dev/mynvme0n1`，能建文件系统、挂载，每个 CPU 有自己的队列和中断。**还没有超时处理**：一条命令丢了，发它的进程会一直等下去（第 8 步解决）。

## 怎么开始

在 Ubuntu 上，进入仓库根目录。前四行只需要做一次（和第 01 章搭实验室相同）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # where the kernel and the builds go
env/setup.sh                                  # packages: cross compiler, QEMU, ...
env/build-kernel.sh                           # fetch and build Linux 6.18
env/make-rootfs.sh                            # a small busybox initramfs

env/project test mynvme 1                     # fails for now: nothing is written yet
```

从第 4 步起，每步开头运行一次 `env/project start mynvme N`：它在你自己的代码上叠加本步给定的文件（头文件、`debugfs.c` 等）和带 `TODO(N)` 的空文件，核心代码仍由你写。

第一次运行 `env/project` 会把起始代码复制到 `projects/mynvme/my/`。**你只改 `my/` 里的文件**，后面的步骤接着用同一份。然后打开[第 1 步](docs/step01/README.md)照着做。

| 命令 | 作用 |
|---|---|
| `env/project test mynvme 2` | 编译你的代码，测试第 1 到 2 步 |
| `env/project shell mynvme 2` | 编译后进虚拟机（代码在 `/mnt`），手动 `insmod mynvme.ko` |
| `env/project start mynvme 4` | 保留你的代码，加上第 4 步发给你的文件 |
| `env/project reset mynvme 3` | **丢掉你的代码**，换成第 3 步开始时的版本 |
| `env/project test mynvme 3 --solution` | 跑参考答案 |

参考答案按步放在 `src/step01` 到 `src/step07`，`src/step00` 是带 `TODO` 的骨架，`src/startNN` 是第 NN 步开头发给你的文件。

## 测试查什么

- **独立读寄存器**：一个小程序从用户态映射 BAR0，核对 `CAP`、`VS`、`CC`、`CSTS`、`AQA`、`ASQ`、`ACQ`。
- **不干净的起点**：加载驱动前，测试故意让控制器处于启用且报致命错误的状态，就像有问题的固件会做的那样。不先停用它的驱动过不了。
- **故障注入**：寄存器读出全 1（设备没了）、控制器一直不就绪、队列地址没对齐、门铃丢失。驱动要能放弃并说明原因。
- **队列绕回**：32 项的队列连续发 100 条命令。
- **绕过驱动核对数据**：磁盘映像在虚拟机里看得到，驱动写的东西直接和文件比；覆盖一个 PRP、两个 PRP 和 PRP list。
- **块设备**：直接和缓冲读写、`fsync`、文件系统、读写进行中解绑驱动、页缓存里有脏数据时解绑驱动。
- **中断**：在每个 CPU 上读，只有它那个队列的中断增加。
- **debug 内核**：带 KASAN、lockdep 和 DMA API 检查的内核上再跑一遍，日志要干净。先 `env/build-kernel.sh blkdebug`，再 `CONFIG=debug env/project test mynvme 7 --solution`。这个内核比通常的调试内核少一个选项 `CONFIG_DEBUG_KOBJECT_RELEASE`，原因见[第 6 步](docs/step06/README.md)。

## 局限

- **只支持 QEMU 模拟的控制器**（`-device nvme`，PCI ID `1b36:0010`）。驱动故意不按 NVMe 设备类别匹配，装到真机上也不会抢走你的硬盘。这是学习项目，不能用于生产。
- 没在真实硬件上试过。行为是对照 Linux 自带的驱动和 QEMU 核对的，没有逐条对照 NVMe 规范。
- 停用控制器后等 `CSTS.RDY` 归零这一步测不出来：QEMU 会立刻清零，漏掉等待的驱动也能通过。
- 没有 shutdown 通知、挂起恢复、PCI 错误恢复和 reset 回调。驱动在用时做一次功能级复位（FLR），下一条命令会超时，需要重新加载。
- 还没有超时处理和控制器重置（第 8 步）。admin 命令超时、控制器被停用时，还在途中的读写请求同样不会结束。
- `swiotlb=force` 下的行为只手工验证过，自动测试不覆盖。
- 有没有写 `.map_queues`，测试查不出来：只有一组向量时，块层的默认映射和它完全相同。
- 只支持 1 号 namespace，不支持元数据、SGL、discard、热插拔和异步事件。
- 没有测过性能。
