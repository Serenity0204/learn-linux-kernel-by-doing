# Lab 11/1　edu 卡：BAR 与 DMA

> **你会做出**：QEMU `edu` 卡的驱动。对 `/dev/edudma0` 的 `pwrite`、`pread` 经 DMA 进出卡里的 4 KiB 缓冲区，文件偏移就是缓冲区里的偏移。  
> **难度**：★★★  
> **需要先会**：[第 11 章](../../README.md)、[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：认出卡，映射 BAR0
✓ 第 2 步：第一次 DMA 往返（coherent 缓冲区）
  （第 3 步开始。如果虚拟机停在这里，说明超界的范围发给了卡）
✓ 第 3 步：超界请求
✓ 第 4 步：四个进程同时读写
✓ 第 5 步：streaming 映射：每次 map 和 unmap
✓ 第 6 步：一直映射着，每次 sync
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch11/1 1     # fails for now
```

**你只改 `my/edudma.c`。** 这台虚拟机（见 `vm.conf`）有三处特别：

- 插槽 5 上有一张 `edu` 卡，启动时把它的 DMA 能力设成 32 位（默认只有 28 位，够不着内存）；
- 内核带参数 `swiotlb=force`：每个 streaming mapping 都走 bounce buffer，漏了 sync 会当场读错；
- 4 个 CPU。

用到的寄存器都在 BAR0：

| 偏移 | 名字 | 作用 |
|---|---|---|
| `0x00` | ID | `0xRRrr00ed`，最低字节总是 `0xed` |
| `0x04` | liveness | 写进去什么，读回按位取反 |
| `0x80` | DMA source | 从哪里读 |
| `0x88` | DMA destination | 写到哪里 |
| `0x90` | DMA count | 多少字节 |
| `0x98` | DMA command | bit 0：开始，做完卡把它清零；bit 1：方向，0 ＝ RAM→卡，1 ＝ 卡→RAM |

卡里缓冲区在**卡的地址** `0x40000`–`0x40fff`（`EDU_BUF_ADDR`）。内存那一端填 DMA 地址。0x80 起的寄存器可以用 `writeq` 写。

三条脾气：写了 command 以后，卡大约 **100 ms** 后才搬数据；这期间对这四个寄存器的写**全被忽略**；范围超出缓冲区或 count 为 0，QEMU 直接让整台虚拟机死掉。

**起始代码给了什么**：`pci_driver` 骨架、寄存器宏、`struct edudma`、misc 设备、sysfs 文件框架，以及**设备被拿走时的保护**。后一样不用你写，但要看懂。

问题是这样的：卡可能在某个进程还开着 `/dev/edudma0` 时就没了（热拔卡，或者往驱动的 sysfs 文件 `unbind` 写设备地址）。`remove()` 一返回，devres 就拆掉 BAR 映射；这时如果还有进程正在读寄存器，或之后又来读，内核就 oops。起始代码用三样东西挡住：

- `dead` 标志：置上以后，新来的 `read`、`write` 直接得到 `-ENODEV`。
- `unbind_sem`，一把**读写信号量**（rw_semaphore，[第 21 章](../../../ch21_mutex_rcu/README.md)细讲）。它能睡眠，有两种拿法：**读锁**可以很多人同时拿着；**写锁**只能一个人拿，而且要等所有读者放手。`edu_rw()` 拿读锁调用你的 `edu_io()`；`remove()` 拿写锁置 `dead`，所以它会等正在进行的传输做完。
- `ref` 引用计数（kref）：`struct edudma` 要等驱动和所有打开的文件都放手才 `kfree`。

注意读锁**不会**让两个使用者互相排队：四个进程可以同时拿着它进到 `edu_io()` 里。让它们一个一个来，是第 4 步要你做的事。

`user/dmatest` 是测试程序，在 `env/lab shell ch11/1` 里也能手工用（用法见源文件开头）。

---

## 第 1 步　认卡

**做什么**：打开设备，映射 BAR0，读 ID，做 liveness 测试；实现 sysfs 文件 `pciinfo`。

**为什么**：碰 DMA 之前，先确认寄存器读写是通的。

**动手**：`TODO(1)` 两处。
- `edu_setup_card()`：`pcim_enable_device()`、`pcim_iomap_region(pdev, 0, "edudma")`；读 `EDU_ID` 存进 `edu->ident`；向 `EDU_LIVENESS` 写一个数，读回是否等于它的取反，存进 `edu->live_ok`；不像 edu 卡返回 `-ENODEV`。
- `pciinfo_show()`：输出四行 `名字 值`：`revision`、`pin`（用 `pci_read_config_byte()` 从配置空间读，偏移宏是 `PCI_REVISION_ID`、`PCI_INTERRUPT_PIN`）、`bar0_start`、`bar0_len`（`pci_resource_*`）。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：认出卡，映射 BAR0
    ident: expected 0x010000ed, got 0x00000000
```

改对后是 `✓ 第 1 步：认出卡，映射 BAR0`。测试还拿你的 `pciinfo` 和 PCI 核心给出的 `revision`、`resource` 对照。

<details><summary>提示</summary>

`resource_size_t` 用 `%pa` 打印，传它的地址。`pciinfo_show` 拿到的 `dev` 用 `to_pci_dev()` 换成 `struct pci_dev *`。

</details>

---

## 第 2 步　第一次 DMA 往返

**做什么**：让 `pwrite`、`pread` 经一块 coherent 缓冲区走 DMA。

**为什么**：设备不认识用户指针。数据的路是：用户缓冲区 ↔ 内核的 DMA 缓冲区 ↔ 卡。

**动手**：`TODO(2)`。
- `edu_setup_card()`：`dma_set_mask_and_coherent()`（32 位）、`pci_set_master()`、`dmam_alloc_coherent()` 分配 `EDU_BUF_SIZE` 字节。
- 写一个函数做一次传输：参数是内存端的 DMA 地址、卡内偏移、长度、方向。写四个寄存器，然后用 `readl_poll_timeout()`（`<linux/iopoll.h>`）等 command 的 bit 0 变 0。超时必须返回错误。
- `edu_io()`：写方向先 `copy_from_user` 再启动；读方向传完再 `copy_to_user`。返回传了多少字节并推进 `*ppos`。本步先不管超界。

**你应该看到**：`✓ 第 2 步：第一次 DMA 往返（coherent 缓冲区）`。没开总线主控时：

```
✗ 第 2 步：第一次 DMA 往返（coherent 缓冲区）
    the card is not a bus master
```

测试中途会 `rmmod` 再 `insmod`，然后读回之前写的数据。把数据只存在驱动里是过不了的。

<details><summary>提示</summary>

超时时卡可能还会写你的内存。起始代码的 `dead` 标志可以用上：`pci_clear_master()` 掐断它，置 `dead`，返回 `-ETIMEDOUT`。

</details>

---

## 第 3 步　边界

**做什么**：处理超出缓冲区的请求：长度超出的截短到末尾；起点在 4096 或之后，写返回 `-ENOSPC`、读返回 0；长度 0 返回 0。

**为什么**：偏移和长度来自用户。真实硬件上，一个没检查的长度可能让设备写坏任意内存；这里 QEMU 用“整机停掉”提醒你。

**动手**：`TODO(3)`，在 `edu_io()` 开头。长度为 0 时**不能**启动 DMA。

**你应该看到**：`✓ 第 3 步：超界请求`。没做时虚拟机中途消失，终端上是：

```
qemu: hardware error: EDU: DMA range 0x0000000000040fa0-0x0000000000041067 out of bounds (0x0000000000040000-0x0000000000040fff)!
...（寄存器内容）
the VM stopped before the command finished (panic or timeout)
```

<details><summary>提示</summary>

先判断 `*ppos >= EDU_BUF_SIZE`，再算 `min_t(size_t, len, EDU_BUF_SIZE - pos)`。别把 `pos + len` 和 4096 比：`len` 很大时加法会溢出。

</details>

---

## 第 4 步　互斥

**做什么**：同一时间只让一个使用者碰 DMA engine 和缓冲区。

**为什么**：传输要 100 ms。期间第二个进程会覆盖你刚填好的缓冲区，它写寄存器又被卡忽略，于是它“成功”返回，数据却没进卡。

**动手**：`TODO(4)`。用 `edu->lock`，范围是“填缓冲区 → 写寄存器 → 等完成 → 拷给用户”整段。用可被信号打断的那个版本。想一想：为什么不能用自旋锁？为什么现成的 `unbind_sem` 帮不上忙？想好了再展开看。

<details><summary>答案</summary>

临界区里要睡眠（等 100 ms 的传输，`copy_from_user` 也可能睡），拿着自旋锁不能睡。`unbind_sem` 在这条路上只拿读锁，读者之间不互斥；它防的是“传输进行中设备被拆掉”，不是“两个传输撞在一起”。

</details>

**你应该看到**：`✓ 第 4 步：四个进程同时读写`。没加锁时（具体数值每次不同）：

```
✗ 第 4 步：四个进程同时读写
    wrong data at offset 1024: expected 0x5a, got 0x03
    wrong data at offset 0: expected 0x32, got 0x03
    (process 2 of 4)
    (process 1 of 4)
    ...
```

不同的进程读到同一个 `0x03`。那是第 3 步的测试留在卡里的旧数据：它们的写命令发出时卡正忙着，被忽略了。

---

## 第 5 步　streaming：每次 map 和 unmap

**做什么**：向 sysfs 文件 `mode` 写 `stream` 后，每次传输用 `kmalloc` 的缓冲区，现映射、现解除。`coherent` 模式照常可用。

**为什么**：数据通常已经在某块内存里，streaming mapping 让设备直接用它。代价是每次要守交接的规矩。

**动手**：`TODO(5)`。
- `mode_store()`：用 `sysfs_match_string()` 接受 `stream`，在 `edu->lock` 下改 `edu->mode`。
- 写方向：`memdup_user()`；读方向：`kzalloc()`（设备没写满时不能把旧内核数据交给用户）。
- `dma_map_single()` → `dma_mapping_error()` → 传输 → `dma_unmap_single()`，**然后**才 `copy_to_user`。方向按实际填。

**你应该看到**：`✓ 第 5 步：streaming 映射：每次 map 和 unmap`。还没做时：

```
✗ 第 5 步：streaming 映射：每次 map 和 unmap
    writing "stream" to mode fails
```

做完后做个实验：把 `dma_unmap_single` 挪到启动传输**之前**。

```
✗ 第 5 步：streaming 映射：每次 map 和 unmap
    wrong data at offset 0: expected 0x01, got 0x00
    (round 1 of 6)
```

unmap 时内核把副本拷回你的缓冲区，那时卡还没写。测试还看 `io_tlb_used_hiwater`（确实做了映射）和 `io_tlb_used`（传完都还了）。

---

## 第 6 步　重用一个映射

**做什么**：`mode` 为 `reuse` 时，用一页在 `probe` 里就映射好、`remove` 时才解除的缓冲区，方向 `DMA_BIDIRECTIONAL`。

**为什么**：map 和 unmap 有开销（有 IOMMU 时要改它的页表）。网卡、存储驱动常常长期持有映射，每次只做 sync。

**动手**：`TODO(6)` 四处。
- `edu_setup_card()`：`devm_get_free_pages()` 拿一页，`dma_map_single()`，检查错误。
- `probe` 的错误路径和 `remove()`：`dma_unmap_single()`。
- `mode_store()` 接受 `reuse`。
- 传输：CPU 要碰缓冲区之前 `dma_sync_single_for_cpu()`，交给卡之前 `dma_sync_single_for_device()`。写和读两条路上各需要哪几次、放在哪？

**你应该看到**：`✓ 第 6 步：一直映射着，每次 sync`。少写了某一次交接时，典型的样子是读到旧数据：

```
✗ 第 6 步：一直映射着，每次 sync
    wrong data at offset 0: expected 0x01, got 0x02
    (round 1 of 6)
```

`0x02` 是上一次写的内容：卡里要读的新数据没有送到驱动手上。对照两条路径，看哪一次交接漏了。

<details><summary>提示</summary>

想象缓冲区上挂着一块牌子，“CPU”或“设备”。映射之后是“设备”。`copy_from_user` 和 `copy_to_user` 只能在牌子是“CPU”时做，启动 DMA 只能在牌子是“设备”时做。读路径上传输**之前**那次 `for_device`，本机的测试查不出来漏没漏，但缓存不一致的硬件需要它。

</details>

---

## 做完了？

用调试内核（KASAN、lockdep、DMA-API 调试）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch11/1`。参考答案在 `solution/`。测试结尾会检查 dmesg，`DMA-API:` 的报告（第 11 章 8.4 节）也算失败。

做三个不计分的实验，每个都是真实项目里会遇到的现象。

**1. 设备够不着内存。** 把卡改回默认的 28 位（驱动仍写 32 位）：

```bash
QEMU_ARGS='-device edu,addr=5' env/lab test ch11/1 2
```

```
EDU: clamping DMA 0x0000000042320000 to 0x0000000002320000!
...
✗ 第 2 步：第一次 DMA 往返（coherent 缓冲区）
    wrong data at offset 1000: expected 0x2b, got 0x00
```

**2. 忘了总线主控。** 注释掉 `pci_set_master()`，在 `env/lab shell ch11/1` 里：

```
/mnt # insmod edudma.ko; ./user/dmatest fill 0 64 7; ./user/dmatest check 0 64 7
/mnt # rmmod edudma; insmod edudma.ko; ./user/dmatest check 0 64 7
    wrong data at offset 0: expected 0x07, got 0x00
```

第一行居然通过了：卡一个字节都没搬，读回来的是驱动 coherent 缓冲区里自己刚填的内容。dmesg 里没有任何报错。

**3. 正常启动的机器看不见漏 sync。** 删掉读路径的 `sync_for_cpu`，用 `KARGS=` 去掉 `swiotlb=force`：

```bash
KARGS= env/lab shell ch11/1
```

虚拟机里 `insmod edudma.ko; echo reuse > /sys/class/misc/edudma0/device/mode; ./user/dmatest rounds 6`，什么也不输出，全部通过。

## 想更进一步

- 用完成中断代替轮询：command 的 bit 2 置 1，中断状态位 `0x100`，向 `0x64` 写它应答（[第 22 章](../../../ch22_interrupts/README.md)）。
- 在 `reuse` 模式下只 sync 实际用到的字节，和 sync 整页比较耗时。
- 让驱动支持两张卡：设备名要带编号。

回到：[第 11 章](../../README.md)
