# Lab 11/2　edu 卡：mmap 给用户，MSI 报完成

> **你会做出**：驱动 `/dev/edumap0`。程序用 `mmap` 直接看到卡的寄存器和一块 DMA 缓冲区，数据经卡往返时内核一个字节也不拷；传输做完由 MSI 中断通知，程序用 `poll`、`read` 等它。  
> **难度**：★★★★  
> **需要先会**：[Lab 11/1](../lab1_edu_dma/README.md)、[Lab 14/2](../../../ch14_vma_mmap/labs/lab2_drvmmap/README.md)、[Lab 22/1](../../../ch22_interrupts/labs/lab1_edu_irq/README.md)；[第 08 章](../../../ch08_waiting/README.md) 的 `poll`

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：只读映射寄存器页
  （第 2 步开始。如果虚拟机停在这里，说明超界的范围发给了卡）
✓ 第 2 步：映射 DMA 缓冲区，数据经卡往返
✓ 第 3 步：MSI：睡到完成中断到来
✓ 第 4 步：提交后不等：poll 和 read
✓ 第 5 步：映射着、传输着的时候 unbind
```

“把设备交给用户态”是 DPDK、GPU、AI 加速卡驱动的常见形状：数据和状态走映射，内核只管那些不能交给用户的事。

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch11/2 1     # fails for now
```

**你只改 `my/edumap.c`。** `my/edumap.h` 是驱动和用户程序共用的接口，先读一遍。虚拟机和 Lab 11/1 一样带一张 `edu` 卡（插槽 5，32 位 DMA，见 `vm.conf`）。

本 lab 用到的 BAR0 寄存器：

| 偏移 | 名字 | 作用 |
|---|---|---|
| `0x00` | ID | 读出 `0x010000ed` |
| `0x24` | interrupt status | 为什么在中断；`0x100` 表示 DMA 做完了 |
| `0x64` | acknowledge | 写入的位从 interrupt status 清掉 |
| `0x80`–`0x90` | DMA source、destination、count | 同 Lab 11/1 |
| `0x98` | DMA command | bit 0 开始，bit 1 方向，**bit 2（`0x04`）做完发中断** |

动手之前先查清卡支持什么。下面的依据是 QEMU 8.2 的 `hw/misc/edu.c`、`docs/specs/edu.rst`，和在虚拟机里读到的配置空间：

| 问题 | 答案 |
|---|---|
| BAR | 只有 BAR0，1 MiB 内存 BAR；寄存器都在第一页 |
| 中断 | INTx 和 **MSI（1 个向量）**；没有 MSI-X |
| DMA 做完能发中断吗 | 能，command 的 bit 2 |
| DMA 地址 | 默认 28 位，本虚拟机设成 32 位 |
| 能中止进行中的传输吗 | 没有这样的寄存器；命令发出约 100 ms 后数据才搬 |

插槽里的 MSI 能力可以自己看（加载驱动前）。配置空间 `0x34` 指向第一个 capability：

```
# od -A x -t x1 -j 0x34 -N 1 /sys/bus/pci/devices/0000:00:05.0/config
000034 40
000035
# od -A x -t x1 -j 0x40 -N 4 /sys/bus/pci/devices/0000:00:05.0/config
000040 05 00 80 00
000044
```

`05` 是 MSI 的 capability ID，下一个字节 `00` 表示后面没有别的能力，`0x0080` 表示支持 64 位地址、只要 1 个向量、还没启用。

**起始代码给了什么**：认卡、开总线主控、分配 4096 字节的 coherent 缓冲区、misc 设备、写 DMA 寄存器的 `edu_start()` 和“占住引擎”的 `edu_submit()`、一个**轮询版**的 `edu_wait()`、`dead` 标志和 `unbind_sem`（Lab 11/1 讲过）、打开文件的链表 `edu->files`、sysfs 文件 `irqs` 和 `maps`。

`mmap` 的偏移按页数选区域：第 0 页是寄存器，第 1 页是缓冲区（本虚拟机一页是 4 KiB）。

---

## 第 1 步　只读映射寄存器页

**做什么**：让程序能读寄存器：`mmap` 偏移 0、长度一页，只读。

**为什么**：读一个状态寄存器本来要一次系统调用，映射之后只是一次内存读。但寄存器页能不能**写**给用户，要先看页里有什么。这一页里有 DMA 的源地址、目的地址和命令：谁能写它，谁就能让卡读写内存的任何地方，绕过所有权限检查（本机没有 IOMMU 挡着）。所以只给读。

**动手**：`TODO(1)`，`edu_mmap_regs()`。
- 只接受一页、`MAP_SHARED`；否则 `-EINVAL`。
- 要写或要执行的返回 `-EPERM`。还要想一想：只读映射成功后，用户能不能再 `mprotect()` 成可写？看 `VM_MAYWRITE`、`vm_flags_clear()`。
- 寄存器不是内存：页属性要设成不缓存的设备类型（`pgprot_noncached()`）。
- 映射用 `vm_iomap_memory()`，物理地址是 `pci_resource_start(pdev, 0)`，长度 `PAGE_SIZE`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：只读映射寄存器页
    mmap of the registers: Operation not supported
```

改对后是 `✓ 第 1 步：只读映射寄存器页`。忘了清 `VM_MAYWRITE` 是：

```
✗ 第 1 步：只读映射寄存器页
    mprotect() made the register page writable
```

忘了 `pgprot_noncached` 是：

```
✗ 第 1 步：只读映射寄存器页
    regs: expected memory type index 3 4, the mapping has 0
```

注意这条是怎么查出来的：QEMU 的纯模拟没有缓存，属性写错时读到的 ID 照样正确。测试只能去看页表属性的编号：起始代码里的 `edu_record_attr()` 在映射建好后读出**页表项本身**的属性，记在 sysfs 的 `maps` 里（0 是普通内存，3、4 是两种设备内存，见 `arch/arm64/include/asm/memory.h`）。所以属性必须在调 `vm_iomap_memory()` **之前**设好，事后再改 `vm_page_prot` 改不到已经建好的页表项。这项检查只看属性编号，它相信你没有改动记录它的代码；真机上带缓存地映射寄存器会读到旧值，那个现象这里看不到。

<details><summary>提示</summary>

6.18 里不能直接给 `vma->vm_flags` 赋值。`vm_iomap_memory()` 会按 `vma->vm_pgoff` 在区域里偏移，寄存器区域的 `vm_pgoff` 正好是 0。

</details>

---

## 第 2 步　映射缓冲区，数据经卡往返

**做什么**：把 coherent 缓冲区映射给用户，并检查 `ioctl` 传来的偏移和长度。

**为什么**：Lab 11/1 里每次传输要 `copy_from_user` 一次。映射之后，程序直接写缓冲区，卡直接从那里 DMA。这块内存的页属性和寄存器不同：本机 PCI 缓存一致，用带缓存的普通内存就行；不一致的机器上要用别的属性。**不要自己猜**，交给 `dma_mmap_coherent()`。

| 区域 | 怎么映射 | 页属性 |
|---|---|---|
| BAR 寄存器 | `vm_iomap_memory()` | 设备内存：你用 `pgprot_noncached()` 指定 |
| coherent 缓冲区 | `dma_mmap_coherent()` | DMA API 按机器决定（本机：带缓存） |

**动手**：`TODO(2)` 两处。
- `edu_mmap_buf()`：一页、`MAP_SHARED`（私有映射一写就换成自己的副本，卡看不到）；然后 `dma_mmap_coherent()`。读一下 `kernel/dma/direct.c:dma_direct_mmap`：它怎样使用 `vma->vm_pgoff`？
- `edu_check_xfer()`：`dir` 只能是两个值；`len` 在 1 到 4096；两个偏移加上长度都不能超出缓冲区。四个字段都来自用户。

**你应该看到**：`✓ 第 2 步：映射 DMA 缓冲区，数据经卡往返`。没处理 `vm_pgoff` 时：

```
✗ 第 2 步：映射 DMA 缓冲区，数据经卡往返
    mmap of the buffer: No such device or address
```

把检查写成 `buf_off + len > 4096` 时，32 位加法会回绕：

```
EDU: clamping DMA 0x0000000141ef6ff0 to 0x0000000041ef6ff0!
✗ 第 2 步：映射 DMA 缓冲区，数据经卡往返
    xfer with buf_off 0xfffffff0 (the sum wraps): expected EINVAL, got success
```

第一行是 QEMU 说的：卡真的往缓冲区外面的内存 DMA 了（地址每次不同）。

<details><summary>提示</summary>

调用 `dma_mmap_coherent()` 前把 `vm_pgoff` 清 0，回来再改回原值。检查时先确认 `len <= 4096`，再写 `off > 4096 - len`。

</details>

---

## 第 3 步　MSI：睡到完成中断到来

**做什么**：DMA 做完让卡发 MSI，`edu_wait()` 睡着等，不再轮询。

**为什么**：轮询时 CPU 每毫秒醒一次看寄存器。中断的登记和应答在 [Lab 22/1](../../../ch22_interrupts/labs/lab1_edu_irq/README.md) 做过，这里新的是 **DMA 完成中断**，以及只用 MSI。MSI 是设备向内存地址发起的一次写，有两个好处：不和别的设备共享；它不会超过设备先前写的数据，处理函数运行时数据已经在内存里了（`Documentation/PCI/msi-howto.rst`，Why use MSIs）。`edu` 卡只有 MSI 的 1 个向量；每个 CPU 一个队列要用 MSI-X，见 [mynvme 第 7 步](../../../../projects/mynvme/docs/step07/README.md)。

**动手**：`TODO(3)`。
- 写处理函数：读 interrupt status，0 则 `IRQ_NONE`；应答；`atomic_inc(&edu->irqs)`；状态含 `EDU_IRQ_DMA` 时调 `edu_complete()`。
- `probe`：`pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI)`，`request_irq(pci_irq_vector(pdev, 0), ...)`，名字 `edumap`。错误路径和 `remove` 里反序释放。
- `edu_start()`：command 加上 `EDU_DMA_IRQ`。
- `edu_wait()`：改成带超时的 `wait_event_timeout()`，条件是 `edu_is_done()`。超时的处理保留。

**你应该看到**：`✓ 第 3 步：MSI：睡到完成中断到来`。`/proc/interrupts` 里（中断号可能不同）：

```
           CPU0       CPU1       
 20:          6          0 ITS-PCI-MSI-0000:00:05.0   0 Edge      edumap
```

漏了应答时，MSI 是边沿的，不会像电平线那样风暴，传输看起来正常，只是状态位一直挂着：

```
✗ 第 3 步：MSI：睡到完成中断到来
    interrupt status is still 0x100: the handler does not acknowledge
```

测试正是用第 1 步的只读映射读到它的。忘了 `EDU_DMA_IRQ` 时，这次是第 2 步先失败（`edu_wait` 等不到中断）：

```
✗ 第 2 步：映射 DMA 缓冲区，数据经卡往返
    EDUM_IOC_XFER of 4096 bytes: Connection timed out
```

<details><summary>提示</summary>

处理函数和进程都碰 `busy`、`done`：`edu_complete()` 已经用了 `spin_lock_irqsave`。不需要 `IRQF_SHARED`。

</details>

---

## 第 4 步　提交后不等：poll 和 read

**做什么**：`EDUM_IOC_SUBMIT` 启动传输就返回；`read()` 读出本文件那次传输的编号（`u32`），没做完就睡；`poll()` 报告可读。

**为什么**：传输要 100 ms，程序应该能同时干别的、同时等别的 fd。“中断变成可以 `poll` 和 `read` 的 fd”也是内核里 UIO 框架的做法。

**动手**：`TODO(4)`。
- `ioctl`：接受 `SUBMIT`，把 `edu_submit()` 给的编号记在 `f->want`。引擎忙时它已经返回 `-EBUSY`。
- `read()`：没提交过返回 0；没做完时，`O_NONBLOCK` 返回 `-EAGAIN`，否则可打断地睡；设备没了返回 `-ENODEV`；读走以后 `f->want` 清 0。
- `poll()`：`poll_wait()` 挂在 `edu->wq` 上；做完了报 `EPOLLIN | EPOLLRDNORM`，`dead` 时报 `EPOLLERR | EPOLLHUP`。
- 加进 `edu_fops`。

**你应该看到**：`✓ 第 4 步：提交后不等：poll 和 read`。还没写时：

```
✗ 第 4 步：提交后不等：poll 和 read
    read before any submit: expected 0 (nothing submitted), got -1 Invalid argument
```

<details><summary>提示</summary>

编号从 1 开始，0 可以当“没有”。`edu_is_done()` 用减法比较，编号回绕也对。

</details>

---

## 第 5 步　映射着、传输着的时候 unbind

**做什么**：测试程序映射两个区域、提交一次传输，立刻 `unbind`。要求：`unbind` 返回时卡已经停手；之后访问两个映射都得到 `SIGBUS`；`ioctl`、`mmap` 得到 `ENODEV`。

**为什么**：这是本 lab 最危险的地方。`remove()` 返回后缓冲区被释放，那些页马上可能分给别人，而用户进程的页表还指着它：它能读写别人的内存。内核不会替你解除映射，`dmesg` 里也不会有任何提示。

**动手**：`TODO(5)`，在 `edu_remove()` 里。下面四件事都要做，**顺序自己排**，每一对想一想反过来会怎样：

- 叫醒睡在 `edu->wq` 上的人；
- 收回所有映射：对 `edu->files` 里每个文件调 `unmap_mapping_range(file->f_mapping, 0, 0, 1)`，拿着 `files_lock`；
- 等进行中的传输结束（给个超时；超时就 `pci_clear_master()`）；
- `free_irq()`、`pci_free_irq_vectors()`。

`misc_deregister()` 和置 `dead`（拿写锁，等正在跑的 `ioctl`、`mmap`）起始代码已经有了。

**你应该看到**：`✓ 第 5 步：映射着、传输着的时候 unbind`。什么都没做时：

```
✗ 第 5 步：映射着、传输着的时候 unbind
    unbind returned while the card was still doing DMA
    the registers are still mapped after unbind
    the buffer is still mapped after unbind: it is freed memory
```

<details><summary>答案和理由</summary>

`dead` → 叫醒 → 收回映射 → 等传输 → 释放中断 → 返回（devres 释放缓冲区、解除 BAR 映射、关设备）。

- 先置 `dead` 再收回映射。反过来，别人可以在两者之间又 `mmap` 一次。
- 等传输要在 `free_irq` 之前：完成是由处理函数记下的。反过来时本机实测，`remove` 白等满 1 秒超时（正确顺序 99 ms），那次传输永远不算完成，测试报 `read after unbind: ...`。
- 也不能先 `pci_clear_master()` 再等：MSI 也是卡发起的写，关了总线主控就到不了。
- 缓冲区最后释放：此时卡和用户都不再碰它。

访问被收回的页为什么是 `SIGBUS`：这个共享映射没有 `fault` 处理函数，缺页时内核没有东西可给（`mm/memory.c:do_fault`）。

</details>

**还剩一个很窄的缝，本 lab 没有堵上**：内核先调你的 `->mmap`，返回之后才把 VMA 挂进文件的映射树（`mm/vma.c:__mmap_new_vma`，先 `__mmap_new_file_vma`，后 `vma_link_file`）。`unmap_mapping_range` 靠这棵树找 VMA。如果 `->mmap` 刚放掉 `unbind_sem`，`remove` 就在 VMA 挂进树之前做完了置 `dead` 和收回映射，这个新映射就漏掉了。

后果不轻：漏掉的是缓冲区映射时，`remove` 返回后缓冲区被释放，进程仍能读写那一页，而它可能已经分给内核或别的进程；漏掉的是寄存器映射时，进程还能读到卡的寄存器。窗口很小，要正好在别的进程 `mmap` 的那一瞬间 `unbind`，但“很小”不等于没有，**不要把这份写法原样搬进产品驱动**。

真实驱动有两类做法：

- **不在 `->mmap` 里建页表，改在 `fault` 里**：缺页时 VMA 早已在树上，处理函数拿锁、查“设备还在吗”、再填页，撤销的一方拿写锁置标志并收回映射，就没有缝了。[Lab 15/2](../../../ch15_page_fault/labs/lab2_lazybuf/README.md) 写过 `fault`。VFIO 的 BAR 映射就是这样（`drivers/vfio/pci/vfio_pci_core.c:vfio_pci_mmap_huge_fault`，它防的是设备内存被关掉或复位）。寄存器页很容易改成这样；`dma_mmap_coherent()` 是给 `->mmap` 用的，缓冲区不能照搬。
- **让 `unbind` 等用户放手**：VFIO 解绑时通知用户，并一直等到对方关掉设备（`drivers/vfio/vfio_main.c:vfio_unregister_group_dev`）。映射拿着文件，所以等到文件都关了，就不会再有映射。代价是一个不配合的进程能让 `unbind` 一直卡着。

另外，第 5 步“卡还在做 DMA”这一项靠时间：传输约 100 ms，测试在 `unbind` 返回后立刻看卡忙不忙。宿主机慢到 `unbind` 本身超过 100 ms 时，不等传输的驱动也可能蒙混过这一项（另外两项映射检查不受影响）。

---

## 做完了？

本 lab 只在 QEMU 的 `edu` 卡上跑过：**没有在真实硬件上试过，也没有在 DMA 缓存不一致的机器上试过**（页属性、缓存行为在那里才会显出差别）。

用调试内核（KASAN、lockdep、DMA-API 调试）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch11/2`。参考答案在 `solution/`。

有一个错只有它能发现。把 `ioctl` 里的 `copy_from_user` 挪到 `down_read(&edu->unbind_sem)` **里面**，五步在普通内核上照样全过。调试内核上多出（有删节）：

```
WARNING: possible circular locking dependency detected
...
 Possible unsafe locking scenario:
...
✗ the kernel log has a warning or an oops:
```

`mmap` 是拿着 `mmap_lock` 进来、再拿 `unbind_sem`；`copy_from_user` 缺页时要拿 `mmap_lock`。两个方向相反，加上 `remove` 这个写者就能死锁。

还可以看一看进程这一侧（`env/lab shell ch11/2 --solution`，`insmod edumap.ko` 后）：

```
/mnt # ./user/maptest hold & sleep 1
pid 74: registers at 0xffff963fb000 (ID 0x010000ed), buffer at 0xffff963fa000
/mnt # grep -A24 edumap0 /proc/74/smaps | grep -e edumap0 -e VmFlags
ffff963fa000-ffff963fb000 rw-s 00001000 00:06 107                        /dev/edumap0
VmFlags: rd wr sh mr mw me ms pf io de dd 
ffff963fb000-ffff963fc000 r--s 00000000 00:06 107                        /dev/edumap0
VmFlags: rd sh mr ms pf io de dd 
/mnt # rmmod edumap
rmmod: can't unload module 'edumap': Resource temporarily unavailable
```

`pf` 是纯 PFN 映射，`io` 是 MMIO 一类，`de` 不许扩大。寄存器那个没有 `mw`：`mprotect` 改不成可写。映射着的时候 `rmmod` 不掉（映射拿着文件，文件拿着模块引用），但 `unbind` 拦不住，所以才有第 5 步。

## 想更进一步

- 寄存器页改用 `fault` 处理函数（`vmf_insert_pfn()`），堵上第 5 步末尾那个缝的一半。
- 让 `edu_wait()` 可以被杀死信号打断。想清楚：进程走了，引擎谁来归还？
- 用 `eventfd` 代替 `read`：用户传一个 fd 进来，处理函数里通知它。
- 查一查 VFIO 为什么必须配 IOMMU，才敢把带 DMA 寄存器的页写给用户。

回到：[第 11 章](../../README.md)
