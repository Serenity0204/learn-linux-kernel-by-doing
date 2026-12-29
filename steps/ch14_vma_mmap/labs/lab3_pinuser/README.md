# Lab 14/3　映射用户内存

> **你会做出**：`/dev/lkdpin`。用户给一个缓冲区，内核 pin 住它的页，经 `vmap` 直接写进去；再支持“注册一次、反复写”。  
> **难度**：★★★  
> **需要先会**：[Lab 14/2](../lab2_drvmmap/README.md)、[第 14 章](../../README.md)

---

## 目标

```
✓ 第 1 步：算对页数，pin 了就 unpin
✓ 第 2 步：经 vmap 写进用户缓冲区
✓ 第 3 步：出错时干净地退回
✓ 第 4 步：长期持有：注册、写入、注销
✓ 第 5 步：记账：VmLck 和 RLIMIT_MEMLOCK
```

接口在 `lkdpin.h`：

| ioctl | 做什么 |
|---|---|
| `LKDP_FILL` | pin、填字节、unpin，返回页数 |
| `LKDP_REGISTER` | pin 住不放，返回页数 |
| `LKDP_POKE` | 把注册的缓冲区填成 `arg` 这个字节 |
| `LKDP_UNREGISTER` | 放掉 |

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch14/3 1     # fails for now
```

**你只改 `my/lkdpin.c`。** 测试从 `/proc/vmstat` 的 `nr_foll_pin_acquired` 减 `nr_foll_pin_released` 看有没有 pin 没还。这两个计数先记在各 CPU 上，读之前要 `echo 1 > /proc/sys/vm/stat_refresh` 汇总（测试程序已经做了）。

---

## 第 1 步　pin 和 unpin

**做什么**：`LKDP_FILL` 算出缓冲区 `[addr, addr+len)` 跨几页，pin 住，马上放掉，返回页数。

**为什么**：用户地址不一定页对齐。2 个字节也可能跨两页。

**动手**：`TODO(1)`。`offset_in_page()`、`DIV_ROUND_UP()`、`kvmalloc_array()`、`pin_user_pages_fast()`（`FOLL_WRITE`）、`unpin_user_pages()`。长度上限是 `LKDP_MAX_LEN`。

**你应该看到**。起始代码：

```
✗ 第 1 步：算对页数，pin 了就 unpin
    offset 0, 1 bytes: expected 1 pages, got -1 (errno: Inappropriate ioctl for device)
```

改对后是 `✓ 第 1 步：算对页数，pin 了就 unpin`。

---

## 第 2 步　写进去

**做什么**：把缓冲区的每个字节填成 `value`，前后的字节一个也不许动。

**为什么**：这些页在物理上是零散的，内核里要连续地访问它们，可以用 `vmap()` 拼起来（逐页 `kmap_local_page()` 或做成 scatterlist 交给 DMA 也是常见做法）。

**动手**：`TODO(2)`。`vmap(pages, n, VM_MAP, PAGE_KERNEL)`，加上页内偏移，`memset()`，`vunmap()`。写过的页用 `unpin_user_pages_dirty_lock(..., true)` 放。

**你应该看到**：`✓ 第 2 步：经 vmap 写进用户缓冲区`。

这一步的测试看不出你有没有标脏：pin 时带 `FOLL_WRITE` 走的缺页已经把页表项标脏了。第 4 步的测试会把这个脏位清掉再查。

---

## 第 3 步　错误路径

**做什么**：长度为 0、太长、溢出的返回 `-EINVAL`；内核地址、只读缓冲区、中间有空洞的返回 `-EFAULT`。任何情况都不能留下 pin 住的页。

**为什么**：`pin_user_pages_fast()` 可能只 pin 住前几页就返回。这是最常见的泄漏点。

**动手**：`TODO(3)`。`access_ok()`。返回值小于要求的页数时，把已经拿到的还掉。

**你应该看到**：`✓ 第 3 步：出错时干净地退回`。漏掉部分成功时测试报 `a hole after two good pages: 2 pages stayed pinned`。

---

## 第 4 步　长期持有

**做什么**：实现 `REGISTER`、`POKE`、`UNREGISTER`。一个打开的文件最多注册一个缓冲区（再注册返回 `-EBUSY`，没注册就 `POKE` 返回 `-ENXIO`）。程序没注销就退出，也要放干净。

**为什么**：RDMA、io_uring 固定缓冲区都是这样：pin 一次，反复用。测试还会让你看到两件事：`fork` 之后写仍到达父进程（内核在 `fork` 时为 pin 住的匿名页给子进程另外复制）；`munmap` 后在原地址重新 `mmap`，`POKE` 写的仍是旧页，新映射不变。

**动手**：`TODO(4)`。标志加上 `FOLL_LONGTERM`；`->release` 里清理；用 mutex 保护，`POKE` 和 `UNREGISTER` 可能同时来。

**你应该看到**：`✓ 第 4 步：长期持有：注册、写入、注销`。

这一步还查“写过要标脏”。测试注册缓冲区后对它 `madvise(MADV_FREE)`（“内容我不要了”，内核顺手清掉页表项和页的脏位），再 `POKE`、注销、`MADV_PAGEOUT` 强制回收。`vmap` 的写入不经过用户页表，内核只能靠 `unpin_user_pages_dirty_lock(..., true)` 知道页又被写过。漏了标脏，页被当作可丢弃的扔掉，测试报：

```
✗ 第 4 步：长期持有：注册、写入、注销
    data written through the pin was thrown away: unpin without marking the pages dirty?
```

---

## 第 5 步　记账

**做什么**：注册时用 `account_locked_vm()` 记到进程头上，超过 `RLIMIT_MEMLOCK` 返回它给的错误并放掉页；注销和关闭时减回去。

**为什么**：pin 住的页回收不了。不记账，一个普通用户就能钉住全部内存。

**动手**：`TODO(5)`。记住是记在**哪个** `mm` 上（`mmgrab()`）：关文件的可能是另一个进程，也可能原进程的地址空间已经拆了（`mmget_not_zero()`），最后 `mmdrop()`。

**你应该看到**：`✓ 第 5 步：记账：VmLck 和 RLIMIT_MEMLOCK`。

<details><summary>提示</summary>

有 `CAP_IPC_LOCK`（root）的进程不受限制，所以测试先切到 uid 1000。`account_locked_vm()` 自己拿 `mmap_lock` 写锁，调用时不要持有它。

</details>

---

## 做完了？

- 如果用 `get_user_pages_fast()` 加 `put_page()`，前三步大概也能过。区别在哪里会出事？（[第 14 章第 13 节](../../README.md)）
- `POKE` 期间用户程序也在写同一块内存，会怎样？谁负责同步？

## 想更进一步

- 用 `sg_alloc_table_from_pages()` 把页做成 scatterlist，数一数合并后有几段。
- 读 `mm/gup.c` 的 `writable_file_mapping_allowed()`：哪种映射不许长期可写 pin？

回到：[第 14 章](../../README.md)
