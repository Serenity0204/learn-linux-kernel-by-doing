# mynvme 第 2 步　重置与启用控制器

> **你会做出**：`probe` 把控制器停下、交给它 admin 队列的内存、再启用它；控制器报错或没反应时，驱动能放弃并说明原因。

上一步：[第 1 步](../step01/README.md)。相关背景：[第 11 章](../../../../steps/ch11_pci_dma/README.md)第 6–7 节（DMA 地址、coherent mapping）。

---

## 背景

### 为什么先要停用

你的 `probe` 运行时，控制器未必是“出厂状态”。固件可能用它读过启动盘；上一个内核崩溃后用 kexec 换了新内核；上一个驱动没收拾干净就走了。那时控制器还开着，手里拿着**别人的**队列地址。

所以第一件事永远是停用。停用和启用都通过两个寄存器对话：

- 我们写 `CC`（Controller Configuration）的 bit 0：**EN**。
- 控制器用 `CSTS`（Controller Status）回答：bit 0 **RDY**，bit 1 **CFS**（Controller Fatal Status）。

写完 EN 不等于控制器做完了。必须轮询 RDY，直到它跟上。

![启用控制器的时间顺序](images/handshake.svg)

有一个很容易忽视的点：**只有 EN 从 0 变 1 时，控制器才重新读取配置**。EN 本来就是 1，你再写一次 1，什么都不发生，它继续用旧队列。旧驱动的内存早已释放给别人用，控制器却可能还往里写。这种 bug 表现为别处随机的内存损坏，很难查。

### 启用之前交什么

控制器启用的那一刻，就要知道 **admin 队列**在哪。这是一对特殊的队列，专门发管理命令（下一步发第一条）。要给它三样东西：

![admin 队列的三个寄存器](images/admin_regs.svg)

内存用 `dmam_alloc_coherent()` 分配。它返回两个地址：CPU 用的指针，和设备用的 `dma_addr_t`。寄存器里只能写后者。coherent 表示双方看到的内容自动一致，不需要手动同步；分配到的内存是清零的，并且至少按页对齐。`dmam_` 同样是托管版本，解绑时自动释放。

### CC 里还要填什么

`CC` 不只有 EN。启用时一次写好：

| 字段 | 位置 | 我们填 | 含义 |
|---|---|---|---|
| `EN` | bit 0 | 1 | 启用 |
| `CSS` | bit 6:4 | 0 | NVM 命令集 |
| `MPS` | bit 10:7 | `PAGE_SHIFT - 12` | 内存页大小 = 2^(12+MPS)，4 KiB 时为 0 |
| `AMS` | bit 13:11 | 0 | 轮转仲裁 |
| `SHN` | bit 15:14 | 0 | 不是在关机 |
| `IOSQES` | bit 19:16 | 6 | SQ 项大小 2^6 = 64 字节 |
| `IOCQES` | bit 23:20 | 4 | CQ 项大小 2^4 = 16 字节 |

手算：`6 << 16` = `0x00060000`，`4 << 20` = `0x00400000`，再加 EN，得 `0x00460001`。`<linux/nvme.h>` 里有现成的 `NVME_CC_*` 常量，不要写这个魔数。

### 等多久

`CAP.TO` 是控制器自己声明的最长时间，单位 500 ms。QEMU 给 15，即 7.5 秒。我们用 `(TO + 1) × 500 ms` = 8 秒。写死 1 秒的驱动在模拟器上能过，在慢一点的真盘上就会误报故障。

---

## 动手

这一步改三个文件里的 `TODO(2)`。建议顺序：

**1. `queue.c`：`mynvme_queue_alloc()`**
记下 `ctrl`、`qid`、`depth`，`spin_lock_init()`；用 `dmam_alloc_coherent()` 分配 SQ（`depth * sizeof(*q->sq)`）和 CQ；任何一个失败返回 `-ENOMEM`。顺手算出两个 doorbell 地址（第 3 步才用）：SQ 的在 `bar + NVME_REG_DBS + 2 * qid * db_stride`，CQ 的紧随其后一个 `db_stride`。

**2. `ctrl.c`：`mynvme_wait_ready(ctrl, ready)`**
轮询 `CSTS`，直到 RDY 等于 `ready`。用 `<linux/iopoll.h>` 的 `readl_poll_timeout(地址, 变量, 条件, 睡眠微秒, 超时微秒)`。三种提前退出要想到：

- `CSTS` 读成全 1：设备不在了，返回 `-ENODEV`；
- 正在等 `RDY=1` 时看到 `CFS`：它不会再就绪，返回 `-EIO`，不要干等到超时；
- 超时：返回 `-ETIMEDOUT`。

每种都用 `dev_err()` 打出 `CSTS` 的值。以后查问题全靠它。

**3. `ctrl.c`：`mynvme_ctrl_disable()` 和 `mynvme_ctrl_enable()`**
disable：读 `CC`，清掉 `NVME_CC_ENABLE`，用 `mynvme_write_cc()` 写回，等 `RDY=0`。
enable：按顺序写 `AQA`、`ASQ`（用 `mynvme_write_asq()`）、`ACQ`（`lo_hi_writeq()`），最后用 `mynvme_write_cc()` 写 `CC`，等 `RDY=1`。写之前检查 `PAGE_SHIFT` 在 `MPSMIN+12` 和 `MPSMAX+12` 之间。

**4. `pci.c`：`probe` 和 `remove`**
`probe` 里依次：分配 admin 队列（`qid` 0，`depth` 用 `MYNVME_AQ_DEPTH`）→ disable → `pci_set_master()` → `mynvme_queue_init()`（第 3 步才写内容，现在先调用）→ enable。

注意 `pci_set_master()` 要从第 1 步的位置**挪到 disable 之后**。别人留下的控制器可能还开着、队列地址指向现在已经另作他用的内存；先停掉它，再允许 DMA。停用只用到 MMIO 读写，不需要 bus master。（内核的 `nvme` 驱动是先 `pci_set_master()` 再停用；面试时可以拿这一点讨论。）
`remove` 里 disable，放在 `pci_clear_master()` 之前。

想清楚每个失败点要撤销什么：enable 失败时控制器的 EN 可能已经是 1，要再 disable 一次；哪怕 disable 超时，后面的 `pci_clear_master()` 也必须执行，因为 devres 马上要释放队列内存。

<details><summary>提示：readl_poll_timeout 的条件怎么写</summary>

条件是“可以停止轮询了”，不只是“成功了”：`CSTS == ~0U`，或者（在等 RDY=1 且看到 CFS），或者 RDY 等于目标。跳出后再按同样的顺序判断是哪一种。注意 `CSTS` 全 1 时 RDY、CFS 位也都是 1，所以要最先判断。
</details>

---

## 测试

```bash
./env/project test mynvme 2
```

它先跑第 1 步，然后：

- 用 `tests/user/fw.c` 扮演“粗心的固件”：`AQA` 填 0 就写 `EN=1`，控制器停在 `CSTS=0x2`。不先停用的驱动，一定启动不了它。
- `insmod` 后用 `user/reg` 直接读硬件，检查 `CC`、`CSTS`、`AQA`、`ASQ`、`ACQ`；`rmmod` 后检查控制器停了。
- `inject=badasq`：ASQ 故意不对齐，要求很快失败且停用控制器。
- `inject=noready`：控制器永远不就绪，要求大约 8 秒后放弃（少于 7 秒或超过 30 秒都算错）。

---

## 你应该看到

只做完第 1 步时（`fw` 留下的 `CSTS=0x2` 没人清）：

```
✗ 第 2 步：停用再启用控制器，出错时能放弃
    CSTS（偏移 0x1c；0x2 表示没有先停用就写了 EN=1）：应为 0x00000001，实际 0x00000002
```

写对之后，两条故意制造的故障会留下日志：

```
[    3.534063] mynvme 0000:00:05.0: controller fatal status, CSTS 0x2
[    3.534430] mynvme 0000:00:05.0: probe with driver mynvme failed with error -5
[   12.010074] mynvme 0000:00:05.0: timeout waiting for RDY=1, CSTS 0x0
[   12.010642] mynvme 0000:00:05.0: probe with driver mynvme failed with error -110
✓ 第 2 步：停用再启用控制器，出错时能放弃
```

`-5` 是 `-EIO`，`-110` 是 `-ETIMEDOUT`。两条时间戳相隔约 8.5 秒，是超时那次在等。

在 `./env/project shell mynvme 2` 里，正常加载后 `info` 的后几行是（地址每次可能不同，低 12 位总是 0）：

```
cc      0x00460001
csts    0x00000001
aqa     0x001f001f
asq     0x0000000042524000
acq     0x0000000042523000
```

`rmmod` 之后用 `reg` 读（没有驱动时要先 `echo 1 > .../enable`，读完写回 0）：`CC` 和 `CSTS` 是 0，但 `AQA` 还是 `0x001f001f`。**停用不会清掉 AQA、ASQ、ACQ**，所以下一个驱动必须重新写它们，不能指望里面是空的。

---

## 出错了怎么查

`CSTS=0x2` 只告诉你“不行”，不说为什么。真硬件上只能对着规范逐项检查；模拟器可以直接告诉你。QEMU 能打印它内部的 trace：

```bash
QEMU_EXTRA='-trace pci_nvme_err*' ./env/project shell mynvme 2
```

在虚拟机里执行 `insmod mynvme.ko inject=badasq`，终端上会多出：

```
pci_nvme_err_startfail_asq_misaligned nvme_start_ctrl failed because the admin submission queue address is misaligned: 0x425b8100
pci_nvme_err_startfail setting controller enable bit failed
```

| 现象 | 多半是 | 看哪里 |
|---|---|---|
| `probe` 失败 `-5`，而单独跑一次好像又行 | 没有先停用，接手了别人的状态 | 跑测试里的 `fw` 场景 |
| `CSTS 0x2` | `AQA` 为 0、队列地址没对齐、`CC` 里的页大小或命令集不支持；或先写了 `CC` 后写 `AQA` | QEMU trace |
| 超时，`CSTS 0x0` | `CC` 没带 EN，或超时给得太短 | 读 `CC`，查超时怎么算的 |
| `rmmod` 后 `CC.EN` 还是 1 | `remove` 里没有 disable | `./user/reg 0x14` |

本页对 NVMe 规范行为的描述（EN 由 0 变 1 时才读配置、停用不清 `AQA`／`ASQ`／`ACQ`、各字段含义）只对照了 Linux 驱动和 QEMU 的实际行为，没有逐条核对规范原文。

一个诚实的说明：QEMU 的 RDY 是**同步**变化的，即使你漏了“等 `RDY=0`”这一步，测试也抓不到。真实硬件会。这类“测试过了但仍然是错的”代码，只能靠对照规范和读别人的驱动来发现。

---

## 对照内核源码

`drivers/nvme/host/core.c` 的 `nvme_disable_ctrl()`、`nvme_enable_ctrl()`、`nvme_wait_ready()`。两处值得对比：6.18 算超时用 `(TO + 1) / 2` 秒，并且控制器支持 CRTO 时还会参考 `CRTO` 寄存器（我们只用 `CAP.TO`）；`pci.c` 的 `nvme_pci_configure_admin_queue()` 开头同样先 disable。

## 想一想

<details><summary>`EN=1` 时为什么不能直接改 `ASQ`？</summary>

控制器只在 EN 从 0 变 1 时读这些寄存器并建立队列。运行中改它，行为没有定义。要换队列，必须先停用、等 `RDY=0`、改完再启用。
</details>

<details><summary>probe 失败时，如果不调用 `pci_clear_master()`，最坏会怎样？</summary>

控制器可能仍认为队列在那几页内存里并对它做 DMA，而内核已经把这些页分给了别人。结果是与 NVMe 毫无关系的数据被改写。
</details>

下一步：[第 3 步　doorbell 与第一个命令](../step03/README.md)
