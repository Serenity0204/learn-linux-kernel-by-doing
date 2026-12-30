# 第 00 章　全书地图：一次 `read()` 的旅程

> **这一章你会得到**：一张从用户程序到硬盘再回来的路线图，每一站指向讲它的章；按求职方向排好的读法；开始之前要准备什么。  
> **内核源码**：`fs/read_write.c`、`mm/filemap.c`、`mm/readahead.c`、`fs/ext4/readpage.c`、`block/blk-mq.c`、`arch/arm64/kernel/entry-common.c`  

这一章不要求看懂代码。里面会出现很多陌生的词，先认个脸，每个词后面都有专门的章节。

---

## 1. 为什么需要一张地图？

你写过这样的代码：

```c
int fd = open("hello.txt", O_RDONLY);
ssize_t n = read(fd, buf, 4096);
```

两行，程序拿到了文件内容。可是这两行背后：CPU 换了权限级别，内核查了好几张表，给硬盘发了命令，让你的进程睡着了，又被硬盘发来的中断叫醒。

学内核最容易迷路的地方，是每个子系统单独看都很复杂，却不知道它们怎么接起来。“块层”“页缓存”“中断”看上去是三本不同的书，其实只是同一条路上的三站。

所以先把一条路完整走一遍。后面任何一章读累了，回到这里看看自己在哪一站。

---

## 2. 类比：向图书馆调一本书

你在图书馆的柜台要一本书。柜台后的馆员帮你办事，你自己不能进书库。

![一次 read() 经过的 13 站](images/ch00_map.svg)

书在手边的推车上（刚有人还回来），馆员直接给你。不在的话，他查目录找到书架号，填一张调书单，投给地下书库的机器人，然后**不在原地干等**，先去接待别人。机器人把书送到，按一下铃，馆员把书交给你。

| 图书馆 | 电脑里 | 站号 |
|---|---|---|
| 读者开口要书 | 用户程序调用 `read()` | 1 |
| 走到柜台，只能让馆员办 | `svc` 指令进入内核 | 2 |
| 借书证号对应到哪本书 | fd 对应到 `struct file` | 3 |
| 查目录 | ext4 把文件偏移换成磁盘块号 | 4 |
| 手边推车 | 页缓存（page cache） | 4、5 |
| 填调书单 | 块层的 bio 和 request | 6 |
| 把单子投进书库的投递口 | 驱动把命令写进队列、敲门铃 | 7 |
| 机器人搬书 | NVMe 盘用 DMA 写内存 | 8 |
| 馆员去接待别人 | 进程睡眠，CPU 换人 | 9 |
| 铃响 | 中断 | 10 |
| 喊你的名字 | 唤醒进程 | 11 |
| 把书递到你手上 | 拷贝到用户缓冲区 | 12、13 |

类比在一处不准：图书馆给你的是书本身，`read()` 给你的是一份**复印件**。原件留在内核的页缓存里，下一个人要读就不用再去书库。

---

## 3. 13 站，一站一站走

场景固定：ARM64，一块 NVMe 盘（走 PCIe 接口的固态盘），上面是 ext4（Linux 最常用的文件系统），文件 `hello.txt` 大小 4 KiB，已经 `open` 过，内容不在缓存里。

### 3.1 从用户程序到内核（1–3 站）

**1. libc。** `read()` 是 C 库里的一个小函数。它把参数放进寄存器，系统调用号放进 `x8`（`read` 是 63）。下面是本章实验程序里的两条指令：

```
  411f04:	mov	x8, #0x3f                  	// #63
  411f08:	svc	#0x0
```

读这种汇编见[第 03 章](../ch03_arm64_asm/README.md)。

**2. 系统调用入口。** `svc` 触发一个异常，CPU 从用户态（EL0）切到内核态（EL1），跳到内核事先装好的异常向量。内核保存全部寄存器，经 `el0t_64_sync_handler` → `el0_svc` → `do_el0_svc`，按 `x8` 查表找到 `__arm64_sys_read`。异常和权限级别见[第 04 章](../ch04_mmu_exceptions/README.md)，系统调用见[第 09 章](../ch09_syscall/README.md)。

**3. fd 和 VFS。** 在 `ksys_read` 里，内核用文件描述符 3 在当前进程的文件表里取出 `struct file`。`vfs_read` 检查权限和用户地址，然后调用这个文件所属文件系统提供的函数指针 `f_op->read_iter`。VFS（虚拟文件系统）就是这层“按函数指针分发”的接口。进程的文件表见[第 18 章](../ch18_process/README.md)，`file_operations` 第一次出现在[第 07 章](../ch07_chardev/README.md)，VFS 在[第 27 章](../ch27_vfs_block/README.md)。

### 3.2 找数据（4–5 站）

**4. ext4 和页缓存。** 函数指针指向 `ext4_file_read_iter`，普通读很快交给通用的 `filemap_read`。它先在这个文件的页缓存（内核把读过、写过的文件内容留在内存里的地方）里找偏移 0 那一页：没找到。页缓存见[第 16 章](../ch16_reclaim_oom/README.md)和[第 27 章](../ch27_vfs_block/README.md)。

**5. 分配 folio，问清磁盘位置。** 预读代码（`page_cache_sync_ra`）向伙伴系统要内存，得到一个 folio（一页或连续几页，这里是一页），上锁后挂进页缓存。然后 `ext4_readahead` 查 extent 树（extent 是磁盘上连续的一段块，ext4 用一棵树记录文件的各段放在哪）：文件的第 0 块在磁盘的第 2065 块。内存从哪来见[第 12 章](../ch12_buddy/README.md)，extent 见[第 27 章](../ch27_vfs_block/README.md)。

### 3.3 发给硬盘（6–8 站）

**6. 块层。** ext4 填一个 bio：“从第 16520 扇区读 8 个扇区，放进这个 folio”（扇区 512 字节，2065 × 8 = 16520）。块层把 bio 包成 request，给它编号（tag），放进当前 CPU 对应的硬件队列。见[第 27 章](../ch27_vfs_block/README.md)。

**7. 驱动。** 驱动的 `queue_rq` 函数先用 DMA API 把 folio 映射成设备能用的地址（DMA：设备不经过 CPU，自己读写内存），再在内存中的提交队列（SQ）里写一条 64 字节的读命令，最后写一个设备寄存器，告诉它有新命令（“敲门铃”）。像读写内存那样读写设备寄存器，叫 MMIO。MMIO、DMA 和 PCI 见[第 11 章](../ch11_pci_dma/README.md)，驱动怎么和设备对上号见[第 10 章](../ch10_device_model/README.md)，写内存和敲门铃的先后要靠屏障保证，见[第 05 章](../ch05_cache_barriers/README.md)。

**8. 硬盘自己干活。** 控制器用 DMA 把命令取走，读出数据，再用 DMA 直接写进那个 folio。CPU 不搬这些字节。做完后它在内存中的完成队列（CQ）里写一条记录，并发出中断（打断 CPU、让它来处理的信号；这里用的方式叫 MSI-X）。

### 3.4 等待和叫醒（9–11 站）

**9. 睡眠。** 驱动函数返回后，`filemap_read` 发现 folio 还锁着、数据没到。进程把自己挂到这个页的等待队列上，状态设成 `D`（不可中断睡眠），调用 `io_schedule`。调度器把 CPU 交给别的进程。等待队列见[第 08 章](../ch08_waiting/README.md)，调度见[第 19 章](../ch19_scheduler/README.md)，切换上下文见[第 18 章](../ch18_process/README.md)。

**10. 中断。** 中断打断当时正在跑的那个进程。中断控制器 GIC 告诉 CPU 编号，内核调用驱动注册的处理函数。处理函数从 CQ 里读出记录，按 tag 找回 request。见[第 22 章](../ch22_interrupts/README.md)。中断里不能睡眠，队列靠自旋锁保护，见[第 20 章](../ch20_spinlock/README.md)。

**11. 完成和唤醒。** 驱动解除 DMA 映射，结束 request。`folio_end_read` 把页标成“数据有效”、解锁，唤醒在上面睡觉的进程。唤醒只是把进程放回运行队列，何时运行由调度器决定。本例中中断处理函数里直接完成了请求；有些配置会推给软中断去做，见[第 23 章](../ch23_bottom_half/README.md)。

### 3.5 回家（12–13 站）

**12. 拷贝。** 进程接着从睡下的地方往下跑，重新查页缓存，这次页是有效的。`copy_folio_to_iter` 最终用 `__arch_copy_to_user` 把 4096 字节抄到 `buf`。内核不能直接信任用户给的指针：地址可能非法，也可能那一页还没分配（缺页见[第 15 章](../ch15_page_fault/README.md)，用户地址空间见[第 14 章](../ch14_vma_mmap/README.md)）。

**13. 返回。** 返回值 4096 放进保存下来的 `x0`，内核恢复寄存器，执行 `eret` 回到用户态。libc 把它交给你的程序。

---

## 4. 真的是这样吗：抓一次 `read()`

上面的顺序不是背书背来的。本书的虚拟机里挂一块 QEMU 模拟的 NVMe 盘，驱动用本书 `mynvme` 项目里从零写出来的 `mynvme.ko`（基本内核没有编入 Linux 自带的 NVMe 驱动）。记录工具是内核自带的跟踪器 ftrace，它的 `function_graph` 模式能按调用层次记下执行过的函数；这里只记 CPU 1 上发生的事。工具见[第 24 章](../ch24_oops_ftrace/README.md)和[第 25 章](../ch25_perf_ebpf/README.md)。

为了让故事看得清楚，做了三件事：读之前清空页缓存；把模拟盘限速到每秒 20 次读（小程序 `readit` 先读几次，把这点额度用掉），让被记录的那次读像读真盘一样需要等；在同一个 CPU 上放一个死循环的 `sh`（一个什么也不做、只占着 CPU 的脚本），好看到“换别人跑”。

下面是节选。只列出事先挑的一组函数；删掉了几段被死循环抢占（`sched_switch` 到 `sh` 又切回来）的记录和任务切换的分隔线；行尾 `//` 后面的站号是我加的。

```
 1)   readit-93    |               |  /* sys_read(fd: 3, buf: 0xffffe3e9b6b8, count: 0x1000) */   // 2
 1)   readit-93    |               |  __arm64_sys_read() {
 1)   readit-93    |               |    vfs_read() {                                               // 3
 1)   readit-93    |               |      ext4_file_read_iter() {                                  // 4
 1)   readit-93    |               |        filemap_read() {
 1)   readit-93    |               |          page_cache_sync_ra() {
 1)   readit-93    | ! 274.560 us  |            filemap_alloc_folio_noprof();                       // 5
 1)   readit-93    | + 76.320 us   |            filemap_add_folio();
 1)   readit-93    |               |            ext4_readahead() {
 1)   readit-93    |               |              ext4_mpage_readpages() {
 1)   readit-93    | ! 119.216 us  |                ext4_map_blocks();
 1)   readit-93    | ! 101.824 us  |                blk_mq_submit_bio();                            // 6
 1)   readit-93    | ! 830.560 us  |              }
 1)   readit-93    | ! 915.952 us  |            }
 1)   readit-93    |               |            __blk_flush_plug() {
 1)   readit-93    |               |              mynvme_queue_rq [mynvme]() {                      // 7
 1)   readit-93    | + 12.064 us   |                dma_map_sg_attrs();
 1)   readit-93    |               |                /* block_rq_issue: 259,0 RA 4096 () 16520 + 8 be,0,4 [readit] */
 1)   readit-93    |               |                /* mynvme_setup: qid=2 tag=30 opcode=0x2 slba=16520 bytes=4096 control=0x0 */
 1)   readit-93    | # 5207.200 us |              }
 1)   readit-93    | # 5330.064 us |            }
 1)   readit-93    | # 7789.760 us |          }
 1)   readit-93    |               |          io_schedule() {                                      // 9
 1)   readit-93    |               |            /* sched_switch: prev_comm=readit prev_pid=93 prev_prio=120 prev_state=D ==> next_comm=sh next_pid=92 next_prio=120 */
 1)     sh-92      |               |            /* irq_handler_entry: irq=23 name=mynvme0q2 */     // 10
 1)     sh-92      |               |  mynvme_irq [mynvme]() {
 1)     sh-92      |               |    mynvme_complete_rq [mynvme]() {                            // 11
 1)     sh-92      |               |      /* mynvme_complete: qid=2 tag=30 status=0x0 */
 1)     sh-92      | + 16.896 us   |      dma_unmap_sg_attrs();
 1)     sh-92      |               |      blk_mq_end_request() {
 1)     sh-92      |               |        /* block_rq_complete: 259,0 RA () 16520 + 8 be,0,4 [0] */
 1)     sh-92      |               |        folio_end_read() {
 1)     sh-92      |               |          try_to_wake_up() {
 1)     sh-92      |               |            /* sched_waking: comm=readit pid=93 prio=120 target_cpu=001 */
 1)     sh-92      | ! 179.056 us  |          }
 1)     sh-92      | ! 538.304 us  |        }
 1)     sh-92      | ! 933.536 us  |      }
 1)     sh-92      | # 1005.984 us |    }
 1)     sh-92      | # 1065.408 us |  }
 1)     sh-92      |               |  /* sched_switch: prev_comm=sh prev_pid=92 prev_prio=120 prev_state=R ==> next_comm=readit next_pid=93 next_prio=120 */
 1)   readit-93    | * 25524.86 us |          } /* io_schedule */                                  // 12
 1)   readit-93    | * 40624.62 us |        } /* filemap_read */
 1)   readit-93    | * 40813.71 us |      } /* ext4_file_read_iter */
 1)   readit-93    | * 41003.61 us |    } /* vfs_read */
 1)   readit-93    | * 41383.05 us |  } /* __arm64_sys_read */
 1)   readit-93    |               |  /* sys_read -> 0x1000 */                                     // 13
```

怎么读：

- 左边是 CPU 号和当时在 CPU 上的进程。花括号表示调用嵌套，`/* … */` 是穿插进来的事件。
- `mynvme_irq` 那几行的进程名是 `sh-92`：中断借用了正在跑的进程的上下文，和它毫无关系。
- `prev_state=D` 是主动睡下；`R` 或 `R+` 是还想跑、被换下来。
- 时间**不能当性能看**：纯软件模拟、开着跟踪、盘还限了速。
- 第 8 站发生在盘里，记录里看不见；第 12 站的拷贝函数不在过滤器认得的函数里，所以也没有单独一行。

![读文件的进程、忙循环和硬盘在时间上的关系](images/ch00_timeline.svg)

换一次运行，数字、tag 和进程号会变，中断到来的时机也会变。盘如果够快，中断可能在进程睡下之前就到了；这时 `filemap_read` 发现数据已经有效，根本不睡。内核必须两种顺序都处理对，这正是[第 08 章](../ch08_waiting/README.md)的主题。

真实系统用的是内核自带的 `drivers/nvme/host/pci.c`，对应的函数叫 `nvme_queue_rq`（或批量的 `nvme_queue_rqs`）、`nvme_irq`、`nvme_pci_complete_rq`。路线一样。

---

## 5. 如果数据已经在缓存里

同一个文件刚读过，再 `read()` 一次。同样的过滤器，整个记录只有这些：

```
 1)   readit-97    |               |  /* sys_read(fd: 3, buf: 0xffffca21cd28, count: 0x1000) */
 1)   readit-97    |               |  __arm64_sys_read() {
 1)   readit-97    |               |    vfs_read() {
 1)   readit-97    |               |      ext4_file_read_iter() {
 1)   readit-97    | ! 121.152 us  |        filemap_read();
 1)   readit-97    | ! 160.832 us  |      }
 1)   readit-97    | ! 178.576 us  |    }
 1)   readit-97    | ! 205.776 us  |  }
 1)   readit-97    |               |  /* sys_read -> 0x1000 */
```

没有 folio 分配，没有块层和驱动，没有睡眠和中断。

![缓存命中与未命中经过的站](images/ch00_hit.svg)

这就是为什么内存里“空闲”的部分常被页缓存占着（`free` 命令里的 `buff/cache`），也是为什么第一次读大文件慢、第二次快。想绕开页缓存的程序（比如数据库）用 `O_DIRECT`，见[第 27 章](../ch27_vfs_block/README.md)；缓存占满后怎么回收，见[第 16 章](../ch16_reclaim_oom/README.md)。

---

## 6. 全书怎么分组，谁依赖谁

本书 30 章（00–29），带 66 个 lab。

![章节分组和依赖关系](images/ch00_chapters.svg)

按编号顺序读是默认走法。有几个 lab 要用到编号在后面的内容，走到时先跳过去读那一章（或先做那个 lab），也可以回头补：

| lab | 先要会 |
|---|---|
| 03/2 | Lab 06/1 |
| 04/1 | Lab 07/1 |
| 10/3 | Lab 08/1、第 11 章、Lab 22/1 |
| 11/2 | 第 08 章、Lab 14/2、Lab 22/1 |
| 17/2 | Lab 20/2 |
| 18/2、19/2 | 第 21 章 |
| 20/3 | 第 22 章 |

---

## 7. 按目标选路线

时间是**估计**，没有让读者实测过。算法：正文每章 2–4 小时；lab 按难度星数，两星 2–3 小时，三星 3–6 小时，四星 6–10 小时。卡在一个 bug 上一整天也很正常。

全书读完并做完所有 lab，约 270–500 小时。每周 10 小时，大约 6–12 个月。

求职不必全做。先走“必读”，面试之前再补“可以晚点”的部分。

| 方向 | 必读的章 | 必做的 lab | 可以晚点 | 必读部分约需 |
|---|---|---|---|---|
| 系统软件 | 01、02、06–09、12–15、18、20、21、24 | 01/1、02/1、06/1、07/1、08/1、09/2、12/1、14/1、15/1、18/1、20/1、21/1、24/1 | 03–05、16、17、19、22、23、25–29 | 70–120 小时 |
| 基础设施（infra） | 01、02、06–09、12–16、18–22、24、25、27–29 | 01/1、06/1、07/1、14/1、15/1、16/1、18/1、19/1、25/1、25/2、27/1、28/1、29/1 | 03–05、10、11、17、23、26 | 70–140 小时 |
| 嵌入式 | 01–03、06–08、10、11、20、22–24 | 01/1、06/1、07/1、08/1、10/1、10/2、11/1、22/1、23/1、23/2、24/1 | 04、05、12、13、17、19、26、27 | 50–100 小时 |
| 固件 | 01–08、11、20、22、24 | 01/1、01/2、03/1、04/1、04/2、05/1、06/1、07/1、08/1、11/1、22/1、24/1 | 10、17、23、26 | 50–100 小时 |

表里两栏都没列的章，和这个方向关系较远，按兴趣读。

每一章的入口：[01](../ch01_lab_setup/README.md)、[02](../ch02_toolbox/README.md)、[03](../ch03_arm64_asm/README.md)、[04](../ch04_mmu_exceptions/README.md)、[05](../ch05_cache_barriers/README.md)、[06](../ch06_modules/README.md)、[07](../ch07_chardev/README.md)、[08](../ch08_waiting/README.md)、[09](../ch09_syscall/README.md)、[10](../ch10_device_model/README.md)、[11](../ch11_pci_dma/README.md)、[12](../ch12_buddy/README.md)、[13](../ch13_slab_vmalloc/README.md)、[14](../ch14_vma_mmap/README.md)、[15](../ch15_page_fault/README.md)、[16](../ch16_reclaim_oom/README.md)、[17](../ch17_memory_debug/README.md)、[18](../ch18_process/README.md)、[19](../ch19_scheduler/README.md)、[20](../ch20_spinlock/README.md)、[21](../ch21_mutex_rcu/README.md)、[22](../ch22_interrupts/README.md)、[23](../ch23_bottom_half/README.md)、[24](../ch24_oops_ftrace/README.md)、[25](../ch25_perf_ebpf/README.md)、[26](../ch26_kdump_crash/README.md)、[27](../ch27_vfs_block/README.md)、[28](../ch28_net/README.md)、[29](../ch29_containers_virt/README.md)。

### 项目：mynvme

本书带一个项目：[mynvme，从零写一个 NVMe 驱动](../../projects/mynvme/README.zh.md)，10 步，就是上面记录里用的那个驱动。建议读完第 07、11 章后开始；做到中后段会用到中断（第 22 章）和块层（第 27 章）。四个方向做它都值得。

### 开始之前要有什么

**知识**：会写 C（指针、结构体、函数指针要熟），会用 Linux 命令行。不需要内核经验，不需要汇编，不需要开发板。

**电脑**：Ubuntu 24.04（WSL2 或虚拟机也行），能用 `sudo`，能联网。不需要 KVM。本书在一台 4 核、没有 KVM 的机器上验证。

**磁盘**（本书环境里用 `du` 量的）：

| 装到什么程度 | 占用 | 用在 |
|---|---|---|
| 源码 2.0 GB + 基本内核 1.7 GB | 约 3.7 GB | 大部分 lab |
| 再加 debug 内核 | +2.0 GB | 带 KASAN、lockdep 的几个 lab |
| 再加 bpf 内核和 Ubuntu 根文件系统 | +2.1 GB、+0.8 GB | 第 25 章、Lab 26/1 |
| 再加 virt 内核 | +1.9 GB | 第 29 章 |

以上合计约 10.5 GB。另外还有零头：`kcsan` 内核约 1.8 GB，`blkdebug` 内核（Lab 27/2 和 mynvme 查内存错误时用）约 2.0 GB，Lab 09/1 自己复制一棵源码树约 3.3 GB（做完可删），Lab 29/3 的 Docker 镜像约 2.4 GB。全都要的话留 25 GB 比较稳妥（这个余量是估计值）。

**时间成本**：4 核上从头编译基本内核约 7 分钟。

### 一个 lab 怎么做

```
steps/ch07_chardev/labs/lab1_fifo/
  README.md    分步说明
  starter/     起始代码，能编译但通不过测试
  my/          你改的地方（第一次运行时从 starter/ 复制）
  solution/    参考答案
  test.sh      在虚拟机里跑的测试
```

`env/lab test ch07/1` 编译你的代码、启动虚拟机、跑测试；加步骤号只测前几步，加 `--solution` 跑参考答案，`env/lab reset ch07/1` 重新开始。有些 lab 的测试在主机上跑（`host-test.sh`），或需要别的内核，该 lab 的“准备”一节会写明。

lab 页有两种写法，正在逐个换成新的。页面里有“完整答案”一节的是新写法（如 Lab 07/1、08/2）：每一步先讲问题和概念，再给代码并解释，只照着这一页就能做完；卡住时 `env/lab reset ch07/1 --step 3` 给你“做完第 3 步”的 `my/`，原来的 `my/` 改名保留。其余的页面给任务和提示，代码自己写。

### 模拟器能看到什么，看不到什么

能看到：内核的全部逻辑、系统调用、页表、中断和调度的行为、设备寄存器和 DMA 的编程接口、各种调试工具的报告。改坏了重启就好。

看不到或不可信：

- **性能**：没有 KVM 时每条指令都是软件翻译的，时间只能在同一环境里粗略比较。
- **缓存和内存顺序**：QEMU 不模拟 CPU 缓存；在 x86 宿主机上，ARM64 的弱内存顺序大多不会表现出来。缺屏障的代码可能在这里一直正常，到真机上出错（见[第 05 章](../ch05_cache_barriers/README.md)）。
- **硬件的脾气**：硬件缺陷、缓存不一致的 DMA、电源管理、真实设备的时序，都要到真硬件上学。

---

## 8. 版本差异

网上的 `read()` 流程图很多是旧版本的。本书以 6.18 为准：

| 旧资料里的写法 | 6.18 |
|---|---|
| `generic_file_buffered_read` | `filemap_read`（5.12 起） |
| 页缓存以 `struct page` 为单位 | 以 folio 为单位（5.16 起逐步改） |
| 文件系统实现 `readpage`、`readpages` | `read_folio`（5.19 起）、`readahead`（5.8 起） |
| `generic_make_request` | `submit_bio_noacct`（5.9 起） |
| 单队列块层、电梯算法是必经之路 | 只有多队列 blk-mq（5.0 起）；调度器可以没有 |

---

## 9. 跑起来

需要先做完[第 01 章](../ch01_lab_setup/README.md)的准备（基本内核和根文件系统），主机上要有 `mkfs.ext4`。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
steps/ch00_map/demo/run.sh
```

它编译 `mynvme.ko` 和读文件的小程序 [`readit.c`](demo/readit.c)，做一个带 ext4 的 64 MiB 盘镜像，启动虚拟机执行 [`trace.sh`](demo/trace.sh)。本书环境里的输出：

```
mounted: /dev/mynvme0n1 /tmp/disk ext4 rw,noatime 0 0
read() = 4096, first bytes: hello
read() = 4096, first bytes: hello
traces: /tmp/lkd-ch00/trace-miss.txt /tmp/lkd-ch00/trace-hit.txt
```

打开两个记录文件对照第 4、5 节。你的文件里还会有被删掉的抢占片段。挂载用了 `noatime`，免得读文件顺带更新访问时间、把记录搅乱。

---

## 10. 常见错误

这些是刚开始时常见的误解：

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 以为每次 `read()` 都读盘 | 性能测试量到的其实是内存拷贝 | 测盘之前清缓存，或用 `O_DIRECT` |
| 以为 `read()` 一定读满 `count` 字节 | 管道、socket、文件末尾返回得更少，数据被截断 | 按返回值循环读，处理 0 和 -1 |
| 内核里直接解引用用户指针 | 崩溃或安全漏洞 | 用 `copy_from_user`、`copy_to_user` |
| 在中断处理函数里睡眠或拿 mutex | 死机或 `scheduling while atomic` 报告 | 用自旋锁，慢活推到下半部 |
| 用虚拟机里量到的时间下结论 | 结论在真机上不成立 | 只看行为和顺序，性能到真机上量 |

---

## 11. 面试常见问题

下面的第一题很常被问到。回答时先给一条主线，再按面试官的兴趣展开某一站。

<details><summary>一个程序调用 read()，发生了什么？（What happens when a program calls read()?）</summary>

libc 把系统调用号和参数放进寄存器，执行 `svc` 进内核。内核按 fd 找到 `struct file`，经 VFS 调到文件系统，先查页缓存。命中就直接拷给用户返回。未命中则分配页、由文件系统算出磁盘块号、经块层交给驱动，驱动发命令后进程睡眠。设备用 DMA 写入内存并发中断，内核唤醒进程，拷贝数据后返回。
</details>

<details><summary>系统调用和普通函数调用有什么区别？</summary>

函数调用是同一权限级别内的一次跳转。系统调用通过专门的指令（ARM64 上是 `svc`）触发异常，CPU 提升权限级别并跳到内核指定的入口，用户程序不能选择跳到哪里。内核要保存寄存器、检查参数、返回时再降权限，所以开销大得多。
</details>

<details><summary>为什么进程睡眠而不是忙等？有例外吗？</summary>

读盘要等很久，睡眠让 CPU 去做别的事。代价是两次上下文切换和一次中断。设备极快时这个代价可能比等待本身还大，所以 NVMe 和 io_uring 支持轮询（polling）模式：不开中断，让 CPU 盯着完成队列。
</details>

<details><summary>中断处理函数运行在谁的上下文里？能睡眠吗？</summary>

它打断当时正在运行的任意进程，借用那个 CPU，和发起 I/O 的进程没有关系。它不代表任何进程，不能睡眠。所以里面只能用不睡眠的锁和内存分配方式，耗时的工作要推后做。
</details>

<details><summary>write() 是不是把上面的路反着走一遍？</summary>

不是。普通的 `write()` 通常只把数据拷进页缓存、把页标脏就返回，内核过一阵子才写回磁盘。所以 `write()` 成功不代表数据落盘，需要持久化要调 `fsync()`。
</details>

<details><summary>read() 和 mmap() 读文件有什么不同？</summary>

`read()` 每次进内核，把页缓存里的数据拷一份到你的缓冲区。`mmap()` 把页缓存的页直接映射进进程地址空间，访问时第一次缺页建立映射，之后读内存即可，少一次拷贝。代价是缺页和页表的开销，出错时收到的是信号而不是返回值。
</details>

---

## 12. 练习

1. 记录里 `slba=16520`、`bytes=4096`。这个文件的数据在 ext4 的第几块？（文件系统块 4 KiB，扇区 512 字节。）
2. 把 `trace.sh` 里启动死循环的两行删掉再跑，第 9 站的 `sched_switch` 会切到谁？先猜，再验证。
3. 对照第 3 节的 13 站，缓存命中时哪几站不发生？为什么第 4 站还在？

<details><summary>答案</summary>

1. 16520 × 512 ÷ 4096 = 2065，第 2065 块。可以在主机上用 `debugfs -R "blocks hello.txt" /tmp/lkd-ch00/disk.img` 核对。
2. 切到 `swapper/1`，即 CPU 1 的空闲任务（pid 0）。没有别的进程可跑时，CPU 就跑它。
3. 5 到 11 站不发生。第 4 站仍在，因为必须先查页缓存，才知道用不用去读盘。
</details>

---

## 本章小结

- `read()` 穿过 libc、系统调用入口、VFS、文件系统、页缓存、块层、驱动，到设备，再原路回来。
- 页缓存命中时只有“进内核、查到、拷贝、返回”，不碰盘也不睡眠。
- 未命中时 CPU 不等盘：进程睡下，中断来了再叫醒。
- 设备用 DMA 直接写内存；内核最后再拷一份给用户。
- 中断和发起 I/O 的进程无关，唤醒也不等于立刻运行。
- 写内核代码的主干是 01 → 02 → 06 → 07 → 08，其余按目标选。
- 模拟器适合学逻辑和接口，不适合下性能和内存顺序的结论。

上一章：无　｜　下一章：[第 01 章](../ch01_lab_setup/README.md)
