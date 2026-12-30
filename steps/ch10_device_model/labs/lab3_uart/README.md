# Lab 10/3　16550 串口驱动

> **你会做出**：QEMU `pci-serial` 卡的驱动：两个端口变成 `/dev/lkdser0`、`/dev/lkdser1`，写一个，另一个读到。有中断、环形缓冲、阻塞读写。  
> **难度**：★★★★  
> **需要先会**：[Lab 08/1](../../../ch08_waiting/labs/lab1_pipe/README.md)、[Lab 22/1](../../../ch22_interrupts/labs/lab1_edu_irq/README.md)、[第 11 章](../../../ch11_pci_dma/README.md)、[第 10 章](../../README.md)

---

## 目标

```
✓ 第 1 步：认出两个串口并设好 115200 8N1
✓ 第 2 步：轮询发送：字节到达另一端
✓ 第 3 步：接收中断与环形缓冲
✓ 第 4 步：阻塞读、O_NONBLOCK 与信号
✓ 第 5 步：发送中断：32 KiB 一字不差
✓ 第 6 步：有人在睡时 unbind
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch10/3 1     # fails for now
```

虚拟机多了两张 `pci-serial` 卡，PCI 地址 `00:02.0` 和 `00:03.0`。两条串口线通过一个 socket 对接（见 `vm.conf`），相当于一根交叉线。

**实验室内核没开内核自带的 8250 驱动**，所以卡没人抢。发行版内核上它会先被 `8250_pci` 认领（sysfs 里这个 PCI 驱动叫 `serial`），`insmod lkdser.ko` 之后什么也不发生。要用第 10 章第 5 节的办法把卡要过来，每张卡做一遍（root）：

```bash
d=0000:00:02.0                                  # then 0000:00:03.0
echo lkdser > /sys/bus/pci/devices/$d/driver_override
echo $d > /sys/bus/pci/drivers/serial/unbind
echo $d > /sys/bus/pci/drivers_probe
```

在把 8250 编成模块加载进来的实验内核上试过；没有在发行版系统上试。别对正在当控制台的串口这么做。

**只改 `my/lkdser.c`。** 寄存器在 BAR0，是 8 个 I/O 端口，`ioread8`/`iowrite8`（起始代码的 `reg_read`/`reg_write`），偏移和位名在 `<linux/serial_reg.h>`：

| 偏移 | 读 | 写 |
|---|---|---|
| `UART_RX`/`UART_TX` (0) | 收到的字节 | 发一个字节 |
| `UART_IER` (1) | 中断使能：`UART_IER_RDI` 收到数据、`UART_IER_THRI` 发送寄存器空 | |
| `UART_IIR` (2) | 哪个中断；`UART_IIR_NO_INT` 表示没有 | `UART_FCR`：FIFO 控制 |
| `UART_LCR` (3) | 帧格式；`UART_LCR_DLAB` 置位时偏移 0、1 变成除数 `UART_DLL`/`UART_DLM` | |
| `UART_MCR` (4) | DTR、RTS、OUT2 | |
| `UART_LSR` (5) | `UART_LSR_DR` 有数据、`UART_LSR_THRE` 可以发 | |
| `UART_SCR` (7) | 草稿寄存器：写什么读什么 | |

起始代码给了：PCI 的 probe/remove 骨架、misc 设备、引用计数、sysfs 文件（`regs`、`lsr`、`rx_count`、`tx_irqs`、`overruns`）、测试程序 `user/sertest.c`。

真实串口驱动不这么写：它接在 tty 子系统下（`uart_driver` 和 `uart_port`，实现 `struct uart_ops`），得到 `/dev/ttyS*`、波特率设置和行规程。这里做字符设备，是为了看清硬件和并发；`drivers/tty/serial/8250/` 值得读。

---

## 第 1 步　认卡、设线路

**做什么**：用草稿寄存器确认是 UART；设成 115200、8 数据位、无校验、1 停止位，开 FIFO。

**为什么**：不设波特率和帧格式，两端对不上。

**动手**：`TODO(1)`。
- 写 `0x5a` 到 `UART_SCR` 读回，不对返回 `-ENODEV`。
- `lkdser_hw_init()`：关中断；置 `UART_LCR_DLAB`，除数 1（115200），清 DLAB 并设 `UART_LCR_WLEN8`；`UART_FCR` 开并清空 FIFO；`UART_MCR` 设 DTR、RTS、OUT2。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：认出两个串口并设好 115200 8N1
    expected lcr=03 dll=01 mcr=0b, got lcr=00 dll=0c mcr=08 ier=00
```

改对后是 `✓ 第 1 步：认出两个串口并设好 115200 8N1`。

---

## 第 2 步　轮询发送

**做什么**：`write` 逐字节发送。

**为什么**：最简单的能动的版本，也是早期启动日志（earlycon）的做法。

**动手**：`TODO(2)`：对每个字节，循环读 `UART_LSR` 直到 `UART_LSR_THRE`，再写 `UART_TX`。用 `copy_from_user()`。

**你应该看到**：`✓ 第 2 步：轮询发送：字节到达另一端`。写 `/dev/lkdser0` 后，对端 `lsr` 的第 0 位变 1。

<details><summary>提示</summary>

忙等循环里放 `cpu_relax()`。这版只为过渡，第 5 步换掉。

</details>

---

## 第 3 步　接收中断

**做什么**：字节一到就进中断，读进 `rx` 环（`kfifo`）。

**为什么**：硬件 FIFO 只有 16 字节，不及时取就丢。

**动手**：`TODO(3)`。
- 处理函数：`UART_IIR` 表示没有中断就返回 `IRQ_NONE`；`UART_LSR_DR` 时循环读 `UART_RX`，`kfifo_put()`，放不下记 `overruns`；`rx_count` 加一；唤醒 `rx_wq`。
- `request_irq(..., IRQF_SHARED, ...)`，之后才开 `UART_IER_RDI`。
- `remove` 里：关 `UART_IER`，`free_irq()`。

**你应该看到**：`✓ 第 3 步：接收中断与环形缓冲`。

<details><summary>提示</summary>

一个生产者（中断）、一个消费者（`read`）的 `kfifo` 不需要锁。多个读者要用 `rx_mutex` 串起来。

</details>

---

## 第 4 步　阻塞读

**做什么**：`read` 没数据时睡；`O_NONBLOCK` 返回 `-EAGAIN`；信号打断返回。

**为什么**：和第 08 章一样，只是唤醒者是中断。

**动手**：`TODO(4)`。拿 `rx_mutex`，空就**放锁**、`wait_event_interruptible()`、再拿锁重查；有数据就 `kfifo_to_user()`，返回读到的字节数（可能比 `count` 少）。

**你应该看到**：`✓ 第 4 步：阻塞读、O_NONBLOCK 与信号`。

<details><summary>提示</summary>

`return ret ?: copied;`（`copied` 是 `unsigned int`）会把 `-ENODEV` 变成巨大的正数。分两句返回。

</details>

---

## 第 5 步　发送中断

**做什么**：`write` 只把数据放进 `tx` 环，由「发送寄存器空」中断慢慢送出；环满时睡。

**为什么**：轮询让 CPU 干等串口。中断驱动让 `write` 几乎立即返回。

**动手**：`TODO(5)`。
- `write`：`tx_mutex`；满则 `O_NONBLOCK` 返回 `-EAGAIN`，否则睡；`kfifo_from_user()`；然后在 `spin_lock_irqsave(&s->lock)` 下开 `UART_IER_THRI`。
- 处理函数：`IER` 开了 `THRI` 且 `LSR_THRE`：最多取 16 字节写 `UART_TX`；环空了就**关掉 `THRI`**；`tx_irqs` 加一；唤醒 `tx_wq`。改 `IER` 也在 `s->lock` 下。整个处理函数都要拿这把锁：读 `regs` 文件时会临时置 `UART_LCR_DLAB`，这期间偏移 0、1 读到的是除数而不是数据和 `IER`，另一个 CPU 上的中断处理不能插进来。

**你应该看到**：`✓ 第 5 步：发送中断：32 KiB 一字不差`。

<details><summary>提示</summary>

环空了不关 `THRI`，中断会一直来。漏了 `THRI` 的打开，`write` 在环满后永远睡着。32 KiB 一次写不进 4 KiB 的环，所以测试也查了 `write` 的睡眠和唤醒。

</details>

---

## 第 6 步　unbind

**做什么**：读者睡着时执行 `echo 0000:00:03.0 > /sys/bus/pci/drivers/lkdser/unbind`，它立刻得到 `ENODEV`；旧的 fd 上再读也是 `ENODEV`；重新 bind 后能用。

**为什么**：devm 和打开的文件寿命不同（第 10 章第 6 节）。

**动手**：`TODO(6)`：`remove` 里在 `s->lock` 下置 `dead`、关 `IER`，`wake_up_all()` 两个队列。`wait_event` 的条件、`read`、`write` 拿锁后都要看 `dead`。内存由 `kref` 释放。`lkdser_start_tx` 那种访问寄存器的地方要在锁下检查 `dead`。

**你应该看到**：`✓ 第 6 步：有人在睡时 unbind`。

---

## 做完了？

用调试内核跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch10/3`。参考答案在 `solution/`。手动玩一下：

```
# insmod lkdser.ko
# cat /dev/lkdser1 &
# echo "hello from port 0" > /dev/lkdser0
hello from port 0
# cat /sys/bus/pci/devices/0000:00:02.0/modalias
pci:v00001B36d00000002sv00001AF4sd00001100bc07sc00i02
```

## 想更进一步

- 加 `poll()`（第 08 章）。
- 用 `ioctl` 改波特率：除数 = 115200 / 波特率。
- 读 `drivers/tty/serial/8250/8250_port.c` 里的 `serial8250_handle_irq()`，看真实驱动怎样处理线路错误。

回到：[第 10 章](../../README.md)
