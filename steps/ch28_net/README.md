# 第 28 章　网络：从 socket 到网卡

> **这一章你会得到**：能从 `write()` 一直讲到网卡、再从中断讲回 `read()`；看得懂 `sk_buff`、NAPI、netfilter；答得出 TCP 队列、TIME_WAIT、零拷贝这些面试题；会查一个包丢在哪里。  
> **内核源码**：`net/core/{dev.c,skbuff.c,sock.c}`、`include/linux/skbuff.h`、`net/ipv4/{ip_input.c,ip_output.c,tcp.c,tcp_input.c}`、`net/netfilter/core.c`、`net/socket.c`  
> **Labs**：[Lab 28/1　skb 与 netfilter](labs/lab1_netfilter/README.md)、[Lab 28/2　虚拟网卡与 NAPI](labs/lab2_netdev/README.md)、[Lab 28/3　自己的传输协议](labs/lab3_transport/README.md)

---

## 1. 为什么需要关心网络栈？

线上服务慢了，你看到的现象可能是：偶尔超时；CPU 有一个核 100% 花在 `ksoftirqd` 上；`connect()` 要 1 秒才返回；抓包看到包到了，程序却没收到。

这些问题都要回答同一件事：**一个包现在走到哪一站了，在那一站等什么。** 这一章先把整条路走一遍，再看每一站。

---

## 2. 类比：寄快递

![发送和接收的整条路](images/ch28_path.svg)

| 快递里的东西 | 内核里的东西 |
|---|---|
| 一个箱子，外面贴着一张跟踪卡 | 缓冲区和 `struct sk_buff` |
| 每经过一层就多贴一张面单 | 加协议头 |
| 前台的取件柜 | socket 的接收队列 |
| 装车区排队 | qdisc（排队规则） |
| 货车车厢的格子 | 网卡的 DMA 环（[第 11 章](../ch11_pci_dma/README.md)） |
| 门铃 | 网卡中断（[第 22 章](../ch22_interrupts/README.md)） |
| 分拣员按批搬货 | NAPI 轮询，运行在软中断里（[第 23 章](../ch23_bottom_half/README.md)） |

发送和接收很不一样。发送时，多数工作就在调用 `send()` 的进程里做完。接收时，包什么时候来由对方决定：中断和软中断把它送进 socket 的队列，然后叫醒等在那里的进程（[第 08 章](../ch08_waiting/README.md)）。

---

## 3. 三个对象：file、socket、sock

`socket()` 是一个系统调用（[第 09 章](../ch09_syscall/README.md)），返回一个文件描述符。它背后是三层结构：

```
fd ──> struct file ──private_data──> struct socket ──sk──> struct sock
       VFS 的对象                     系统调用看到的一面      协议栈干活用的一面
       (read、poll、close)            (state、ops)           (收发队列、缓冲区上限、状态)
```

- `struct file` 让 socket 能像文件一样 `read`、`write`、`epoll`。
- `struct socket` 带着一张 `const struct proto_ops *ops`：`bind`、`connect`、`sendmsg` 从这里分派。
- `struct sock` 是网络栈里流动的那个对象。软中断收包时只找 `sock`，根本不碰 `file`。进程关掉 fd 以后，`sock` 还可以活着（TCP 还要发完数据、走完挥手）。

`sock` 里面还有一张 `struct proto *sk_prot`（`tcp_prot`、`udp_prot`）。具体协议的数据结构用嵌套表示：`tcp_sock` 的开头是 `inet_connection_sock`，它的开头是 `inet_sock`，最里面是 `sock`，拿 `container_of` 互相换（[第 02 章](../ch02_toolbox/README.md)）。[Lab 28/3](labs/lab3_transport/README.md) 就是填这两张表。

---

## 4. sk_buff：内核里的一个包

![sk_buff 的内存布局，clone 与 copy](images/ch28_skb.svg)

`struct sk_buff`（简称 skb）是描述卡，数据在另一块缓冲区里。卡上四个指针：`head`、`data`、`tail`、`end`。

手算一次。要发 1000 字节，头部是以太网 14、IP 20、TCP 32（带时间戳选项），先假设数据也放在这块缓冲区里：

```
分配后    data = tail = head + 预留            headroom 要装得下后面所有的头
skb_put(1000)   tail 右移 1000                 放数据
skb_push(32)    data 左移 32                   TCP 头
skb_push(20)    data 左移 20                   IP 头
skb_push(14)    data 左移 14                   以太网头
skb->len = 1000 + 32 + 20 + 14 = 1066
```

每层只挪指针，数据一次也没搬。接收反过来：`skb_pull()` 让 `data` 右移，把看完的头「剥掉」。虚拟机里发 1000 字节，跟踪点报出的就是 `len=1066`（见「跑起来」）。

### 线性部分和分页部分

数据不一定都在这块缓冲区里。缓冲区末尾的 `struct skb_shared_info` 有一个数组 `frags[]`，每项指向别的页里的一段。跟踪点里的 `data_len=1000` 就是说：1066 字节里只有 66 字节头部是**线性**（linear）的，1000 字节数据在页里。

所以**解析头部之前，必须保证它在线性部分**：

```c
/* include/linux/skbuff.h，pskb_may_pull_reason()，经过删节 */
	if (likely(len <= skb_headlen(skb)))
		return SKB_NOT_DROPPED_YET;		/* 已经是线性的 */

	if (unlikely(len > skb->len))
		return SKB_DROP_REASON_PKT_TOO_SMALL;	/* 包本身就没这么长 */

	if (unlikely(!__pskb_pull_tail(skb, len - skb_headlen(skb))))
		return SKB_DROP_REASON_NOMEM;		/* 从页里拷过来失败 */
```

两个常用办法：

| 办法 | 做什么 | 注意 |
|---|---|---|
| `pskb_may_pull(skb, n)` | 让前 n 字节变成线性的 | 可能换掉缓冲区：**之前取的头部指针全部作废**，要重新取 |
| `skb_header_pointer(skb, off, len, &buf)` | 返回一个能读的指针，不改 skb | 不连续时拷到 `buf`；只读时用它 |

直接 `(void *)skb->data + 偏移` 去读，小包上一切正常，遇到分页数据就读到垃圾。这是网络模块最常见的 bug。

### clone 和 copy

- `skb_clone()`：新的描述卡，共享数据。TCP 发包时就这么做：原件留在重传队列里等 ACK，发下去的是克隆。
- `pskb_copy()`：复制线性部分，页仍然共享。
- `skb_copy()`：全部复制成一块线性缓冲区。

共享的数据不能改。要改头部（比如做 NAT），先调 `skb_cow_head()` 或 `skb_ensure_writable()`，它们在需要时复制。

用完的 skb 有两个释放函数：`consume_skb()` 表示正常用完；`kfree_skb_reason(skb, 原因)` 表示**丢包**。分清楚，丢包工具才有用。

---

## 5. 发送：从 write 到网卡

在虚拟机里打开 `net:net_dev_start_xmit` 的调用栈，`write()` 一条 TCP 连接，得到（跑法见「跑起来」）：

```
 => dev_hard_start_xmit      驱动的入口前一步
 => __dev_queue_xmit         设备层：选队列、过 qdisc
 => ip_finish_output2        邻居子系统（ARP）已经知道 MAC
 => __ip_finish_output
 => ip_output                netfilter POSTROUTING 在这附近
 => __ip_queue_xmit          加 IP 头、查路由
 => ip_queue_xmit
 => __tcp_transmit_skb       加 TCP 头（传下去的是 clone）
 => tcp_write_xmit           拥塞窗口、接收窗口允许发多少
 => __tcp_push_pending_frames
 => tcp_push
 => tcp_sendmsg_locked       把用户数据拷进 skb
 => tcp_sendmsg
 => inet_sendmsg
 => __sock_sendmsg
 => sock_write_iter          从文件层进入 socket 层
 => vfs_write
 => ksys_write
```

要点：

- **`send()` 返回只表示数据进了内核的发送缓冲区**，不表示发出去了，更不表示对方收到了。缓冲区满了，阻塞 socket 睡着，非阻塞的返回 `EAGAIN`。
- **qdisc** 是设备前面的软件队列：限速、公平排队、丢包策略都在这里。物理网卡常见 `mq` 下面挂 `pfifo_fast` 或 `fq_codel`（发行版可改默认值）。veth、lo 这类默认不排队的虚拟设备是 `noqueue`。
- 驱动的 `ndo_start_xmit()` 把 skb 放进 TX 环，做 DMA 映射，敲网卡的 doorbell 寄存器，然后返回。网卡发完发中断，驱动这时才释放 skb。
- 环快满时，驱动调 `netif_stop_queue()`，上层就停止往下送；腾出位置后 `netif_wake_queue()`。这是发送端的反压，[Lab 28/2](labs/lab2_netdev/README.md) 要亲手写。

---

## 6. 接收：NAPI、GRO 和唤醒

每个包来一次中断，高速网卡上 CPU 会被中断淹没。NAPI 的办法是：**第一个中断之后把这条队列的中断关掉，改为轮询。**

![NAPI 的时间线](images/ch28_napi.svg)

```
硬中断处理函数：  关掉本队列中断；napi_schedule()
软中断 NET_RX：   net_rx_action() → 驱动的 poll(napi, budget)
poll：           取最多 budget 个包，交给 napi_gro_receive()
                取到的少于 budget：napi_complete_done()，打开中断
                取满了：返回 budget，下一轮继续
```

`net_rx_action()` 还有自己的总预算：

```c
/* net/core/dev.c，net_rx_action()，经过删节 */
	unsigned long time_limit = jiffies +
		usecs_to_jiffies(READ_ONCE(net_hotdata.netdev_budget_usecs));
	int budget = READ_ONCE(net_hotdata.netdev_budget);
	/* ... */
	for (;;) {
		/* ... */
		n = list_first_entry(&list, struct napi_struct, poll_list);
		budget -= napi_poll(n, &repoll);

		if (unlikely(budget <= 0 ||
			     time_after_eq(jiffies, time_limit))) {
			WRITE_ONCE(sd->time_squeeze, sd->time_squeeze + 1);
			break;
		}
	}
```

每个驱动一次最多取 64 个（`NAPI_POLL_WEIGHT`），整轮最多 300 个或约 2 个 tick。超了就记一次 `time_squeeze`（`/proc/net/softnet_stat` 第 3 列），还有活就重新挂起软中断。软中断一直忙，就轮到 `ksoftirqd` 线程跑（第 23 章），`top` 里看到的就是它。用 NAPI 的网卡还可以改由专门的内核线程轮询：`echo 1 > /sys/class/net/<网卡>/threaded`，线程名是 `napi/<网卡>-编号`（veth 默认没开 NAPI，写它得到 `Operation not supported`）。

**GRO**（generic receive offload）在轮询时把同一条流的连续小包拼成一个大 skb，上面的协议栈只走一遍。

之后的路：`__netif_receive_skb_core()` → `ip_rcv()` → `ip_local_deliver()` → `tcp_v4_rcv()`。TCP 找到 `sock`，把数据挂进接收队列，然后调 `sk->sk_data_ready`。普通 socket 的这个指针是 `sock_def_readable`：

```c
/* net/core/sock.c */
void sock_def_readable(struct sock *sk)
{
	struct socket_wq *wq;

	trace_sk_data_ready(sk);

	rcu_read_lock();
	wq = rcu_dereference(sk->sk_wq);
	if (skwq_has_sleeper(wq))
		wake_up_interruptible_sync_poll(&wq->wait, EPOLLIN | EPOLLPRI |
						EPOLLRDNORM | EPOLLRDBAND);
	sk_wake_async_rcu(sk, SOCK_WAKE_WAITD, POLL_IN);
	rcu_read_unlock();
}
```

这就是 `epoll` 和 socket 的接头处（第 08 章）。`epoll_ctl(ADD)` 在 `wq` 上挂了一个项，它的回调是 `ep_poll_callback()`。唤醒时回调把这个文件放进 epoll 的就绪链表，再叫醒 `epoll_wait()` 里的线程。所以 `epoll_wait` 不用扫描所有 fd。最后一行 `sk_wake_async_rcu` 是异步通知（`SIGIO`）。

有一种情况要多走一步：进程此刻正占着 `sock` 的锁（比如在 `recvmsg` 里）。软中断不能睡，TCP 把包放进 `sk_backlog`，进程解锁时自己处理。

### 多个 CPU 一起收

| 名字 | 在哪做 | 做什么 |
|---|---|---|
| RSS | 网卡硬件 | 按流的哈希分到多个 RX 队列，每个队列一个中断，绑到不同 CPU |
| RPS | 软件（`queues/rx-0/rps_cpus`） | 硬件只有一个队列时，收包后把协议处理发给别的 CPU |
| RFS | 软件 | 在 RPS 基础上，尽量送到应用所在的 CPU |
| XPS | 软件（`queues/tx-0/xps_cpus`） | 发送时按 CPU 选 TX 队列，少抢锁 |

本书的虚拟机没有多队列网卡，这张表里各项的实际效果未在本环境验证。

同一条流的包总走同一个队列，避免乱序。所以**一条 TCP 连接的接收通常压在一个核上**，这是面试常问的「单流跑不满带宽」的原因之一。

### 卸载（offload）

| 名字 | 谁做 | 效果 |
|---|---|---|
| TX／RX checksum | 网卡 | CPU 不用算校验和；skb 上标 `CHECKSUM_PARTIAL`（请硬件算） |
| TSO | 网卡 | 协议栈交一个最大 64 KB 的 skb，网卡切成 MTU 大小 |
| GSO | 软件 | 和 TSO 一样晚切，但在进驱动前由内核切；网卡不支持 TSO 时用 |
| GRO | 软件 | 收方向的合并 |

`ethtool -k <网卡>` 查看和开关。抓包时看到远超 MTU 的「巨包」，就是因为抓包点在切分之前（或合并之后）。

---

## 7. 检查站：netfilter、tc、XDP

![各个钩子在路上的位置](images/ch28_hooks.svg)

netfilter 在 IP 层有 5 个钩子。任何人可以用 `nf_register_net_hook()` 挂函数，返回判决：`NF_ACCEPT` 放行，`NF_DROP` 丢掉（核心代码替你释放 skb，记原因 `NETFILTER_DROP`），`NF_STOLEN` 表示「skb 归我了」。

- **nftables**（以及旧的 iptables）就是挂在这些钩子上的规则引擎。现在发行版的 `iptables` 命令多半是翻译成 nftables 规则的兼容层（在本书的 Ubuntu 24.04 宿主机上，`iptables -V` 输出 `iptables v1.8.10 (nf_tables)`；虚拟机里没有装这两个命令）。
- **conntrack** 在优先级 -200 处记录每条连接。有状态防火墙和 NAT 都靠它，有规则用到它时内核才挂上这个钩子。表满了、又没有可淘汰的旧项时，新连接的包被丢掉，`dmesg` 里出现 `nf_conntrack: table full, dropping packet`。
- **XDP** 和 **tc**（6.6 起的 tcx）是更早的钩子，挂 eBPF 程序（[第 25 章](../ch25_perf_ebpf/README.md)）。XDP 在驱动里、还没分配 skb 时就能丢包或改发，抗 DDoS 和负载均衡用它；xlb 项目专门做这个。

网络命名空间（`ip netns`）让每个容器有自己的网卡、路由表、netfilter 规则和端口表。本章的实验用它在一台机器里做出「两台机器」；它本身留到[第 29 章](../ch29_containers_virt/README.md)。

---

## 8. TCP：面试要问的部分

![握手的两个队列和 TIME_WAIT](images/ch28_tcp.svg)

**两个队列。** `listen(fd, backlog)` 的 backlog 先和 `net.core.somaxconn`（默认 4096）取小。

- 半连接：收到 SYN 后只分配一个小的 `request_sock`，放进全局的连接哈希表，监听 socket 只记个数。个数到了 backlog，就改用 SYN cookie（把状态编进序号，不占内存）；没有 cookie 就丢掉。发行版内核默认带 cookie，本书的内核没编进这个选项。
- 全连接：握手完成、等 `accept()` 的连接。满了就丢最后的 ACK 或新的 SYN，客户端看到的是慢（要等重传），而不是立刻报错。实际能排 backlog + 1 个：虚拟机里 `listen(fd, 1)` 后排进了 2 个。

`ss -ltn` 里监听行的 `Send-Q` 是上限，`Recv-Q` 是当前排队数；`Recv-Q` 长期顶着上限，说明程序 `accept` 太慢。

**状态。** 主动方：`SYN_SENT → ESTABLISHED → FIN_WAIT1 → FIN_WAIT2 → TIME_WAIT`。被动方：`SYN_RECV → ESTABLISHED → CLOSE_WAIT → LAST_ACK`。

- 大量 `CLOSE_WAIT`：对方关了，**你的程序忘了 `close()`**。是程序 bug。
- 大量 `TIME_WAIT`：你是先关的一方，短连接多就会这样。Linux 里固定 60 秒。客户端端口不够时，用长连接最好；`tcp_tw_reuse` 默认值 2 只对回环地址生效。服务重启 `bind` 失败，设 `SO_REUSEADDR`。

**拥塞控制**（大纲）。发送方维护拥塞窗口 `cwnd`：开头每个 RTT 翻倍（慢启动），过了阈值改为线性增长，丢包时缩小。默认算法是 CUBIC。BBR 不主要看丢包，而是估计瓶颈带宽和最小 RTT 来定发送速率，在有随机丢包的长链路上通常更快（本书内核没编 BBR，未在本环境验证）。能发多少取 `cwnd` 和对方接收窗口里小的那个。

**两个老问题。** Nagle 算法在有未确认数据时攒小包；对方的延迟 ACK 又想晚点回（Linux 里 40 到 200 毫秒），两边就互相等。虚拟机里实测：客户端连写两次 10 字节再等回答，多数一来一回约 47 毫秒，设了 `TCP_NODELAY` 后约 3 毫秒。交互式协议设 `TCP_NODELAY`，或者把数据拼好一次写出。

### 零拷贝（大纲）

- `sendfile()`：文件页直接挂到 skb 的 `frags[]` 上，不经过用户缓冲区。内核内部现在靠 `MSG_SPLICE_PAGES`。
- `MSG_ZEROCOPY`（先设 `SO_ZEROCOPY`）：用户缓冲区直接给网卡。发完之前不能改，完成通知从 socket 的错误队列读。只有大块数据划算。走环回时内核照样复制：在本书虚拟机里发 64 KiB 到 `127.0.0.1`，完成通知带着 `SO_EE_CODE_ZEROCOPY_COPIED`。真网卡上的效果未在本环境验证。

---

## 9. 怎么查问题

| 想知道 | 用什么 |
|---|---|
| 连接状态、队列长度、重传、cwnd | `ss -tan`、`ss -ltn`、`ss -tin` |
| 线上到底有什么 | `tcpdump`（注意它在哪一站抓） |
| **包丢在哪、为什么** | 跟踪点 `skb:kfree_skb`，带 `reason` 和 `location`；`perf record -e skb:kfree_skb`；发行版的 `dropwatch` |
| 软中断忙不忙 | `/proc/softirqs`、`/proc/net/softnet_stat` |
| 协议层计数 | `nstat`、`/proc/net/netstat`（`ListenOverflows`、`ListenDrops`） |
| 网卡层丢包 | `ip -s link`、`ethtool -S` |

`reason` 是 `enum skb_drop_reason` 里的名字，例如 `NO_SOCKET`（没人监听）、`NETFILTER_DROP`、`SOCKET_RCVBUFF`（接收缓冲区满）。

---

## 10. 版本差异

| 书和旧文章里 | 6.18 |
|---|---|
| `nf_register_hook()`（全局） | 4.13 起只有 `nf_register_net_hook()`，按网络命名空间挂 |
| 半连接队列是监听 socket 里单独的 SYN 哈希表 | 4.4 起 `request_sock` 在连接哈希表里 |
| `tcp_tw_recycle` | 4.12 删掉了（有 NAT 时会丢连接） |
| `netif_rx_ni()` | 5.18 删掉，直接用 `netif_rx()` |
| `kfree_skb()` 丢包不说原因 | 有 `kfree_skb_reason()`、`sk_skb_reason_drop()` |
| `netif_napi_add(dev, napi, poll, weight)` | 6.1 起没有 weight 参数，另有 `netif_napi_add_weight()` |
| `sendpage` 操作 | 6.5 起删掉，改用 `sendmsg` 加 `MSG_SPLICE_PAGES` |
| `skb_frag_t` 就是 `bio_vec`，里面是 `struct page *` | 现在是 `netmem_ref`，可以指设备内存；用 `skb_frag_page()` 之类的函数取 |

---

## 11. 跑起来

需要 base 内核和 Ubuntu 根文件系统（它的 `ip`、`ss` 是完整版）。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/make-ubuntu-rootfs.sh        # once; about half a minute
mkdir -p /tmp/net
ROOTFS=$LKD_WORK/ubuntu-arm64.ext4 MEM=1G env/vm shell /tmp/net
```

虚拟机里**先敲 `bash`**（默认的 shell 是 busybox 的，会用它自带的简化版 `ip`）。造两台「机器」，起一个回声服务：

```
# bash
# ip netns add ns1
# ip link add v0 type veth peer name v1 netns ns1
# ip addr add 10.1.0.1/24 dev v0; ip link set v0 up
# ip netns exec ns1 ip addr add 10.1.0.2/24 dev v1; ip netns exec ns1 ip link set v1 up
# ip netns exec ns1 busybox nc -ll -p 5000 -e cat >/dev/null &
# sleep 1; ip netns exec ns1 ss -ltn
State    Recv-Q    Send-Q    Local Address:Port    Peer Address:Port
LISTEN   0         2                     *:5000               *:*
```

（输出里多余的空格和空列去掉了。`Send-Q` 是 2：busybox 的 `nc` 给的 backlog 很小。）

**看发送的路。** 给大于 1000 字节的包记调用栈：

```
# cd /sys/kernel/tracing
# echo 'stacktrace if len > 1000' > events/net/net_dev_start_xmit/trigger
# echo 1 > events/net/net_dev_start_xmit/enable
# head -c 1000 /dev/zero | busybox nc -w 1 10.1.0.2 5000 > /dev/null
# echo 0 > events/net/net_dev_start_xmit/enable
# grep -v '^#' trace | head -45
```

输出里能找到这样的事件行（删节），后面跟着第 5 节那段调用栈：

```
busybox-86 [001] b....  3.736931: net_dev_start_xmit: dev=v0 ... protocol=0x0800 ip_summed=3 len=1066 data_len=1000 ...
```

`ip_summed=3` 是 `CHECKSUM_PARTIAL`：校验和留给「网卡」算。

**看接收的路。** 换成 `sk_data_ready`：

```
# echo '!stacktrace' > events/net/net_dev_start_xmit/trigger
# echo > trace
# echo 'stacktrace' > events/sock/sk_data_ready/trigger
# echo 1 > events/sock/sk_data_ready/enable
# head -c 1000 /dev/zero | busybox nc -w 1 10.1.0.2 5000 > /dev/null
# echo 0 > events/sock/sk_data_ready/enable
# grep -v '^#' trace | head -60
```

第二个事件的调用栈是数据到达（从下往上读）：

```
 => sock_def_readable
 => tcp_data_ready
 => tcp_data_queue
 => tcp_rcv_established
 => tcp_v4_do_rcv
 => tcp_v4_rcv
 => ip_protocol_deliver_rcu
 => ip_local_deliver_finish
 => ip_local_deliver
 => ip_rcv
```

把 `head -60` 放大、往下翻，还会看到 `process_backlog`、`net_rx_action`、`__local_bh_enable_ip`、`__dev_queue_xmit`：veth 没有硬中断，接收的软中断就在**发送者的上下文里**做了。真网卡的栈底是中断入口。

**看连接状态和丢包原因。**

```
# echo '!stacktrace' > events/sock/sk_data_ready/trigger
# echo > trace
# ss -tan
State        Recv-Q    Send-Q    Local Address:Port     Peer Address:Port
TIME-WAIT    0         0              10.1.0.1:38018         10.1.0.2:5000
TIME-WAIT    0         0              10.1.0.1:38022         10.1.0.2:5000
# echo 1 > events/skb/kfree_skb/enable
# busybox nc 10.1.0.2 5999
nc: can't connect to remote host (10.1.0.2): Connection refused
# echo 0 > events/skb/kfree_skb/enable
# grep NO_SOCKET trace
busybox-82 [000] .Ns1.  2.285405: kfree_skb: skbaddr=00000000d70c9652 rx_sk=0000000000000000 protocol=2048 location=tcp_v4_rcv+0x2fc/0x1000 reason: NO_SOCKET
```

两次 `nc` 都是客户端先关，所以 `TIME-WAIT` 在客户端。端口、时间、地址每次不同。

**几个数和默认值。**

```
# cat /proc/net/softnet_stat
00000004 00000000 00000000 ...
0000001d 00000000 00000001 ...
# tc qdisc show
qdisc noqueue 0: dev v0 root refcnt 2
# sysctl net.core.netdev_budget net.core.netdev_budget_usecs net.core.somaxconn net.ipv4.tcp_congestion_control
net.core.netdev_budget = 300
net.core.netdev_budget_usecs = 8000
net.core.somaxconn = 4096
net.ipv4.tcp_congestion_control = cubic
```

`softnet_stat` 一行一个 CPU，前三列是处理的包数、丢弃数、`time_squeeze`。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 直接从 `skb->data` 加偏移读传输层头 | 分页数据上读到垃圾，偶尔才错 | `skb_header_pointer()` 或 `pskb_may_pull()` |
| `pskb_may_pull()` 后继续用旧指针 | 释放后使用 | 重新取 `ip_hdr(skb)` 等 |
| 改共享（cloned）skb 的数据 | 重传的包、抓包看到的内容被改坏 | `skb_cow_head()`、`skb_ensure_writable()` |
| 丢包路径忘了释放 | 内存泄漏，socket 发送缓冲区越来越小 | 每条退出路径要么交出去，要么释放 |
| netfilter 钩子里先 `kfree_skb` 再返回 `NF_DROP` | 释放两次 | 只返回 `NF_DROP` |
| 钩子或 poll 里用 `GFP_KERNEL`、mutex | 在软中断里睡眠 | `GFP_ATOMIC`、自旋锁、RCU |
| 发送环满了返回 `NETDEV_TX_BUSY` 当流控 | 核心反复重排队，空转 | 放进最后一个空位时就 `netif_stop_queue()` |
| `netif_stop_queue()` 之后不复查 | 队列可能永远停着 | 加内存屏障后再看一次环（[第 05 章](../ch05_cache_barriers/README.md)） |

---

## 13. Labs

| Lab | 内容 |
|---|---|
| [Lab 28/1](labs/lab1_netfilter/README.md) | netfilter 模块：安全解析头部（含分页数据），运行时改规则丢包，计数 |
| [Lab 28/2](labs/lab2_netdev/README.md) | 两张相连的虚拟网卡：环、NAPI、停启队列、统计和 ethtool，卸载干净 |
| [Lab 28/3](labs/lab3_transport/README.md) | IP 之上的小传输协议：`bind`、`connect`、`send`、`recv` |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>一个包从网卡到应用的 read()，经过了什么？</summary>

网卡把数据 DMA 到 RX 环里的缓冲区，发中断。处理函数关掉该队列的中断、调度 NAPI。软中断里驱动的 poll 取包、建 skb，经 GRO 合并后进协议栈：IP 层过 netfilter、查路由，TCP 层找到 sock，按序挂进接收队列。然后 `sk_data_ready` 唤醒等待者，进程在 `recvmsg` 里把数据拷到用户缓冲区。

</details>

<details><summary>NAPI 解决什么问题？budget 有什么用？</summary>

高包率下每包一个中断会让 CPU 一直在进出中断，应用得不到运行（接收活锁）。NAPI 在第一个中断后关中断、改轮询，包越多每次中断摊到的包越多；包少时仍然靠中断，延迟低。budget 限制一次轮询的量，让别的网卡、别的软中断和进程也能运行。

</details>

<details><summary>skb_clone 和 skb_copy 的区别？什么时候必须复制？</summary>

clone 只复制 `sk_buff` 结构，数据缓冲区共享、引用计数加一，很便宜。copy 连数据一起复制。只读或只挪自己的指针时用 clone；要改数据内容时，如果缓冲区是共享的，必须先复制。

</details>

<details><summary>半连接队列和全连接队列满了分别怎样？怎么发现？</summary>

半连接到了 backlog 时，发行版默认改发 SYN cookie，没有 cookie 则丢 SYN。全连接满了丢握手包，客户端靠重传，表现为连接慢或超时。`ss -ltn` 看监听 socket 的 `Recv-Q`，`nstat` 看 `ListenOverflows` 和 `ListenDrops`。

</details>

<details><summary>TIME_WAIT 为什么存在？太多了怎么办？</summary>

先关闭的一方要能重发丢失的最后一个 ACK，并让网络里迟到的旧包在新连接复用同一四元组前消失。它占内存很少，真正的问题是客户端可能耗尽本地端口。用长连接，或扩大端口范围；不要找已经删掉的 `tcp_tw_recycle`。

</details>

<details><summary>epoll 怎么知道 socket 可读了？</summary>

`epoll_ctl` 在 socket 的等待队列上挂了带回调 `ep_poll_callback` 的项。数据入队后协议栈调 `sk_data_ready`，唤醒队列时执行回调，把这个文件放进就绪链表并叫醒 `epoll_wait`。所以开销和就绪的数目有关，不和监视的总数成正比。

</details>

<details><summary>sendfile 为什么快？</summary>

`read` 加 `write` 要把数据从页缓存拷到用户缓冲区、再拷进 socket。`sendfile` 让 skb 直接引用页缓存里的页，省掉这两次拷贝和一次系统调用；网卡支持分散 DMA 和校验和卸载时，CPU 不用碰数据。

</details>

---

## 15. 练习

1. MTU 1500，TCP 带时间戳选项（TCP 头 32 字节）。发 10000 字节会在线上分成几个包？

<details><summary>答案</summary>

每包数据 1500 − 20 − 32 = 1448 字节。10000 ÷ 1448 = 6.9，分 7 个包。有 TSO 时协议栈只走一遍，由网卡切。

</details>

2. 抓包看得到发给本机 80 端口的 SYN，程序却收不到连接。举三个可能的原因，各用什么确认？

<details><summary>答案</summary>

netfilter 规则丢了（抓包点在它之前；看 `kfree_skb` 的 `NETFILTER_DROP` 或规则计数）；没有监听（`ss -ltn`，原因 `NO_SOCKET`）；全连接队列满（`Recv-Q`、`ListenOverflows`）。也可能是校验和错，或反向路径过滤 `rp_filter`。

</details>

3. 为什么 NAPI 的 poll 打开中断之后，还要再看一眼环？

<details><summary>答案</summary>

最后一次看环和打开中断之间到达的包，到达时中断是关着的，网卡未必会补发。不复查，这个包要等下一个包到来才被处理。真硬件怎么避免，看它的手册。

</details>

---

## 本章小结

- `fd → file → socket → sock`；软中断只认 `sock`。
- skb 是描述卡加缓冲区；加头剥头只挪指针。
- 数据可能在 `frags[]` 里；读头部前先保证它可读。
- 发送：socket → TCP → IP → qdisc → 驱动 → TX 环。
- 接收：硬中断只调度 NAPI；软中断里轮询、GRO、协议栈，最后唤醒进程。
- netfilter 5 个钩子；XDP、tc 更早。
- 丢包看 `kfree_skb` 的 `reason`。

---

上一章：[第 27 章 VFS、文件系统与块层](../ch27_vfs_block/README.md)　｜　下一章：[第 29 章](../ch29_containers_virt/README.md)
