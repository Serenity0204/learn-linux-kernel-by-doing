# 动手学 Linux 内核

一套简体中文的 Linux 内核教程：在 QEMU 里跑一个自己编译的内核，一章一章地读原理、看源码、写代码。

**在线阅读**：<https://serenity0204.github.io/learn-linux-kernel-by-doing/>

全部 30 章和 66 个 lab 已经写完；8 个项目里完成了 1 个（mynvme），其余 7 个在计划中。下面两张表列出各部分的状态。

## 写给谁

会一点 C、想找下面这些方向工作的人：系统软件、基础设施（infra）、嵌入式、固件。章节里有面试题和练习；项目做完后，可以写进简历、在面试里讲清楚。

## 有什么特点

- **新内核**：Linux 6.18（长期支持版本），源码讲解以它为准。
- **ARM64**：内核跑在 QEMU 的 ARM64 虚拟机里，不需要开发板，也不会弄坏自己的系统。
- **lab 先失败、后通过**：每个 lab 都带自动测试。拿到的起始代码过不了测试，你把它写到通过为止；做不出来还有参考答案。
- **配图和真实输出**：插图、内核源码片段、在本书环境里实际跑出来的终端输出；没有验证过的地方会标明。

## 怎么开始

需要：Ubuntu 24.04、能联网、能用 sudo。不需要 KVM（本书就是在纯模拟下验证的）。

```bash
sudo apt-get install -y git
git clone https://github.com/Serenity0204/learn-linux-kernel-by-doing
cd learn-linux-kernel-by-doing

env/setup.sh                      # install the tools (needs sudo)
env/build-kernel.sh               # download Linux 6.18 and build it
env/make-rootfs.sh                # build the small root file system
env/lab test ch01/1               # first lab: fails until you have written the code
env/lab test ch01/1 --solution    # the same tests with the reference solution
```

第一次运行 lab 时，起始代码会复制到该 lab 的 `my/` 目录，你在里面改。新读者先看[第 00 章　全书地图](steps/ch00_map/README.md)：全书讲什么、按什么顺序读；然后从[第 01 章](steps/ch01_lab_setup/README.md)动手。

**磁盘**：内核源码、编译结果等默认放在 `~/lkd-work`（可用环境变量 `LKD_WORK` 改）。实测源码约 2.0 GB，基本内核的编译目录约 1.6 GB；这两样（约 3.6 GB）够做大部分 lab。少数 lab 要别的内核（`env/build-kernel.sh debug`、`bpf`、`virt` 等，每个约 2 GB），另有 lab 要单独的源码树或 Docker 镜像。大部分内容做下来约 10 GB；全部都做，留 25 GB 比较稳妥（这个余量是估计值）。明细见[第 00 章](steps/ch00_map/README.md)第 7 节。

**时间**：4 核上从头编译基本内核约 6 分钟（实测，不含下载）。安装工具和下载源码的时间取决于网速，未计时。

## 章节

<!-- chapters -->
| 章 | 主题 | 状态 |
|---|---|---|
| 00 | 全书地图 | [完成](steps/ch00_map/README.md) |
| 01 | 搭实验室 | [完成](steps/ch01_lab_setup/README.md) |
| 02 | C 技巧、链表、哈希表、红黑树、git 与补丁 | [完成](steps/ch02_toolbox/README.md) |
| 03 | ARM64 汇编 | [完成](steps/ch03_arm64_asm/README.md) |
| 04 | 异常、MMU、页表、TLB、线性映射 | [完成](steps/ch04_mmu_exceptions/README.md) |
| 05 | Cache、伪共享、内存屏障 | [完成](steps/ch05_cache_barriers/README.md) |
| 06 | 内核模块与 Kbuild | [完成](steps/ch06_modules/README.md) |
| 07 | 字符设备、proc/sysfs/debugfs | [完成](steps/ch07_chardev/README.md) |
| 08 | 等待：阻塞、poll、异步通知 | [完成](steps/ch08_waiting/README.md) |
| 09 | 系统调用 | [完成](steps/ch09_syscall/README.md) |
| 10 | 设备模型、设备树、platform 驱动 | [完成](steps/ch10_device_model/README.md) |
| 11 | MMIO、DMA、PCI 驱动 | [完成](steps/ch11_pci_dma/README.md) |
| 12 | 物理内存与伙伴系统 | [完成](steps/ch12_buddy/README.md) |
| 13 | slab、kmalloc、vmalloc | [完成](steps/ch13_slab_vmalloc/README.md) |
| 14 | 地址空间：VMA、mmap | [完成](steps/ch14_vma_mmap/README.md) |
| 15 | 缺页与写时复制 | [完成](steps/ch15_page_fault/README.md) |
| 16 | folio、LRU、回收、OOM | [完成](steps/ch16_reclaim_oom/README.md) |
| 17 | 内存诊断：KASAN、kmemleak、slub_debug、lockdep | [完成](steps/ch17_memory_debug/README.md) |
| 18 | 进程：fork、exec、信号、exit、上下文切换 | [完成](steps/ch18_process/README.md) |
| 19 | 调度器、实时 | [完成](steps/ch19_scheduler/README.md) |
| 20 | 原子操作与自旋锁 | [完成](steps/ch20_spinlock/README.md) |
| 21 | mutex、rwsem、RCU | [完成](steps/ch21_mutex_rcu/README.md) |
| 22 | 中断 | [完成](steps/ch22_interrupts/README.md) |
| 23 | softirq、tasklet、workqueue、定时器 | [完成](steps/ch23_bottom_half/README.md) |
| 24 | printk、oops、ftrace | [完成](steps/ch24_oops_ftrace/README.md) |
| 25 | perf 与 eBPF | [完成](steps/ch25_perf_ebpf/README.md) |
| 26 | kdump 与 crash | [完成](steps/ch26_kdump_crash/README.md) |
| 27 | VFS、文件系统、块层 | [完成](steps/ch27_vfs_block/README.md) |
| 28 | 网络 | [完成](steps/ch28_net/README.md) |
| 29 | 容器与虚拟化 | [完成](steps/ch29_containers_virt/README.md) |
<!-- /chapters -->

## 项目

每个项目分成约 10 步，每步有讲解、代码和测试。

<!-- projects -->
| 项目 | 内容 | 状态 |
|---|---|---|
| mynvme | 从零写 NVMe 驱动 | [完成](projects/mynvme/README.zh.md) |
| tnpu-drv | AI 加速器驱动（QEMU 里的虚拟 NPU） | 计划中 |
| kscope | 基于 eBPF 的诊断工具 | 计划中 |
| safeboot | 嵌入式 A/B 安全更新：U-Boot、签名镜像、回滚 | 计划中 |
| agentbox | 容器与 AI 代码沙箱 | 计划中 |
| tinyvmm | 基于 KVM 的小型虚拟机 | 计划中 |
| jfs-lite | 带日志的文件系统 | 计划中 |
| xlb | 基于 XDP 的负载均衡器 | 计划中 |
<!-- /projects -->

## 许可证

- 代码（含脚本，以及书中引用的 Linux 内核源码片段）：GPL-2.0，见 [LICENSE](LICENSE)。
- 文字和插图：CC BY-SA 4.0，见 [LICENSE-docs](LICENSE-docs)。
