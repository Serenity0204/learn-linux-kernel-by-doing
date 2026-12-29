# mynvme 第 4 步　Identify：问清控制器和磁盘

> **你会做出**：驱动在加载时发两条 Identify 命令，问出序列号、型号、一次最多能传多少、盘有多大。以后的每一步都用这些答案，不写死任何一个数。

上一步：[第 3 步](../step03/README.md)。相关背景：[第 11 章](../../../../steps/ch11_pci_dma/README.md)第 6、7 节（DMA 地址、coherent 映射）。

---

## 背景

### 为什么要问

块设备要告诉内核“我有多少个扇区、块多大”。这些数因盘而异，只有控制器知道。NVMe 用一条 admin 命令回答：**Identify**。它像一次查户口：问一次控制器（身份和能力），再问一次 **namespace**（控制器上划出来的一块可读写的存储，编号从 1 开始；Linux 里的 `nvme0n1`，`n1` 就是它）。

问哪一种，由命令里的 **CNS**（Controller or Namespace Structure）字段决定：

| CNS | 名字 | 还要给 | 回答 |
|---|---|---|---|
| 1 | Identify Controller | 无 | 4096 字节的 `struct nvme_id_ctrl` |
| 0 | Identify Namespace | `nsid` | 4096 字节的 `struct nvme_id_ns` |

![Identify 交回的两页里有哪些字段](images/identify.svg)

这里只取几个字段。其余的偏移和名字，看 `include/linux/nvme.h` 里这两个结构体。

### 第一个带数据的命令

第 3 步的 Get Features 把答案放在完成项里。Identify 的答案有 4096 字节，放不下，要由控制器 **DMA 写进我们给的内存**。于是命令里要带一个地址：`dptr.prp1`。

- 缓冲区用 `dma_alloc_coherent()` 分配：它返回两个地址，CPU 用虚拟地址读，设备用 DMA 地址写。填进命令的是**后者**。
- 缓冲区正好一页、页对齐，所以只用 PRP1 一个地址就说清楚了。一般情况下的 PRP 规则在第 5 步。

还有一件事要先想清楚：**万一超时了，这页内存能不能释放？** 能，但只因为第 3 步做对了：`mynvme_admin_sync()` 超时后先停用控制器再返回。如果它只是返回错误，你在这里 `dma_free_coherent()` 之后，迟到的 DMA 就会写进别人的数据。

### 两个容易错的地方

- **字符串不是 C 字符串。** `sn`、`mn`、`fr` 用空格补满固定长度，末尾没有 NUL。用 `strcpy()` 或 `%s` 会越界读。驱动里用 `memcpy()` 原样存下，打印时用带长度的 `%.*s`。
- **多字节字段是小端的。** `nsze` 是 `__le64`，要 `le64_to_cpu()`。arm64 通常也是小端，漏掉了照样能跑，但 `sparse` 会报，review 也过不了。

---

## 动手

在仓库根目录运行，把本步发给你的文件叠加到 `my/` 上（你前几步写的代码原样保留）：

```bash
env/project start mynvme 4
```

`mynvme.h`、`regs.h`、`debugfs.c`、`Kbuild` 是给定的（`ctrl` 多了几个字段，debugfs 多了 `id` 文件），会覆盖旧版本，不要在里面改东西。`identify.c` 是空的 stub；`mynvme_identify()` 直接返回 0，什么也没问。要写的地方标着 `TODO(4)`：`identify.c` 和 `pci.c`（`pci.c` 里那段注释还提到第 5、6 步的事，先不管）。

想直接从本步的起点开始（丢掉自己的代码）：`env/project reset mynvme 4`。

**TODO(4) 之一：`identify.c`**，实现 `int mynvme_identify(struct mynvme_ctrl *ctrl)`。成功返回 0，失败返回负的 errno。

1. `dma_alloc_coherent()` 一页（`NVME_IDENTIFY_DATA_SIZE`）。
2. 组命令：`cmd.identify.opcode = nvme_admin_identify`，填 `cns`、`nsid`、`dptr.prp1`，交给 `mynvme_admin_sync()`。它可能返回**正的** NVMe 状态码，别原样当 errno 往外传。
3. CNS 1：复制 `sn`、`mn`、`fr`；记下 `mdts` 和 `vwc & NVME_CTRL_VWC_PRESENT`；算出 `ctrl->max_bytes`。
4. CNS 0（`nsid = MYNVME_NSID`）：`nsze` 是容量（单位：逻辑块）。当前的 LBA 格式是 `lbaf[flbas & NVME_NS_FLBAS_LBA_MASK]`，它的 `ds` 是块大小的对数。
5. 不支持的情况要拒绝：`nsze == 0`（这个 namespace 不存在）、`ds < 9` 或大于 `PAGE_SHIFT`、`ms != 0`（每块还带元数据）。
6. 所有出口都要释放缓冲区。

`max_bytes` 的算法：`MDTS`（Maximum Data Transfer Size）是“最小页大小的 2 的几次方倍”，最小页大小来自 `CAP.MPSMIN`；0 表示不限。QEMU 给 7，即 512 KiB。我们自己再限到 `MYNVME_MAX_BYTES`（256 KiB），这样第 5 步一页 PRP list 绰绰有余。

<details><summary>提示：移位不要溢出</summary>

`1 << (mdts + mpsmin + 12)` 里的指数来自设备。`mdts` 是一个字节，设备给个 40，32 位的移位就是未定义行为。先判断指数小于 32，再和上限取较小值。
</details>

**TODO(4) 之二：`pci.c`**：`probe` 里启用控制器之后调用 `mynvme_identify()`，失败走已有的 `err_disable`。

---

## 测试

```bash
env/project test mynvme 4
```

测试读 `id`，核对序列号（`vm.conf` 里写的 `serial=lkd0001`）、型号、容量（直接量 `disk.img` 的大小再除以 512）、块大小、`mdts`、`max_bytes`、`vwc`。容量不写死：换一个大小的映像，测试照样成立。

---

## 你应该看到

还没写时：

```
✗ 第 4 步：Identify：问清控制器和 namespace
    id 里的 sn：应为 lkd0001，实际 
```

写对之后是一行 `✓ 第 4 步`。进虚拟机自己看（`env/project shell mynvme 4`）：

```
# insmod mynvme.ko
# cd /sys/kernel/debug/mynvme/0000:00:05.0
# cat id
sn        lkd0001
mn        QEMU NVMe Ctrl
fr        8.2.2
mdts      7
max_bytes 262144
vwc       1
lba_size  512
nsze      262144
```

`fr` 是 QEMU 的版本号，你的可能不同。`nsze` 262144 个 512 字节的块，正好 128 MiB。

---

## 出错了怎么查

下表是把正确代码逐个改坏后实际跑出来的。因为 `probe` 现在依赖 Identify，错误常常在第 1 步就表现为“没有绑定上”，要看日志那几行。

| 改坏了什么 | 现象 |
|---|---|
| 漏填 `cns`（留 0） | 第一条变成“问 namespace 0”：`Identify (CNS 1) failed: 16395`，即 `0x400b`，Invalid Namespace |
| `prp1` 填了别的地址，而不是 DMA 地址 | 缓冲区始终是全 0：`namespace 1 does not exist` |
| `max_bytes` 没有和上限取较小值 | `max_bytes：应为 262144，实际 524288` |

想看设备收到了什么，用 `QEMU_EXTRA='-trace pci_nvme_identify*' env/project shell mynvme 4`。

---

## 对照内核源码

`drivers/nvme/host/core.c`：`nvme_identify_ctrl()` 用 `kmalloc` 的缓冲区走内核自己的 admin 请求队列，映射由块层做；`nvme_update_ns_info_block()` 里能看到同样的 `nsze`、`lbaf` 解析，以及对元数据的处理。它支持任意多个 namespace、热插拔和重新扫描，我们只认 1 号。

## 想一想

<details><summary>为什么这里用 coherent 分配，而不是 kmalloc 再 dma_map_single？</summary>

两种都正确。coherent 适合“设备和 CPU 都要看、一次性的控制数据”，不需要考虑什么时候同步。streaming 映射适合已经存在的缓冲区（比如文件系统要读写的页），第 5 步就用它。
</details>

<details><summary>驱动直接相信 `flbas` 当数组下标，安全吗？</summary>

与 `NVME_NS_FLBAS_LBA_MASK` 相与之后最大是 15，`lbaf` 有 64 项，不会越界。规范支持超过 16 种格式时，还要拼上高两位；这里没有做，遇到那样的盘会认错格式。
</details>

下一步：[第 5 步](../step05/README.md)，建 I/O 队列，读写扇区。
