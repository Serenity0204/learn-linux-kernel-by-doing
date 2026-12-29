# Lab 16/1　逼内核回收内存，看它先拿走什么

> **你会做出**：一块 zram swap、一个观察回收结果的小工具 `memlab`，和一个回答“是谁在回收”的脚本。  
> **难度**：★★  
> **需要先会**：[Lab 15/1](../../../ch15_page_fault/labs/lab1_faults/README.md)、[第 16 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的（数字每次略有不同）：

```
✓ 第 1 步：用 zram 做一块 swap
✓ 第 2 步：超出限额：换出，再换入，数据不变
    swapped 8369 of 16384 pages; pswpout 24747, pswpin 16398, pgsteal_direct 24794
✓ 第 3 步：先回收谁：冷文件页，热页留下，匿名页另说
    before hot 1024 cold 3072 swapped 0
    file_only hot 1024 cold 1018 swapped 0
    anon_only hot 1024 cold 1018 swapped 2055
✓ 第 4 步：工作集放不下：refault 和 PSI
    limit 48M:
      pass 1 refault 0
      pass 2 refault 0
      pass 3 refault 0
    limit 12M:
      pass 1 refault 0
      pass 2 refault 5110
      pass 3 refault 5100
    memory.pressure: some avg10=0.69 avg60=0.18 avg300=0.04 total=229881
✓ 第 5 步：全局压力：kswapd 与直接回收
    file cache before: 67416 kB, then hog 427 MB
    kswapd_wake 9
    direct_begin 12
    pgsteal_kswapd 8825
    pgsteal_direct 516
```

---

## 准备

这台虚拟机多了一块 64 MiB 的小盘 `/dev/vda`（见 `vm.conf`）。直接读块设备也经过页缓存，所以不用建文件系统就有“文件页”可玩。注意：最后一个打开它的进程关掉时，这些缓存会被丢掉。

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch16/1 1     # fails for now
```

你改的是 `my/` 里的三个文件：`swapon.sh`、`user/memlab.c`、`trace.sh`。

测试用 cgroup v2 给进程设内存上限：建一个目录，写 `memory.max`，再把进程号写进 `cgroup.procs`。这部分 `test.sh` 已经做好，值得读一遍。用 cgroup 的好处是结果只取决于限额，和机器有多少空闲内存无关。

---

## 第 1 步　做一块 swap

**做什么**：在 `swapon.sh` 里把 `/dev/zram0` 设成 128 MiB，并启用为 swap。

**为什么**：匿名页没有对应的文件，没有 swap 就无处可去。zram 是一块“压缩后仍放在内存里”的盘，实验里用它最方便。

**动手**：三条命令。大小写进 `/sys/block/zram0/disksize`，然后是 `mkswap` 和 `swapon`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：用 zram 做一块 swap
    /dev/zram0 is not in /proc/swaps
```

---

## 第 2 步　看着页换出去，再换回来

**做什么**：实现 `count_swapped()`：数一段匿名内存里有多少页此刻在 swap 里。

**为什么**：`memlab swap` 在 32 MiB 的 cgroup 里写 64 MiB，至少一半必须换出。再逐页读一遍并核对内容：数据不能变。

**动手**：读 `/proc/self/pagemap`。每个虚拟页对应 8 字节，哪一位表示“在 swap 里”，查内核文档 `Documentation/admin-guide/mm/pagemap.rst`。

<details><summary>提示</summary>

地址 `a` 的条目在文件偏移 `a / 4096 * 8` 处，用 `pread`。第 63 位是“在内存”，第 62 位是“在 swap”。

</details>

**你应该看到**：`swapped` 约 8300 页。`pswpout` 比它大得多，因为校验时一边换入、一边又要换出别的页。

---

## 第 3 步　先回收谁

**做什么**：实现 `count_resident()`，再把 `cmd_pick()` 里两次 `reclaim()` 的参数填对：第一次只要 8 MiB **文件页**，第二次只要 8 MiB **匿名页**。

**为什么**：cgroup 里有 16 MiB 文件页（前 4 MiB 读过多次）和 16 MiB 匿名页。`memory.reclaim` 是“主动回收”接口，可以指定要多少、偏向哪一类，结果比撞上限额好观察。

**动手**：`mincore()` 每页返回一个字节。`memory.reclaim` 的写法是 `"大小 swappiness=值"`，取值见 `Documentation/admin-guide/cgroup-v2.rst` 的 `memory.reclaim` 一节。想一想：哪个值表示“完全不换出”，哪个值表示“只换出”。

<details><summary>提示</summary>

在 cgroup 回收里 `swappiness=0` 就是不碰匿名页。`swappiness=max` 只回收匿名页。

</details>

**你应该看到**：第一次回收后，热页 1024 页一页没少，冷页少了约 2048 页，`swapped` 仍是 0。第二次只有 `swapped` 增加。

---

## 第 4 步　工作集放不下时：refault

**做什么**：实现 `stat_value()`：从 `<cgroup>/memory.stat` 里读出某一行的值。

**为什么**：`workingset_refault_file` 数的是“刚被回收、很快又被读回来”的页。它比“用了多少内存”更能说明内存够不够。`memlab refault` 把同一段 20 MiB 读三遍，测试分别给 48 MiB 和 12 MiB 的限额。

**动手**：文件每行是“名字 空格 数字”，名字要整个相等。

**你应该看到**：48 MiB 时三遍都是 0。12 MiB 时第 1 遍是 0（第一次读不算 refault），之后每遍约 5120，也就是 20 MiB 的每一页都重读了一次盘。经典 LRU 对“比内存大的循环读”就是这样：每页刚好在下次用到之前被挤掉。

---

## 第 5 步　全局压力：kswapd 还是进程自己

**做什么**：写 `trace.sh`。它运行给它的命令，然后打印四行：两个 tracepoint 各触发了几次，以及 `pgsteal_kswapd`、`pgsteal_direct` 增加了多少。

**为什么**：cgroup 撞上限额时，由分配者自己回收；后台线程 kswapd 只在**整机**空闲页跌破水位时被唤醒。测试先缓存 64 MiB 文件页，再让 `memlab hog` 用掉比空闲内存略多的匿名内存。

**动手**：事件在 `/sys/kernel/tracing/events/vmscan/` 下，往 `enable` 写 1。计数在 `/proc/vmstat`。跑之前清空 `/sys/kernel/tracing/trace`。

**你应该看到**：`kswapd_wake` 和 `pgsteal_kswapd` 不为 0。通常也有少量直接回收：分配得比 kswapd 回收得快时，分配者得自己补上。

---

## 做完了？

- `memory.stat` 的 `pgsteal_direct` 在第 2 步很大，`/proc/vmstat` 的 `pgsteal_kswapd` 在第 2 步却不会因为这个 cgroup 增加。为什么？
- 第 3 步的回收记在 `pgsteal_proactive` 上，不算 direct。

## 想更进一步

两个实验：打开 MGLRU，以及把硬限额换成 `memory.high`。用 `env/lab shell ch16/1` 进虚拟机（用的是你在 `my/` 里写好的代码；`sh test.sh` 会把 MGLRU 关掉，所以这里手动跑），在 `/mnt` 里依次输入：

```bash
sh swapon.sh
mount -t cgroup2 none /sys/fs/cgroup; echo +memory > /sys/fs/cgroup/cgroup.subtree_control
echo y > /sys/kernel/mm/lru_gen/enabled
export CG=/sys/fs/cgroup/pick; mkdir $CG; echo 128M > $CG/memory.max
sh -c 'echo $$ > $CG/cgroup.procs; exec ./user/memlab pick'
export CG=/sys/fs/cgroup/slow; mkdir $CG; echo 12M > $CG/memory.high
time sh -c 'echo $$ > $CG/cgroup.procs; exec ./user/memlab refault'
grep -E '^(high|max) ' $CG/memory.events
```

在本环境得到（用参考代码）：

```
before hot 1024 cold 3072 swapped 0
file_only hot 0 cold 2045 swapped 0
anon_only hot 0 cold 2045 swapped 2110
pass 1 refault 0
pass 2 refault 5120
pass 3 refault 5118
real	0m 11.92s
user	0m 0.45s
sys	0m 9.71s
high 145
max 0
```

和第 3、4 步比一比：

- 先被收走的是**热页**（`hot 0`）。热页最先读入，在最老的一代里排在最前面；它们虽然读过 4 遍，但 MGLRU 还没见过这类页被丢掉后又读回来，不会特意保护。用 `echo n` 关掉再跑，热页又能留下。换成先读冷数据会怎样？自己改改看。
- 比内存大的循环读，两种 LRU 都几乎每页 refault。
- `memory.high` 下没有撞到 `max`，只记了一百多次 `high`。这里丢的是干净页，回收很容易跟得上，耗时和用 `memory.max` 时差不多（时间是 QEMU 模拟下的，只能相对比较）。

回到：[第 16 章](../../README.md)
