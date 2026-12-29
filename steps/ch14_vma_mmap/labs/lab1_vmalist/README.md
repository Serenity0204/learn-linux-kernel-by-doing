# Lab 14/1　列出 VMA

> **你会做出**：一个模块 `vmalist`。向 `/proc/lkd_vmas` 写一个 pid，读出那个进程的全部 VMA，和 `/proc/PID/maps` 逐行一致。  
> **难度**：★★  
> **需要先会**：[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 14 章](../../README.md)

---

## 目标

```
✓ 第 1 步：按 pid 找到 mm
✓ 第 2 步：在 mmap_lock 下遍历所有 VMA
✓ 第 3 步：权限和文件偏移
✓ 第 4 步：设备号、inode 和名字
✓ 第 5 步：查一个地址属于哪个 VMA
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch14/1 1     # fails for now
```

**你只改 `my/vmalist.c`。** `/proc` 文件的读写框架已经写好：`write` 把请求存进 `struct query`，`read` 走到 `vmas_show()`。`user/vmas.c` 在同一个打开的文件上先写后读；`user/target.c` 是被观察的进程，造了各种各样的映射。

---

## 第 1 步　按 pid 找到 mm

**做什么**：写 `mm_of_pid()`。成功返回带引用的 `mm`；没有这个进程返回 `ERR_PTR(-ESRCH)`，内核线程这类没有 `mm` 的返回 `ERR_PTR(-EINVAL)`。

**为什么**：进程随时可能退出。要先拿到引用，才能安全地看它的地址空间。

**动手**：`TODO(1)`。用到 `find_get_pid()`、`get_pid_task()`、`get_task_mm()`；每拿一个引用，想清楚在哪里还（`put_pid()`、`put_task_struct()`、`mmput()`）。

**你应该看到**。起始代码：

```
✗ 第 1 步：按 pid 找到 mm
    asking about the shell (pid 67) should work, got: error: No such process
```

改对后是 `✓ 第 1 步：按 pid 找到 mm`。

---

## 第 2 步　遍历

**做什么**：对每个 VMA 调一次 `show_vma()`，这一步它只打印起止地址。

**为什么**：这是本 lab 的核心。目标进程同时在 `mmap`、`munmap` 时，树在变，VMA 会被释放。测试让目标进程不停地改地址空间，同时读 100 次。

**动手**：`TODO(2)`。`VMA_ITERATOR`、`for_each_vma()`。哪把锁、读还是写、要不要能被信号打断？出锁之后还能碰 `vma` 吗？

**你应该看到**：`✓ 第 2 步：在 mmap_lock 下遍历所有 VMA`。

<details><summary>提示</summary>

`mmap_read_lock_killable()`／`mmap_read_unlock()`。`show_vma()` 只往 `seq_file` 的缓冲区写，持锁调用没问题。

</details>

忘了拿锁，普通内核上多半侥幸通过。开了 lockdep 的 debug 内核会报 `suspicious RCU usage`：

```bash
env/build-kernel.sh debug
CONFIG=debug env/lab test ch14/1
```

---

## 第 3 步　权限和偏移

**做什么**：补上 `rwxp` 四个字符和文件偏移（`%08llx`，字节数；匿名映射是 0）。

**为什么**：这四个字符就是 `vm_flags` 的四个位。注意第四个是 `s` 或 `p`。

**动手**：`TODO(3)`。`VM_READ`、`VM_WRITE`、`VM_EXEC`、`VM_MAYSHARE`；`vm_pgoff` 的单位是页。匿名私有映射的 `vm_pgoff` 不是 0，但 maps 打印 0。

**你应该看到**：`✓ 第 3 步：权限和文件偏移`。失败时测试会列出和 maps 不同的行（`-` 是 maps 的，`+` 是你的）。

<details><summary>提示</summary>

第四个字符看 `VM_MAYSHARE` 而不是 `VM_SHARED`：只读打开文件做的 `MAP_SHARED` 映射没有 `VM_SHARED`，maps 仍显示 `s`。只有 `vm_file` 非空时才打印偏移。

</details>

---

## 第 4 步　名字

**做什么**：补上 `主:次设备号 inode`，再加名字。

**为什么**：知道一段地址是谁的，靠的就是它。

**动手**：`TODO(4)`。文件映射：`file_inode()`、`inode->i_sb->s_dev`、`seq_path(m, &file->f_path, "\n")`。匿名的有几种特殊名字：`vm_ops->name`、`vma_is_initial_heap()`、`vma_is_initial_stack()`。对照 `fs/proc/task_mmu.c` 的 `get_vma_name()`（写完再看）。

**你应该看到**：`✓ 第 4 步：设备号、inode 和名字`。你的输出长这样：

```
00400000-00482000 r-xp 00000000 00:15 1147365 /mnt/user/target
2e68a000-2e6ac000 rw-p 00000000 00:00 0 [heap]
ffffaaefd000-ffffaaefe000 r--s 00000000 00:01 2 /dev/zero (deleted)
ffffaaf0a000-ffffaaf0b000 r-xp 00000000 00:00 0 [vdso]
```

（节选；地址和 inode 每次不同。）

---

## 第 5 步　查一个地址

**做什么**：写 `"pid 地址"` 时只显示包含这个地址的 VMA；地址在空洞里返回 `-ENOENT`。

**为什么**：这是缺页处理要做的第一件事，也是最容易用错 `find_vma()` 的地方。

**动手**：`TODO(5)`。同样在锁里查。

**你应该看到**：`✓ 第 5 步：查一个地址属于哪个 VMA`。如果用了 `find_vma()` 又没检查 `vm_start`，空洞里的地址会返回下一个 VMA，测试会指出来。

---

## 做完了？

- 真正的 `/proc/PID/maps` 会做权限检查（`PTRACE_MODE_READ`）。我们的模块没有，所以文件只给 root（0600）。为什么别人进程的布局算敏感信息？
- 对照 `env/lab test ch14/1 --solution`。

## 想更进一步

- 每行再加上 VMA 的页数，最后打印总和，和 `mm->total_vm` 比一比。
- 读一读 6.18 的 `m_start()`：真正的 maps 怎样不拿 `mmap_lock` 遍历，什么时候退回去拿。

回到：[第 14 章](../../README.md)
