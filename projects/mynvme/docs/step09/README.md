# mynvme 第 9 步　轮询与 tracepoint

> **你会做出**：几对不发中断的队列，给 io_uring 的 IOPOLL 读写用；两个 tracepoint，让你看见每条命令什么时候发出、什么时候结束。

上一步：[第 8 步](../step08/README.md)。相关背景：[第 22 章](../../../../steps/ch22_interrupts/README.md)（中断的代价）、[第 24 章](../../../../steps/ch24_oops_ftrace/README.md)（ftrace 和 tracepoint）。

---

## 背景

### 中断不是免费的

一次中断要打断正在跑的东西、保存现场、跑处理函数，多半还要唤醒睡着的进程、等它被调度上来。盘要几百微秒时这点开销无所谓；盘只要几微秒时，它就占了大头。另一种办法是**轮询**（polling）：提交之后 CPU 不睡，自己盯着 CQ。

![中断和轮询的时间轴](images/polling.svg)

像等外卖：等门铃响可以去干别的；站在门口盯着能早几秒拿到，可这段时间什么也干不了。

### NVMe 和块层各要做什么

| 层 | 要做的 |
|---|---|
| 控制器 | 建 CQ 时不置 `NVME_CQ_IRQ_ENABLED`，这个 CQ 就永远不发中断 |
| tag set | `nr_maps = HCTX_MAX_TYPES`：默认、读、轮询三张 CPU→hctx 表 |
| `.map_queues` | 默认表给中断队列，轮询表给轮询队列（`queue_offset` 指向它们在 hctx 里的起点） |
| `.poll` | 收一次那个队列的 CQ，返回收到了几个 |

有轮询队列时块层自动打开 `BLK_FEAT_POLL`（`/sys/block/.../queue/io_poll` 变 1）。带 `REQ_POLLED` 的请求走轮询表，其余照旧。应用要明确要求：io_uring 带 `IORING_SETUP_IOPOLL` 加 `O_DIRECT`（`tests/user/uring.c`，fio 里是 `--hipri`），或 `preadv2()` 带 `RWF_HIPRI`。

队列从哪来？我们的 QEMU 控制器最多给 4 对。`poll_queues=2` 意味着 2 对中断、2 对轮询；轮询队列不占中断向量。要得太多时至少留一对带中断的队列。

轮询队列还带来一个并发问题：`.poll` 不受 quiesce 约束，重置进行时别的任务照样可能在收 CQ。所以取 CQ 项必须在 `cq_lock` 里：控制器停下后，谁收走一项都由锁排好了先后，之后不会再有新项，每个请求仍然只结束一次。

### tracepoint

`dev_info` 不能给每条 I/O 打一行：太慢，日志也淹了。**tracepoint** 平时几乎没有开销（那个位置只是一条 nop，打开时内核才把它改成跳转），打开后把字段记进环形缓冲区。定义写在一个头文件里，用 `TRACE_EVENT()`：原型、记录哪些字段、怎么赋值、怎么打印。一个 `.c` 文件在包含它之前定义 `CREATE_TRACE_POINTS`，宏就展开成实现；别处包含只得到声明。

树外模块要多做两件事：`TRACE_INCLUDE_PATH .`，并在 Kbuild 里给那个 `.c` 加 `-I$(src)`，否则它找不到自己。

---

## 动手

```bash
env/project start mynvme 9
```

给你新版 `mynvme.h`、`Kbuild` 和 `mynvme_trace.h` 的框架。注释 `TODO(9)` 标出要改的地方。

**TODO(9) 之一：`ioq.c`**

- 模块参数 `poll_queues`（默认 0）。
- 向控制器要“中断队列数 + 轮询队列数”对。拿到的不够时，至少留一对中断队列。中断向量只为中断队列分配：`ctrl->nr_irq`。
- 排在后面的队列 `q->polled = true`：Create CQ 不置中断位，不 `request_irq()`，删除时不 `free_irq()`。

**TODO(9) 之二：`io.c`、`reset.c`**

- `.map_queues`：默认表 `nr_queues = nr_irq`；读表 `nr_queues = 0`（和默认共用）；轮询表 `queue_offset = nr_irq`，用 `blk_mq_map_queues()`（没有中断，没有亲和性可依）。
- `.poll`，`set->nr_maps`。
- 重置时只对中断队列 `synchronize_irq()`，收 CQ 是所有队列都要。
- 在 `queue_rq` 提交前调 `trace_mynvme_setup()`，在 `.complete` 里调 `trace_mynvme_complete()`。

**TODO(9) 之三：`mynvme_trace.h`**：两个事件，打印格式按文件里的注释（测试按它解析）。

---

## 测试

```bash
env/project test mynvme 9
```

- 默认 `queue/io_poll` 是 0；`poll_queues=2` 是 1，两类队列各自覆盖全部 CPU，只有两条中断；
- 64 次 IOPOLL 读数据正确，中断次数**一次都不增加**，trace 里它们都在 qid 3、4 上；普通读仍走中断；
- 轮询队列上丢一条命令，同样超时、重置、恢复；
- 丢过命令的读在 trace 里是两条 setup、一条 complete；
- `poll_queues=99` 时还剩一对中断队列。

不比较快慢：模拟器上单次测量的抖动太大。性能数字在[第 10 步](../step10/README.md)。

---

## 你应该看到

还没写时：

```
✗ 第 9 步：轮询与 tracepoint
    缺少 tracepoint：/sys/kernel/tracing/events/mynvme/mynvme_setup 和 mynvme_complete
```

写对之后：

```
# insmod mynvme.ko poll_queues=2
# grep . /sys/block/mynvme0n1/mq/*/cpu_list
/sys/block/mynvme0n1/mq/0/cpu_list:0, 1
/sys/block/mynvme0n1/mq/1/cpu_list:2, 3
/sys/block/mynvme0n1/mq/2/cpu_list:0, 1
/sys/block/mynvme0n1/mq/3/cpu_list:2, 3
# grep mynvme /proc/interrupts
 21:          0          0          0          0 ITS-PCI-MSIX-0000:00:05.0   1 Edge      mynvme0q1
 22:          0          0          1          0 ITS-PCI-MSIX-0000:00:05.0   2 Edge      mynvme0q2
# ./user/uring /dev/mynvme0n1 0 100 > /tmp/a
# grep mynvme /proc/interrupts
 21:          0          0          0          0 ITS-PCI-MSIX-0000:00:05.0   1 Edge      mynvme0q1
 22:          0          0          1          0 ITS-PCI-MSIX-0000:00:05.0   2 Edge      mynvme0q2
```

100 次读，中断一次没多。再看一次丢了命令的读（先 `cd /sys/kernel/tracing; echo 1 > events/mynvme/enable`，再 `drop=1`、超时 2 秒）：

```
# cat trace | grep mynvme_
              dd-101     [001] .....    17.746857: mynvme_setup: qid=1 tag=26 opcode=0x2 slba=800 bytes=4096 control=0x0
    kworker/0:0H-11      [000] .....    20.948053: mynvme_setup: qid=1 tag=26 opcode=0x2 slba=800 bytes=4096 control=0x0
          <idle>-0       [001] .Ns1.    20.949862: mynvme_complete: qid=1 tag=26 status=0x0
```

第一次由 `dd` 自己发出；3.2 秒后由一个 kworker（requeue 的 work）再发一次；完成只有一条。超时与重置的全过程，两行时间戳就说清楚了。

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`nvme_poll()`、`nvme_pci_map_queues()`、参数 `poll_queues`。`drivers/nvme/host/trace.h` 是一份写得很全的 tracepoint。`block/blk-mq.c` 的 `blk_mq_poll()` 和 `blk_hctx_poll()` 是轮询的循环本身。

## 想一想

<details><summary>轮询队列上的命令丢了，谁发现？</summary>

还是 blk-mq 的超时计时器，它和中断无关。超时处理函数先收一次 CQ，再往下走，和中断队列完全一样。
</details>

<details><summary>什么时候轮询反而更慢？</summary>

盘很慢、并发的线程比 CPU 多时：轮询的线程占着 CPU 空转，别的线程排不上。轮询适合低队列深度、要低延迟、CPU 有富余的场合。
</details>

下一步：[第 10 步](../step10/README.md)，fio、ext4、故障注入和收尾。
