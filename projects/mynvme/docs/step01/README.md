# mynvme 第 1 步　找到卡，读出它会什么

> **你会做出**：一个能认出 QEMU NVMe 控制器的 PCI 驱动：`probe` 打开设备、映射 BAR0、读出 `CAP` 和 `VS`；`rmmod` 和出错时都收拾干净。

这是 mynvme 的第一步，一共 10 步（[项目首页](../../README.md)）。做之前最好看过：[第 07 章](../../../../steps/ch07_chardev/README.md)（模块与 debugfs）、[第 11 章](../../../../steps/ch11_pci_dma/README.md)的第 3–5 节（PCI、BAR、MMIO）。

---

## 背景

### 这张卡在哪

项目的虚拟机比平常多一块“NVMe 盘”：QEMU 模拟的控制器，插在 PCI 的 `0000:00:05.0`（见 `vm.conf`）。内核里**故意没有编译**系统自带的 NVMe 驱动，所以这张卡没人管，等你来认。

内核扫描 PCI 总线时，已经从配置空间读出了每张卡的厂商号、设备号和类别。它们在 sysfs 里看得到：

```
# cd /sys/bus/pci/devices/0000:00:05.0
# cat vendor device class; head -1 resource
0x1b36
0x0010
0x010802
0x0000008000004000 0x0000008000007fff 0x0000000000140204
```

`1b36:0010` 就是 QEMU 的 NVMe 控制器。`resource` 第一行是 BAR0：从 `0x8000004000` 到 `0x8000007fff`，一共 16 KiB。

驱动要做的第一件事，是用一张 **id_table** 告诉内核“这种卡归我”。匹配上了，内核就为那张卡调用你的 `probe()`。

`class 0x010802` 的意思是“NVMe 存储控制器”，任何厂商的 NVMe 盘都是这个值。**我们偏偏不按类别匹配**：这是一个教学驱动，万一有人在真机上 `insmod` 它，按类别匹配会让它去抢装着系统的那块盘。

### BAR0 里有什么

把 BAR0 映射进内核虚拟地址后，控制器的所有寄存器就是“基地址 + 偏移”：

![BAR0 寄存器布局](images/bar_map.svg)

两个要点：

- 这是 MMIO，不是内存。用 `readl()`／`writel()` 访问，不能直接解引用指针。读可能有副作用，写可能触发设备动作。
- `CAP`、`ASQ`、`ACQ` 是 64 位寄存器。我们用 `lo_hi_readq()`，它拆成两次 32 位访问（先低后高），不要求总线支持一次读 64 位。

### 先读 CAP：控制器的“说明书”

`CAP`（Controller Capabilities）是只读的。驱动后面所有的“该等多久”“doorbell 在哪”“页能用多大”都从它来。QEMU 给的值是 `0x004018200f0107ff`：

![CAP 的字段](images/cap_fields.svg)

自己手算一遍，以后看任何寄存器都是这个方法。把 64 位分成两半：低 32 位 `0x0f0107ff`，高 32 位 `0x00401820`。

- `MQES` 是低半的 bit 15:0 = `0x07ff` = 2047。它是“项数 − 1”，所以一个 I/O 队列最多 2048 项。
- `TO` 是低半的 bit 31:24 = `0x0f` = 15，单位 500 ms。
- `DSTRD` 是高半的 bit 3:0（即 bit 35:32）= 0。doorbell 间隔是 `4 << 0` = 4 字节。
- `MPSMIN`、`MPSMAX` 是高半的 bit 19:16 和 23:20 = 0 和 4。页大小是 `2^(12+值)`，即 4 KiB 到 64 KiB。

---

## 动手

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
./env/project test mynvme 1                   # fails for now
```

第一次运行会把 `src/step00` 复制到 `projects/mynvme/my/`。**你只改 `my/` 里的文件**，后面几步接着用同一份。这一步只改 `my/pci.c` 里的两处 `TODO(1)`，和 `mynvme_ids`。

给定的文件先认一下：`mynvme.h`（结构体）、`regs.h`（少数几个寄存器访问函数，测试靠它们注入故障，**请用它们**）、`debugfs.c`（把寄存器摆到 `/sys/kernel/debug/mynvme/`）。其他 `.c` 是后两步的空壳。

按顺序做：

1. **id_table**：`PCI_DEVICE(PCI_VENDOR_ID_REDHAT, 0x0010)`。
2. **打开设备**：`pcim_enable_device()`。它让卡开始响应对 BAR 的访问。带 `pcim_` 前缀的是“托管”版本：驱动解绑时内核自动撤销，你不用写对应的释放代码。
3. **映射 BAR0**：`pcim_iomap_region(pdev, 0, KBUILD_MODNAME)`，结果存进 `ctrl->bar`。失败返回错误指针，用 `IS_ERR()` 判断。
4. **DMA mask**：`dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64))`，告诉内核这张卡能访问 64 位地址。
5. **`pci_set_master()`**：允许卡自己发起 DMA。现在用不上，第 3 步少了它命令就没有回音。
6. **读 CAP**：`mynvme_read_cap(ctrl)`，存进 `ctrl->cap`。如果读到全 1（`~0ULL`），说明设备已经不在了（PCIe 上读一个消失的设备就是这个结果）：打印原因，返回 `-ENODEV`。
7. **读 VS** 存进 `ctrl->vs`；算出 `ctrl->db_stride = 4 << NVME_CAP_STRIDE(ctrl->cap)`。
8. **remove**：调用 `pci_clear_master()`，让卡不能再发起 DMA。

第 8 条看起来多余（`pcim_enable_device` 的撤销动作本来就会关掉它），关键在**顺序**：devres 在 `remove` 返回之后按“后申请、先释放”的次序清理。第 2 步分配的队列内存会比“关闭设备”更早被释放，所以我们要在 `remove` 里亲手先把门关上。

错误路径：`pci_set_master()` 之后的任何失败，都要走到 `pci_clear_master()`。用 `goto`，标签名写清它撤销什么（例如 `err_master`）。

<details><summary>提示：为什么读到全 1 要自己打印</summary>

`probe` 返回 `-ENODEV` 时，内核认为“这个驱动不认这个设备”，**一个字也不说**。其他错误码内核会打印 `probe with driver mynvme failed with error -N`。所以返回 `-ENODEV` 之前要自己用 `dev_err()` 说清楚。

</details>

---

## 测试

```bash
./env/project test mynvme 1
```

测试做的事（都在 `tests/test.sh`）：

- `insmod` 后确认设备绑定到了 `mynvme`；
- 用 `tests/user/reg.c`（**不经过你的驱动**，直接 `mmap` sysfs 的 `resource0`）读寄存器，和你在 `info` 里打印的 `cap`、`vs` 对照，不写死任何常数；
- `rmmod` 后再加载一次；
- `insmod mynvme.ko inject=gone`：让 CAP 读成全 1，要求 `probe` 失败并给出说明。

---

## 你应该看到

一开始（你还什么都没写）：

```
✗ 第 1 步：找到卡、映射 BAR0、读出 CAP 和 VS
    insmod 之后设备没有绑定到 mynvme（应有链接 /sys/bus/pci/devices/0000:00:05.0/driver）。日志：
      [    1.069843] mynvme: loading out-of-tree module taints kernel.
```

写对之后（中间那行内核日志是 `inject=gone` 的正常输出）：

```
[    1.725612] mynvme 0000:00:05.0: CAP reads as all ones, is the device gone?
✓ 第 1 步：找到卡、映射 BAR0、读出 CAP 和 VS
```

再进虚拟机亲眼看一看（`./env/project shell mynvme 1`）：

```
# insmod mynvme.ko
# cat /sys/kernel/debug/mynvme/*/info
cap     0x004018200f0107ff
vs      0x00010400
mqes    2047
cqr     1
to      15
dstrd   0
css     0xc1
mpsmin  0
mpsmax  4
...
# ./user/reg 0x0; ./user/reg 0x4; ./user/reg 0x8
0x0f0107ff
0x00401820
0x00010400
```

`vs 0x00010400` 表示规范版本 1.4.0（高 16 位是主版本，中间 8 位是次版本）。加载时还会看到 `enabling device (0000 -> 0002)`：`0002` 就是“响应内存访问”那一位被打开了。`info` 后面的几行是第 2 步的寄存器，现在还是 0。

---

## 出错了怎么查

先记住一条：**`probe` 失败时 `insmod` 仍然返回 0**。模块装上了，只是没有接管设备。判断成败要看链接和日志：

```
# ls -l /sys/bus/pci/devices/0000:00:05.0/driver
# dmesg | grep mynvme
```

| 现象 | 多半是 | 怎么确认 |
|---|---|---|
| 没有 `driver` 链接，日志里也没有你的话 | id_table 空着或号码写错，`probe` 根本没被调用 | `cat vendor device` 对照 id_table |
| `CAP reads as all ones` | 忘了 `pcim_enable_device()`：卡不响应内存访问 | 看日志里有没有 `enabling device` |
| `info` 里 `cap` 只有低 32 位 | 用 `readl` 读了 64 位寄存器 | 和 `./user/reg 0x4` 对照 |
| 第二次 `insmod` 失败 | 错误路径或 `remove` 漏了清理 | 看第二次加载时的日志 |

忘记 `pcim_enable_device()` 这一条有个陷阱：如果这张卡之前已经被别人打开过，寄存器照样读得出来，错误就藏住了。

---

## 对照内核源码

读，不要抄：`drivers/nvme/host/pci.c` 的 `nvme_pci_enable()`。它做的事和你几乎一样：打开设备、`pci_set_master()`、读 `CSTS` 看是不是全 1，再读 `CAP`、算 `db_stride`。它支持各种真实硬件的怪癖，所以长得多。

## 想一想

<details><summary>为什么 id_table 不用 class 匹配？什么时候应该用？</summary>

按 class 匹配适合通用驱动：系统自带的 `nvme` 驱动就要接管任何厂商的 NVMe 控制器。我们的驱动功能不全，只应该碰它测试过的那一种设备。
</details>

<details><summary>`pcim_` 开头的函数帮你省了什么？它不能帮你做什么？</summary>

它们在驱动解绑（包括 `probe` 失败）时自动撤销。它不能替你决定顺序之外的事：比如“释放内存之前设备必须已经停止 DMA”，仍然要你在 `remove` 和错误路径里保证。
</details>

下一步：[第 2 步　重置与启用](../step02/README.md)
