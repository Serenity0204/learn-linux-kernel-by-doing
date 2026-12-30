# Lab 28/1　skb 与 netfilter

> **你会做出**：一个挂在 netfilter 上的模块 `skbfw`：安全地解析每个 IPv4 包，数数，按运行时写入的规则丢包。  
> **难度**：★★★  
> **需要先会**：[第 28 章](../../README.md) 第 4、7 节，[第 07 章](../../../ch07_chardev/README.md) 的 proc 文件，[第 21 章](../../../ch21_mutex_rcu/README.md) 的 RCU

---

## 目标

装上模块、写一条规则，从 `ns1` 发 5 个到 9000 端口的 UDP 包，再 `ping` 两次：

```
# insmod skbfw.ko
# echo "drop udp 9000" > /proc/skbfw
# ...                          (the traffic from ns1)
# cat /proc/skbfw
seen 7
tcp 0
udp 5
icmp 2
other 0
nonlinear 0
dropped 5
rule udp 9000 hits 5
```

全部测试是这样的：

```
✓ 第 1 步：挂上钩子，数到进来的包
✓ 第 2 步：安全地认出协议（包括分页数据）
✓ 第 3 步：运行时改规则，匹配的包丢掉
✓ 第 4 步：有流量时改规则、卸载
```

---

## 准备

这个实验要用 Ubuntu 根文件系统（`vm.conf` 里设好了，为了完整的 `ip netns`）。在仓库根目录，只需做一次：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/make-ubuntu-rootfs.sh
env/lab test ch28/1 1     # fails for now
```

测试在虚拟机里造出两端：`v0`（10.1.0.1）和网络命名空间 `ns1` 里的 `v1`（10.1.0.2），包从 `ns1` 发来。

**你只改 `my/skbfw.c`。** `user/pkt.c` 是给定的发包工具，能造出 IP 选项、后续分片、头部落在分页数据里的包。想手工试：`env/lab shell ch28/1`，进去先敲 `bash`，再照 `test.sh` 里的 `setup` 搭网络。

---

## 第 1 步　挂钩子

**做什么**：在 `init_net` 的 `NF_INET_PRE_ROUTING` 挂一个 IPv4 钩子，每个包把 `seen` 加一，返回 `NF_ACCEPT`。卸载时摘掉。

**为什么**：这是最小的 netfilter 模块。钩子运行在软中断里，不能睡，计数要用原子变量。

**动手**：`TODO(1)`。填一个 `struct nf_hook_ops`（`.hook`、`.pf = NFPROTO_IPV4`、`.hooknum`、`.priority`），用 `nf_register_net_hook()`。钩子函数的原型在 `include/linux/netfilter.h` 的 `nf_hookfn`。

**你应该看到**（起始代码先是失败）：

```
✗ 第 1 步：挂上钩子，数到进来的包
    3 pings came in, 'seen' grew by 0: is the hook registered?
```

改对后是 `✓ 第 1 步`。

---

## 第 2 步　安全地认出协议

**做什么**：按 IP 头的 `protocol` 数 `tcp`、`udp`、`icmp`、`other`；`skb_is_nonlinear()` 的包数进 `nonlinear`；取出 TCP、UDP 的目的端口（下一步用）。

**为什么**：到这个钩子时，IP 层只保证了 **IP 头**在线性部分。传输层头可能还在页里。测试用的大包就是这样：线性部分只有以太网头，IP 层再拉进来 20 字节，UDP 头不在里面。

**动手**：`TODO(2)`。

- `ip_hdr(skb)` 可以直接用；头长用 `ip_hdrlen(skb)`，不要假设是 20（有 IP 选项时更长）。
- 传输层头用 `skb_header_pointer(skb, 偏移, 大小, &缓冲)`，返回 `NULL` 说明包太短，放行。
- 分片包里只有第一片有传输层头。`iph->frag_off & htons(IP_OFFSET)` 非零就不要读端口。

**你应该看到**：

```
✓ 第 2 步：安全地认出协议（包括分页数据）
```

这一步查不出你有没有读错位置，下一步会。

---

## 第 3 步　规则

**做什么**：支持写 `/proc/skbfw`：`drop tcp 端口`、`drop udp 端口`、`drop icmp`、`flush`；别的内容返回 `-EINVAL`。匹配的包返回 `NF_DROP`，`dropped` 加一；读 `/proc/skbfw` 时每条规则一行 `rule udp 9000 hits 22`（`drop icmp` 的端口印 0）。

**为什么**：规则由进程写、由软中断读，正是 RCU 的场景：读者不加锁，写者之间用 mutex。

**动手**：`TODO(3)`。链表用 `list_add_tail_rcu()`、`list_del_rcu()`、`kfree_rcu()`；钩子里用 `list_for_each_entry_rcu()`（netfilter 调用钩子时已经在 `rcu_read_lock()` 里）。解析命令可以用 `sscanf()` 和 `sysfs_streq()`。只返回 `NF_DROP`，**不要自己释放 skb**。

**你应该看到**：

```
✓ 第 3 步：运行时改规则，匹配的包丢掉
```

<details><summary>提示：「headers in paged data: sent 4 to port 9000, expected 0 to arrive, got 1」</summary>

你直接从 `skb->data` 加偏移去读了。那块内存里是别的包留下的旧内容，所以大部分时候「碰巧对」。

</details>

---

## 第 4 步　卸载要干净

**做什么**：有流量时不停改规则、最后 `rmmod`，都要没事。

**为什么**：`rmmod` 时别的 CPU 可能正在执行你的钩子、拿着规则指针。顺序应当是：先去掉 proc 文件（不再有写者），摘钩子（`nf_unregister_net_hook()` 返回时，钩子可能还在别的 CPU 上跑），**等正在跑的钩子结束**，最后释放规则。

**动手**：`TODO(4)`。摘钩子后调 `synchronize_net()`。

**你应该看到**：

```
✓ 第 4 步：有流量时改规则、卸载
```

测试查不出少了 `synchronize_net()`：规则是用 `kfree_rcu()` 释放的，它本身会等宽限期，卸载模块的代码时内核也会等。显式等一次，是让顺序一眼看清；哪天改成 `kfree()`，少了它就是释放后使用。再用 debug 内核跑一次（先 `env/build-kernel.sh debug`）：`CONFIG=debug env/lab test ch28/1`。

---

## 做完了？

- 对照 `solution/skbfw.c`。
- 打开跟踪点 `skb:kfree_skb`，看你丢的包的 `reason` 和 `location`。

## 想更进一步

- 用 `skb_linearize()` 也能读对，但每个大包都多一次大拷贝。量一量两种写法在大流量下的差别（测试分不出它们）。
- 改成每个网络命名空间一套规则：`register_pernet_subsys()`。
- 用 nftables 写出同样的规则（虚拟机里没有 `nft`，要自己加进根文件系统）。

回到：[第 28 章](../../README.md)
