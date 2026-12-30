# Lab 28/2　虚拟网卡与 NAPI

> **你会做出**：模块 `lkdnet`：两张网卡 `lkd0`、`lkd1`，一根只存在于内存里的网线。有发送环、「中断」、NAPI 轮询、停启队列、统计和 ethtool。  
> **难度**：★★★★  
> **需要先会**：[第 28 章](../../README.md) 第 5、6 节，[第 22 章](../../../ch22_interrupts/README.md)，[第 05 章](../../../ch05_cache_barriers/README.md) 的 acquire／release

---

## 目标

`lkd1` 放进另一个网络命名空间以后，两边能 `ping`、能传 TCP。全部测试是这样的：

```
✓ 第 1 步：ping 和 TCP 通过 NAPI 走过虚拟网线
✓ 第 2 步：环满就停队列，有空再唤醒；轮询守预算
✓ 第 3 步：统计和 ethtool 与实际一致
✓ 第 4 步：有流量时 down/up、卸载
```

---

## 准备

和 Lab 28/1 一样要 Ubuntu 根文件系统：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/make-ubuntu-rootfs.sh      # skip if you have done it
env/lab test ch28/2 1          # fails for now
```

**你只改 `my/lkdnet.c`。** 这块「硬件」的工作方式：

- 每张卡有一个 32 格的**发送环** `ring[]`。`head` 只由本卡的 `ndo_start_xmit()` 写，`tail` 只由对方卡写。两个数只增不减，下标是 `head % RING_SIZE`。
- 对方卡的 NAPI poll 从环里取帧，**复制**一份（相当于 DMA 搬运），把副本交给自己的协议栈，再释放原来的 skb（相当于发送完成）。
- 中断线用一个 `hrtimer` 代替。`lkd_raise_irq()` 已经写好：只有对方「开着中断」时才响，响之前先把开关关掉。模块参数 `irq_delay_us` 是从发出到中断的延迟，测试会调大它来制造拥塞。

起始代码还给了：两张卡的创建和注销（注销时两张卡放进一批 `unregister_netdevice_many()`：一张卡的 poll 会用另一张的环和计数器，要等两张都关了才能释放）、`ndo_open`、一半的 `ndo_stop`。用户态工具 `user/nettool.c` 代替 `iperf` 和 `ethtool`。

---

## 第 1 步　让包走过去

**做什么**：写 `ring_used()`、发送、中断处理函数、poll。

**为什么**：这就是所有网卡驱动的骨架：发送把描述符放进环；中断只做 `napi_schedule()`；活都在 poll 里干。

**动手**：`TODO(1)`。

- 发送：skb 放进 `ring[head % RING_SIZE]`，用 `smp_store_release()` 发布新的 `head`，然后 `lkd_raise_irq(p->peer)`。对方没打开（`peer->up` 为假）时丢掉并记 `dev_core_stats_tx_dropped_inc()`。
- poll：最多取 `budget` 个。每个：`napi_alloc_skb()`、`skb_copy_and_csum_dev()`（分页数据和待填的校验和它都处理）、`eth_type_trans()`、`napi_gro_receive()`。然后让出这一格，`dev_consume_skb_any()` 释放原件。
- 取的数少于 `budget`：`napi_complete_done()`，置位 `LKD_IRQ_ENABLED`，**再看一次环**。

**你应该看到**（起始代码先是失败）：

```
✗ 第 1 步：ping 和 TCP 通过 NAPI 走过虚拟网线
    ping over the cable fails
```

改对后是 `✓ 第 1 步`。测试还从跟踪点确认两张卡确实在做 NAPI 轮询；在发送函数里直接 `netif_rx()` 给对方，会得到 `frames are handed over with netif_rx()`。

---

## 第 2 步　反压

**做什么**：环放满时停发送队列；poll 腾出至少 `WAKE_SPACE` 格后唤醒。

**为什么**：硬件跟不上时，包应该排在 qdisc 里，最后让发送者的 `send()` 睡下，而不是丢在驱动里。

**动手**：`TODO(2)`。在 `ndo_start_xmit()` 里，放进**最后一个空位之后**就 `netif_stop_queue()`。这里有个竞争：对方可能刚好在你停队列之前把环取空了，那就再没人唤醒你。解法：停队列，`smp_mb()`，再看一次空位。poll 那边对称：更新 `tail`，`smp_mb()`，再看队列是否停着。

`ndo_open()` 里的 `netif_start_queue()` 也要想一下：上次关网卡时排进环的帧，对方可能还没取走，环仍是满的。

**你应该看到**：

```
✓ 第 2 步：环满就停队列，有空再唤醒；轮询守预算
```

<details><summary>提示：「N frames were handed back to the queue」</summary>

环满了才返回 `NETDEV_TX_BUSY`，核心层只好把包重新排队。要在还没出错时就停队列。

</details>

测试不一定撞得上上面说的那个竞争窗口；漏掉屏障或复查也可能通过。

---

## 第 3 步　统计和 ethtool

**做什么**：收发包数和字节数（`ip -s link` 看到的）；`ethtool_ops` 给出驱动名、环大小和五个计数 `irqs`、`polls`、`full_polls`、`tx_stops`、`tx_wakes`。

**为什么**：线上查问题全靠这些数，数错了比没有更糟。

**动手**：`TODO(3)`。

- 在 setup 里设 `dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS`，核心层就分配每 CPU 计数器；用 `dev_sw_netstats_rx_add()` 和 `dev_sw_netstats_tx_add()` 记。发送数记在**完成**时。`len` 要在 `eth_type_trans()` 之前取。
- `ethtool_ops`：`.get_drvinfo`（名字 `lkdnet`）、`.get_link`、`.get_ringparam`、`.get_sset_count`、`.get_strings`、`.get_ethtool_stats`。

**你应该看到**：

```
✓ 第 3 步：统计和 ethtool 与实际一致
```

测试拿你的数和跟踪点 `napi:napi_poll` 对账：轮询次数、取满预算的次数、取走的帧数都要一致，中断次数要远少于帧数。

---

## 第 4 步　关网卡

**做什么**：补完 `ndo_stop()`。

**为什么**：关 `lkd1` 时，`lkd0` 可能正在往这边发；`lkd0` 的环里还排着给你的帧，它的队列可能是停着的。不处理的话，重新打开以后 `lkd0` 永远发不出东西。

**动手**：`TODO(4)`。顺序：标记自己关了 → `synchronize_net()`（等对方正在执行的发送函数结束）→ `napi_disable()` → `hrtimer_cancel()` → 把对方环里的帧全部释放（记 `tx_dropped`）→ 唤醒对方队列。

**你应该看到**：

```
✓ 第 4 步：有流量时 down/up、卸载
```

<details><summary>提示：「the sender hangs after the peer went down」</summary>

对方的队列停着，环里的帧没人取。

</details>

最后用 debug 内核跑一次（先 `env/build-kernel.sh debug`）：`CONFIG=debug env/lab test ch28/2`。少一个引用没还时，会看到 `unregister_netdevice: waiting for ... to become free`。

---

## 做完了？

- 对照 `solution/lkdnet.c`。真驱动里还有什么：`dma_map_single()` 和 RX 缓冲区预先填环（[第 11 章](../../../ch11_pci_dma/README.md)）、多队列、BQL（`netdev_tx_sent_queue()`）、XDP。看一个真的小驱动：`drivers/net/veth.c` 或 `drivers/net/virtio_net.c`。

## 想更进一步

- 改 `BUDGET` 和 `irq_delay_us`，看 `irqs`／帧数怎么变。
- 加 BQL，看它怎样限制环里的字节数。
- 声明 `NETIF_F_TSO`，让虚拟硬件收下大包（接收端要怎么办？）。

回到：[第 28 章](../../README.md)
