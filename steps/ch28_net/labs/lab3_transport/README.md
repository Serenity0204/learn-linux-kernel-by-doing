# Lab 28/3　自己的传输协议

> **你会做出**：模块 `mytp`：直接跑在 IPv4 上的小传输协议（端口号、长度、校验和）。用户程序用普通的 socket 调用收发。  
> **难度**：★★★★  
> **需要先会**：[第 28 章](../../README.md) 第 3–6 节，[第 08 章](../../../ch08_waiting/README.md)，[第 20 章](../../../ch20_spinlock/README.md)

---

## 目标

```c
fd = socket(AF_INET, SOCK_DGRAM, 253);    /* 253: reserved for experiments */
bind(fd, ...);  connect(fd, ...);  send(fd, ...);  recv(fd, ...);
```

全部测试是这样的：

```
✓ 第 1 步：socket 和 bind：端口不能重复，按网络命名空间分开
✓ 第 2 步：发送：线上的头部和校验和正确
✓ 第 3 步：接收：交给对的 socket，唤醒读者，拒绝坏包
✓ 第 4 步：connect 只收对端；有流量时关闭、卸载
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/make-ubuntu-rootfs.sh      # skip if you have done it
env/lab test ch28/3 1          # fails for now
```

**你只改 `my/mytp.c`。** 协议头在 `mytp.h`：

```c
struct mytp_hdr {
	__be16 source;		/* port */
	__be16 dest;		/* port */
	__be16 len;		/* header and data, in bytes */
	__sum16 check;		/* like UDP: over pseudo header, header and data */
};
```

起始代码给了「接线」：`proto_register()`、`inet_add_protocol()`、`inet_register_protosw()`，和一张 `struct proto_ops`（里面多是现成的 `inet_*` 函数，它们再调你的 `struct proto`）。所以加载后 `socket()` 已经能成功。同样的接法见 `net/l2tp/l2tp_ip.c`。

```
sendto() → mytp_ops.sendmsg = inet_sendmsg → mytp_prot.sendmsg = 你的 mytp_sendmsg
                                  └─ 没有端口时先调 mytp_prot.get_port
```

---

## 第 1 步　端口

**做什么**：`get_port`、`unhash`、`bind`。端口表是一个哈希表加自旋锁。

**为什么**：收包时靠端口找 socket，所以同一个网络命名空间里，一个（地址，端口）只能有一个主人。

**动手**：`TODO(1)`。

- `get_port(sk, snum)`：`snum` 为 0 时自己挑一个空的。查重要比较网络命名空间（`sock_net(sk)`）和地址（任意地址 0 和任何地址冲突）。成功时设 `inet_sk(sk)->inet_num`。
- 软中断也要查这张表，进程上下文里用 `spin_lock_bh()`。
- `bind`：检查长度和地址族；非零地址必须是本机的（`inet_addr_type()` 返回 `RTN_LOCAL`），否则 `-EADDRNOTAVAIL`；已经有端口返回 `-EINVAL`。设好 `inet_rcv_saddr`、`inet_saddr`、`inet_sport`，`getsockname()` 就自动对了。

**你应该看到**（起始代码先是失败）：

```
✗ 第 1 步：socket 和 bind：端口不能重复，按网络命名空间分开
bind to port 7000 fails: -95 (mytptool.c line 76, errno: Operation not supported)
```

改对后是 `✓ 第 1 步`。

---

## 第 2 步　发送

**做什么**：`connect` 和 `sendmsg`。

**为什么**：这是发送路径的缩小版：找目的地、查路由、分配 skb、留 headroom、加自己的头、交给 IP。

**动手**：`TODO(2)`。

- 目的地来自 `msg->msg_name`；没有就要求已经 `connect`（`sk_state == TCP_ESTABLISHED`），否则 `-EDESTADDRREQ`。
- `ip_route_output_ports()` 查路由，得到源地址。一个数据报一个包：超过 `dst_mtu()` 返回 `-EMSGSIZE`。
- `sock_alloc_send_skb()`（记在 socket 的发送缓冲区上，会按需睡眠），`skb_reserve()` 留出链路层和 IP 头，`skb_put()`，`memcpy_from_msg()`。
- 校验和：`csum_tcpudp_magic(源, 目的, 长度, IPPROTO_MYTP, csum_partial(头, 长度, 0))`，算之前 `check` 置 0。
- `skb_dst_set()` 后 `ip_queue_xmit(sk, skb, flowi4_to_flowi(&fl4))`。正的返回值用 `net_xmit_errno()` 换算。

**你应该看到**：

```
✓ 第 2 步：发送：线上的头部和校验和正确
```

测试在对端用原始 socket 收下整个 IP 包来检查，和你的接收代码无关。

---

## 第 3 步　接收

**做什么**：`mytp_rcv()`（软中断里由 IP 层调用，`skb->data` 指着你的头）和 `recvmsg`。

**为什么**：网络上来的每个字节都不可信。长度字段可以撒谎，包可以比头还短，头可以在分页数据里。

**动手**：`TODO(3)`。

- `pskb_may_pull()` → 检查 `len`（不小于 8，不大于 `skb->len`）→ `pskb_trim()` 去掉多余的尾巴 → **重新取指针** → 校验和（`skb_checksum()` 能处理分页数据）。
- 按目的端口、目的地址、`dev_net_rcu(skb->dev)` 找 socket，锁里 `sock_hold()`，用完 `sock_put()`。
- `skb_dst_drop()`，`sock_queue_rcv_skb_reason()`：它查接收缓冲区上限、排队、唤醒。返回非零就用 `sk_skb_reason_drop()` 丢掉。其他失败路径用 `kfree_skb_reason()`；没人监听用 `SKB_DROP_REASON_NO_SOCKET`。
- `recvmsg`：`skb_recv_datagram()`（阻塞、非阻塞、`MSG_PEEK` 它都管）、`skb_copy_datagram_msg()`、填源地址、`skb_free_datagram()`。缓冲区小就设 `MSG_TRUNC`。

`poll` 和 `epoll` 不用你写：`datagram_poll` 看接收队列，唤醒来自章节第 6 节说的 `sk_data_ready`。

**你应该看到**：

```
✓ 第 3 步：接收：交给对的 socket，唤醒读者，拒绝坏包
```

---

## 第 4 步　只听对端，收拾干净

**做什么**：`connect` 过的 socket 只收来自对端的数据报；`connect` 到 `AF_UNSPEC`（走 `disconnect`）后恢复。然后确认有流量时关 socket、卸模块都没事。

**为什么**：和 UDP 的语义一致。卸载方面：`proto_ops` 和 `proto` 的 `.owner` 让每个打开的 socket 持有模块引用，所以有 socket 开着时 `rmmod` 会失败；引用没还干净时它会一直失败。

**动手**：`TODO(4)`。

**你应该看到**：

```
✓ 第 4 步：connect 只收对端；有流量时关闭、卸载
```

最后用 debug 内核跑一次（先 `env/build-kernel.sh debug`）：`CONFIG=debug env/lab test ch28/3`。

---

## 做完了？

- 对照 `solution/mytp.c`，再对照 `net/ipv4/udp.c` 里的 `udp_sendmsg()` 和 `__udp4_lib_rcv()`：它们多做了哪些事？（`MSG_MORE`、广播组播、校验和卸载、GRO、ICMP 错误……）

## 想更进一步

- 没人监听时回 ICMP「端口不可达」（`icmp_send()`），让发送方的 `recv()` 得到错误。
- 加序号和确认，做成可靠传输。想一想要加哪些定时器（[第 23 章](../../../ch23_bottom_half/README.md)）、`close()` 时数据没发完怎么办。
- 用 RCU 换掉收包路径上的自旋锁（socket 要设 `SOCK_RCU_FREE`）。

回到：[第 28 章](../../README.md)
