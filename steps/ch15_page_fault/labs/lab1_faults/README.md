# Lab 15/1　数缺页、观察写时复制

> **你会做出**：一个小工具 `faults`，数自己的缺页次数、读自己的页帧号，外加一个用 kprobe 事件追踪缺页函数的脚本。  
> **难度**：★★☆  
> **需要先会**：[第 15 章](../../README.md)、[Lab 14/1](../../../ch14_vma_mmap/labs/lab1_vmalist/README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：匿名内存：读、写、再写各缺页几次
✓ 第 2 步：pagemap：读出来的是同一张零页
✓ 第 3 步：文件映射：major、fault-around、私有与共享
✓ 第 4 步：fork 之后第一次写：页号变了谁的
✓ 第 5 步：用 kprobe 事件看是哪个函数处理的
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch15/1 1     # fails for now
```

**你改 `my/user/faults.c`（第 1～4 步）和 `my/trace.sh`（第 5 步）**，都是用户态代码。想手工运行：`env/lab shell ch15/1`，然后 `./user/faults anon`。

起始代码给了 `map_anon()`、`read_pages()`、`write_pages()`、打印差值的 `report()`，以及进程间排队用的 `tell()`、`wait_for()`。每一步动手之前，**先在纸上写下你猜的数字**，再看实测。

---

## 第 1 步　数缺页

**做什么**：让 `faults_now()` 返回本进程到现在的 minor 和 major 缺页次数。

**为什么**：之后每个实验都是“做一件事，看计数涨了多少”。

**动手**：`TODO(1)`。查 `man 2 getrusage`。

**你应该看到**：起始代码是

```
✗ 第 1 步：匿名内存：读、写、再写各缺页几次
    read_min: expected 256..260, got '0'
```

改对后是 `✓ 第 1 步：匿名内存：读、写、再写各缺页几次`。手工运行：

```
read_min=256
read_maj=0
write_min=256
write_maj=0
again_min=0
again_maj=0
```

读一遍缺 256 次，写一遍又缺 256 次：读时只接上了零页。

---

## 第 2 步　看页帧号

**做什么**：让 `pfn_of()` 返回一个虚拟地址背后的页帧号，没有映射返回 0。

**为什么**：缺页次数只说明“出过事”，页帧号说明换了哪张纸。

**动手**：`TODO(2)`。`/proc/self/pagemap` 每个虚拟页占 8 字节；bit 63 表示在内存里，bit 0～54 是 PFN（只有 root 读得到，虚拟机里就是 root）。用 `pread()`。格式见内核文档 `Documentation/admin-guide/mm/pagemap.rst`。

**你应该看到**：`✓ 第 2 步：pagemap：读出来的是同一张零页`，手工运行（`faults zero`，页号每次不同）：

```
untouched_pfn=0
read_distinct=1
zero_pfn=0x411b4
other_mapping_pfn=0x411b4
write_distinct=64
still_zero_pfn=0x411b4
```

64 个读过的虚拟页、外加另一段映射，全指着同一个页帧；写完各不相同。

---

## 第 3 步　文件映射

**做什么**：实现两个实验。

`do_major(path)`：用 `make_file()` 建 64 页的文件；用 `posix_fadvise(..., POSIX_FADV_DONTNEED)` 让内核丢掉缓存；私有只读映射并逐页读，`report("cold", ...)`；解除后再映射读一遍，`report("warm", ...)`。

`do_file(path)`：

1. 只读映射并读 64 页，`report("read", ...)`，记下第一页的 PFN。
2. 另做一个可写的**私有**映射。读第一页后打印 `private_read_same=`（PFN 和刚才相同为 1）；写入 `'P'` 后打印 `private_write_same=`；用 `pread()` 读文件第一个字节，打印 `file_after_private=`。
3. 做一个**共享**映射，写入 `'S'`，打印 `shared_write_same=`、`file_after_shared=`、私有映射里现在看到的 `private_still=`。

**为什么**：这是 `do_read_fault`、`do_cow_fault`、`do_shared_fault` 三条路的现场。

**动手**：`TODO(3)`。测试让 `major` 用 `/mnt`（9p 文件系统，虚拟机里这样挂载时没有预读），`file` 用 `/tmp`（tmpfs），并且改一次 `/sys/kernel/debug/fault_around_bytes` 作对比。

**你应该看到**：`✓ 第 3 步：文件映射：major、fault-around、私有与共享`，两个命令的输出：

```
cold_min=0
cold_maj=64
warm_min=5
warm_maj=0
```

```
read_min=5
read_maj=0
private_read_same=1
private_write_same=0
file_after_private=A
shared_write_same=1
file_after_shared=S
private_still=P
```

冷读 64 次 major；缓存热了以后只要 5 次 minor（fault-around 一次填最多 16 页）。在虚拟机里把 `fault_around_bytes` 写成 4096 再跑，`read_min` 变回 64 左右。

<details><summary>提示</summary>

数缺页之前先调用一次 `faults_now()`，让测量代码自己的缺页先发生完。`printf` 放在读完计数之后。

</details>

---

## 第 4 步　fork 和写时复制

**做什么**：匿名页写入 `'a'` 后 `fork`。按这个顺序做，每个时刻用 `show(名字, p)` 打印：

1. 子进程刚开始：`child_start`。
2. 父进程写 `'b'`（用 `report("parent_write", ...)` 数缺页），然后 `parent_wrote`。
3. 子进程再看一眼：`child_later`；自己写 `'c'`（`child_write`），然后 `child_wrote`。

**为什么**：猜一猜：父进程写的时候谁换页？子进程后写时还复制吗？

**动手**：`TODO(4)`。两条管道已经有现成的 `tell()`、`wait_for()`，别用 `sleep` 排队。父进程最后 `waitpid`。

**你应该看到**：`✓ 第 4 步：fork 之后第一次写：页号变了谁的`，`faults fork`：

```
before_pfn=0x4808f
before_data=a
child_start_pfn=0x4808f
child_start_data=a
parent_write_min=1
parent_write_maj=0
parent_wrote_pfn=0x40ecb
parent_wrote_data=b
child_later_pfn=0x4808f
child_later_data=a
child_write_min=1
child_write_maj=0
child_wrote_pfn=0x4808f
child_wrote_data=c
```

先写的父进程拿到新页。子进程后写也缺了一次页，但页号没变：引用只剩它自己，内核直接放开写权限。

---

## 第 5 步　是哪个函数处理的

**做什么**：在 `trace.sh` 里给 `do_anonymous_page`、`do_wp_page`、`do_fault` 各建一个 kprobe 事件（组名 `lkd`，事件名同函数名），打开它们，并且只追踪传进来的那个程序。

**为什么**：arm64 没有现成的缺页 tracepoint。kprobe 事件能在几乎任何内核函数上临时造一个。

**动手**：`TODO(5)`。往 `$T/kprobe_events` 追加 `p:组/名字 函数`；`$T/events/组/名字/enable` 写 1；`$T/set_event_pid` 里写 PID 后只记这个进程。麻烦在于要在程序启动**之前**知道它的 PID：可以让一个子 shell 先写下 `$$`，再 `exec` 成目标程序。

`faults work` 在两个标记之间做的事是：读 16 个新匿名页，再写它们；写另外 8 个新页；读 64 页缓存过的文件。先算三个数各是多少。

**你应该看到**：`✓ 第 5 步：用 kprobe 事件看是哪个函数处理的`，脚本输出：

```
do_anonymous_page=24
do_wp_page=16
do_fault=5
```

24 = 读 16 次（零页）加直接写 8 次；写零页的 16 次走 `do_wp_page`。

<details><summary>提示</summary>

`sh -c 'echo $$ > 文件; exec "$@"' sh "$@"`。`exec` 不换 PID。

</details>

---

## 做完了？

- `./env/lab test ch15/1` 五步全过。
- 能解释第 3 步里的 5 为什么不是 4。

## 想更进一步

- 第 5 步再加一个事件：在 `handle_mm_fault` 上打出 `flags`（写法 `flags=$arg3`），看哪些缺页带写标志。
- 第 4 步里 `fork` 之后让子进程先 `exit`，父进程再写。还分新页吗？
- 用 `madvise(MADV_DONTFORK)` 再做一次 `fork`，子进程访问那页会怎样？

回到：[第 15 章](../../README.md)
