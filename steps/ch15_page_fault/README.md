# 第 15 章　缺页异常与写时复制

> **这一章你会得到**：说得清一次缺页从硬件到页表项走过哪些函数；分得清匿名、文件、写时复制、换入几种缺页；会解释 `fork` 为什么快、`SIGSEGV` 和 `SIGBUS` 差在哪；会在驱动里实现 `->fault` 和脏页跟踪。  
> **内核源码**：`arch/arm64/mm/{fault.c,extable.c}`、`mm/{memory.c,filemap.c,mmap.c,mmap_lock.c}`、`fs/userfaultfd.c`  
> **Labs**：[Lab 15/1　数缺页、观察 COW](labs/lab1_faults/README.md)、[Lab 15/2　自己的 fault 处理](labs/lab2_lazybuf/README.md)

---

## 1. 为什么需要缺页？

[第 14 章](../ch14_vma_mmap/README.md)停在这里：`malloc(64 MB)` 和 `mmap` 只在地址空间里记了一段 VMA，一页内存也没给。可是程序马上就能用，写进去、读出来都对。内存是什么时候、由谁给的？

答案是**缺页异常（page fault）**。CPU 访问一个页表里没有（或不许这样访问）的地址时，停下这条指令，跳进内核。内核查账本（VMA），把页准备好，填上页表，再让同一条指令重做一遍。程序毫无察觉。

有了这一招，内核可以“先答应，用到再给”：

- 分配立刻返回，从没碰过的页不花内存；
- 程序和共享库只把执行到的部分读进来；
- `fork` 不用复制内存，父子先共用，谁写谁复制（**写时复制**，copy-on-write，COW）；
- 内存紧张时把页换出去，下次访问再换回来（[第 16 章](../ch16_reclaim_oom/README.md)）。

代价是：每一页的第一次访问都要进出一次内核，几微秒起步，要读盘就是毫秒级。对延迟敏感的程序要提前把页备好。

---

## 2. 类比：按需复印的活页册

![按需复印的活页册](images/ch15_binder.svg)

图书馆发给你一本活页册和一张目录。目录上写着哪些页码是你的，活页册一开始是空的。翻到空槽，管理员才去把那一页弄来。

| 图书馆里的东西 | 内核里的东西 |
|---|---|
| 目录 | VMA：哪段地址合法、内容从哪来 |
| 活页册的槽 | 页表项（PTE） |
| 全馆公用的一张白纸 | 零页（zero page） |
| 阅览室书架上的复印底稿 | 页缓存 |
| 书库里的原书 | 磁盘上的文件 |
| 和同桌合看一页，谁要涂改谁先另印 | 写时复制 |
| 管理员跑一趟书库 | major 缺页 |
| 从手边拿一张装上 | minor 缺页 |

不同之处：管理员有时顺手把前后几页一起装上（fault-around），内存紧张时还会趁你不看把页抽走。

---

## 3. 读缺页要用到的页表知识

页表是一棵树。arm64 用 4 KiB 页、48 位地址时有四级，最后一级的一项（**PTE**）管一页；一张末级页表 512 项，管 2 MiB。一个 PTE 里和本章有关的信息：

| 信息 | 意思 |
|---|---|
| 页帧号（PFN） | 这一页在物理内存的哪里 |
| 有效 | 硬件能不能用这一项。无效就缺页 |
| 只读 | 写它就缺页 |
| access（young） | 这一页最近被访问过 |
| dirty | 这一页被写过 |

无效但不为 0 的 PTE，内核拿来记别的事，例如“内容在交换区的第几格”。

“只读”是本章的主角。VMA 说“可写”，PTE 却可以故意设成只读：第一次写时缺页，内核趁机做点事（复制页、标脏），再改成可写。**VMA 是约定，PTE 是当前实情**，两者不一致正是内核插手的机会。

不支持硬件维护 access 位的 CPU（本书虚拟机的 cortex-a72 就是），PTE 上没有这个位时也会触发一次异常，内核补上就返回。

---

## 4. 从异常到 handle_mm_fault

![一次缺页走过的路](images/ch15_path.svg)

访问失败时，硬件记下两样东西再跳进异常向量：

- **FAR_EL1**：出事的虚拟地址。
- **ESR_EL1**：为什么。高 6 位（EC）是异常类别：`0x24` 用户态的数据访问，`0x20` 用户态取指，`0x25` 内核态的数据访问。数据访问时 bit 6（WnR）为 1 表示写；低 6 位（DFSC）是细分原因：`0x04`～`0x07` 找不到翻译，`0x08` 起是 access 标志，`0x0c` 起是权限。

手算一个：`ESR = 0x92000047`。右移 26 位得 `0x24`：用户态数据访问。低位 `0x47` = bit 6 加 `0x07`：写操作，第 3 级没有翻译。第一次写一页还没映射的内存，常见的就是这种值。

`el0_da()` 读这两个寄存器，`do_mem_abort()` 按低 6 位查 `fault_info[]` 表。翻译、权限、access 三类最终都到 `do_page_fault()`（`arch/arm64/mm/fault.c`）：

1. 当前在中断里，或者没有用户地址空间（`mm` 为 `NULL`）？不能处理。
2. 从 ESR 得出这次要什么权限：取指要 `VM_EXEC`，写要 `VM_WRITE`，读要可读（可写的也算）。
3. 锁住地址所在的 VMA。没有 VMA：`SIGSEGV`/`SEGV_MAPERR`；权限不够：`SEGV_ACCERR`。
4. 调 `handle_mm_fault()`，它是和 CPU 架构无关的部分。
5. 按返回值收尾：成功就返回；`VM_FAULT_SIGBUS` 发 `SIGBUS`；`VM_FAULT_OOM` 交给 OOM 处理。

---

## 5. 两把锁与重试

用户态缺页先走快路径：在 RCU 保护下找到 VMA，只锁这一个（per-VMA 锁，第 14 章）。走不通才拿整个地址空间的 `mmap_lock` 读锁。节选自 `do_page_fault()`：

```c
	if (!(mm_flags & FAULT_FLAG_USER))
		goto lock_mmap;

	vma = lock_vma_under_rcu(mm, addr);
	if (!vma)
		goto lock_mmap;
	/* ... permission checks ... */
	fault = handle_mm_fault(vma, addr, mm_flags | FAULT_FLAG_VMA_LOCK, regs);
	if (!(fault & (VM_FAULT_RETRY | VM_FAULT_COMPLETED)))
		vma_end_read(vma);
	/* ... */
lock_mmap:

retry:
	vma = lock_mm_and_find_vma(mm, addr, regs);
```

回到慢路径的常见原因：

- 没找到 VMA（例如栈要向下长），或者 VMA 正在被修改；
- 处理函数说“这件事拿着 VMA 锁做不了”：没有 `->map_pages` 的 `->fault`（多数驱动），或这个 VMA 还没有 `anon_vma` 而 `mmap_lock` 又没抢到；
- 要等很久（读盘、等用户态处理 `userfaultfd`）。

后两类靠返回 **`VM_FAULT_RETRY`**：处理函数**先放掉锁**再返回，读盘期间别的线程可以 `mmap`。因为等 I/O 而重来时带 `FAULT_FLAG_TRIED`。返回 `RETRY` 之后手里的 `vma` 指针就不能再用了，必须重新查。

---

## 6. handle_mm_fault：分类

`__handle_mm_fault()` 逐级走页表，缺哪级补哪级，到最后一级交给 `handle_pte_fault()`：

![缺页的分派](images/ch15_dispatch.svg)

```c
	if (!vmf->pte)
		return do_pte_missing(vmf);	/* anonymous or file */

	if (!pte_present(vmf->orig_pte))
		return do_swap_page(vmf);
	/* ... NUMA balancing, take the page table lock, recheck ... */
	if (vmf->flags & (FAULT_FLAG_WRITE|FAULT_FLAG_UNSHARE)) {
		if (!pte_write(entry))
			return do_wp_page(vmf);
		else if (likely(vmf->flags & FAULT_FLAG_WRITE))
			entry = pte_mkdirty(entry);
	}
	entry = pte_mkyoung(entry);
```

参数 `struct vm_fault *vmf` 是一次缺页的工单：VMA、按页对齐的地址、`pgoff`（文件里第几页）、标志、指向 PTE 的指针和它原来的值。

好几个线程可能同时缺同一页。大家各自准备页，**拿到页表锁后再看一眼 PTE**：已经被别人填了，就扔掉自己的那份返回。

---

## 7. 匿名内存：零页和新页

读一页从没写过的匿名内存，应该读到 0。内核不分配页，而是让 PTE 只读地指向全系统共用的**零页**。写的时候才分一页清零的内存。

所以对同一段新内存“先读一遍再写一遍”，每页缺**两次**；直接写只缺一次。Lab 15/1 实测 256 页：读 256 次，写又是 256 次，再写 0 次，零页阶段 64 个虚拟页的 PFN 全相同。

清零不能省：不清零，别的进程丢下的数据就泄露给你了。

---

## 8. 文件映射：读、私有写、共享写

文件页先进**页缓存**，页表指向缓存页。`do_fault()` 分三路：

| 访问 | 函数 | 做什么 |
|---|---|---|
| 读 | `do_read_fault` | 把缓存页只读映射上 |
| 写私有映射 | `do_cow_fault` | 分匿名页，从缓存页复制过来；文件不变 |
| 写共享映射 | `do_shared_fault` | 通知文件系统（`->page_mkwrite`），映射缓存页本身，标脏，以后回写 |

页缓存里没有时要读盘，`filemap_fault()` 返回 `VM_FAULT_MAJOR`。

**major 和 minor**：要等 I/O（或者缺页重试过）记为 major，其余是 minor。`getrusage()` 的 `ru_majflt`、`ru_minflt`，`ps -o maj_flt,min_flt`，`perf stat -e major-faults` 都能看。major 多说明内存不够或预读没跟上。

**fault-around**：读缺页时，内核顺便把周围**已经在缓存里**的页一起填进页表，默认一次最多 16 页（64 KiB，debugfs 里的 `fault_around_bytes`）。它不读盘，只省掉以后的缺页。所以顺序读 64 页缓存过的文件，只缺 4、5 次，不是 64 次。匿名内存没有 fault-around。

---

## 9. 写时复制和复用规则

`fork` 把父进程的 PTE 抄给子进程，并把**两边**都改成只读。之后第一次写就进 `do_wp_page()`。它先问：这一页能不能直接给我？

![fork 之后的写时复制](images/ch15_cow.svg)

```c
	if (folio && folio_test_anon(folio) &&
	    (PageAnonExclusive(vmf->page) || wp_can_reuse_anon_folio(folio, vma))) {
		/* ... */
		wp_page_reuse(vmf, folio);	/* just make the PTE writable */
		return 0;
	}
	/* ... */
	return wp_page_copy(vmf);
```

（`folio` 是内核管理一页或一组连续页的单位，[第 16 章](../ch16_reclaim_oom/README.md)细讲；这里当成“这一页”读即可。）

- 只有**匿名页**能原地复用。私有映射里的页缓存页和零页，写时一定复制。
- **PageAnonExclusive** 标记“这页肯定只属于这一个进程”。新分的匿名页带着它，`fork` 时去掉。
- 没有标记时看**引用数**：只剩自己这一个引用，才能复用；多一个都复制，哪怕多出来的引用不是某个进程的页表。
- 共享映射不复制，只是把写权限放开（前面可能先调 `->page_mkwrite`）。

为什么宁可多复制？历史上的教训（面试常问）：

- **Dirty COW**（CVE-2016-5195，4.9 修复）：经 `/proc/self/mem` 强写一个只读的私有文件映射时，内核先做 COW，再去掉“要写”标志重试一次。另一个线程用 `madvise(MADV_DONTNEED)` 不停丢掉刚复制出的页，重试时按“只读”查到的就是页缓存里的原页，数据写了进去：普通用户能改只读文件。
- **CVE-2020-29374**：`fork` 后子进程经 `vmsplice` 拿住共享页的一个引用，再解除自己的映射。父进程写时只数“有几个页表映射它”，认为独占而复用，子进程经那个引用读到了父进程新写的数据。

第二个问题的修复走了三步：5.8 先让 `get_user_pages()` 拿这类页时就做 COW；5.9 把 `do_wp_page()` 改成看引用数再决定复用；5.19 加上 `PageAnonExclusive` 记清归属，免得被 pin 住的页在写时被错误地换掉。结论：**“能不能复用”要数全部引用者，不只是页表。**

---

## 10. fork 的代价和 vfork

`fork` 不复制数据，但要复制账本：每个 VMA，还有**页表**。内存用得越多，页表越多。`faultdemo fork` 在虚拟机里量到（模拟器，只看相对大小）：

```
  0 MiB written:  fork    1700 us   vfork  1460 us
 64 MiB written:  fork    6858 us   vfork  1242 us
192 MiB written:  fork   15501 us   vfork  1481 us
```

所以几十 GB 的 Redis 做快照时，`fork` 本身会卡一下；之后父进程每写一页还要多一次缺页和复制。

没有匿名页、缺页能原样重建的 VMA（例如没写过的文件映射），`copy_page_range()` 直接跳过页表（`vma_needs_copy()`）。

`vfork` 连地址空间都不复制：子进程**借用**父进程的内存，父进程挂起到子进程 `exec` 或 `_exit`。子进程在这之前乱改变量、从当前函数返回，都会毁掉父进程。glibc 的 `posix_spawn` 走的就是这条路：`clone` 带 `CLONE_VM | CLONE_VFORK`，另给子进程一块栈。

如果程序要 `fork` 又有一块不需要继承的大内存，可以用 `madvise(MADV_DONTFORK)`。

---

## 11. 透明大页（THP）

**THP** 让一次缺页直接填一个中间级表项，映射 2 MiB；6.8 起还有几种中间尺寸（mTHP）。好处是缺页少、TLB 覆盖大；代价是清零 2 MiB 慢、可能浪费内存。`khugepaged` 线程会在后台把小页合并成大页。`fork` 只抄一个表项；写时复制大页时若不能复用，一般先拆成小页，只复制写到的那一页。本书虚拟机的内核没开 THP，实验里数到的都是 4 KiB 缺页。

---

## 12. 栈是怎么变大的

主线程的栈 VMA 带 `VM_GROWSDOWN`。访问它下面的地址时，`vma_lookup` 找不到，慢路径里的 `lock_mm_and_find_vma()` 发现紧挨着上面是向下生长的 VMA，就调 `expand_stack_locked()` 把 `vm_start` 挪下去。两道关卡：总大小不超过 `RLIMIT_STACK`（`ulimit -s`，常见 8 MiB）；离下面的映射至少隔 `stack_guard_gap`（256 页）。过不了就是 `SIGSEGV`，这就是无限递归的下场。

线程的栈不会长：它是创建时一次 `mmap` 好的固定区间。**内核栈**也不会长，它很小（arm64 默认 16 KiB），内核里别放大数组。

---

## 13. 内核访问用户内存时缺页

`copy_from_user()` 里的某条指令访问了还没填页表的用户页，一样缺页，一样走 `do_page_fault()`，补上页后继续。所以它**可能睡眠**，不能在持自旋锁时调用。

如果用户给的地址根本不合法呢？这时不能给内核发信号。编译时，每条允许碰用户内存的指令都在**异常表**（`__ex_table` 节）里登记了一项：“这条指令出错就跳到那里”。缺页处理救不回来时，`__do_kernel_fault()` 调 `fixup_exception()` 查表、改 PC，`copy_from_user()` 于是返回**没复制成的字节数**，驱动返回 `-EFAULT`。

表里查不到的指令访问坏地址，就是 oops。开着 PAN 保护时，直接解引用用户指针，即使地址合法也会 oops。

---

## 14. SIGSEGV 还是 SIGBUS

![两种信号](images/ch15_signals.svg)

`faultdemo signals` 的输出：

```
no VMA (address 0)                 SIGSEGV SEGV_MAPERR
write to a read-only VMA           SIGSEGV SEGV_ACCERR
file mapping, byte 100             ok      
file mapping, second page          SIGBUS  BUS_ADRERR
```

`SIGSEGV` 是**账本**不同意。`SIGBUS` 是账本同意，但处理函数拿不出页：访问超过文件末尾（包括映射后文件被别人 `truncate`）、tmpfs 或大页用完、读盘出错、驱动返回 `VM_FAULT_SIGBUS`。地址没对齐的某些访问也发 `SIGBUS`。

---

## 15. userfaultfd：让用户态来补页

`userfaultfd` 把缺页交给另一个线程或进程处理：注册一段地址，之后这里缺页时，出事线程睡住，处理者从文件描述符读到事件，用 `UFFDIO_COPY` 填页，唤醒对方。它还能做写保护跟踪。

用途：虚拟机热迁移（先在新机器跑起来，缺哪页从旧机器拉）、CRIU 的惰性迁移、垃圾回收时搬移堆里的页（`UFFDIO_MOVE`）。处理者想拖多久就拖多久，内核代码要是正好停在缺页上，竞争漏洞的窗口就被任意拉大。所以默认（`vm.unprivileged_userfaultfd=0`）无特权进程经这个系统调用只能处理用户态的缺页。

---

## 16. 驱动里的 ->fault

第 14 章的驱动在 `->mmap` 里一次填完页表。另一种做法是什么都不填，挂上 `vm_ops`，缺到哪页给哪页：

```c
static const struct vm_operations_struct my_vm_ops = {
	.fault = my_fault,		/* which page belongs at vmf->pgoff? */
	.page_mkwrite = my_mkwrite,	/* a shared page turns writable */
};
```

| `->fault` 怎么交页 | 用法 |
|---|---|
| 交一个页 | `get_page(page); vmf->page = page; return 0;` 引用计数由内核管 |
| 自己填 PTE | `return vmf_insert_pfn(vma, vmf->address, pfn);` 用于没有 `struct page` 的设备内存；`->mmap` 里先设 `VM_PFNMAP`，写跟踪用 `->pfn_mkwrite` |
| 给不了 | `VM_FAULT_SIGBUS`（超出范围）、`VM_FAULT_OOM`（分配失败） |

有 `->page_mkwrite` 时，内核把共享映射的 PTE 先设成只读，第一次写就通知你：这是**脏页跟踪**的基础（文件系统、帧缓冲的延迟刷新都靠它）。想再跟踪下一轮，要把页重新写保护或者干脆撤掉 PTE：`unmap_mapping_range()`。Lab 15/2 把这一套做一遍。

`->fault` 运行在进程上下文，可以睡眠；进来时已经持有 `mmap_lock` 或 VMA 锁。

---

## 17. 版本差异

| 旧书、旧文章 | 6.18 |
|---|---|
| 缺页一定拿 `mmap_sem` 读锁 | 用户态缺页先试 per-VMA 锁（6.4） |
| `int (*fault)(struct vm_area_struct *, struct vm_fault *)` | `vm_fault_t (*fault)(struct vm_fault *)` |
| `vm_insert_pfn()` | `vmf_insert_pfn()`，返回 `vm_fault_t` |
| `handle_mm_fault(mm, vma, addr, flags)` | `handle_mm_fault(vma, addr, flags, regs)` |
| 按 `mapcount` 决定 COW 能否复用 | 看 `PageAnonExclusive` 和引用数 |
| 以 `struct page` 为单位 | 内部多以 folio 为单位 |

---

## 18. 跑起来

`demo/faultdemo.c` 有四个子命令：`signals`、`stack`、`fork`、`uffd`。

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/faultdemo && cp -r steps/ch15_page_fault/demo /tmp/faultdemo
aarch64-linux-gnu-gcc -static -O2 -Wall -pthread -o /tmp/faultdemo/faultdemo /tmp/faultdemo/faultdemo.c
env/vm shell /tmp/faultdemo
```

```
/mnt # ./faultdemo stack
at the start           [stack]  132 KiB
after 1 MiB of calls   [stack] 1040 KiB
/mnt # ./faultdemo uffd
first page:  page 0, made by user space
second page: page 1, made by user space
/mnt # grep -E "^pg(maj)?fault" /proc/vmstat
pgfault 1558
pgmajfault 179
```

`signals` 和 `fork` 的输出见第 14、10 节。`/proc/vmstat` 是开机以来全系统的累计，你的数字会不同。

---

## 19. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `->fault` 交页前不 `get_page()` | 解除映射时引用数多减一，页被提前释放 | 每交一次加一个引用 |
| `->fault` 不检查 `vmf->pgoff` | `mmap` 可以比缓冲区长，数组越界 | 超出返回 `VM_FAULT_SIGBUS` |
| 驱动页的 `->page_mkwrite` 返回 0 | 页没有 `->mapping`，内核以为它被截断，同一缺页无限重来 | `lock_page()` 后返回 `VM_FAULT_LOCKED` |
| 清脏标记后不撤 PTE | 之后的写悄无声息，改动丢失 | 在页锁下清标记并 `unmap_mapping_range()` |
| 持驱动的锁时 `copy_to_user()`，而 `->fault` 也拿这把锁 | 和 `mmap_lock` 形成环，可能死锁 | 先复制到局部变量，放锁再拷 |
| 实时路径上第一次访问新内存 | 缺页带来不可预期的延迟 | 预先写一遍，`mlock()` |
| `vfork` 后在子进程里改变量或 `return` | 父进程的栈被破坏 | 只 `exec` 或 `_exit` |

---

## 20. Labs

| Lab | 内容 |
|---|---|
| [15/1](labs/lab1_faults/README.md) | 数缺页，用 pagemap 看零页和写时复制换页号，用 kprobe 事件看走了哪个函数 |
| [15/2](labs/lab2_lazybuf/README.md) | 驱动 `->fault` 按需分页，`SIGBUS`，`->page_mkwrite` 脏页跟踪 |

<!-- labs -->

---

## 21. 面试常见问题

<details><summary>讲一下一次缺页的处理过程。</summary>

硬件把原因和地址写进 ESR、FAR，进异常向量。arm64 上到 `do_page_fault`：找 VMA（先试 per-VMA 锁），查权限，调 `handle_mm_fault`。后者走页表到 PTE：空的分匿名或文件缺页，不在场的换入，写只读的做 COW。填好 PTE 后异常返回，原指令重做。

</details>

<details><summary>major fault 和 minor fault 有什么区别？怎么减少？</summary>

major 要等 I/O，例如读文件或换入；minor 只需分页或填页表。减少 major：加内存、预读（`madvise(MADV_WILLNEED)`）、`mlock` 关键内存。减少 minor：`MAP_POPULATE`、大页、复用内存而不是反复 `mmap`/`munmap`。

</details>

<details><summary>fork 之后写时复制是怎么实现的？最后一个进程写时还会复制吗？</summary>

`fork` 复制页表，把父子的可写匿名页都改成只读。写时缺页进 `do_wp_page`。如果这页带独占标记，或引用数只剩自己，直接改成可写，不复制；否则分新页复制。所以先写的一方复制，另一方之后通常原地复用。

</details>

<details><summary>Dirty COW 是什么问题？</summary>

强制写只读私有文件映射的路径里，“先 COW 再写”分成两步，中间可以被 `madvise(DONTNEED)` 丢掉复制出的页，重试时写到了页缓存的原页。结果是无权限者能改只读文件。根子是用“去掉写标志再重试”表示“COW 做过了”。修复（4.9）改用单独的标志 `FOLL_COW`，并检查 PTE 是脏的，确认看到的确实是复制出来的页。

</details>

<details><summary>什么时候收到 SIGBUS 而不是 SIGSEGV？</summary>

`SIGSEGV`：没有 VMA 或权限不符。`SIGBUS`：VMA 合法但拿不出数据，典型是访问超过文件末尾的整页、映射后文件被截短、tmpfs 写满。

</details>

<details><summary>copy_from_user 遇到坏地址为什么不会让内核崩溃？</summary>

访问用户内存的指令在异常表里有登记。缺页处理发现补不了时查表，把返回地址改到修复代码，函数返回未复制的字节数。没登记的指令访问坏地址就是 oops。

</details>

<details><summary>缺页处理为什么会返回 VM_FAULT_RETRY？</summary>

要等待慢事件时，拿着锁等会挡住别人的 `mmap`。于是放锁、返回 `RETRY`，之后重新查 VMA 再处理。per-VMA 锁下做不了的事（例如很多驱动的 `->fault`）也靠它退回 `mmap_lock`。

</details>

---

## 22. 练习

1. 一段新 `mmap` 的匿名内存共 100 页。程序先逐页读，`fork`，子进程逐页写。子进程大约缺页几次（只算这段内存）？分到几个新页？

<details><summary>答案</summary>

读过的页 PTE 指向零页、只读，`fork` 后仍然如此。子进程写每页缺一次，共 100 次，零页不能复用，分 100 个新页。

</details>

2. 文件长 6000 字节，`mmap` 了 4 页。访问偏移 7000 和 9000 各发生什么？

<details><summary>答案</summary>

文件占 2 页（末尾页的余下部分补 0）。7000 在第 2 页内，读到 0；9000 在第 3 页，超出文件，`SIGBUS`。

</details>

3. 顺序读一段缓存过的 64 页文件映射，fault-around 为 16 页，为什么可能缺 5 次而不是 4 次？

<details><summary>答案</summary>

一次填的范围按页表项下标的 16 对齐。映射起点没对齐到 64 KiB 时，64 页跨 5 个对齐块。

</details>

---

## 本章小结

- 内存在缺页时才真正给出：VMA 是约定，PTE 是实情。
- arm64 从 ESR、FAR 进 `do_page_fault`，再到与架构无关的 `handle_mm_fault`。
- 用户态缺页先试 per-VMA 锁，做不了或要等就退回 `mmap_lock`、重试。
- 匿名读给零页，写才分页；文件页经页缓存，fault-around 省缺页。
- 写时复制能否复用看独占标记和引用数。
- `fork` 的代价主要在页表；内核访问用户内存靠异常表兜底。
- `SIGSEGV` 是地址不归你，`SIGBUS` 是归你但没有数据。
- 驱动可以用 `->fault` 按需给页，用 `->page_mkwrite` 跟踪写。

---

上一章：[第 14 章](../ch14_vma_mmap/README.md)　｜　下一章：[第 16 章](../ch16_reclaim_oom/README.md)
