# Lab 22/1　接住一张真的 PCI 卡的中断

> **你会做出**：QEMU `edu` 卡的驱动。向 `/dev/edu0` 写一个数，`read` 睡到完成中断到来，读出它的阶乘（模 2³²）。  
> **难度**：★★★  
> **需要先会**：[Lab 08/1](../../../ch08_waiting/labs/lab1_pipe/README.md)、[第 22 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：认出两张卡：ident 与 liveness
✓ 第 2 步：处理中断：应答，只认自己的卡
✓ 第 3 步：read 睡到完成中断到来
✓ 第 4 步：改用 MSI
✓ 第 5 步：两张卡、同一张卡上的多个使用者
✓ 第 6 步：有人在睡时 unbind
```

---

## 准备

这台虚拟机多了两张 `edu` 卡，插在 PCI 插槽 5 和 6（见 `vm.conf`）。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch22/1 1     # fails for now
```

**你只改 `my/edufact.c`。** `edu` 卡的寄存器（都在 BAR0，用 `readl`/`writel`，32 位）：

| 偏移 | 名字 | 作用 |
|---|---|---|
| `0x00` | ID | `0xRRrr00ed`，最低字节总是 `0xed` |
| `0x04` | liveness | 写进去什么，读回按位取反 |
| `0x08` | factorial | 写 n 开始计算，算完读出 n! |
| `0x20` | status | `0x01` 正在算（只读）；`0x80` 算完要发中断 |
| `0x24` | interrupt status | 为什么在中断；`0x01` 表示阶乘好了 |
| `0x60` | raise | 写入的位并进 interrupt status，并发出中断 |
| `0x64` | acknowledge | 写入的位从 interrupt status 清掉 |

PCI 部分起始代码已经写好，只需知道三件事（细节见[第 11 章](../../../ch11_pci_dma/README.md)）：`pci_driver` 的 `id_table` 按厂商号和设备号 `1234:11e8` 匹配，每张卡调一次 `probe`；`pcim_enable_device()` 打开卡；`pcim_iomap_region()` 把 BAR0 映射成可以 `readl` 的指针。

起始代码还给了：sysfs 文件 `ident`、`liveness`、`irqs`、`raise`；引用计数（打开的文件让 `struct edu` 活着）；`edu_count_irq()`，它数中断，超过 10 万次就关掉这条线，免得风暴卡死虚拟机。

---

## 第 1 步　认卡

**做什么**：读 ID 寄存器存进 `edu->ident`；做一次 liveness 测试，结果存进 `edu->live_ok`；不像 edu 卡就返回 `-ENODEV`。

**为什么**：任何中断代码之前，先确认映射对了、能读能写。

**动手**：`edu_probe()` 的 `TODO(1)`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：认出两张卡：ident 与 liveness
    edu0 ident: expected 0x010000ed, got 0x00000000
```

改对后是 `✓ 第 1 步：认出两张卡：ident 与 liveness`。在 `env/lab shell ch22/1` 里也能看：

```
# insmod edufact.ko; cd /sys/class/misc/edu0/device; cat ident liveness
0x010000ed
1
```

---

## 第 2 步　处理中断

**做什么**：写处理函数并登记：读 interrupt status，是 0 返回 `IRQ_NONE`；否则应答，返回 `IRQ_HANDLED`。`remove` 里释放。

**为什么**：这是最小的正确处理函数。测试用 `echo 0x100 > raise` 让卡发一次中断，然后数处理函数被算了几次。

**动手**：`TODO(2)`。用 `request_irq(pdev->irq, ..., IRQF_SHARED, edu->name, edu)`，把号存进 `edu->irq`。认领到中断后调用一次 `edu_count_irq()`，它返回 `true` 就直接返回。错误路径和 `remove` 里 `free_irq`，想清楚它和设备谁先停。

**先做一个实验**：故意不写应答那一行。你会看到：

```
[    1.445064] edufact 0000:00:05.0: interrupt storm: line 15 disabled
✗ 第 2 步：处理中断：应答，只认自己的卡
    interrupt storm: the handler does not acknowledge the card
```

`/proc/interrupts` 里是一次 `raise` 换来的十万多次调用：

```
 15:     100001          0    GICv3  36 Level     edu0
```

没有那个保险，这个数会一直涨，这颗 CPU 再也回不到原来的任务。内核不会报 `nobody cared`，因为你说了 `IRQ_HANDLED`。

**你应该看到**（补上应答后）：`✓ 第 2 步：处理中断：应答，只认自己的卡`

<details><summary>提示</summary>

应答就是把读到的状态原样写回 `0x64`。`no handler: ...` 表示名字不是 `edu->name` 或没有登记成功。

</details>

---

## 第 3 步　read 睡到完成

**做什么**：`write` 一个数就开始计算；`read` 睡到结果出来，返回文本（如 `3628800\n`）。

**为什么**：这是「进程睡下，中断叫醒」的完整一圈。

**动手**：`TODO(3)`，三处。
- `write`：加锁，记下「单元忙、是谁在等」（`edu->busy`、`edu->owner`），往 status 写 `0x80`，往 factorial 写 n。
- 处理函数：状态含 `0x01` 时读出结果，交给 `owner`，清 `busy`，`wake_up_all(&edu->wq)`。
- `read`：`wait_event_interruptible()` 等 `f->done`。
- 锁处理函数和进程都碰：进程侧选哪个变体？

**你应该看到**：`✓ 第 3 步：read 睡到完成中断到来`。测试会检查大数计算时读者处于 `S`（睡眠）状态，以及每次计算恰好一次中断，所以轮询过不了。

<details><summary>提示</summary>

结果要在处理函数里读出来存进 `struct edu_file`，不要留到 `read` 里读寄存器：那时单元可能已经在算别人的数。文件关闭时 `release` 已经把 `owner` 清掉。

</details>

---

## 第 4 步　改用 MSI

**做什么**：用 MSI 代替 INTx 线。

**为什么**：PCIe 设备的常态。MSI 不共享，登记时可以不带 `IRQF_SHARED`。

**动手**：`TODO(4)`：`pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI | PCI_IRQ_INTX)`，号用 `pci_irq_vector(pdev, 0)`。MSI 是设备发起的内存写，还缺一个调用。释放时先 `free_irq`，再 `pci_free_irq_vectors()`。

**你应该看到**：`✓ 第 4 步：改用 MSI`。改之前和之后的 `/proc/interrupts`：

```
 15:          6          0    GICv3  36 Level     edu0
```

```
           CPU0       CPU1       
 20:          1          0 ITS-PCI-MSI-0000:00:05.0   0 Edge      edu0
 22:          0          0 ITS-PCI-MSI-0000:00:06.0   0 Edge      edu1
```

<details><summary>提示</summary>

忘了 `pci_set_master()`，分配照样成功，中断一次也收不到。

</details>

---

## 第 5 步　多个使用者

**做什么**：一张卡只有一个阶乘单元。它忙时，后来的 `write` 要睡着等；两张卡互不影响。

**为什么**：卡在计算时会**忽略**对 factorial 的写入。不排队，第二个人会拿到第一个人的结果，第一个人永远睡着。

**动手**：`TODO(5)`：`write` 里在锁下检查 `busy`，忙就放锁、睡、醒来**重新检查**（[第 08 章](../../../ch08_waiting/README.md)）。状态要放在 `struct edu` 里，不要用全局变量。

**你应该看到**：`✓ 第 5 步：两张卡、同一张卡上的多个使用者`。没做时是：

```
✗ 第 5 步：两张卡、同一张卡上的多个使用者
    second user of edu0: expected 120, got 0
    first user of edu0: still asleep after 30 s
```

---

## 第 6 步　有人在睡时 unbind

**做什么**：有读者和写者在睡时执行 `echo 0000:00:05.0 > /sys/bus/pci/drivers/edufact/unbind`：它们立刻得到 `ENODEV`，内核不报错，之后没有处理函数残留；重新 bind 后照常工作。

**为什么**：热拔插和卸载驱动是驱动最容易崩的地方。打开的文件比设备活得长。

**动手**：`TODO(6)`。`remove` 返回后 BAR 就没了，`remove` 之后任何路径都不能再碰寄存器。加一个 `dead` 标志：在锁下置位、唤醒所有人；`write`、`read` 醒来和拿锁后都要检查它。然后停设备、`free_irq`。内存由引用计数释放。

**你应该看到**：`✓ 第 6 步：有人在睡时 unbind`。忘了唤醒时是：

```
✗ 第 6 步：有人在睡时 unbind
    reader asleep in read(): still asleep after 30 s
```

<details><summary>提示</summary>

两处 `wait_event` 的条件都要包含 `dead`。`misc_deregister()` 只挡住新的 `open`，管不了已经打开的文件。

</details>

---

## 做完了？

用调试内核（KASAN、lockdep）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch22/1`。参考答案在 `solution/`。

## 想更进一步

- 支持 `O_NONBLOCK` 和 `poll()`。
- 把完成处理改成 `request_threaded_irq()`，观察 `ps` 里的 `irq/N-edu0`。
- `echo 2 > /proc/irq/N/smp_affinity`，看计数跑到哪个 CPU。

回到：[第 22 章](../../README.md)
