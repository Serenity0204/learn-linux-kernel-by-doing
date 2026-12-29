# Lab 15/2　自己的 fault 处理

> **你会做出**：驱动 `/dev/lazybuf`：一个 64 页的缓冲区，哪页被碰到才分哪页，还能告诉用户哪些页被写过。  
> **难度**：★★★  
> **需要先会**：[第 15 章](../../README.md)、[Lab 14/2](../../../ch14_vma_mmap/labs/lab2_drvmmap/README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：碰到哪页，才分哪页
✓ 第 2 步：越界、超额：SIGBUS 与 EFAULT
✓ 第 3 步：page_mkwrite：记下被写过的页
✓ 第 4 步：收走脏页后重新写保护
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch15/2 1     # fails for now
```

**你只改 `my/lazybuf.c`。** 起始代码已经写好：misc 设备、`->mmap`（只收共享映射，挂上 `lazy_vm_ops`）、两个 `ioctl`（`lazybuf.h`）：`LAZY_STAT` 返回已分页数和 `->fault` 被调次数；`LAZY_COLLECT` 返回 64 位的脏页位图。模块参数 `max_pages` 限制最多分几页。

测试程序在 `user/lazytest.c`，`./user/lazytest 2` 跑第 2 步。

---

## 第 1 步　按需给页

**做什么**：在 `lazy_fault()` 里：按 `vmf->pgoff` 找到页，没有就分一张清零的页记进 `pages[]`；把它交给内核。

**为什么**：这是驱动 `->fault` 的标准做法。页属于驱动（解除映射后内容还在），映射只是引用它。

**动手**：`TODO(1)`。`alloc_page(GFP_HIGHUSER | __GFP_ZERO)`；交页用 `vmf->page`，交之前 `get_page()`。两个进程可能同时缺同一页，查和分要在 `lazy_lock` 里一起做。模块卸载时的释放已经写好。

**你应该看到**：起始代码是

```
✗ 第 1 步：碰到哪页，才分哪页
    writing page 0: Bus error
```

改对后是 `✓ 第 1 步：碰到哪页，才分哪页`。

<details><summary>提示</summary>

返回 0 就好，内核自己给页上锁。忘了 `get_page()` 时，往往要到解除映射或卸载模块时才出怪事。

</details>

---

## 第 2 步　该拒绝时拒绝

**做什么**：`pgoff` 超出缓冲区、或新分页会超过 `max_pages` 时返回 `VM_FAULT_SIGBUS`；`alloc_page()` 失败返回 `VM_FAULT_OOM`。

**为什么**：`mmap` 时没有限制长度，用户可以映射 66 页；越界检查就在这里。`vmf->pgoff` 是用户能左右的数。

**动手**：`TODO(2)`。

**你应该看到**：`✓ 第 2 步：越界、超额：SIGBUS 与 EFAULT`。注意测试的一项：内核替用户写这个地址（`read()` 到超额的页）时，不发信号，系统调用返回 `EFAULT`：这是第 15 章讲的异常表。你不用为此写代码。

---

## 第 3 步　知道谁被写过

**做什么**：加 `->page_mkwrite`，在 `dirty` 位图里记下页号；`lazy_collect()` 返回位图并清零。

**为什么**：有了 `->page_mkwrite`，内核把共享映射先设成只读，第一次写时通知你。

**动手**：`TODO(3)`。我们的页没有 `->mapping`（不属于任何文件缓存），所以必须在里面 `lock_page(vmf->page)` 并返回 `VM_FAULT_LOCKED`。位操作用 `set_bit()`、`test_and_clear_bit()`。

**你应该看到**：`✓ 第 3 步：page_mkwrite：记下被写过的页`。如果返回 0 而不上锁，同一个缺页会无限重来，测试报：

```
    writing page 0: the access never finished (the fault repeats)
```

---

## 第 4 步　下一轮还能发现

**做什么**：第 3 步的位图收走以后，已经可写的 PTE 不会再缺页，第二次写就漏了。收集每个脏页时，把映射它的 PTE 撤掉。

**为什么**：撤掉 PTE 后，下次访问重新走 `->fault` 和 `->page_mkwrite`。页本身和数据都还在。延迟刷新的帧缓冲驱动（`fb_defio`）就是这个思路。

**动手**：`TODO(4)`。用给好的 `lazy_unmap_page(mapping, page, i)`：它先检查页锁，再调 `unmap_mapping_range()`，撤掉所有进程里对这一页的映射。顺序很要紧：对每一页 `lock_page()`，在页锁里清位并撤 PTE，再 `unlock_page()`。

页锁防的是这个交错：第一次访问就是写时，内核先调 `->page_mkwrite`（记下脏位），然后才装上可写的 PTE。要是收集恰好插在中间，清了位，撤 PTE 时又还没有 PTE 可撤，之后装上的可写 PTE 就再也不会缺页。`->page_mkwrite` 返回后、PTE 装好之前，内核一直拿着页锁，所以先拿页锁就插不进去。

这个窗口很窄，靠反复读写几乎碰不到。测试因此换了个查法：撤 PTE 时没拿页锁，`lazy_unmap_page()` 会在内核日志里留下 `WARNING`，测试报：

```
✗ 第 4 步：收走脏页后重新写保护
    撤 PTE 时没有拿页锁（lock_page）
```

它只查“撤的那一刻有没有上锁”。绕开这个函数，或者解锁以后才清位，测试发现不了，要靠自己推理。

**你应该看到**：没做这一步时

```
✗ 第 4 步：收走脏页后重新写保护
    writing pages 5 and 6 again: got 0x40
```

做对后四步全是 `✓`。最后一项让子进程乱写、父进程同时收集，检查没有丢掉任何改动。

<details><summary>提示</summary>

`copy_to_user()` 不要放在 `lazy_lock` 里面：它可能缺页要 `mmap_lock`，而 `->fault` 是拿着 `mmap_lock` 来要 `lazy_lock` 的。用 debug 内核跑，lockdep 会指出这个环。

</details>

---

## 做完了？

- `./env/lab test ch15/2` 四步全过；`checkpatch.pl --no-tree --strict` 无警告。
- 能解释：为什么 `LAZY_STAT` 里的 `faults` 在每次收集后会继续增长。

## 想更进一步

- 在 `->page_mkwrite` 和 `->fault` 里打 `pr_info`，看“先读后写”和“直接写”各调了什么。
- 改用 `vmf_insert_pfn()`（`->mmap` 里设 `VM_PFNMAP`，写通知换成 `->pfn_mkwrite`），比较两种做法。
- 加 `->map_pages` 做自己的 fault-around 值得吗？先想想锁。

回到：[第 15 章](../../README.md)
