# 第 22 章　中断：从 GIC 到 handler

> **这一章你会得到**：知道一根中断线怎样变成一次函数调用；会读 `/proc/interrupts`；会写硬中断和线程化的处理函数；能修好中断风暴和 `nobody cared`。  
> **内核源码**：`arch/arm64/kernel/{entry.S,entry-common.c}`、`drivers/irqchip/irq-gic-v3.c`、`kernel/irq/{chip.c,handle.c,manage.c,irqdomain.c,spurious.c}`、`include/linux/interrupt.h`  
> **Labs**：[Lab 22/1　接住一张真的 PCI 卡的中断](labs/lab1_edu_irq/README.md)、[Lab 22/2　共用一条中断线](labs/lab2_shared/README.md)

---

## 1. 为什么需要中断？

你的驱动让设备做一件事，比如算一个数、收一包数据。做完要多久？可能几微秒，可能几秒。最直接的写法是一直读状态寄存器：

```c
while (readl(regs + STATUS) & BUSY)	/* polling */
	cpu_relax();
```

这叫**轮询（polling）**。等键盘这种可能一小时没动静的设备时，这颗 CPU 什么别的都干不成；隔一阵看一次，又要么反应慢，要么白白醒来。[第 08 章](../ch08_waiting/README.md)教你让进程睡下等条件，可是**谁来叫醒它**？只能是设备自己。

**中断（interrupt）**就是设备叫 CPU 的办法：设备拉一根信号线，CPU 放下手里的事，执行你登记过的函数，再回去接着干。

---

## 2. 类比：酒店前台

![酒店前台](images/ch22_desk.svg)

| 酒店里的东西 | 内核里的东西 |
|---|---|
| 房间里的客人 | 设备 |
| 呼叫铃 | 中断线 |
| 总机 | 中断控制器 GIC |
| 服务员 | CPU |
| 房间号（建楼时定的） | 硬件中断号 hwirq |
| 分机号本上的编号（前台自己编的） | Linux 中断号 irq |
| 接铃后马上说一句「收到」 | 硬中断处理函数 |
| 记下来，交给后勤慢慢办 | 中断线程 |
| 两个房间共用一个铃 | 共享中断 |

---

## 3. GIC：总机

ARM64 上最常见的中断控制器是 **GIC**（Generic Interrupt Controller）。本教程的 QEMU `virt` 机器用的是 GICv3。

![GICv3 和四类中断](images/ch22_gic.svg)

### 3.1 四类中断

GIC 给每个中断源一个号码，叫 **INTID**。号码段决定类型：

| 类型 | INTID | 谁发 | 送给谁 | 例子 |
|---|---|---|---|---|
| SGI（软件生成） | 0–15 | CPU 写寄存器 | 指定的 CPU | 核间中断 IPI：叫别的核重新调度 |
| PPI（每核私有） | 16–31 | 每个核自己的外设 | 本核 | 本地时钟、PMU |
| SPI（共享外设） | 32–1019 | 板上的外设 | 任一 CPU | 串口、RTC、PCI INTx |
| LPI | 8192 起 | 一次内存写 | 指定 CPU | PCIe 的 MSI |

1020–1023 是特殊号，表示「其实没事」，内核读到就直接返回（`gic_irqnr_is_special`）。

### 3.2 三个部件

- **Distributor**：全机一个。管 SPI 的开关、优先级、触发方式、送给哪个 CPU。
- **Redistributor**：每个 CPU 一个。管这个 CPU 的 SGI、PPI 和 LPI。
- **CPU interface**：CPU 这一侧的接口，GICv3 里是系统寄存器。读 `ICC_IAR1_EL1` 得到号码（应答），写 `ICC_EOIR1_EL1` 表示办完了（EOI，End Of Interrupt）。

### 3.3 状态和优先级

每个中断在 GIC 里处于四种状态之一：

| 状态 | 意思 |
|---|---|
| inactive | 没事 |
| pending | 来了，还没有 CPU 接 |
| active | CPU 读了 `IAR`，还没 EOI |
| active and pending | 正在处理，同一个源又来了 |

active 期间同一个号不会再送给 CPU。所以同一根线的处理函数不会在两个 CPU 上同时跑。

GIC 支持优先级，但 Linux 给普通中断设同一个值（`dist_prio_irq`），处理函数执行时本 CPU 中断是关的。**硬中断不嵌套**，先来的办完才轮到下一个。

### 3.4 电平与边沿

| | 电平触发（level） | 边沿触发（edge） |
|---|---|---|
| 信号 | 线保持高（或低） | 线跳变一下 |
| 设备什么时候撤 | 驱动**应答设备**以后 | 不用撤 |
| 忘了应答 | 一 EOI 立刻又进来：**中断风暴** | 可能收不到下一次 |

这里有两个「应答」，别混：**EOI 是告诉 GIC**，内核替你做；**应答设备是告诉外设**「我知道了，把线放下」，这是你的处理函数的活。

### 3.5 MSI：不拉线，写一个数

传统的 PCI 中断（INTx）只有 A–D 四根线，很多设备要共用。**MSI**（Message Signaled Interrupt）让设备直接往一个约定的地址写一个数，GIC 的 **ITS** 部件收到后翻译成一个 LPI。好处：

- 每个设备、每个队列有自己的号，不用共享；
- 它是一次内存写，排在设备之前的 DMA 写后面，中断到时数据已经到了；
- PCIe 本来就没有实体中断线，INTx 是用消息模拟的。

### 3.6 读 /proc/interrupts

本教程虚拟机里的真实输出（有删节）：

```
           CPU0       CPU1       
 11:        181        184    GICv3  27 Level     arch_timer
 13:          0          0    GICv3  33 Level     uart-pl011
 16:          0          0    GICv3  34 Level     rtc-pl031
 19:          0         24 ITS-PCI-MSIX-0000:00:01.0   1 Edge      virtio0-requests
IPI0:        30          9       Rescheduling interrupts
```

| 列 | 第 2 行的值 | 意思 |
|---|---|---|
| 第 1 列 | 13 | Linux 中断号 irq |
| `CPU0`、`CPU1` | 0、0 | 每个 CPU 处理了几次 |
| 控制器 | GICv3 | `irq_chip` 的名字 |
| 号码 | 33 | hwirq |
| 触发 | Level | 电平或边沿 |
| 最后 | uart-pl011 | `request_irq` 时给的名字 |

---

## 4. 两套号码：hwirq 和 irq

hwirq 是硬件定的。一块板子上可以有好几个中断控制器（GIC 下面还挂 GPIO 控制器），它们的 0 号会撞车。内核于是给每根线另发一个全局唯一的 **Linux 中断号（irq）**，驱动只用它。负责对照的是 **irq_domain**：每个控制器一个。

手算串口。`virt` 机器的设备树节点 `pl011@9000000` 里：

```
interrupts = <0x00 0x01 0x04>;
```

GIC 规定这三个数是（类型，编号，触发方式）。类型 0 是 SPI，SPI 从 32 开始，所以 INTID＝1＋32＝**33**；4 是高电平。做这个翻译的是 `gic_irq_domain_translate()`：

```c
switch (fwspec->param[0]) {
case 0:			/* SPI */
	*hwirq = fwspec->param[1] + 32;
	break;
case 1:			/* PPI */
	*hwirq = fwspec->param[1] + 16;
	break;
/* ... */
```

然后内核分配一个空闲的 irq（这次启动是 13），建立「33 → 13」的映射。每个 irq 有一个 `struct irq_desc`：

![号码和结构体](images/ch22_numbers.svg)

| 结构体 | 装什么 |
|---|---|
| `irq_desc` | 这根线的全部：状态、锁、`handle_irq`、处理函数链 |
| `irq_data` | `irq`、`hwirq`、所属 domain 和 chip |
| `irq_chip` | 控制器的操作：`irq_mask`、`irq_unmask`、`irq_eoi`、`irq_set_type`、`irq_set_affinity` |
| `irqaction` | 一次 `request_irq` 的登记：`handler`、`thread_fn`、`name`、`dev_id`、`next` |

驱动里拿 irq 号的常见办法：平台设备用 `platform_get_irq()`，PCI 设备用 `pci_irq_vector()`。它们替你走完上面的翻译。

---

## 5. 一次中断在 6.18 里的路

![一次中断走过的台阶](images/ch22_path.svg)

CPU 收到 IRQ 后跳到异常向量表。打断内核代码走 `el1h_64_irq`，打断用户程序走 `el0t_64_irq`。`entry.S` 保存寄存器后调用 C 函数（`arch/arm64/kernel/entry-common.c`，有删节）：

```c
static __always_inline void __el1_irq(struct pt_regs *regs,
				      void (*handler)(struct pt_regs *))
{
	irqentry_state_t state;

	state = enter_from_kernel_mode(regs);

	irq_enter_rcu();		/* now in hardirq context */
	do_interrupt_handler(regs, handler);	/* switches to the IRQ stack */
	irq_exit_rcu();			/* softirqs may run here */

	exit_to_kernel_mode(regs, state);	/* may preempt */
}
```

`handler` 是 `handle_arch_irq`，GIC 驱动启动时把它设成 `gic_handle_irq`。它读出号码，交给 domain（`drivers/irqchip/irq-gic-v3.c`）：

```c
static void __gic_handle_irq(u32 irqnr, struct pt_regs *regs)
{
	if (gic_irqnr_is_special(irqnr))
		return;

	gic_complete_ack(irqnr);

	if (generic_handle_domain_irq(gic_data.domain, irqnr)) {
		WARN_ONCE(true, "Unexpected interrupt (irqnr %u)\n", irqnr);
		gic_deactivate_unhandled(irqnr);
	}
}
```

domain 找到 `irq_desc`，调用它的 `handle_irq`，叫**流控处理函数（flow handler）**：决定什么时候 mask、什么时候 EOI。

| 流控处理函数 | 用于 |
|---|---|
| `handle_fasteoi_irq` | GIC 的 SPI 和 LPI：办完写一次 EOI |
| `handle_percpu_devid_irq` | PPI、SGI |
| `handle_level_irq` | 老式电平控制器：先 mask 和 ack |
| `handle_edge_irq` | 老式边沿控制器、很多 GPIO |

`handle_fasteoi_irq` 经 `handle_irq_event()` 走到真正调用你的地方（`kernel/irq/handle.c`，`__handle_irq_event_percpu`，有删节）：

```c
for_each_action_of_desc(desc, action) {
	irqreturn_t res;
	/* ... */
	res = action->handler(irq, action->dev_id);
	/* ... */
	switch (res) {
	case IRQ_WAKE_THREAD:
		/* ... */
		__irq_wake_thread(desc, action);
		break;
	default:
		break;
	}
	retval |= res;
}
```

注意是**遍历**：共享的线上每个处理函数都会被调用，不管前面的返回了什么。

返回路上依次是：写 `ICC_EOIR1_EL1`（`gic_eoi_irq`）；`irq_exit_rcu()` 处理挂起的 softirq；回内核时若开了抢占且需要调度，在 `irqentry_exit()` 里换任务；回用户态则走 `ret_to_user`。

---

## 6. 写一个处理函数

```c
static irqreturn_t my_irq(int irq, void *dev_id)
{
	struct mydev *d = dev_id;
	u32 status = readl(d->regs + IRQ_STATUS);

	if (!status)
		return IRQ_NONE;		/* not my device */
	writel(status, d->regs + IRQ_ACK);	/* the line goes down */
	/* ... take the data, wake somebody ... */
	return IRQ_HANDLED;
}

ret = request_irq(irq, my_irq, IRQF_SHARED, "mydev", d);
/* ... */
free_irq(irq, d);
```

| 返回值 | 意思 |
|---|---|
| `IRQ_NONE` | 不是我的 |
| `IRQ_HANDLED` | 处理了 |
| `IRQ_WAKE_THREAD` | 剩下的交给线程 |

| 标志 | 意思 |
|---|---|
| `IRQF_SHARED` | 这条线可以和别人共用。`dev_id` 必须非空且唯一，大家的触发方式、`ONESHOT` 要一致 |
| `IRQF_ONESHOT` | 线程做完之前不放开这条线 |
| `IRQF_NO_AUTOEN` | 登记后先不打开，稍后 `enable_irq()`；不能和 `IRQF_SHARED` 一起用 |

`dev_id` 有两个用途：原样传给处理函数；`free_irq` 靠它认出链上哪一个是你的。一般传设备结构体指针。

### 6.1 硬中断里不能做什么

这里没有「当前进程」可睡（`current` 只是碰巧被打断的那个）：

- 不能调用任何会睡的东西：`mutex_lock`、`msleep`、`kmalloc(GFP_KERNEL)`、`copy_to_user`；
- 要分配只能 `GFP_ATOMIC`，并处理失败；
- 不要忙等几毫秒，不要大量打印。

### 6.2 顺序

初始化：**先让设备安静** → 准备好数据、锁、等待队列 → `request_irq` → **最后让设备开始发中断**。`request_irq` 返回前处理函数就可能被调用（共享线上别人响了也算）。

拆除：**先让设备停止发中断** → `free_irq` → **最后释放数据**。`free_irq` 会等正在执行的处理函数返回。`devm_request_irq` 要等 `remove()` 返回**之后**才释放，别在 `remove()` 里提前释放处理函数要用的东西。

### 6.3 暂时关掉

| 函数 | 做什么 |
|---|---|
| `synchronize_irq(irq)` | 等这条线上正在跑的处理函数（包括线程）结束 |
| `disable_irq(irq)` | 屏蔽这条线，再 `synchronize_irq` |
| `disable_irq_nosync(irq)` | 只屏蔽，不等 |
| `enable_irq(irq)` | 放开；和 disable 成对，有嵌套计数 |

在处理函数里对自己这条线调 `disable_irq` 会死锁：它等处理函数结束，而你就是那个处理函数。只能用 `_nosync`。共享线上尽量别 disable，别人的设备也跟着聋了。

### 6.4 nobody cared

如果一条线不停地来，而所有处理函数都说 `IRQ_NONE`，内核会认为它坏了。每 10 万次检查一次，其中超过 99900 次没人认领，就打印 `irq N: nobody cared`，列出处理函数，然后 `Disabling IRQ #N`（`kernel/irq/spurious.c`，`note_interrupt`）。共享线上的所有设备一起失去中断。

反过来，处理函数不应答设备却返回 `IRQ_HANDLED`，内核**不会**发现，CPU 就陷在风暴里。两种情况都在 Lab 里亲手做一次。

---

## 7. 线程化中断

有些设备要通过 I2C、SPI 这种慢总线才能读状态，读一次就要睡。办法是把活分两半：

```c
ret = request_threaded_irq(irq, my_hard, my_thread,
			   IRQF_ONESHOT, "mydev", d);
```

- `my_hard` 在硬中断里：快速判断，返回 `IRQ_WAKE_THREAD`；
- `my_thread` 在内核线程 `irq/N-mydev` 里：可以睡，可以拿 mutex。线程默认是 `SCHED_FIFO` 实时优先级。

`my_hard` 可以传 `NULL`，内核用一个只返回 `IRQ_WAKE_THREAD` 的默认函数。

![为什么要 ONESHOT](images/ch22_oneshot.svg)

硬部分返回时，电平线往往还是高的（要到线程里才能应答设备）。这时放开它，硬中断立刻又来，线程永远得不到 CPU。`IRQF_ONESHOT` 让内核保持屏蔽，直到 `thread_fn` 返回。`handler=NULL` 又不带它，`request_threaded_irq` 直接失败（`__setup_irq`，打印 `Threaded irq requested with handler=NULL and !ONESHOT`），除非控制器自己声明了 `IRQCHIP_ONESHOT_SAFE`。代价：共享线上的其他设备也要等线程做完。

**和 PREEMPT_RT 的关系**。实时内核会把大部分处理函数强制放进线程（启动参数 `threadirqs` 在普通内核上也能打开）。带 `IRQF_ONESHOT`、`IRQF_NO_THREAD`、`IRQF_PERCPU` 的不会被强制。所以你自己写了硬部分又带 `ONESHOT` 时，硬部分在 RT 上仍是真正的硬中断，里面只能用 `raw_spinlock_t`。调试内核的 lockdep 会为此报 `Invalid wait context`（Lab 22/2）。

不想建线程、只是想把活推后一点，还有 softirq、tasklet、workqueue，[第 23 章](../ch23_bottom_half/README.md)讲。

---

## 8. 和处理函数共享数据

处理函数随时可能打断进程上下文。规则和[第 20 章](../ch20_spinlock/README.md)一样：

```c
/* process context */
spin_lock_irqsave(&d->lock, flags);
/* ... */
spin_unlock_irqrestore(&d->lock, flags);

/* in the handler */
spin_lock(&d->lock);
/* ... */
spin_unlock(&d->lock);
```

进程侧只用 `spin_lock` 的话，本 CPU 中断可能正好打进临界区，处理函数去等一把永远不会放的锁。

叫醒睡着的读者，用[第 08 章](../ch08_waiting/README.md)的等待队列：

```c
/* handler: publish first, then wake */
d->done = true;
wake_up_interruptible(&d->wq);

/* read() */
if (wait_event_interruptible(d->wq, d->done))
	return -ERESTARTSYS;
```

`wake_up` 不会睡，硬中断里可以用。`wait_event` 会睡，只能在进程侧。

---

## 9. 中断亲和性

SPI 可以送给任意 CPU。`/proc/irq/N/smp_affinity` 是允许的 CPU 位掩码。本机实测：

```
/proc/irq/13 # grep . smp_affinity effective_affinity
smp_affinity:3
effective_affinity:1
/proc/irq/13 # echo 2 > smp_affinity     ->  effective_affinity:2
```

掩码 3 表示两个 CPU 都行，但 GICv3 实际只路由到一个（`effective_affinity`）。PPI 属于固定的核，写它会得到 `Operation not permitted`。网卡等多队列设备给每个队列一个 MSI-X 向量，分到不同 CPU 上。

---

## 10. 版本差异

| 书和旧文章里 | 6.18 |
|---|---|
| `entry.S` 里的 `el1_irq` 和汇编宏 `irq_handler` | 汇编只保存现场；逻辑在 `entry-common.c` 的 `el1h_64_irq_handler` |
| `handle_domain_irq()` | `generic_handle_domain_irq()` |
| 位图 `allocated_irqs` 加数组 `irq_desc[NR_IRQS]` | arm64 用 `SPARSE_IRQ`，描述符存在 maple tree `sparse_irqs` 里 |
| `IRQF_DISABLED` | 删了，处理函数本来就关着中断 |
| 书里用 GICv2、32 位 vexpress 举例 | 本教程是 GICv3、ARM64 `virt`；GICv3 用系统寄存器代替 `GICC_IAR`/`GICC_EOIR` |

---

## 11. 跑起来

`demo/irqwatch.c` 不需要额外硬件。串口驱动登记时带了 `IRQF_SHARED`，demo 就在同一条线上旁听：打印这根线的信息，第一次被调用时 `dump_stack()`，永远返回 `IRQ_NONE`（中断不是它的，串口驱动会认领）。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/irqwatch && cp -r steps/ch22_interrupts/demo /tmp/irqwatch
make -C $LKD_WORK/build-base M=/tmp/irqwatch ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/irqwatch
```

虚拟机里敲命令，你打的每个字都让串口产生接收中断：

```
/mnt # dmesg -n 1; insmod irqwatch.ko
/mnt # echo hello
hello
/mnt # grep -E 'CPU|pl011' /proc/interrupts
           CPU0       CPU1       
 13:          3          0    GICv3  33 Level     uart-pl011, irqwatch
/mnt # rmmod irqwatch; dmesg | sed -n "/irqwatch: irq=/,\$p"
[    5.445099] irqwatch: irq=13 hwirq=33 chip=GICv3 domain=:intc@8000000-1 trigger=level
[    6.355996] irqwatch: in_hardirq=1 irqs_disabled=1
...
[    6.357005] Call trace:
...
[    6.357929]  dump_stack_lvl+0x6c/0x80
[    6.357962]  dump_stack+0x14/0x20
[    6.357976]  watch_handler+0x6c/0x78 [irqwatch]
[    6.358374]  __handle_irq_event_percpu+0x5c/0x288
[    6.358390]  handle_irq_event+0x50/0xb0
[    6.358400]  handle_fasteoi_irq+0x104/0x210
[    6.358409]  handle_irq_desc+0x44/0x60
[    6.358418]  generic_handle_domain_irq+0x20/0x30
[    6.358428]  gic_handle_irq+0x54/0xd0
[    6.358461]  call_on_irq_stack+0x30/0x58
[    6.358479]  do_interrupt_handler+0x80/0x90
[    6.358492]  el1_interrupt+0x38/0x58
[    6.358508]  el1h_64_irq_handler+0x14/0x20
[    6.358519]  el1h_64_irq+0x70/0x78
[    6.358587]  default_idle_call+0x38/0x158 (P)
...
[    8.400515] irqwatch: the handler ran 3 times
```

从下往上读，就是第 5 节的路：CPU 正在空闲循环里，被打断，走向量、GIC、流控处理函数，到你的代码。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 处理函数不应答设备 | 电平线一直高，CPU 陷在风暴里 | 读状态后写应答寄存器 |
| 不看状态就返回 `IRQ_HANDLED` | 共享线上掩盖别人的问题，坏线也发现不了 | 不是自己的返回 `IRQ_NONE` |
| `IRQF_SHARED` 传 `dev_id=NULL` | `request_irq` 返回 `-EINVAL` | 传设备结构体指针 |
| 先 `request_irq`，后初始化锁和等待队列 | 中断早到，用了没初始化的数据 | 先备好数据 |
| 先 `kfree` 后 `free_irq` | use-after-free | 停设备 → `free_irq` → 释放 |
| 处理函数里 `mutex_lock`、`msleep` | `scheduling while atomic` | 用线程化中断 |
| 用 MSI 忘了 `pci_set_master()` | 设备写不出消息，收不到中断 | 打开总线主控 |

---

## 13. Labs

| Lab | 内容 |
|---|---|
| [Lab 22/1](labs/lab1_edu_irq/README.md) | 给 QEMU 的 `edu` PCI 卡写驱动：处理中断、睡眠读、MSI、unbind |
| [Lab 22/2](labs/lab2_shared/README.md) | 两张卡共用一条线：共享中断、`nobody cared`、线程化、锁 |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>电平触发和边沿触发有什么区别？对驱动有什么影响？</summary>

电平触发在设备撤掉信号前一直有效，边沿触发只认一次跳变。电平中断必须在处理函数里让设备放下线，否则风暴。边沿中断要注意处理期间又来的事件，通常循环读状态直到为空。共享中断一般用电平。
</details>

<details><summary>hwirq 和 irq 有什么区别？</summary>

hwirq 是控制器自己的编号，不同控制器可以重复。irq 是内核分配的全局编号，驱动和 `/proc/interrupts` 用它。irq_domain 负责两者的映射，支持多级控制器。
</details>

<details><summary>IRQF_ONESHOT 解决什么问题？</summary>

线程化中断的硬部分返回时，电平线通常还有效。立即放开就会反复进硬中断，线程跑不上。ONESHOT 让这条线保持屏蔽到 `thread_fn` 结束。
</details>

<details><summary>硬中断处理函数里为什么不能睡眠？</summary>

它借用了被打断的那个任务，自己不是可以调度的任务。睡下去会把无辜的任务一起停住，而且本 CPU 的中断还关着、GIC 还在等 EOI，这条线上的中断都进不来。要睡就用线程化中断或 workqueue。
</details>

<details><summary>几个设备共用一条中断线时，内核怎么知道是谁响的？</summary>

内核不知道。它依次调用这条线上的每个处理函数，由每个函数读自己设备的状态寄存器，不是自己的就返回 `IRQ_NONE`。登记时都要带 `IRQF_SHARED`，并传各自唯一的 `dev_id`，`free_irq` 靠它认人。
</details>

---

## 15. 练习

1. 设备树里写着 `interrupts = <0 7 4>`，INTID 是多少？什么触发方式？`<1 11 4>` 呢？
   <details><summary>答案</summary>SPI 7 → 39，高电平。PPI 11 → 27（虚拟机里的 arch_timer）。</details>
2. `/proc/interrupts` 里某行只有 `CPU0` 在涨，想让 `CPU1` 处理，怎么做？
   <details><summary>答案</summary><code>echo 2 > /proc/irq/N/smp_affinity</code>（SPI 或 MSI 才行，PPI 不行）。</details>
3. 处理函数每次耗时 50 µs，设备每秒中断 2 万次。占一个 CPU 多少？
   <details><summary>答案</summary>50 µs × 20000 = 1 s，整个 CPU。要缩短硬部分、合并中断或改用轮询。</details>

---

## 本章小结

- 中断让设备叫 CPU，CPU 不用轮询。
- GIC 按号码分 SGI、PPI、SPI、LPI；读 `IAR` 应答，写 `EOIR` 结束。
- hwirq 是硬件的号，irq 是内核的号，irq_domain 做对照。
- 路径：向量 → `gic_handle_irq` → `generic_handle_domain_irq` → 流控处理函数 → 你的函数。
- 处理函数：认自己的设备，应答它，快点返回，不能睡。
- 顺序：先静设备再登记；先停设备、再 `free_irq`、最后释放内存。
- 要睡就线程化，电平线配 `IRQF_ONESHOT`。
- 和处理函数共享数据，进程侧关中断加锁。

---

上一章：[第 21 章](../ch21_mutex_rcu/README.md)　｜　下一章：[第 23 章](../ch23_bottom_half/README.md)
