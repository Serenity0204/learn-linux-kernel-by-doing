# Lab 24/2　写一个分配追踪器

> **你会做出**：模块 `ktrace.ko`。登记一个进程，它分配了多少内存、还了多少、哪些没还、在哪分配的，全都列出来。  
> **难度**：★★★  
> **需要先会**：[第 24 章](../../README.md) 第 7、8 节；[第 12 章](../../../ch12_buddy/README.md)；[第 20 章](../../../ch20_spinlock/README.md)

---

## 目标

`victim.ko` 每跑一轮分配 6 次、释放 4 次，故意漏两个。你的模块要把账算准：

```
pid 65 allocs 6 bytes 912 frees 4 live 2 live_bytes 356
missed 0
```

```
pid 65 size 100 from one_round+0x3c/0x138 [victim]
pid 65 size 256 from one_round+0x78/0x138 [victim]
```

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch24/2          # 全部
env/lab test ch24/2 2        # 到第 2 步
env/lab shell ch24/2         # 进虚拟机手动玩
```

只改 `my/ktrace.c` 和 `my/ktrace_trace.h`。`victim.c` 和 `user/run.c` 不用改，但先读一遍：`run one 3` 表示登记自己、让 victim 跑 3 轮、停止登记，并打印自己的 PID。

接口约定（测试按它检查）：

| 文件 | 内容 |
|---|---|
| 写 `/proc/ktrace` | `add PID`、`stop PID`（停止计新分配）、`del PID`（删掉并忘记它的对象） |
| 读 `/proc/ktrace` | 每个进程一行，最后一行 `missed N` |
| 读 `/proc/ktrace_leaks` | 每个未释放对象一行 |

动手前想好一条规矩：**探针处理函数里不能睡眠，也不要分配内存**（你正在探分配函数）。所以表是静态数组，用 raw 自旋锁关中断保护。

---

## 第 1 步　登记进程

**做什么**：实现写 `/proc/ktrace` 的三个命令。

**为什么**：系统里每秒有大量分配，只记关心的进程。

**动手**：`sscanf` 解析，在 `procs[]` 里找或占一个槽。重复 `add` 返回 `-EEXIST`，不认识的 PID 返回 `-ESRCH`，槽满返回 `-ENOSPC`。`find_proc(0)` 找到的就是空槽。

**你应该看到**：

```
✓ 第 1 步：登记进程
```

---

## 第 2 步　看见分配

**做什么**：用 kretprobe 统计被登记进程的分配次数和请求字节数。

**为什么**：大小在函数**入口**的参数里，地址在**返回值**里，只有 kretprobe 两头都能拿到。`kmalloc()` 本身是内联函数，没有符号可探：编译期大小不定时调 `__kmalloc_noprof(size, flags)`，大小是常量时调 `__kmalloc_cache_noprof(cache, flags, size)`。先确认它们在 `/proc/kallsyms` 里。

**动手**：`entry_handler` 里用 `regs_get_kernel_argument(regs, n)` 取参数，存进 `ri->data`（记得设 `data_size`）；不关心的进程返回 1，这次就不会调返回处理函数。返回处理函数用 `regs_return_value()`，调用者用 `get_kretprobe_retaddr(ri)`。注意中断里的 `current` 只是路过的进程，用 `in_task()` 挡掉。

**你应该看到**：

```
✓ 第 2 步：kretprobe：次数和字节数
```

<details><summary>提示</summary>

只探了一个函数时，数字会是 `allocs 20` 之类。两个 `struct kretprobe` 可以共用返回处理函数，用 `register_kretprobes()` 一次注册。
</details>

---

## 第 3 步　看见释放

**做什么**：探 `kfree()`，更新 `frees`、`live`、`live_bytes`。

**为什么**：`kfree()` 只给地址，大小得靠第 2 步记下的“地址 → 记录”对照表。分配者和释放者可以是不同进程，所以释放时按地址找，不看 `current`。

**动手**：普通的 `struct kprobe`，`pre_handler` 就够。在 `records[]` 里占一项并挂进 `live_objects`（[第 02 章](../../../ch02_toolbox/README.md)的哈希表）。表满时计数到 `dropped`。如果新分配的地址已经在表里，说明上一次释放没经过 `kfree()`（比如 `kfree_rcu`、`kmem_cache_free`），先把旧记录销掉。

**你应该看到**：

```
✓ 第 3 步：kfree：谁还活着
```

---

## 第 4 步　列出漏掉的对象

**做什么**：新增 `/proc/ktrace_leaks`。

**为什么**：数字只说明有泄漏，调用者地址才能指出改哪里。几百行超过一页，`single_open` 不合适，要用带迭代器的 seq_file。

**动手**：实现 `start/next/stop/show`，用 `proc_create_seq()`。位置 `*pos` 可以就是数组下标。`start` 里加锁，`stop` 里解锁；`%pS` 打印调用者。

**你应该看到**：

```
✓ 第 4 步：列出没有释放的对象
```

<details><summary>提示</summary>

输出超过缓冲区时，seq_file 会 `stop` 之后再从同一个 `*pos` 调 `start`。`next` 必须让 `*pos` 前进。
</details>

---

## 第 5 步　自己的 tracepoint

**做什么**：每记一次分配，触发事件 `ktrace:ktrace_alloc`，字段 `pid`、`ptr`、`size`、`caller`。

**为什么**：统计只有总数。有了事件，可以看时间线、按字段过滤、用触发器，别人写的工具也能读。

**动手**：在 `ktrace_trace.h` 写 `TRACE_EVENT`，照着第 7 节和 `demo/oopsdemo_trace.h`。在**一个** `.c` 里定义 `CREATE_TRACE_POINTS` 后包含。在锁外面调用它。

**你应该看到**：

```
✓ 第 5 步：自己的 tracepoint
```

虚拟机里过滤 `size == 100` 后的样子：

```
run-65      [000] d..2.     1.465740: ktrace_alloc: pid=65 ptr=000000003896dbf3 size=100 caller=one_round+0x3c/0x138 [victim]
```

---

## 第 6 步　不撒谎，拔得掉

**做什么**：输出 `missed N`，把所有没记上的都算进去；模块在高负载下能随时卸载。

**为什么**：kretprobe 同时在途的调用数受 `maxactive` 限制，超了就悄悄漏掉。追踪器不报告漏数，你会把“没记到”当成“没发生”。卸载时顺序错了，处理函数还在跑，代码或数据已经没了。

**动手**：`missed` = 你自己的 `dropped` + 每个 kretprobe 的 `nmissed` 和 `kp.nmissed` + kprobe 的 `nmissed`。`ktrace_exit()` 里先删 proc 文件，再注销探针，最后 `tracepoint_synchronize_unregister()`。想想为什么是这个顺序。模块参数 `maxactive` 要传给两个 kretprobe。

**你应该看到**：

```
✓ 第 6 步：漏掉的要报告，压力下能卸载
```

测试用 `maxactive=1` 跑两个并发进程。漏不漏看运气，所以它只要求“记到的 + missed ≥ 实际次数”。

---

## 做完了？

回答自己：为什么 `run.c` 要 `mlockall()`？（去掉它，重新编译跑一次，开着 `ktrace_alloc` 事件，看多了哪些调用者。在本书虚拟机里，程序放在 9p 共享目录上，缺页会以它的名义分配内存。）

## 想更进一步

- 用 `fprobe` 改写分配探针，比较代码。
- 加上 `__kmalloc_node_noprof`、`kmem_cache_alloc_noprof`/`kmem_cache_free`。
- 对比内核自带的 `kmemleak` 和 `memory allocation profiling`：它们各能回答什么？

回到：[第 24 章](../../README.md)
