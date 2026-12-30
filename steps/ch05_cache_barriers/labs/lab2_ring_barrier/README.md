# Lab 05/2　无锁环形队列少了屏障

> **你会做出**：一个单生产者单消费者的无锁环，用 KCSAN 找到它缺的内存屏障，再用内核内存模型证明修法。  
> **难度**：★★★☆☆  
> **需要先会**：编模块；读过[本章](../../README.md)第 7 到 9 节。

## 目标

模块 `lkdring` 起两个内核线程，一个往环里放消息，一个取。每条消息带序号，取的一方核对。现在的代码**跑几百万条也不出一条错**，可它是错的。修好后：

```text
lkdring: 744044 messages sent, 744039 received, 0 bad
✓ 第 1 步：消息写完，才公布新的 head
✓ 第 2 步：消息读完，才归还槽位
✓ 第 3 步：看到新的 head，才读消息
```

为什么不出错：本书的虚拟机是 QEMU 在 x86 上模拟 ARM64（TCG），实际的内存顺序由 x86 主机决定，弱顺序表现不出来。`0 bad` 在这里什么也证明不了，要靠工具。

## 准备

需要带 KCSAN 的内核。做过 lab 20/3 的可选部分就已经有了；否则要编一次（本书环境只给 2 个编译任务时约 18 分钟，占 1.7 GB 磁盘）。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh kcsan
env/lab test ch05/2          # 第一次运行会把 starter/ 复制到 my/
```

这个 lab 目录里的 `config` 文件让 `env/lab` 自动用 `kcsan` 内核。你只改 `my/ring.c`。`harness.c` 起线程、核对消息，不用改。

`env/lab test ch05/2` 通常一分钟左右：虚拟机里模块一轮跑 3 秒，最多 10 轮。分轮是因为 KCSAN 对同一对函数 3 秒内只报一次，而本环的两处问题都发生在 `ring_push()` 和 `ring_pop()` 之间，只跑一轮常常只看到其中一处。

**KCSAN 怎样抓缺屏障**：普通的 KCSAN 抓「两个 CPU 同时碰一个地址」。打开弱内存模式（`CONFIG_KCSAN_WEAK_MEMORY`）后，它还会挑一些**普通访问**，假装它被推迟到本函数后面的操作之后，再看这时别的 CPU 会不会正好碰同一地址。碰到了，说明中间缺一个挡住它的屏障（`Documentation/dev-tools/kcsan.rst`，Modeling Weak Memory）。它模拟的是「推迟」，不需要硬件真的重排，所以在模拟器里也有效。

测试脚本除了看报告，还会反汇编 `ring.o` 检查有没有相应的指令。原因：KCSAN 靠抽样，可能漏；有一类错它根本看不见（第 3 步）。

## 第 1 步　先写消息，再公布 head

**做什么**：保证消费者看到新的 `head` 时，槽位里的消息已经完整。

**为什么**：`ring_push()` 先写 `m->seq`、`m->check`，再写 `head`。两处写的地址不同，ARM64 允许别人先看到后一个。

**动手**：`ring.c` 的 `TODO(1)`。先跑一遍，读报告：

**你应该看到**（修之前）：

```text
✗ 第 1 步：消息写完，才公布新的 head
    KCSAN 报告（节选）：
      BUG: KCSAN: data-race in ring_pop [lkdring] / ring_push [lkdring]
      read to 0xffff000002527100 of 8 bytes by task 72 on cpu 1:
       ring_pop+0x78/0xf8 [lkdring]
      write (reordered) to 0xffff000002527100 of 8 bytes by task 73 on cpu 0:
       ring_push+0x8c/0xd8 [lkdring]
        +-> reordered to: ring_push+0xb8/0xd8 [lkdring]
    ring_push() 的目标代码里没有能挡住这两次写的屏障指令
```

读法：CPU0 的一个写（`ring_push+0x8c`），如果推迟到 `+0xb8`（已经过了写 `head`），就会和 CPU1 在 `ring_pop` 里对同一地址的读撞上。完整日志在脚本最后打印的 `kcsan.log` 里。想知道偏移对应哪一行，用 `$LKD_WORK/linux/scripts/faddr2line` 加构建目录里的 `lkdring.ko`。

修好后第 1 步变 `✓`（`env/lab test ch05/2 1`）。

<details><summary>提示</summary>

要的是「之前的访问不能拖到这次写之后」。本章第 8 节的表里哪一个是这个意思？
</details>

## 第 2 步　先读消息，再归还槽位

**做什么**：保证生产者看到新的 `tail` 时，消费者已经读完那个槽位。

**为什么**：`ring_pop()` 读消息，然后写 `tail`。如果写 `tail` 先被看到，生产者会覆盖正在读的槽位。这次要挡的是「读」和后面的「写」。

**动手**：`TODO(2)`。

**你应该看到**（只修了第 1 步时）：

```text
✓ 第 1 步：消息写完，才公布新的 head
✗ 第 2 步：消息读完，才归还槽位
    KCSAN 报告（节选）：
      BUG: KCSAN: data-race in ring_pop [lkdring] / ring_push [lkdring]
      write to 0xffff00000222a348 of 8 bytes by task 73 on cpu 0:
       ring_push+0x94/0xd8 [lkdring]
      read (reordered) to 0xffff00000222a348 of 8 bytes by task 72 on cpu 1:
       ring_pop+0x90/0xf8 [lkdring]
        +-> reordered to: ring_pop+0xb8/0xf8 [lkdring]
    ring_pop() 写 tail 之前没有 release（smp_rmb() 不算：它只保证读与读的顺序）
```

这次是「read (reordered)」：读被推迟到了写 `tail` 之后。

**当心一个假的修法**：在写 `tail` 前放 `smp_rmb()`，本书试过，KCSAN 不再报告。在 arm64 上它生成 `dmb ishld`，碰巧也能挡住「读、后写」；但内核 API 只承诺 `smp_rmb()` 管读与读。（这一点在内核源码里没有注释说明；本书用 herdtools7 自带的、Arm 维护的 AArch64 内存模型跑过「读；`dmb ishld`；写」的 LB 测试，坏结果是 `Never`。）工具没意见不等于代码对，下面的 litmus 会说明这一点。

生产者那边为什么不用改：它读 `tail` 后，只在 `if` 里面**写**槽位，这是控制依赖（本章第 9 节）。

## 第 3 步　看到新的 head，才读消息

**做什么**：保证消费者读槽位发生在读 `head` 之后。

**为什么**：第 1 步的 release 只是一对里的一半。消费者的两次读（`head`、消息）之间没有依赖，ARM64 可以先读消息，读到旧的。

**动手**：`TODO(3)`。

**KCSAN 在这里帮不上忙**：它只模拟把访问往后推，不模拟把读提前（kcsan.rst 原话的意思是运行时没法「prefetch」）。所以缺 acquire 时没有任何报告，只能靠读代码和内存模型。测试靠反汇编判断，它只看有没有 `ldar` 或读屏障指令，不看位置对不对。

**你应该看到**（修了前两步时）：

```text
✓ 第 1 步：消息写完，才公布新的 head
✓ 第 2 步：消息读完，才归还槽位
✗ 第 3 步：看到新的 head，才读消息
    ring_pop() 里读 head 之后没有 acquire 或读屏障（KCSAN 查不出这一种，见 README）
```

三步都修好后就是「目标」里的输出。

## 做完了？

- [ ] 三步都打印 `✓`。
- [ ] 能说出每个屏障和哪一个配对。
- [ ] 能解释为什么第 3 步 KCSAN 不报。

## 想更进一步

**用内存模型证明。** `litmus/` 里把这个环缩成了几个几行的测试。`herd7` 穷举内核内存模型允许的所有执行。它要从源码装（Ubuntu 24.04 上本书试过，编译几分钟）：

```bash
sudo apt-get install ocaml-nox ocaml-dune menhir libmenhir-ocaml-dev libzarith-ocaml-dev ocaml-findlib
git clone --depth 1 -b 7.58 https://github.com/herd/herdtools7
cd herdtools7 && make && H=$PWD
export PATH=$H/_build/install/default/bin:$PATH
```

在内核源码的 `tools/memory-model/` 里运行，`$LAB` 是这个 lab 目录的绝对路径：

```bash
for f in $LAB/litmus/*.litmus; do
	herd7 -set-libdir $H/herd/libdir -conf linux-kernel.cfg $f | grep Observation
done
```

```text
Observation ring-free-release Never 0 2
Observation ring-free-rmb Sometimes 1 2
Observation ring-publish-no-barrier Sometimes 1 3
Observation ring-publish-release-acquire Never 0 3
Observation ring-publish-release-only Sometimes 1 3
```

三条结论都在这里：只有 release 没有 acquire 不够（`release-only` 还是 `Sometimes`）；`smp_rmb()` 不能代替归还时的 release（`free-rmb` 是 `Sometimes`）。

**关掉弱内存模式。** 在 `vmtest.sh` 里加一行 `echo 0 > /sys/module/kcsan/parameters/weak_memory`，对没修的代码再跑：本书试过，一条关于环的报告都没有。测完记得删掉。

**其他**：把 `RING_SLOTS` 改成 2 或 1024，报告出现的快慢有变化吗？有 ARM64 真机（树莓派等）时，把这个环移植成用户态程序跑一下，看看 `bad` 是不是 0（本书未在 ARM64 硬件上验证）。

回到：[第 05 章](../../README.md)
