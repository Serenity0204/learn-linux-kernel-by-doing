# Lab 27/3　最小文件系统

> **你会做出**：`lkdfs`，一个可以 `mount`、建文件和目录、读写、`mmap`、删除的内存文件系统。  
> **难度**：★★★  
> **需要先会**：[第 27 章](../../README.md)第 3–6、13 节，[第 21 章](../../../ch21_mutex_rcu/README.md)

---

## 目标

```
# mount -t lkdfs none /tmp/m; cd /tmp/m; echo hi > a; mkdir d; ls -ai; cat a
    466 .         1 ..     1151 a       467 d
hi
# echo 3 > /proc/sys/vm/drop_caches; cat a
hi
```

（inode 号每次不同。）

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch27/3 1     # fails for now
```

**你只改 `my/lkdfs.c`。** 设计已经定好，数据结构和「造一个 inode」的 `lkdfs_new_inode()` 给了：

- 每个目录的 inode 挂一条名字链表（`struct lkdfs_dir`），每项记名字和 inode。
- **名字链表是唯一的真相**，dentry 只是缓存。这和 `ramfs` 不同：`ramfs` 靠把 dentry 钉在内存里当目录用。
- 文件内容只存在页缓存里。卸载就没了。

---

## 第 1 步　能挂载

**做什么**：写 `fill_super`、`get_tree`、`init_fs_context`，注册文件系统。

**为什么**：这是一个文件系统向 VFS 报到的最小手续。

**动手**：`TODO(1)`。没有底层块设备，用 `get_tree_nodev()`。`fill_super` 里分配 `struct lkdfs_sb` 挂到 `s_fs_info`，设 `s_magic`、`s_blocksize`、`s_blocksize_bits`、`s_maxbytes`、`s_time_gran`、`s_op`（`lkdfs_sops` 给了），用 `lkdfs_new_inode()` 和 `d_make_root()` 建根。记得 `lkdfs_exit` 里注销。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：注册、挂载、根目录
    lkdfs is not in /proc/filesystems
```

改对后是 `✓ 第 1 步：注册、挂载、根目录`。

---

## 第 2 步　名字：create、lookup、readdir

**做什么**：建文件时记进链表；`->lookup()` 在链表里找；`->iterate_shared()` 列出来。

**为什么**：测试会先 `drop_caches` 把 dentry 全扔掉，只有 `lookup` 能把名字找回来。测试还会建 1000 个文件，检查它们的 dentry 能被回收：像 `ramfs` 那样 `dget()` 把 dentry 钉住，过不了这一步。

**动手**：`TODO(2)`。

- `lookup`：找到就 `ihold()` 一次，再 `d_splice_alias(inode, dentry)`；找不到传 `NULL`，这就缓存了一个负 dentry。
- `create`：分配一项和一个 inode，挂到目录链表和超级块链表，`d_instantiate()`。链表项和 dentry **各持一个** inode 引用。
- `iterate_shared`：先 `dir_emit_dots()`；每项用它的 `cookie` 当 `ctx->pos`，`dir_emit()` 返回假就停下，下次从这里继续。

`dir->i_rwsem` 由 VFS 拿好（查找和遍历是读锁，增删是写锁），目录链表不用自己加锁。超级块的链表被不同目录共用，要加 `sbi->lock`。

**你应该看到**：`✓ 第 2 步：create、lookup、readdir`。

<details><summary>提示</summary>

名字用 `kmalloc(struct_size(e, name, len), ...)`。`dentry->d_name` 里有 `name` 和 `len`，要自己复制一份。

</details>

---

## 第 3 步　内容：经页缓存读写

**做什么**：写 `read_folio`、`write_end`，填 `address_space_operations` 和文件的 `file_operations`。

**为什么**：通用的读写代码已经会管页缓存，你只要回答两个问题：缓存里没有的页是什么内容？写完一页后要做什么？

**动手**：`TODO(3)`。

- 没有后备存储，没缓存过的页就是全零：`folio_zero_range`、`folio_mark_uptodate`、`folio_unlock`。
- `write_begin` 用现成的 `simple_write_begin`。`write_end` 要负责：没 uptodate 的页补零并标记、必要时更新 `i_size`、`folio_mark_dirty`、解锁、`folio_put`，返回复制的字节数。
- `.dirty_folio = noop_dirty_folio`。
- `file_operations`：`generic_file_read_iter`、`generic_file_write_iter`、`generic_file_mmap_prepare`、`noop_fsync`。

**你应该看到**：`✓ 第 3 步：经页缓存读写文件内容`。`user/fsprobe.c` 检查了空洞、跨页写、`mmap`、截断。

---

## 第 4 步　删除和卸载

**做什么**：`unlink`、`mkdir`、`rmdir`；`kill_sb` 里归还名字持有的引用。

**为什么**：引用计数是文件系统最容易错的地方。多放一次是释放后使用，少放一次卸载时报 `Busy inodes`。

**动手**：`TODO(4)`。

- `unlink`：`drop_nlink()`，摘掉链表项，`iput()`。还开着的文件仍能读写。
- `mkdir` 返回 `struct dentry *`（出错用 `ERR_PTR`，成功返回 `NULL`），父目录链接数加 1。
- `rmdir`：非空返回 `-ENOTEMPTY`。**不能用 `simple_rmdir`**：它只看缓存着的子 dentry，`drop_caches` 之后会以为目录是空的。
- `kill_sb`：先对超级块链表里每一项 `iput()` 并释放，再 `kill_anon_super()`。

卸载时不用担心还有打开的文件：这时 `umount` 会返回 `EBUSY`；用 `umount -l` 时，`kill_sb` 推迟到最后一个文件关掉才调用。

**你应该看到**：

```
✓ 第 1 步：注册、挂载、根目录
✓ 第 2 步：create、lookup、readdir
✓ 第 3 步：经页缓存读写文件内容
✓ 第 4 步：unlink、mkdir、rmdir、卸载
```

---

## 做完了？

对照 `solution/`，再读一遍 `fs/ramfs/inode.c`，看它哪里比你省事、为什么。

本实现的限制：没有 `rename`、链接和配额，名字查找是线性的，内存用多少不受限。

## 想更进一步

- 加 `rename`（注意它要处理两个目录和被覆盖的目标）和硬链接。
- 加挂载选项 `maxfiles=`，用 `fs_parameter_spec`。
- 用 `statfs` 报告真实的文件数。

回到：[第 27 章](../../README.md)
