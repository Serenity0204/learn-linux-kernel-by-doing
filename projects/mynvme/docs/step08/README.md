# mynvme 第 8 步　超时、abort 与控制器重置

> **你会做出**：丢了命令、丢了中断、控制器不再响应时，驱动能自己收场。要么重置之后把请求重发一遍，读写的进程毫无察觉；要么干脆放弃，让每个等着的进程拿到错误。没有进程永远睡下去。

上一步：[第 7 步](../step07/README.md)。相关背景：[第 23 章](../../../../steps/ch23_bottom_half/README.md)（workqueue）、[第 27 章](../../../../steps/ch27_vfs_block/README.md)第 11 节（blk-mq）、[第 22 章](../../../../steps/ch22_interrupts/README.md)（`synchronize_irq`）。

---

## 背景

### 设备不回话会怎样

到第 7 步为止，驱动假设每条命令都有回音。blk-mq 其实一直在给每个请求计时（默认 30 秒），只是我们没有 `.timeout` 回调，它到点了就重新计时。一条命令丢了，发它的进程就永远睡在那里，`rmmod` 也卸不掉。

更糟的是第 3 步留下的：admin 命令超时后驱动停掉了控制器，这时还在路上的读写请求再也不会有完成项。

像快递：单子发出去就不管了，丢一件，收件人就一直等下去。得有人到点去查：是签收了没登记？能不能撤单？实在不行，整个网点重开。

### 从轻到重的四招

![丢了一条命令之后](images/lost.svg)

`.timeout` 由 blk-mq 在一个 work 里调用，可以睡眠。按代价从小到大：

1. **自己收一次 CQ**。命令可能早做完了，只是中断丢了。收到就结束，什么都不用重置。
2. **Abort**：一条 admin 命令，请控制器放弃某个 SQ 上的某个命令号。回来的结果第 0 位为 0 才算中止成功。QEMU 的控制器收到后什么也不做，永远回 1（`hw/nvme/ctrl.c` 的 `nvme_abort()`），所以“中止成功、再等它的完成项”这条分支在这里跑不到。
3. **重置控制器**：停用、启用、重建队列，把在途请求重发一遍。
4. **放弃**：在途请求以错误结束，磁盘标记为 dead。

什么时候放弃？重置或重建队列本身失败；admin 命令超时；或者**同一个请求**重置后重发又超时了（每个请求记一个 `retries`）。最后一条防止“重置、重发、超时、再重置”无限循环。

### 一台状态机

超时处理函数、admin 超时、`remove` 可能同时发生。如果各自动手停控制器、结束请求，同一个请求就可能被结束两次。办法是只留一个状态字段和一个干活的地方：

![控制器状态图](images/states.svg)

状态用 `cmpxchg()` 改：LIVE 到 RESETTING、RESETTING 回到 LIVE 都只在原值没变时成功，所以 DEAD 一旦写下就不会被改回去。停控制器、处理在途请求全部放在一个 `reset_work` 里；同一个 work 不会同时跑两份。

### 重置的顺序

顺序错了就是内存被踩坏或请求丢失。`reset_work` 做的事：

| 步 | 做什么 | 为什么在这里 |
|---|---|---|
| 1 | `blk_mq_quiesce_tagset()` | 返回后不会再有 `queue_rq` 在跑或开始跑 |
| 2 | `blk_sync_queue()` | 停掉超时计时器，等正在跑的超时处理函数结束 |
| 3 | 停用控制器（停不下来就 `pci_clear_master()`） | 从这里起设备不再做 DMA |
| 4 | `synchronize_irq()`，再收一遍各个 CQ | 停之前已经写进来的完成项要认账 |
| 5 | 启用控制器 | |
| 6 | 对每个还在途的请求：解除映射、重排；DEAD 则以错误结束 | 第 3 步之后解除映射才安全 |
| 7 | 重新告诉控制器队列个数，重建 CQ、SQ | 停用之后它把队列全忘了 |
| 8 | 状态改回 LIVE，`unquiesce`，`blk_mq_kick_requeue_list()`；DEAD 则在这之后 `blk_mark_disk_dead()` | 重排的请求从 `queue_rq` 再走一遍。磁盘标记为 dead 会通知挂在上面的文件系统，它可能要等队列里的请求结束，所以队列要先放开 |

表里第 6 行用 `blk_mq_tagset_busy_iter()` 遍历所有已经 `start` 的请求。第 4 行里刚收到完成的请求状态已经是 complete，要跳过，否则就结束两次。重置时队列个数必须不变：blk-mq 的每个 hctx 都指着一个队列。

还有一个细节：`mynvme_queue_init()` 会清空 CQ，迟到的中断处理函数可能正在看它，所以清空时要拿 `cq_lock`。

### remove 遇上丢命令

`del_gendisk()` 会等在途请求做完。如果其中一条丢了，还得靠超时和重置把它救回来，所以**不能**在 `del_gendisk()` 之前取消 `reset_work`。顺序是：`del_gendisk()`，这时已经没有任何请求；然后 `disable_work_sync()`（等正在跑的跑完，并且以后排不进去）；最后才 `put_disk()`。`probe` 失败的路径也要 `disable_work_sync()`，因为返回后 `ctrl` 就被释放了。

---

## 动手

```bash
env/project start mynvme 8
```

它给你新版的 `mynvme.h`、`regs.h`、`debugfs.c`、`Kbuild` 和空的 `reset.c`。你原来文件里的 `TODO(8)` 注释标出要改的地方。

`debugfs.c` 里新增了三个故障注入文件，和两个要你调用的函数：

| 文件 | 效果 | 你要做的 |
|---|---|---|
| `drop` | 写 N：接下来 N 条 I/O 命令不进 SQ | `queue_rq` 里用 `mynvme_submit_io()` 代替 `mynvme_submit()` |
| `noirq` | 写 N：接下来 N 个 I/O 中断被忽略 | 中断处理函数开头：`mynvme_lose_irq()` 为真就直接返回 |
| `gone` | 写 1：控制器忽略所有写入，像被拔掉 | `ctrl.c` 里读 CSTS 改用 `mynvme_read_csts()` |

`mynvme.h` 里暂时还留着 `bool dead`，让旧代码能编译；改用 `ctrl->state` 之后删掉它。

**TODO(8) 之一：`ctrl.c`、`queue.c`**

- `mynvme_ctrl_stop()`：停用；停不下来就 `pci_clear_master()`，返回错误。
- `mynvme_ctrl_kill()`：状态设为 DEAD，admin 队列置 dead，停控制器，然后 `queue_work(system_long_wq, &ctrl->reset_work)`，让它结束在途请求。
- `mynvme_queue_init()` 里拿 `cq_lock`。

**TODO(8) 之二：`io.c`**

- 把收 CQ 的函数改名为 `mynvme_reap()`（不再是 `static`），超时处理和重置都要用。
- `mynvme_timeout()`：状态不是 LIVE 就返回 `BLK_EH_RESET_TIMER`（重置反正会处理它）。然后按上面四招做。返回 `BLK_EH_DONE` 的意思是“这个请求我来负责结束或重排”。Abort 是 admin 命令：`cmd.abort.sqid`、`cmd.abort.cid`。
- `mynvme_reclaim_requests()`：上面表格第 6 行，之后 `blk_mq_tagset_wait_completed_request()`。
- `.complete` 里把 `retries` 清零：这块 pdu 下一个请求还要用。
- `set->timeout`：加模块参数 `io_timeout`（秒，默认 30）。
- `mynvme_disk_remove()` 按上一节的顺序改。

**TODO(8) 之三：`reset.c`、`ioq.c`、`pci.c`**

- `reset.c`：`mynvme_reset_work()`，按表格。启用控制器那一段要拿着 `admin_lock`，免得别人的 admin 命令发给一个停着的控制器，超时后把它判了死刑。`ctrl->disk` 还是空的（probe 中途失败）就直接返回。
- `ioq.c`：`mynvme_restart_io_queues()`：Set Features 要回原来的个数，逐个重建。内存、中断都还在，不用重新分配。
- `pci.c`：第一条 admin 命令之前 `INIT_WORK()`；错误路径 `disable_work_sync()`。

---

## 测试

```bash
env/project test mynvme 8
```

测试把 `queue/io_timeout` 改成 2000 毫秒，然后：

- `noirq=1`：读要等约 2 秒后成功，日志说完成项就在 CQ 里，不许重置；
- `drop=1`：超时、Abort、重置、重发，数据正确；
- 四个进程不停读写时丢命令，做三次，数据一个字节不差；
- `drop` 很大：读得到错误，容量变 0，能 `rmmod`、能重新加载，数据还在；
- `gone`：同样放弃；
- 一条 I/O 丢着、超时设成 120 秒时让 admin 命令超时：那次读必须马上拿到错误；
- 分区扫描时命令全丢（`insmod` 要能返回）；丢着一条命令时解绑驱动（写要成功）。

---

## 你应该看到

还没写时：

```
✗ 第 8 步：超时、abort 与控制器重置
    noirq：应当等到超时（约 2 秒）才完成，……
```

写对之后，在 `env/project shell mynvme 8` 里：

```
# insmod mynvme.ko
# echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
# echo 1 > /sys/kernel/debug/mynvme/0000:00:05.0/drop
# time dd if=/dev/mynvme0n1 of=/dev/null bs=64k count=1 iflag=direct
1+0 records in
1+0 records out
real	0m 3.35s
user	0m 0.01s
sys	0m 0.04s
```

`dmesg` 里这几秒是这样的（标签号、队列号每次可能不同）：

```
mynvme 0000:00:05.0: I/O tag 56 QID 3 timeout
mynvme 0000:00:05.0: abort tag 56 QID 3: status 0, result 1
mynvme 0000:00:05.0: reset done
```

超时设的是 2 秒，实际等了三秒多：块层的超时定时器会向上凑整。再让所有命令都丢掉：

```
# echo 1000000 > /sys/kernel/debug/mynvme/0000:00:05.0/drop
# dd if=/dev/mynvme0n1 of=/dev/null bs=64k count=1 iflag=direct
[   15.032907] mynvme 0000:00:05.0: I/O tag 24 timed out after a reset as well, giving up
[   15.045842] mynvme 0000:00:05.0: I/O tag 24 failed, status 0x370
[   15.046014] I/O error, dev mynvme0n1, sector 0 op 0x0:(READ) flags 0x800 phys_seg 16 prio class 2
[   15.046171] mynvme 0000:00:05.0: controller is dead: all I/O fails from now on
dd: /dev/mynvme0n1: Input/output error
# cat /sys/block/mynvme0n1/size
0
```

---

## 出错了怎么查

下表是对着代码推出来的现象，没有逐个改坏实测。

| 写错了什么 | 会怎样 |
|---|---|
| 解除映射放在停控制器之前 | 设备还可能往归还的内存里 DMA。测试不一定看得出来，这正是它危险的地方 |
| 忘了 `blk_mq_kick_requeue_list()` | 重排的请求躺在 requeue 链表上，进程一直等 |
| 重建队列前没清 CQ 和 phase | 上一轮的完成项看起来像新的，日志里 `completion for unknown tag` |
| 超时处理函数里直接 `disable_work_sync` 或等 `reset_work` | 死锁：`reset_work` 正在 `blk_sync_queue()` 里等超时处理函数返回 |
| `remove` 里先取消 `reset_work`，再 `del_gendisk()` | 丢掉的命令没人救，`unbind` 卡住 |

调试时看 `/sys/kernel/debug/mynvme/*/info` 里的 `cc`、`csts`，以及卡住进程的栈（`cat /proc/<pid>/stack`）。

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`nvme_timeout()`、`nvme_reset_work()`、`nvme_dev_disable()`。`drivers/nvme/host/core.c`：`nvme_cancel_request()`、`nvme_mark_namespaces_dead()`。内核驱动多出很多我们没有的情况：它先读 CSTS，发现控制器 fatal 就直接重置；Abort 有数量上限（Identify 的 `acl`）；控制器状态有 NEW、CONNECTING、DELETING 等好几个。`block/blk-mq.c` 的 `blk_mq_timeout_work()`、`blk_mq_rq_timed_out()` 不长，值得读。

## 想一想

<details><summary>超时了，为什么不能直接把缓冲区释放、给进程返回错误？</summary>

“超时”只说明我们没等到回音，不说明设备放弃了。它可能过一会儿还往那块内存写数据，而那块内存已经给了别人。必须先确认设备停了（或 Abort 成功、拿到它的完成项），才能解除映射。
</details>

<details><summary>重置期间新来的读写去哪了？</summary>

队列处于 quiesce 状态，`queue_rq` 不会被调用，请求在块层排着；`unquiesce` 之后照常下发。进程只觉得慢。
</details>

<details><summary>重发一次写请求安全吗？</summary>

控制器停用之后，它要么做过了要么没做。同样的数据写同样的位置，做两次结果一样。但如果请求之间有顺序依赖，就要靠上层（文件系统等前一个写完成才发下一个）保证；NVMe 本来就不保证队列里命令的执行顺序。
</details>

下一步：[第 9 步](../step09/README.md)，轮询和 tracepoint。
