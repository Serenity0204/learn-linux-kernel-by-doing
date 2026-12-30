# 第 11 章　MMIO、DMA 与 PCI 驱动：让设备自己搬数据

> **这一章你会得到**：知道一张 PCI 卡怎样被内核认出来、寄存器怎样变成一个指针；能分清虚拟地址、物理地址和 DMA 地址；会用 coherent 和 streaming 两种映射，并知道漏了 sync 为什么平时看不出来。  
> **内核源码**：`drivers/pci/{probe.c,pci-driver.c,devres.c}`、`kernel/dma/{mapping.c,direct.h,swiotlb.c,debug.c}`、`include/linux/{pci.h,dma-mapping.h,io.h}`、`drivers/nvme/host/pci.c`  
> **Labs**：[Lab 11/1　edu 卡：BAR 与 DMA](labs/lab1_edu_dma/README.md)、[Lab 11/2　edu 卡：mmap 给用户，MSI 报完成](labs/lab2_edu_mmap/README.md)

---

## 1. 为什么需要 DMA？

[第 22 章](../ch22_interrupts/README.md)的 lab 里，你给 `edu` 卡写过驱动。当时有两行是现成给你的：`pcim_enable_device()` 和 `pcim_iomap_region()`。它们在做什么？`readl()` 为什么能读到卡里的东西？

还有一个更大的问题。假设要把 4 KiB 数据交给卡。最直接的办法是一个寄存器一个寄存器地写：

```c
for (i = 0; i < 1024; i++)	/* programmed I/O */
	writel(data[i], regs + DATA_PORT);
```

这叫 **PIO**（programmed I/O，CPU 亲手搬）。每次 `writel` 是一次跨总线的访问，比读写内存慢得多，而且 CPU 全程被占着。磁盘和网卡每秒要搬几个 GB，这条路走不通。

答案是 **DMA**（Direct Memory Access）：CPU 只告诉设备“数据在内存的哪里、多长、往哪个方向搬”，设备自己读写内存，做完了再通知 CPU。麻烦也从这里开始：设备用哪种地址？CPU 和设备同时碰一块内存会怎样？这一章回答这两个问题。

---

## 2. 类比：街对面的外包加工厂

![外包加工厂](images/ch11_factory.svg)

你在办公室里接单，加工外包给街对面的工厂。你不进厂，只能通过它给你开的几个口子打交道。

| 工厂里的东西 | 计算机里的东西 |
|---|---|
| 门牌和营业执照 | config space：厂商号、设备号、要多大地方 |
| 外墙上的控制面板 | BAR 里的寄存器，用 MMIO 读写 |
| 厂里的工作台 | 设备自己的内存（`edu` 卡是 4 KiB 缓冲区） |
| 搬运工 | 卡上的 DMA engine |
| 搬运工认得的收货地址 | DMA 地址（`dma_addr_t`），不是你的指针 |
| 两边随时都看得见的公告板 | coherent mapping |
| 交出去的包裹，路上不许拆，收回来才能看 | streaming mapping 的“所有权” |
| 按门铃说“有新单子” | doorbell 寄存器 |

---

## 3. PCI 设备是怎么被认出来的

按类比的顺序走：先看门牌（认出这是什么卡），再找到控制面板（寄存器），最后才轮到搬运工（DMA）。

### 3.1 三个号码定位一个设备

PCI（和今天的 PCIe）设备用 **总线号:设备号.功能号** 定位，写作 `0000:00:05.0`，最前面的 `0000` 是域（domain）。本章的虚拟机把 `edu` 卡插在 0 号总线的 5 号插槽。

每个功能都有一块 **配置空间（config space）**：传统 PCI 是 256 字节，PCIe 扩到 4 KiB。开头 64 字节的布局由规范固定，所以内核不需要认识这张卡，就能读出它是什么。

![config space 的前 64 字节](images/ch11_config.svg)

手算前 4 个字节 `34 12 e8 11`：多字节的值低位在前（little-endian），所以厂商号是 `0x1234`，设备号是 `0x11e8`。

### 3.2 从扫描到 probe

开机时内核逐个插槽读厂商号，读得到就建一个 `struct pci_dev`（`drivers/pci/probe.c`：`pci_scan_device()`、`pci_setup_device()`）。驱动注册时带一张表，说明自己认哪些设备：

```c
static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }				/* end of the table */
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edudma",
	.id_table = edu_ids,
	.probe = edu_probe,		/* a matching device appeared */
	.remove = edu_remove,		/* it goes away, or rmmod */
};
module_pci_driver(edu_driver);
```

表和某个设备对上了，内核就调 `probe`，每个设备一次（路上经过 `drivers/pci/pci-driver.c:local_pci_probe`）。先插卡还是先 `insmod` 都一样。`MODULE_DEVICE_TABLE` 把这张表写进 `.ko` 的元数据，用户态据此在发现设备时自动加载模块。这就是[第 10 章](../ch10_device_model/README.md)设备模型里“匹配”那一步的 PCI 版本。

---

## 4. BAR：卡要多大地方，放在哪

卡上的寄存器要让 CPU 能访问，就得占一段物理地址。卡不能自己挑地址（两张卡会撞），它只通过 **BAR**（Base Address Register，配置空间 0x10 起，最多 6 个）声明两件事：要多大、是内存类型还是 I/O 端口类型。地址由固件或内核分配，再写回 BAR。

怎么问出大小？向 BAR 写全 1，再读回来。卡把“地址里归它内部译码的低位”固定为 0（`drivers/pci/probe.c`，`__pci_size_bars`）：

```c
for (i = 0; i < count; i++, pos += 4, sizes++) {
	pci_read_config_dword(dev, pos, &orig);
	pci_write_config_dword(dev, pos, mask);		/* all ones */
	pci_read_config_dword(dev, pos, sizes);
	pci_write_config_dword(dev, pos, orig);		/* restore */
}
```

手算。`edu` 的 BAR0 读回 `0xfff00000`：低 20 位改不动，大小就是 2^20 = **1 MiB**。最低几位是类型标志（全 0 表示 32 位、不可预取的内存 BAR），算大小时要先去掉。

本机固件没有分配地址，是内核分的。开机日志：

```
pci 0000:00:05.0: BAR 0 [mem 0x00000000-0x000fffff]
pci 0000:00:05.0: BAR 0 [mem 0x10000000-0x100fffff]: assigned
```

结果能在 sysfs 里看到，每行一个资源，三列是起点、终点、标志：

```
0x0000000010000000 0x00000000100fffff 0x0000000000040200
```

驱动里用 `pci_resource_start(pdev, 0)` 和 `pci_resource_len(pdev, 0)`，不要自己读 BAR 寄存器：CPU 看到的地址和总线上的地址在有些机器上并不相同。

---

## 5. 打开设备，映射寄存器

### 5.1 probe 开头的固定动作

```c
ret = pcim_enable_device(pdev);			/* switch decoding on */
if (ret)
	return ret;
regs = pcim_iomap_region(pdev, 0, "edudma");	/* claim BAR0 and map it */
if (IS_ERR(regs))
	return PTR_ERR(regs);
pci_set_master(pdev);				/* the card may do DMA */
```

这三步分别动了哪里，都能从外面看到。配置空间里的 command 寄存器（偏移 0x04）有两个关键位：bit 1 让卡响应内存访问，bit 2 允许卡自己发起访问，即 **总线主控（bus master）**。本机实测它从 `0x0000` 变成 `0x0006`。占用 BAR 之后，`/proc/iomem` 里多出驱动的名字：

```
  10000000-100fffff : 0000:00:05.0
    10000000-100fffff : edudma
```

占用（request）是为了防止两个驱动同时操作同一段寄存器；映射（iomap）是为这段物理地址建页表，返回一个内核虚拟地址。

函数名里的 `pcim_` 表示 **managed**（devres）：内核记下你拿了什么，`probe` 失败或 `remove` 返回后按相反的顺序自动归还，包括解除映射、释放区域、关掉设备和总线主控。错误路径因此短很多。要记住的是时间点：归还发生在 `remove()` 返回**之后**。

### 5.2 MMIO 不是内存

映射到指针以后，为什么不能直接 `*(u32 *)regs`？因为读写寄存器有副作用，和读写内存不一样：

- 读两次状态寄存器可能得到两个值，读一次中断状态可能顺便清掉它。编译器却认为内存没人改，会合并、省掉、重排访问。
- 页表属性必须是“设备内存”：不缓存、不合并写。`ioremap` 一族负责这个。
- 访问宽度有要求。`edu` 卡 0x80 以下的寄存器只接受 4 字节访问。
- PCI 寄存器是小端的，`readl()` 会替你转成 CPU 的字节序。

所以只用访问函数：`readb/readw/readl/readq` 和对应的 `write*`。返回的指针带 `__iomem` 标记，直接解引用时静态检查工具 sparse 会报警。

---

## 6. DMA 地址和 DMA mask

寄存器能读写了，可以叫搬运工干活了。第 1 节的第一个问题马上出现：DMA 的地址寄存器里，应该填什么？

### 6.1 三种地址

![一块缓冲区的三种地址](images/ch11_address.svg)

| 地址 | 谁用 | 类型 |
|---|---|---|
| 虚拟地址 | CPU 上的代码 | 指针 |
| 物理地址 | 内存总线 | `phys_addr_t` |
| DMA 地址 | 设备 | `dma_addr_t` |

设备不经过 CPU 的页表，你的指针对它毫无意义。机器上有 **IOMMU**（给设备用的 MMU）时，设备发出的地址还要经过它翻译，DMA 地址和物理地址完全可以不同。本章的虚拟机没有 IOMMU，两者恰好相等。**这是巧合，不是规则**：DMA 地址一律向 DMA API 要，不要自己用 `virt_to_phys()` 算。

### 6.2 mask：设备能伸手多远

有些设备只有 32 根甚至更少的地址线。驱动要在分配和映射任何东西之前声明这一点：

```c
ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
if (ret)
	return ret;
```

`DMA_BIT_MASK(n)` 是低 n 位全 1。内核据此决定从哪里分配、要不要中转；做不到就返回 `-EIO`。mask 是对硬件的陈述，写大写小都要出事。

QEMU 的 `edu` 卡默认只有 **28 位**，即只能访问前 256 MiB。而 `virt` 机器的内存从 `0x40000000`（1 GiB）开始，没有一个字节在它够得着的地方。两种写法的结果：

| 驱动写的 | QEMU 卡实际 | 现象 |
|---|---|---|
| 28 位（照实写） | 28 位 | `dma_set_mask_and_coherent` 返回 -5，probe 失败 |
| 32 位（撒谎） | 28 位 | 地址高位被卡截掉，数据错；内核一声不吭 |

第二种情况只有 QEMU 自己在终端上抱怨（本机实测）：

```
EDU: clamping DMA 0x0000000042320000 to 0x0000000002320000!
```

真硬件不会替你打这行字，只会读写到别的地址上去。本章的 lab 用启动参数把卡改成 32 位（`-device edu,dma_mask=0xffffffff`）。

如果设备支持 64 位，直接传 `DMA_BIT_MASK(64)`；按内核文档，大于 32 位的 mask 不会返回失败，不需要“失败了再试 32 位”。

---

## 7. coherent mapping：两边随时都看得见

地址有了，剩下第 1 节的第二个问题：CPU 和设备碰同一块内存，怎样保证看到的是对的数据？内核给两种办法，对应类比里的公告板和包裹。先看公告板。

```c
cpu = dmam_alloc_coherent(&pdev->dev, size, &dma, GFP_KERNEL);
```

一次拿到一块清零的内存和它的两个地址：`cpu` 给驱动，`dma` 写进设备寄存器。任何一方写了，另一方不需要额外操作就能读到。代价是：在缓存和设备不一致的机器上（CPU 有缓存，而设备读写内存时绕过它），这块内存通常映射成不带缓存的（`kernel/dma/mapping.c:dma_pgprot`），CPU 访问它很慢。本章的虚拟机是一致的，这个代价在这里观察不到。

适合**长期存在、两边反复读写的小东西**：描述符环、状态块、邮箱。`probe` 时分配一次，一直用。

**一致不等于有序**。CPU 连续写两个字段，设备不一定按这个顺序看到，第 9 节会用到。

分配粒度至少是一页。需要很多几十、几百字节且设备要能访问的小块时，用 **DMA pool**，它向 coherent 内存批发整页再切开：

```c
pool = dmam_pool_create("prp", dev, 256, 256, 0);	/* size, alignment */
desc = dma_pool_alloc(pool, GFP_KERNEL, &desc_dma);
/* ... */
dma_pool_free(pool, desc, desc_dma);
```

---

## 8. streaming mapping：借给设备用一下

要传的数据往往已经在某块内存里了：网络栈给的包（[第 28 章](../ch28_net/README.md)）、页缓存里的页。这时不另外分配，而是把现成的缓冲区临时“借”给设备：

```c
dma = dma_map_single(dev, buf, len, DMA_TO_DEVICE);
if (dma_mapping_error(dev, dma))		/* always check */
	return -ENOMEM;
start_transfer(dma, len);
wait_until_done();
dma_unmap_single(dev, dma, len, DMA_TO_DEVICE);	/* same len, same direction */
```

方向要说实话，它决定内核在交接时做什么：

| 方向 | 数据从哪到哪 |
|---|---|
| `DMA_TO_DEVICE` | CPU 先写好，设备读 |
| `DMA_FROM_DEVICE` | 设备写，CPU 之后读 |
| `DMA_BIDIRECTIONAL` | 两个方向都有 |

`dma_map_page()` 是给 `struct page`（[第 12 章](../ch12_buddy/README.md)）用的版本。能映射的缓冲区要来自页分配器或 `kmalloc`。**栈、`vmalloc` 出来的内存、模块里的静态数组不行**：它们不在线性映射里，`virt_to_page` 算不对。

### 8.1 所有权

streaming mapping 的规矩只有一条：**同一时刻缓冲区只归一方**。`map` 之后归设备，CPU 不读也不写；`unmap` 之后归 CPU。

想保留映射、反复使用同一块缓冲区时，用 sync 交接：

```c
dma_sync_single_for_cpu(dev, dma, len, dir);	/* now the CPU owns it */
/* ... read or write buf ... */
dma_sync_single_for_device(dev, dma, len, dir);	/* give it back */
```

### 8.2 为什么漏了也“好好的”

![所有权和 bounce buffer](images/ch11_ownership.svg)

两类机器上，sync 是有实际工作的（下面第一类本教程的虚拟机模拟不出来，是按源码和内核文档写的，未在本环境验证）：

- **缓存不一致**（很多嵌入式 SoC）：设备直接读写内存，绕过 CPU 缓存。sync 负责写回或作废缓存行（arm64 的实现是 `arch/arm64/mm/dma-mapping.c` 里的 `arch_sync_dma_for_device()` 和 `arch_sync_dma_for_cpu()`）。
- **用 bounce buffer**：设备够不着你的缓冲区时，内核在它够得着的地方放一个副本，叫 **swiotlb**。map、sync、unmap 就是在两者之间 `memcpy`。

本章虚拟机的 PCI 是缓存一致的（设备树里有 `dma-coherent`），32 位的卡又够得着全部内存。于是上面两件事都不发生，漏写 sync、提早读，**结果照样正确**。代码搬到另一块板子上才开始偶尔出错。

办法是用启动参数 `swiotlb=force`，让每个 streaming mapping 都走副本。源码里就是一个提前返回（`kernel/dma/direct.h`，`dma_direct_map_phys`，有删节）：

```c
if (is_swiotlb_force_bounce(dev)) {
	/* ... */
	return swiotlb_map(dev, phys, size, dir, attrs);
}
```

副本建立时，连 `DMA_FROM_DEVICE` 也先把原缓冲区复制进去（`kernel/dma/swiotlb.c`），这样设备只写了一部分时，其余字节不会被毁掉。所以太早读到的是**原来的旧内容**。

本章的 lab 实测：复用映射时删掉读路径上的 `sync_for_cpu`，正常启动时测试全部通过；加上 `swiotlb=force`，第一轮就读到上一次写的数据。

同一参数下的 coherent 内存不受影响，它本来就是按设备够得着的要求分配的。

### 8.3 scatter-gather

一个大缓冲区在物理上常常是许多不连续的页。带 **scatter-gather** 能力的设备接受一张“（地址，长度）”清单，一次做完：

```c
ret = dma_map_sgtable(dev, sgt, DMA_TO_DEVICE, 0);
if (ret)
	return ret;
for_each_sgtable_dma_sg(sgt, sg, i)
	add_segment(sg_dma_address(sg), sg_dma_len(sg));
```

注意遍历的是映射后的段：有 IOMMU 时，相邻的几页可能被合成一段。用完 `dma_unmap_sgtable()`。`edu` 卡一次只认一个地址，lab 里不练。

### 8.4 让内核帮你查：DMA-API debug

开了 `CONFIG_DMA_API_DEBUG` 的内核（本教程的 debug 内核开了）记下每一次映射和分配，解除时逐项核对。下面三条都是故意改坏 lab 的参考答案后实测的（地址省略）：

```
DMA-API: edudma 0000:00:05.0: device driver frees DMA memory with different size [...] [map size=1024 bytes] [unmap size=512 bytes]
DMA-API: edudma 0000:00:05.0: device driver failed to check map error[...] [size=1024 bytes] [mapped as phy]
DMA-API: pci 0000:00:05.0: device driver has pending DMA allocations while released from device [count=1]
```

依次是：unmap 的长度写错（只 unmap 一半，走 bounce 时后一半数据也没拷回来）、没调 `dma_mapping_error()`、卸载时还有映射没解除。默认只打印第一个错；`echo 1 > /sys/kernel/debug/dma-api/all_errors` 打开全部，`error_count` 累计个数。

它只能看见你**调用过**的 DMA API。漏掉的 sync 不是一次错误的调用，而是没有调用，它查不出来。

---

## 9. 给 NVMe 驱动打底：队列与门铃

`edu` 卡一次做一件事，CPU 把地址、长度、命令写进寄存器，再等。真正的高速设备（NVMe 盘、网卡）让 CPU **不用等**：命令排在内存里的环形队列上，设备自己去取。

`edu` 卡没有队列，所以本章的 lab 里没有这一节的实验。要亲手做一遍，是 [mynvme](../../projects/mynvme/README.md) 这个 project：从零写 NVMe 驱动，队列、门铃、phase 位、PRP 清单都在 QEMU 里实现并测试。这里先当作读 NVMe 驱动之前的地图。

![NVMe 式的队列](images/ch11_ring.svg)

1. CPU 在提交队列（SQ，coherent 内存）的 tail 处写一条命令；
2. CPU 把新的 tail 写进 BAR 里的 **doorbell** 寄存器；
3. 设备用 DMA 取走命令，按里面的 DMA 地址搬数据；
4. 设备把完成项（CQE）写进完成队列（CQ），并发中断；
5. CPU 处理完，写 CQ 的 head doorbell。

这里有三个顺序问题。

**第一，命令要先于门铃到达。** `writel()` 已经包含了需要的屏障：arm64 上它在写寄存器之前先做 `dma_wmb()`。内核文档的说法是，`writeX()` 会等本线程之前对内存的写完成（`Documentation/memory-barriers.txt`，KERNEL I/O BARRIER EFFECTS）。所以敲门铃前不用另加屏障；`writel_relaxed()` 没有这个保证。

**第二，CPU 怎么知道完成项是新的？** CQE 里有一个 **phase** 位。设备每绕环一圈就把写入的 phase 取反，CPU 记着本轮期望的值，不用清空队列。读的时候，必须先确认 phase，再读其他字段（`drivers/nvme/host/pci.c`，有删节）：

```c
static inline bool nvme_cqe_pending(struct nvme_queue *nvmeq)
{
	struct nvme_completion *hcqe = &nvmeq->cqes[nvmeq->cq_head];

	return (le16_to_cpu(READ_ONCE(hcqe->status)) & 1) == nvmeq->cq_phase;
}

/* in nvme_poll_cq() */
	while (nvme_cqe_pending(nvmeq)) {
		/* ... */
		dma_rmb();
		nvme_handle_cqe(nvmeq, iob, nvmeq->cq_head);
		nvme_update_cq_head(nvmeq);
	}
```

`dma_rmb()` 阻止 CPU 把后面的读提前到 phase 检查之前（[第 05 章](../ch05_cache_barriers/README.md)讲屏障）。反过来，你往 coherent 内存里先写内容、再写一个“归设备了”的标志，而设备会自己轮询这个标志时，两次写之间要放 `dma_wmb()`。

**第三，`writel()` 返回不代表设备已经收到。** PCI 的写是 **posted**：发出去就走，不等回应。需要确认写已到达时（比如随后要延时），读一次同一设备的寄存器，读请求会把前面的写“推”过去。QEMU 模拟的设备立刻收到每一次写，这个现象在本教程的虚拟机里看不到。

**数据页怎么描述？** NVMe 用 **PRP**：`PRP1` 指第一段（可以不从页首开始），数据只跨两页时 `PRP2` 直接指第二页，更多时 `PRP2` 指向一页“地址清单”。清单页从 DMA pool 拿（`nvme_pci_setup_data_prp`）。

手算，页大小 4 KiB。页对齐的 16 KiB：4 页，`PRP1` 加清单里 3 项。同样 16 KiB 但从页内偏移 `0x800` 开始：第一段只有 2 KiB，剩下 14 KiB 需要清单里 4 项。

---

## 10. 版本差异

| 书和旧文章里 | 6.18 |
|---|---|
| `pci_set_dma_mask()`、`pci_alloc_consistent()`、`pci_map_single()` | 已删，用 `dma_*` |
| `pcim_iomap_regions()` 加 `pcim_iomap_table()` | 标为 DEPRECATED，用 `pcim_iomap_region()` |
| `pcim_enable_device()` 之后 `pci_request_region()` 也自动释放 | 不再如此；要自动就用 `pcim_*` 版本 |
| `pci_enable_msi()` | `pci_alloc_irq_vectors()`（第 22 章） |
| `dma_map_page` 的实现围绕 `struct page` | 底层改为按物理地址：`kernel/dma/mapping.c:dma_map_phys` |

---

## 11. 跑起来

lab 的虚拟机带一张 `edu` 卡。在仓库根目录（要先按[第 01 章](../ch01_lab_setup/README.md)装好环境）：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab shell ch11/1 --solution
```

加载驱动**之前**，内核已经认得这张卡：

```
/mnt # cd /sys/bus/pci/devices/0000:00:05.0
/sys/bus/pci/devices/0000:00:05.0 # cat vendor device class revision
0x1234
0x11e8
0x00ff00
0x10
/sys/bus/pci/devices/0000:00:05.0 # od -A x -t x1 -N 64 config
000000 34 12 e8 11 00 00 10 00 10 00 ff 00 00 00 00 00
000010 00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00
000020 00 00 00 00 00 00 00 00 00 00 00 00 f4 1a 00 11
000030 00 00 00 00 40 00 00 00 00 00 00 00 00 01 00 00
000040
/sys/bus/pci/devices/0000:00:05.0 # head -n 1 resource
0x0000000010000000 0x00000000100fffff 0x0000000000040200
```

加载驱动，看什么变了（`[...]` 里的时间每次不同）：

```
/sys/bus/pci/devices/0000:00:05.0 # cd /mnt
/mnt # insmod edudma.ko
[   12.074333] edudma: loading out-of-tree module taints kernel.
[   12.113823] edudma 0000:00:05.0: enabling device (0000 -> 0002)
/mnt # od -A x -t x1 -j 4 -N 2 /sys/bus/pci/devices/0000:00:05.0/config
000004 06 00
000006
/mnt # grep -A1 0000:00:05.0 /proc/iomem
  10000000-100fffff : 0000:00:05.0
    10000000-100fffff : edudma
/mnt # cat /sys/class/misc/edudma0/device/ident /sys/class/misc/edudma0/device/pciinfo
0x010000ed
revision 0x10
pin 1
bar0_start 0x0000000010000000
bar0_len 0x100000
```

经过 DMA 读写卡里的缓冲区，再看 bounce buffer 用了多少（单位是 2 KiB 的 slot）：

```
/mnt # echo hello > /dev/edudma0; head -c 6 /dev/edudma0
hello
/mnt # cat /sys/kernel/debug/swiotlb/io_tlb_used
2
/mnt # echo stream > /sys/class/misc/edudma0/device/mode
/mnt # echo world > /dev/edudma0; head -c 6 /dev/edudma0
world
/mnt # cat /sys/kernel/debug/swiotlb/io_tlb_used /sys/kernel/debug/swiotlb/io_tlb_used_hiwater
2
4
```

常驻的 2 个 slot 是驱动在 `probe` 里建的那个 4 KiB 映射。最高值 4 说明 `stream` 模式传输时另外借过 slot，传完又降回 2，即没有漏掉 unmap。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 忘了 `pci_set_master()` | 命令照样“完成”，数据一个字节没动，dmesg 没有任何提示 | DMA 前打开总线主控 |
| mask 比硬件实际能力大 | 设备读写到被截断的地址上，可能踩坏别人的内存 | 按数据手册写 |
| 把指针或 `virt_to_phys()` 的值给设备 | 没有 IOMMU 的机器上碰巧能跑，换一台就错 | 用 DMA API 返回的 `dma_addr_t` |
| 对栈或 `vmalloc` 缓冲区 `dma_map_single` | 栈默认也在 vmalloc 区：`rejecting DMA map of vmalloc memory`，映射失败 | 用 `kmalloc` 或页分配器 |
| 不查 `dma_mapping_error()` | 映射失败时把无效地址交给设备 | 每次都查 |
| DMA 没完成就读、unmap 或 `kfree` | 读到旧数据；设备往已经归还的内存里写 | 先确认设备做完 |
| 复用映射时漏 sync | 一致性机器上看不出来，别处读到上一次的数据 | 每次交接都 sync；用 `swiotlb=force` 测 |
| `remove()` 之后还有路径访问寄存器 | 映射已经被 devres 拆掉，oops | 置标志，等在途的操作结束（lab 的起始代码做了示范） |

---

## 13. Labs

| Lab | 内容 |
|---|---|
| [Lab 11/1](labs/lab1_edu_dma/README.md) | 给 `edu` 卡写驱动：认卡、映射 BAR、coherent 和 streaming 两种 DMA、边界与互斥 |
| [Lab 11/2](labs/lab2_edu_mmap/README.md) | 同一张卡交给用户态：只读映射寄存器、映射 coherent 缓冲区、DMA 完成走 MSI、`poll`、有映射时安全拆除 |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>coherent mapping 和 streaming mapping 有什么区别？各用在哪？</summary>

coherent 内存由专门的接口分配，CPU 和设备随时看到对方的写，适合长期存在的描述符环和状态块。streaming mapping 把现成的缓冲区临时借给设备，要指定方向，按所有权规则用 unmap 或 sync 交接，适合数据本身。前者在缓存不一致的机器上访问慢，后者能用带缓存的内存。coherent 不代表写操作有序。

</details>

<details><summary>DMA 地址和物理地址有什么区别？</summary>

DMA 地址是设备发到总线上的地址。没有 IOMMU、总线上也没有偏移时，它等于物理地址；有 IOMMU 时它是 I/O 虚拟地址，要经 IOMMU 翻译。所以驱动只能用 DMA API 给的值，不能自己换算。

</details>

<details><summary>驱动里漏了 dma_sync，为什么在 x86 服务器上没问题，到 ARM 板子上出错？</summary>

x86 的 DMA 是缓存一致的，内存又够得着时，sync 基本什么都不做。很多 ARM SoC 上设备绕过 CPU 缓存，不作废缓存行就会读到旧值。在一致性机器上可以用 `swiotlb=force` 强制走副本，让这类错误稳定出现。

</details>

<details><summary>readl/writel 和直接解引用指针有什么区别？</summary>

访问函数保证每次访问都真的发生、宽度正确、处理字节序，`writel` 和 `readl` 还带有和 DMA 内存之间的顺序保证。直接解引用时编译器可以合并、省略、重排。寄存器读写有副作用，这些优化会改变设备行为。

</details>

<details><summary>pci_set_master 做什么？不调用会怎样？</summary>

它在配置空间的 command 寄存器里置总线主控位，允许设备自己发起访问。DMA 和 MSI 都要设备自己发起访问，没置位时它们到不了内存。现象通常是没有任何错误信息，只是数据没来、MSI 中断收不到。

</details>

<details><summary>什么是 posted write？对驱动有什么影响？</summary>

PCI 的内存写不等对方回应，CPU 认为写完时数据可能还在路上。写完立刻延时，或者要确认中断已在设备侧关掉时，需要读一次该设备的寄存器，把写推到位。读寄存器比写慢得多，只在需要时做。

</details>

---

## 15. 练习

1. 一个 BAR 写全 1 后读回 `0xffffc000`。它要多大地址空间？

<details><summary>答案</summary>

低 14 位固定为 0，大小是 2^14 = 16 KiB。最低几位的类型标志这里都是 0。

</details>

2. 网卡驱动 map 了一个接收缓冲区，设备写完后，驱动只想先看一眼包头，决定要不要继续用这个缓冲区接收。该怎么写？

<details><summary>答案</summary>

`dma_sync_single_for_cpu()` 包头那一段，读，不要这个包就 `dma_sync_single_for_device()` 还给设备，不必 unmap。方向两次都写 `DMA_FROM_DEVICE`。

</details>

3. 一个设备只支持 24 位 DMA。机器的内存全在 `0x40000000` 以上，没有 IOMMU。`dma_set_mask_and_coherent` 会怎样？驱动还有办法吗？

<details><summary>答案</summary>

返回 `-EIO`：`kernel/dma/direct.c:dma_direct_supported` 发现没有任何内存落在 24 位以内。软件改不了地址线，只能靠 IOMMU 把高地址翻译成低的 I/O 地址，或者放弃 DMA 改用 PIO。

</details>

---

## 本章小结

- 内核靠配置空间认卡；BAR 声明要多大地址，内核分配后写回去。
- `pcim_enable_device`、`pcim_iomap_region`、`pci_set_master`：打开译码、占用并映射、允许 DMA。
- 寄存器只用 `readl`/`writel` 访问。
- 设备用的是 DMA 地址；先设对 mask，地址向 DMA API 要。
- coherent 给长期共享的控制结构；streaming 给数据，同一时刻只归一方。
- 漏 sync 在一致性机器上看不出来，用 `swiotlb=force` 测。
- 队列式设备：coherent 放描述符，doorbell 用 `writel`，读完成项时先看标志再 `dma_rmb`。

---

上一章：[第 10 章](../ch10_device_model/README.md)　｜　下一章：[第 12 章](../ch12_buddy/README.md)
