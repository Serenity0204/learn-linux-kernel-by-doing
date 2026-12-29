# Lab 16/2　读懂 OOM 日志、调水位、写 shrinker

> **你会做出**：一份 OOM 日志的分析、两个控制“杀谁”的脚本、一个水位计算器，和一个带 shrinker 的内核缓存模块。  
> **难度**：★★★  
> **需要先会**：[Lab 16/1](../lab1_reclaim/README.md)、[第 13 章](../../../ch13_slab_vmalloc/README.md)（slab）、[第 16 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的（省略了内核打印的 `Killed process` 行和 shell 的 `Killed`）：

```
✓ 第 1 步：读懂 OOM 日志
✓ 第 2 步：决定谁被杀：oom_score_adj
✓ 第 3 步：要死一起死：memory.oom.group
✓ 第 4 步：手算水位，和内核对上
    min_free_kbytes=4096 watermark_scale_factor=10: kernel 1024 1280 1536
    min_free_kbytes=16384 watermark_scale_factor=10: kernel 4096 5120 6144
    min_free_kbytes=4096 watermark_scale_factor=200: kernel 1024 3518 6012
✓ 第 5 步：注册 shrinker，报告能放多少
✓ 第 6 步：按 LRU 顺序释放，跳过在用的
✓ 第 7 步：真的内存不够时被调用，卸载干净
    scan_calls +185, freed +20000, SReclaimable 10912 -> 952 kB
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch16/2 1     # fails for now
```

测试会故意制造几次 OOM，屏幕上出现 `Out of memory: Killed process` 是正常的。`user/eat.c` 是现成的“吃内存”程序，测试把它复制成 `keeper`、`leak` 等名字。

---

## 第 1 步　读一份真实的 OOM 报告

**做什么**：读 `my/oom.log`，填 `my/answers.txt`。

**为什么**：线上出事时，日志往往是唯一的现场。面试也常直接给一段让你解释。

**动手**：从上到下读：谁触发的、`Mem-Info` 里还剩什么、任务表、最后两行。任务表里的内存单位是页（4 KiB）。分数按第 16 章的公式手算。注意这份报告的 `min` 里含有一个临时加成 `boost`，题目要的是日志里印出来的 `min`。

**你应该看到**：答错时只告诉你哪几项错了：

```
✗ 第 1 步：读懂 OOM 日志
    wrong or empty in answers.txt: invoker victim scope free_kb min_kb database_rss_mib swap_kb adj_unit_pages worker_points report_points
```

---

## 第 2 步　让该死的那个去死

**做什么**：写 `protect.sh`：cgroup 超限时，OOM killer 第一个要选的是 `leak`，不能是占得更多的 `keeper`。

**为什么**：默认按占用量打分，最大的进程最容易被选中，而最大的常常是你最不想丢的数据库。

**动手**：`/proc/<pid>/oom_score_adj`，范围 −1000 到 1000。

测试只看**第一个**被杀的是谁。第一个受害者的内存还没还完时，分配者可能又触发一次 OOM：机器繁忙时偶尔能在日志里看到紧接着的第二条 `Killed process`。

**你应该看到**（什么都不做时）：

```
✗ 第 2 步：决定谁被杀：oom_score_adj
    the OOM killer chose keeper, not leak
```

---

## 第 3 步　一组进程要么全活要么全死

**做什么**：写 `group.sh`：这个 cgroup 里的进程离开彼此就没有意义，OOM 时要一起杀。

**为什么**：只杀掉一个 worker，剩下的可能卡死等它；整组杀掉、由上层重启，反而恢复得快。

**动手**：一行，cgroup v2 里有现成的开关。

**你应该看到**：没做时是 `2 of the other 2 processes of the job survived the OOM kill`。

---

## 第 4 步　手算水位

**做什么**：完成 `water.sh`：给定 `min_free_kbytes` 和 `watermark_scale_factor`，算出这台机器唯一那个 zone 的 `min low high`（页）。

**为什么**：调这两个参数是服务器上减少直接回收的常用手段。算得出来，才知道调大多少、代价是多少内存。

**动手**：读 `mm/page_alloc.c` 的 `__setup_per_zone_wmarks()`。脚本已经取出了 `managed` 页数。只有一个 zone 时，按比例分摊那一步可以省掉。

**你应该看到**：测试改三组参数，每组把内核算出的值打印出来，和你的对比。

---

## 第 5 步　注册 shrinker

**做什么**：`objcache.c` 是一个缓存 512 字节对象的模块：一条 LRU 链表，有些对象被“钉住”（在用）。实现 `count_objects`，并用 `shrinker_alloc()`、`shrinker_register()` 注册，卸载时 `shrinker_free()`。

**为什么**：自己写的缓存，回收代码看不见里面哪些能丢。不注册 shrinker，这些内存在压力下永远拿不回来。

**动手**：

- `count_objects` 返回现在**能**释放的个数，不含钉住的；一个都没有时返回 `SHRINK_EMPTY`。只要估计值，别为它拿锁。
- 两个回调都必须有，回收代码会直接调用它们。`scan_objects` 这一步先写成 `return SHRINK_STOP;`。
- `module_exit` 里先 `shrinker_free()` 再释放对象。想清楚反过来会怎样。

<details><summary>提示</summary>

`shrinker_alloc(0, "objcache")` 返回指针；把两个回调填进去再 `shrinker_register()`。名字会出现在 `/sys/kernel/debug/shrinker/objcache-<编号>/`。

</details>

**你应该看到**：1000 个对象、钉住 10 个时，debugfs 里的 `count` 文件报告 990。

---

## 第 6 步　真的释放

**做什么**：实现 `scan_objects`：最多**查看** `sc->nr_to_scan` 个对象，从最老的开始，钉住的跳过，返回释放了几个，并把实际查看的个数写进 `sc->nr_scanned`。

**为什么**：回收代码分批调用它，每批一个小数目。一次全丢光，缓存就白建了。

**动手**：注意 `fill_write()`：它**拿着锁**做 `GFP_KERNEL` 分配。这次分配可能进入直接回收，回收又调用你的 `scan`。在里面 `mutex_lock` 同一把锁会怎样？用 `mutex_trylock()`，拿不到就返回 `SHRINK_STOP`。

测试用 debugfs 直接调用：`echo "0 0 110" > .../scan`（cgroup 号、node、个数）。最老的 10 个钉住时，应该正好释放 100 个。

**你应该看到**（`scan_objects` 还只返回 `SHRINK_STOP` 时）：

```
✗ 第 6 步：按 LRU 顺序释放，跳过在用的
    scan of 110 objects, the oldest 10 pinned: expected 100 freed, got 0
```

写完后，`echo 2 > /proc/sys/vm/drop_caches`（让内核调用所有 shrinker）之后只剩钉住的 10 个。

---

## 第 7 步　在真正的压力下

**做什么**：不用写新代码（写对了第 5、6 步就该通过）。

**为什么**：debugfs 调用只证明函数对了。这一步让一个进程要的内存超过整台机器：内核在杀它之前会尽力回收，shrinker 就在其中。

**动手**：跑 `env/lab test ch16/2`。再用 debug 内核跑一次，lockdep 会检查第 6 步说的锁问题：

```bash
env/build-kernel.sh debug                       # once, takes a while
CONFIG=debug TIMEOUT=900 env/lab test ch16/2
```

**你应该看到**：普通内核上 `freed` 通常是全部 20000，`SReclaimable` 明显下降；有时少很多（回收够用就停，不保证拿光），debug 内核上尤其如此。

---

## 做完了？

- 为什么测试能确定 shrinker 一定被调用，而不是“大概会”？
- 如果 `count` 返回了很大的数，`scan` 却总是什么都释放不掉，会怎样？

## 想更进一步

- 打开 `events/vmscan/mm_shrink_slab_start`，看每次调用的 `total_scan` 和 `priority`。
- 查 `SHRINKER_MEMCG_AWARE`：现在这个 shrinker 在 cgroup 撞上限时不会被调用，要怎么改？

回到：[第 16 章](../../README.md)
