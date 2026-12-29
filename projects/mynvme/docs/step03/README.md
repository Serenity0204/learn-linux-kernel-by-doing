# mynvme 第 3 步　doorbell 与第一个命令

> **你会做出**：一对能真正干活的队列。驱动把命令放进内存、敲门铃、轮询到完成项；向 debugfs 写一行，就能看到控制器的回答。

上一步：[第 2 步](../step02/README.md)。相关背景：[第 11 章](../../../../steps/ch11_pci_dma/README.md)第 9 节（队列与门铃）、[第 22 章](../../../../steps/ch22_interrupts/README.md)（这一步用轮询代替中断，第 6 步再换回来）。

---

## 背景

### 两个环

NVMe 不往寄存器里塞命令。命令写在**主内存**的环形队列上：

- **SQ**（Submission Queue）：我们放命令，设备取。每项 64 字节。
- **CQ**（Completion Queue）：设备放结果，我们取。每项 16 字节。

环有两个下标：**tail** 由往里放的人推进，**head** 由往外取的人推进。设备看不到我们内存里的变量，所以要靠 **doorbell** 寄存器告诉它：“SQ 的 tail 现在是 3”“CQ 我读到 3 了”。

![一条命令走六步](images/rings.svg)

doorbell 从 BAR0 的 `0x1000` 开始，交替排列：SQ0 tail、CQ0 head、SQ1 tail、CQ1 head……第 `qid` 对的地址是

```
SQ tail: 0x1000 + (2 * qid)     * (4 << DSTRD)
CQ head: 0x1000 + (2 * qid + 1) * (4 << DSTRD)
```

QEMU 的 `DSTRD` 是 0，admin 队列（qid 0）就是 `0x1000` 和 `0x1004`。第 2 步的 `queue_alloc` 已经算好了。

CQ 的 head 门铃不能省：设备靠它知道哪些格子可以重新使用。不敲它，CQ 迟早“满”。

### 命令和完成项长什么样

内核的 `<linux/nvme.h>` 已经定义好了。命令用 `struct nvme_command` 里的 `common` 视图，这一步只填三个字段：

```c
cmd.common.opcode     /* 做什么 */
cmd.common.command_id /* 我们自己编的号，完成项原样带回 */
cmd.common.cdw10      /* 第 10 个双字：这条命令的参数 */
```

完成项（有删节）：

```c
struct nvme_completion {
	union nvme_result { /* ... */ __le32 u32; } result;
	__le16	sq_head;
	__le16	sq_id;
	__u16	command_id;	/* of the command which completed */
	__le16	status;		/* did the command fail, and if so, why? */
};
```

`status` 的 bit 0 是 **phase**，其余 15 位才是结果：右移 1 位后，0 表示成功，低 8 位是状态码，bit 8–10 是状态类型，`0x4000` 是 DNR（不要重试）。

多字节字段是小端的：往命令里填用 `cpu_to_le32()`，从完成项里读用 `le32_to_cpu()`。`command_id` 原样传递，不转换。

### phase：新结果的记号

CQ 没有“设备的 tail”寄存器可读。办法是：设备每写一项，带一个 phase 位；绕环一圈就把这个位取反。

![phase 位绕两圈](images/phase.svg)

所以读之前要清零 CQ、期待值设为 1，每次 head 绕回 0 时把期待值取反。

### 两处顺序

**提交**：先写好 64 字节命令，再写 doorbell。arm64 的 `writel()` 在写寄存器前自带 `dma_wmb()`，不用另加屏障；`writel_relaxed()` 就没有。

**收取**：先看 phase，**确认是新的之后** `dma_rmb()`，再读其他字段。否则 CPU 可能提前读到 `result`，拿到设备还没写完时的旧内容，而 phase 检查却通过了。arm64 的内存模型允许这种重排，所以少了屏障的代码是错的，即使它在模拟器上一直通过测试；在某块具体的硬件上多久出一次问题，我们没有测过。

### 第一条命令选什么

Get Features 的 “Number of Queues”（opcode `0x0a`，`cdw10 = 0x07`）。它不需要数据缓冲区，答案直接在完成项的 `result` 里：低 16 位是可用的 I/O SQ 数减 1，高 16 位是 CQ 数减 1。虚拟机配置了 4 对，所以应该得到 `0x00030003`。第 4 步的 Identify 要带 4 KiB 缓冲区，放到那时。

---

## 动手

改 `TODO(3)`：`queue.c` 三个函数、`admin.c` 一个、`pci.c` 一行。

**1. `mynvme_queue_init()`**：`sq_tail`、`cq_head`、`next_cid` 归零，`phase = 1`，`dead = false`，CQ 整个清零。第 8 步重置控制器后会再调用它，所以“清零”不能依赖“刚分配的内存本来是 0”。

**2. `mynvme_submit()`**：拿 `q->lock`（`spin_lock_irqsave`，第 6 步起会有别的上下文调用），把命令复制到 `sq[sq_tail]`，tail 加 1 并回绕，`mynvme_ring_sq(q, q->sq_tail)`。

**3. `mynvme_poll_cqe()`**：没有新项返回 `false`。有：`dma_rmb()`，把整项复制给调用者，head 加 1（回绕时翻转 phase），`mynvme_ring_cq(q, q->cq_head)`，返回 `true`。读 `status` 要用 `READ_ONCE()`：这块内存会被设备改，编译器不能假设它不变。

**4. `mynvme_admin_sync()`**：返回 `0`、负的 errno，或正的 NVMe 状态码。

- `mutex_lock(&ctrl->admin_lock)`：一次只处理一条，队列不会满。
- 队列已经 `dead` 就直接返回 `-EIO`。
- 给 `command_id` 编号，提交。
- 包含 `<linux/iopoll.h>`，用 `read_poll_timeout(mynvme_poll_cqe, found, found, 50, 5 * USEC_PER_SEC, false, q, &cqe)` 等待。
- 检查 `cqe.command_id` 是不是刚发的那个。
- 超时或编号不对：这个队列不能再信了。置 `dead`，并 **disable 控制器**；万一停用也失败，再用 `pci_clear_master()` 掐断 DMA。

最后一条是重点。超时只表示“我不等了”，设备可能还拿着这条命令。以后的命令带数据缓冲区时，你一旦返回、释放缓冲区，它迟到的 DMA 就会写进别人的内存。停掉控制器，这件事才不可能发生。第 8 步再做完整的恢复。

**5. `pci.c`**：`probe` 里加 `pci_intx(pdev, 0)`，`remove` **和 `probe` 的错误路径**里恢复为 1（`pci_intx()` 不是托管的，devres 不会替你恢复）。没启用 MSI-X 时，设备用传统的 INTx 线发中断，这条线可能和别的设备共用。我们只轮询，就不要让它拉这条线。

<details><summary>提示：第一条命令就“成功”但 result 是 0</summary>

`phase` 初值是 0，而清零的 CQ 项的 phase 位也是 0，于是空格子被当成了结果。它的 `command_id`、`status`、`result` 全是 0，正好像一次成功。如果设备比你快，你读到的就不是空格子，表现就变成超时。
</details>

---

## 测试

```bash
./env/project test mynvme 3
```

给定的 debugfs 文件 `admin_cmd` 接受 `"opcode cdw10 [次数]"`，只放行 `0x0a 7` 和一个不存在的 `0x7f`：别的命令需要数据缓冲区，不给地址会让设备往地址 0 写。连发时，只要有一次失败或结果和第一次不同就停下，`ok` 是成功的次数。

测试会：发 1 次；连发 100 次（32 项的环绕 3 圈）；发 `0x7f` 看错误状态，再确认队列照常工作；最后 `inject=nodb`（SQ 门铃丢失），要求超时、控制器被停用、之后的命令立刻失败。

---

## 你应该看到

只做完第 2 步时：

```
✗ 第 3 步：admin 队列：发命令、收完成
sh: write error: Operation not supported
    写 admin_cmd（0x0a 7）失败
```

写对之后（这一行日志来自 `inject=nodb`）：

```
[   17.617346] mynvme 0000:00:05.0: admin command 0xa (cid 0) timed out
✓ 第 3 步：admin 队列：发命令、收完成
```

在 `./env/project shell mynvme 3` 里自己发：

```
# insmod mynvme.ko
# cd /sys/kernel/debug/mynvme/0000:00:05.0
# echo '0x0a 7' > admin_cmd; cat admin_cmd
status=0x0 result=0x30003 ok=1
# echo '0x0a 7 100' > admin_cmd; cat admin_cmd
status=0x0 result=0x30003 ok=100
# echo '0x7f 0' > admin_cmd; cat admin_cmd
status=0x4001 result=0x0 ok=0
```

`0x4001` = DNR（`0x4000`）+ Invalid Command Opcode（`0x01`）：控制器说“我不认识这个命令，重试也没用”。注意写文件本身成功了：命令走完了一圈，只是结果是失败。

想看设备那一侧，让 QEMU 打印 trace：

```bash
QEMU_EXTRA='-trace pci_nvme_mmio_doorbell* -trace pci_nvme_admin_cmd -trace pci_nvme_enqueue_req_completion*' \
    ./env/project shell mynvme 3
```

发一条 `0x0a 7`，可以看到上图的几步依次发生：

```
pci_nvme_mmio_doorbell_sq sqid 0 new_tail 1
pci_nvme_admin_cmd cid 0 sqid 0 opc 0xa opname 'NVME_ADM_CMD_GET_FEATURES'
pci_nvme_enqueue_req_completion cid 0 cqid 0 dw0 0x30003 dw1 0x0 status 0x0
pci_nvme_mmio_doorbell_cq cqid 0 new_head 1
```

---

## 出错了怎么查

下表的现象，是把正确代码逐个改坏后在虚拟机里实际跑出来的：

| 改坏了什么 | 现象 |
|---|---|
| 漏掉 `pci_set_master()` | `CSTS` 仍是 1，但第一条命令就超时（cid 0）：设备无法对内存做 DMA |
| 不敲 CQ 门铃 | 前 31 条正常，第 32 条超时：`admin command 0xa (cid 31) timed out` |
| `phase` 初值写成 0 | 这次运行里是第一条超时；见上面的提示，也可能是假的“成功、result=0” |
| 绕圈时不翻转 `phase` | 第 33 条读到上一圈的旧项：`completion for cid 0, expected 32` |

排查顺序：`cat info` 看 `cc`、`csts`（超时后是 0，因为驱动停用了它）；看日志里超时的 **cid**，它直接告诉你是第几条出的事，31、32 这种数字指向环的回绕；最后开 QEMU trace，看门铃到没到、设备回没回。没有 `new_tail` 是提交的问题；有完成项而驱动超时，是收取的问题。

---

## 对照内核源码

`drivers/nvme/host/pci.c`：`nvme_sq_copy_cmd()`、`nvme_cqe_pending()`、`nvme_poll_cq()`、`nvme_handle_cqe()`。你会发现它一次读走所有新完成项之后才敲一次 CQ 门铃；我们每项敲一次，简单但多了 MMIO 写。命令的超时处理在 `nvme_timeout()`，它要先尝试取消命令，再决定是否重置控制器，这是第 8 步的内容。

## 想一想

<details><summary>为什么用 phase 位，而不是让驱动读一个“CQ tail”寄存器？</summary>

读 MMIO 寄存器要等设备回应，很慢，而且每次收完成项都要读。phase 位随完成项一起用 DMA 写进主内存，驱动只读内存就知道有没有新结果。
</details>

<details><summary>现在的 `submit` 不检查 SQ 是否满，为什么没问题？什么时候会出问题？</summary>

`admin_lock` 保证同时只有一条命令在路上。一旦允许多条并发（第 6 步的 I/O 队列），就必须有人限制在途数量不超过 `depth - 1`。到时由 blk-mq 的 tag 来做。
</details>

<details><summary>超时后为什么要停控制器，而不是只返回错误？</summary>

返回错误后调用者会释放或复用缓冲区。设备并不知道你放弃了，仍可能在以后写它。在不能取消这条命令时，停用控制器能让它放弃手里所有的命令；清掉 bus master 则是在总线这一侧拦住它。
</details>

下一步：[第 4 步](../step04/README.md) Identify。
