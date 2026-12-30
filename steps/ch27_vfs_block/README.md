# 第 27 章　VFS、文件系统与块层：`write()` 之后，数据去了哪里

> **这一章你会得到**：分得清 `file`、`dentry`、`inode`、`super_block`；能讲清打开、读、写、`fsync` 各走哪条路；看得懂 ext4 的盘上结构和块层的跟踪输出；写得出一个 blk-mq 磁盘和一个小文件系统。  
> **内核源码**：`fs/{namei.c,open.c,read_write.c,fs-writeback.c,libfs.c}`、`fs/{ext4,jbd2,iomap,ramfs}/`、`mm/filemap.c`、`block/{blk-core.c,blk-mq.c,mq-deadline.c}`、`include/linux/{fs.h,dcache.h,blkdev.h,blk-mq.h}`  
> **Labs**：[Lab 27/1　自己读一个 ext4 镜像](labs/lab1_ext4/README.md)、[Lab 27/2　RAM disk 与 RAID1](labs/lab2_raid1/README.md)、[Lab 27/3　最小文件系统](labs/lab3_lkdfs/README.md)

---

## 1. 为什么需要 VFS 和块层？

`cat notes.txt` 只用了 `open`、`read`、`write`、`close`。可是这个文件可能在 ext4 上、在 U 盘的 FAT 上、在网络另一头的 NFS 上，也可能是 `/proc` 里根本不存在于任何盘上的一行数字。`cat` 一个字都不用改。

夹在系统调用和具体文件系统之间的这层叫 **VFS**（虚拟文件系统，virtual file system）。它定好几种对象和几张函数表，每个文件系统把自己的函数填进去。[第 07 章](../ch07_chardev/README.md)的 `file_operations` 就是其中一张表。

再往下，磁盘又有很多种：SATA、NVMe、U 盘、虚拟机里的 virtio。文件系统不想认识它们，它只想说「把这几页写到第 N 个扇区」。接这句话、排队、合并、再交给驱动的那一层，叫**块层**（block layer）。

```
read() / write()
   → VFS            认对象、查路径、管缓存
   → 文件系统       决定文件的第几块在盘上哪里
   → 块层           排队、合并、分发
   → 驱动 → 设备
```

---

## 2. 类比：一座图书馆

![图书馆里的四种卡片](images/ch27_library.svg)

| 图书馆里的东西 | 内核里的东西 |
|---|---|
| 一座分馆的总登记簿 | `super_block`：一次挂载 |
| 书的档案卡（没有书名） | `inode`：一个文件本身 |
| 书名索引卡 | `dentry`：一个名字指向哪个 inode |
| 一次借阅的借阅单 | `file`：一次 `open` |
| 读者手里的号码牌 | 文件描述符（fd） |
| 阅览区的手推车 | 页缓存（page cache） |
| 书库 | 磁盘 |
| 管理员的工作日志 | 文件系统日志（journal） |
| 送书的小车和调度台 | 块层 |

类比里最要紧的一条：**名字和内容分开记**。档案卡上没有书名，所以一本书可以有好几个名字，改名也不用动书。

---

## 3. 四个对象

![从 fd 到数据](images/ch27_objects.svg)

| 对象 | 记什么 | 活多久 | 它的函数表 |
|---|---|---|---|
| `super_block` | 块大小、根目录、文件系统私有信息 | 挂载到卸载 | `super_operations`：`statfs`、`evict_inode`、`write_inode` |
| `inode` | 类型、权限、大小、时间、链接数、页缓存 | 有人引用时在内存；之后可被回收 | `inode_operations`：`lookup`、`create`、`unlink`、`mkdir` |
| `dentry` | 一个名字、父目录、指向的 inode | 只是缓存，随时可能回收 | `dentry_operations`（多数文件系统不用） |
| `file` | 当前偏移、打开方式 | `open` 到最后一个 fd 关掉 | `file_operations`：`read_iter`、`write_iter`、`fsync` |

还有第五张表 `address_space_operations`，管页缓存和磁盘之间怎么搬数据，第 6 节讲。

对着图回答三个常见问题：

- **`dup` 出来的 fd** 和原来的指向同一个 `file`，偏移是共用的。`fork` 也一样。
- **同一个文件 `open` 两次**得到两个 `file`，偏移各走各的，`inode` 只有一个。
- **硬链接**是两个名字指向同一个 `inode`。`unlink` 删的是名字，链接数减到 0、且没人打开时，内容才真正释放。所以删掉一个还开着的日志文件，磁盘空间不会马上回来。

**dentry 缓存（dcache）。** 解析 `/usr/lib/x.so` 要依次在三个目录里找名字，每次读盘就太慢了。内核把查过的结果记在内存里的 dentry 上。查了但不存在的名字也记下来，叫**负 dentry（negative dentry）**：程序沿着一串目录找头文件或动态库时，大部分尝试都是「没有」。

dentry 是缓存，内存紧张时会被丢掉。需要时文件系统要能重新找出来。Lab 27/3 会专门验证这一点。

---

## 4. 路径查找

`open("/a/b/c")` 的查找从根（相对路径则从当前目录）出发，一段一段走。每一段做三件事：检查能不能进这个目录，找下一段的名字，如果它是挂载点或符号链接就跳过去。主循环是 `link_path_walk()`，走一段的是 `walk_component()`（`fs/namei.c`）：

```c
static const char *walk_component(struct nameidata *nd, int flags)
{
	struct dentry *dentry;
	/* ... 处理 "." 和 ".." ... */
	dentry = lookup_fast(nd);		/* 只查 dcache */
	if (IS_ERR(dentry))
		return ERR_CAST(dentry);
	if (unlikely(!dentry)) {		/* 没有缓存 */
		dentry = lookup_slow(&nd->last, nd->path.dentry, nd->flags);
		if (IS_ERR(dentry))
			return ERR_CAST(dentry);
	}
	/* ... */
	return step_into(nd, flags, dentry);	/* 挂载点、符号链接在这里处理 */
}
```

`lookup_slow()` 拿父目录 `inode` 的 `i_rwsem`（读锁），调用文件系统的 `->lookup()`。只有这条路会读盘。

快路径还有一招 **RCU-walk**（[第 21 章](../ch21_mutex_rcu/README.md)的 RCU）：整条路径都在缓存里时，一个锁也不拿、引用计数也不碰，只在最后确认途中没人改过。`/`、`/usr` 这种目录被所有 CPU 反复经过，写一下计数就会让缓存行在 CPU 之间来回跑。一旦需要睡眠，就退回到逐级加引用的 ref-walk 再来。

符号链接嵌套太深会返回 `ELOOP`（上限 40 层）。

---

## 5. 打开、读、写

### 5.1 open

查到 dentry 后，`do_dentry_open()`（`fs/open.c`）把 `file` 接到 inode 上：

```c
	f->f_op = fops_get(inode->i_fop);	/* 表从 inode 抄到 file */
	/* ... 安全检查、fsnotify、租约 ... */
	if (!open)
		open = f->f_op->open;
	if (open) {
		error = open(inode, f);		/* 文件系统或驱动自己的 open */
		if (error)
			goto cleanup_all;
	}
```

最后把 `file` 指针放进进程 fd 表的空位，下标就是返回值。

### 5.2 read：缓存命中就不碰盘

ext4 上一次普通的 `read`：

```
vfs_read → ext4_file_read_iter → generic_file_read_iter → filemap_read
```

下面的「跑起来」会用 ftrace 把这条链打出来。`filemap_read()`（`mm/filemap.c`）按文件偏移在 `inode` 的页缓存里找页：找到就 `copy_folio_to_iter()` 抄给用户；找不到就发起**预读（readahead）**，经 `->readahead()` 向文件系统要数据，然后睡到页读完。你只读 4 KiB，它可能一次读 256 KiB，赌你接着往下读。

### 5.3 write：先写进缓存

普通写（buffered write）不等磁盘。`generic_perform_write()` 按页循环：

```c
		balance_dirty_pages_ratelimited(mapping);	/* 脏页太多就让写的人等 */
		/* ... */
		status = a_ops->write_begin(iocb, mapping, pos, bytes,
						&folio, &fsdata);	/* 备好这一页 */
		if (unlikely(status < 0))
			break;
		/* ... */
		copied = copy_folio_from_iter_atomic(folio, offset, bytes, i);
		flush_dcache_folio(folio);

		status = a_ops->write_end(iocb, mapping, pos, bytes, copied,
						folio, fsdata);		/* 标脏、解锁 */
```

`write()` 返回时，数据只在内存里。好处是快，多次写同一处只落盘一次。ext4 默认还推迟分配（delayed allocation）：`write_begin` 只预留空间，真正选哪些盘块留到回写时，这样能一次分到一大段连续的。

`mmap` 映射文件时，用的是同一份页缓存。所以通过 `mmap` 改的内容，`read` 马上看得到。

---

## 6. folio、`address_space` 和 iomap

页缓存按文件组织：每个 `inode` 有一个 `address_space`（`i_mapping`），里面是一个以「文件内第几页」为下标的 xarray。元素是 **folio**（[第 12 章](../ch12_buddy/README.md)）：2 的幂个连续页。一个大 folio 顶很多个单页，查找、标脏、回收都少做很多次。6.18 的 ext4 在多数文件上已经会用大 folio。

`address_space_operations` 是缓存和磁盘之间的接口：

| 函数 | 什么时候调 |
|---|---|
| `read_folio`、`readahead` | 缓存里没有，从盘上读进来 |
| `write_begin`、`write_end` | 缓冲写的前后 |
| `dirty_folio` | 页被标脏 |
| `writepages` | 回写，把脏页写出去 |

读写都要回答同一个问题：**文件的这一段在盘上哪里？** 老办法是 `buffer_head`：每一块配一个小结构，一块一块地问。**iomap** 是新办法：文件系统回答一个区间，「从偏移 X 起长 L，对应盘上扇区 Y」或「这是空洞」，通用代码据此拼出大的 I/O。

6.18 里两套并存。XFS 的缓冲读写走 iomap；ext4 只有直接 I/O 走 iomap（`iomap_dio_rw`），缓冲写还是上面的 `write_begin` 这条路。

---

## 7. 回写和 fsync

![write() 返回了，数据在哪里？](images/ch27_fsync.svg)

脏页由**回写（writeback）**线程写出（`fs/fs-writeback.c` 的 `wb_workfn`，跑在工作队列上）。触发它的主要有这几种，括号里是我们虚拟机里读到的默认值：

- 定时：每 `dirty_writeback_centisecs`（500，即 5 秒）醒一次，写出脏了超过 `dirty_expire_centisecs`（3000，即 30 秒）的数据。
- 脏页占可用内存超过 `dirty_background_ratio`（10%）：后台开始写。
- 超过 `dirty_ratio`（20%）：正在 `write` 的进程被 `balance_dirty_pages` 拖慢，逼它别写得比盘快。
- 有人调 `sync`、`fsync`，或要回收内存。

手算：4 GiB 可用内存的机器，大约 400 MiB 脏页开始后台回写，800 MiB 时写入进程被限速。

**`fsync(fd)`** 让这个文件当场落盘，落完才返回。`ext4_sync_file()` 做三步：`file_write_and_wait_range()` 写数据页并等完；让包含它元数据的日志事务提交；需要的话让盘冲刷自己的缓存。

盘也有缓存。块层用两个标志控制顺序：**PREFLUSH** 表示「先把你缓存里的东西写到介质上，再做这条」；**FUA** 表示「这条数据到了介质上才算完成」。盘不支持 FUA 时，块层在写完之后再冲刷一次来代替。

两个容易忽略的点：

- **错误要检查。** 回写失败时错误记在 `address_space` 上（`errseq_t`），下一次 `fsync` 返回它。同一个错误对每个打开的文件只报一次，而失败的页通常不再是脏页，重试 `fsync` 成功并不说明数据写进去了。
- **新建文件还要 `fsync` 目录。** 名字记在父目录里。可移植的写法是：写临时文件、`fsync` 它、`rename` 成正式名字、再 `fsync` 目录。

---

## 8. 日志：掉电后结构不能坏

追加一个块要改好几处：块位图、inode、组描述符，也许还有 extent 树。改到一半掉电，盘上就自相矛盾了。

**日志（journal）**的办法是：先把要改的元数据块的新内容写进一块专门的区域，写一个「提交记录」表示这批完整了，之后才慢慢写回原来的位置（checkpoint）。开机时只看日志：有提交记录的事务重做一遍，没有的整个丢掉。一批修改要么全生效，要么全不生效。

ext4 的日志由 **jbd2** 实现（`fs/jbd2/`），内核线程叫 `jbd2/<设备>-8`，默认最多 5 秒提交一次。三种模式：

| 挂载选项 | 数据怎么办 | 特点 |
|---|---|---|
| `data=journal` | 数据也先进日志 | 数据写两遍，最保守 |
| `data=ordered`（默认） | 只记元数据；提交前先把相关数据写到原位 | 新元数据不会指向还没写的垃圾 |
| `data=writeback` | 只记元数据，不管顺序 | 限制最少，崩溃后文件里可能出现旧内容 |

对缓冲写，6.18 的默认配置还有一道保险：回写给新数据分配块时，先标成「未写入（unwritten）」，数据到盘后才改成已写入，这个改动也走日志。所以中途掉电，读到的是零，不是那些块上别人的旧数据；上面两种模式的差别，主要出现在不走这条路的时候（比如用 `nodelalloc` 挂载）。这一段按源码写（`fs/ext4/inode.c`），没有做掉电实验；`data=writeback` 也没有在本环境挂载过。

日志保证的是**文件系统结构一致**，不保证你刚 `write` 的东西还在。要后者，用 `fsync`。

---

## 9. 磁盘上的 ext4

![ext4 在磁盘上长什么样](images/ch27_ext4.svg)

ext4 把分区切成**块组（block group）**。固定位置只有一个：**超级块**在开头偏移 1024 字节处，写着块大小、每组多少 inode 等等。后面是**组描述符表**，每组一项，写着这组的位图和 inode 表从哪一块开始。

按编号找 inode 是纯算术。inode 从 1 编号，设每组 2048 个，找 3020 号：

```
组     = (3020 - 1) / 2048 = 1
组内号 = (3020 - 1) % 2048 = 971
字节偏移 = 组 1 的 inode 表起始块 × 块大小 + 971 × 256
```

inode 里有 60 字节的 `i_block`，现在放的是 **extent 树**的根。一个 **extent** 说「文件第 A 块起的 N 块，放在盘上第 B 块起」，占 12 字节，一个最长 32768 块。根节点装得下 4 项；装不下就变成树，内部节点指向下一层的块。没有任何 extent 覆盖的地方是**空洞（hole）**，读出来是零。

**目录**也是文件，内容是一串变长记录：inode 号、记录长度、名字长度、名字。大目录另外带一棵按名字哈希的索引（htree），这样不必从头扫。

Lab 27/1 让你用一个普通的用户态程序把这些一层层读出来。

---

## 10. 块层：从 bio 到 request

文件系统交给块层的单位是 **bio**（`include/linux/blk_types.h`）：

| 字段 | 内容 |
|---|---|
| `bi_bdev` | 哪个块设备 |
| `bi_opf` | 读、写、冲刷，加上 `REQ_SYNC`、`REQ_FUA` 等标志 |
| `bi_iter` | 起始扇区（固定按 512 字节算）、剩多少字节 |
| `bi_io_vec` | 一组「页、偏移、长度」：内存在哪 |
| `bi_end_io` | 做完后调谁 |

`submit_bio()` 交出去就返回，结果通过 `bi_end_io` 回来，可能在中断里。

![七个 bio 合成一个 request](images/ch27_bio.svg)

驱动收到的是 **request**：一段连续扇区上的一次操作，可以装好几个 bio。转换发生在 `blk_mq_submit_bio()`（`block/blk-mq.c`），删掉细节后：

```c
	bio = __bio_split_to_limits(bio, &q->limits, &nr_segs);	/* 太大就切开 */
	/* ... */
	if (blk_mq_attempt_bio_merge(q, bio, nr_segs))		/* 能并进已有的 request */
		goto queue_exit;
	/* ... */
		rq = blk_mq_get_new_requests(q, plug, bio);	/* 否则领一个，含 tag */
	/* ... */
	blk_mq_bio_to_request(rq, bio, nr_segs);
	/* ... */
	if (plug) {
		blk_add_rq_to_plug(plug, rq);			/* 先攒在当前任务手里 */
		return;
	}
```

**plug（插塞）。** 提交者知道自己要连发一批时，先 `blk_start_plug()`，request 暂存在当前任务自己的链表上，不用抢任何共享的锁；`blk_finish_plug()`、任务要睡眠、或攒够一定数量时一起下发。相邻的 bio 就在这里合并。

---

## 11. blk-mq 和调度器

早年一个磁盘只有一个请求队列和一把锁，所有 CPU 排队抢它。机械盘每秒几百次时无所谓，NVMe 每秒上百万次时锁成了瓶颈。现在的块层叫 **blk-mq**（多队列）：

- 每个 CPU 一个软件队列，互不打扰。
- 若干**硬件队列**（`blk_mq_hw_ctx`），数量按设备来。NVMe 常常每个 CPU 一个。
- 每个在途请求领一个 **tag**，它是 `0` 到「队列深度 − 1」的编号。设备完成时报 tag，驱动立刻知道是哪个请求。

驱动要给的东西很少：一个 `blk_mq_tag_set`（几个硬件队列、多深），一张 `blk_mq_ops`，核心是 `queue_rq()`。它拿到 request 后 `blk_mq_start_request()`，把活交给硬件，硬件完成时 `blk_mq_end_request()`。没设 `BLK_MQ_F_BLOCKING` 时，`queue_rq()` 里不能睡眠。硬盘的能力（逻辑块大小、最大请求长度……）用 `struct queue_limits` 声明。

有的块设备根本不需要排队，比如镜像、LVM 这类叠在别的盘上面的。它们只实现 `->submit_bio()`，拿到 bio 改一改发给下层。Lab 27/2 两种都写。

**I/O 调度器**插在软件队列和硬件队列之间，决定下发顺序（本书的虚拟机只编进了 `mq-deadline`；`kyber`、`bfq` 两行按源码写，未在本环境验证）：

| 名字 | 做法 | 适合 |
|---|---|---|
| `none` | 不排序，直接发 | 快速多队列 SSD |
| `mq-deadline` | 按扇区排序，但给每个请求期限（读 500 ms，写 5 s），读优先 | 单队列盘、机械盘 |
| `kyber` | 限制在途数量来控制延迟 | 快设备、在意读延迟 |
| `bfq` | 按进程分配带宽 | 慢盘、桌面交互 |

默认值（`elevator_set_default()`）：只有一个硬件队列的设备用 `mq-deadline`，多队列的用 `none`。在 `/sys/block/<盘>/queue/scheduler` 里看和改。老的单队列调度器 CFQ 在 5.0 删掉了。

---

## 12. 缓冲、直接 I/O 和 io_uring

| 方式 | 经过页缓存 | 调用返回时 | 适合 |
|---|---|---|---|
| 缓冲 I/O（默认） | 是 | 写：数据在内存 | 绝大多数程序 |
| `O_DIRECT` | 否，DMA 直接对用户缓冲区 | 设备完成了传输 | 自己管缓存的数据库 |
| `O_SYNC`、`O_DSYNC` | 是（可与上面组合） | 每次写都像带了一次 `fsync` | 小量必须落盘的记录 |

`O_DIRECT` 要求偏移和长度按逻辑块对齐（内存地址也有要求），而且它**不等于落盘**：盘的缓存和文件元数据还要 `fdatasync`。

以上都是「怎么走」。「怎么提交」是另一件事：`read`、`write` 一次系统调用做一个、做完才返回；**io_uring** 在用户和内核之间共享两个环，提交环里放请求，完成环里取结果，一次系统调用可以交一大批，也可以完全不等。缓冲 I/O 和直接 I/O 都能用它提交。

---

## 13. 一个文件系统要登记什么

```
register_filesystem(&type)                     "有我这种文件系统"
mount → type->init_fs_context(fc)              准备一次挂载
      → fc->ops->parse_param()                 一个个解析挂载选项
      → fc->ops->get_tree() → fill_super(sb)   读超级块，建根 inode 和根 dentry
之后   sb->s_op、inode->i_op、inode->i_fop、inode->i_mapping->a_ops
umount → type->kill_sb(sb)
```

内存文件系统 `ramfs`（`fs/ramfs/inode.c`）是最短的完整例子：

```c
static int ramfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	/* ... 块大小、magic、s_op ... */
	inode = ramfs_get_inode(sb, NULL, S_IFDIR | fsi->mount_opts.mode, 0);
	sb->s_root = d_make_root(inode);
	if (!sb->s_root)
		return -ENOMEM;

	return 0;
}

static int ramfs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, ramfs_fill_super);	/* 没有底层块设备 */
}
```

磁盘文件系统用 `get_tree_bdev()`，`fill_super` 里真的去读超级块。`libfs.c` 里还有一批现成的 `simple_*` 函数给内存文件系统用。

---

## 14. 版本差异

| 书和老文章里 | 6.18 |
|---|---|
| `file_system_type->mount` | 新代码写 `init_fs_context`（`->mount` 还在） |
| `->readpage`、`->readpages` | `->read_folio`、`->readahead` |
| `write_begin` 给 `struct page` | 给 `struct folio`，第一个参数是 `kiocb` |
| `->iterate` | `->iterate_shared` |
| `->mkdir` 返回 `int` | 返回 `struct dentry *` |
| `request_fn`、单队列、`blk_init_queue` | 只有 blk-mq 和 `submit_bio` |
| `alloc_disk` 之后 `blk_queue_logical_block_size()` | 先填 `struct queue_limits`，传给 `blk_mq_alloc_disk` 或 `blk_alloc_disk` |
| `BLK_MQ_F_SHOULD_MERGE` | 已删除 |
| `blkdev_get_by_path` | `bdev_file_open_by_path` |

---

## 15. 跑起来

给虚拟机接一块 ext4 盘，看一个文件的数据怎么到盘上。脚本是 [`demo/trace.sh`](demo/trace.sh)，在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
dir=$(mktemp -d); cp steps/ch27_vfs_block/demo/trace.sh $dir/
truncate -s 64M $dir/disk.img && mkfs.ext4 -q $dir/disk.img
QEMU_ARGS="-drive file=$dir/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0" \
  env/vm run -d $dir 'sh trace.sh'
```

开头：

```
scheduler: [none] mq-deadline , hardware queues: 2
Dirty:                 0 kB
Writeback:             0 kB
after writing 256 KiB:
Dirty:               256 kB
Writeback:             0 kB
```

`dd` 写完了 256 KiB，它们还记在 `Dirty` 里，盘上什么都没有（这个计数在各个 CPU 上分批汇总，有时会少几十 KiB）。接着 `sync`。下面是节选，跟踪行里的 `253,0 W 16520 + 512` 表示「设备号，操作，起始扇区 + 扇区数」。时间戳和扇区号每次可能不同。

```
kworker/u9:1-36  [000] .....  1.530334: block_bio_queue: 253,0 W 16520 + 512 [kworker/u9:1]
kworker/u9:1-36  [000] .....  1.531198: block_rq_issue: 253,0 W 262144 () 16520 + 512 be,0,4 [kworker/u9:1]
……
jbd2/vda-8-69    [001] .....  1.539105: block_bio_queue: 253,0 WSM 136 + 8 [jbd2/vda-8]
jbd2/vda-8-69    [001] .....  1.539505: block_bio_backmerge: 253,0 WSM 136 + 8 [jbd2/vda-8]
……
jbd2/vda-8-69    [001] .....  1.540744: block_rq_issue: 253,0 WSM 28672 () 128 + 56 be,0,3 [jbd2/vda-8]
jbd2/vda-8-69    [001] .....  1.541892: block_bio_queue: 253,0 FWFSM 184 + 8 [jbd2/vda-8]
kworker/1:1H-71  [001] .....  1.542042: block_rq_issue: 253,0 FF 0 () 0 + 0 none,0,0 [kworker/1:1H]
kworker/1:1H-71  [001] .....  1.543726: block_rq_issue: 253,0 WSM 4096 () 184 + 8 be,0,3 [kworker/1:1H]
kworker/1:1H-71  [001] .....  1.544035: block_rq_issue: 253,0 FF 0 () 0 + 0 none,0,0 [kworker/1:1H]
```

操作列的字母：`W` 写，`R` 读，`S` 同步，`M` 元数据，`A` 预读；开头的 `F` 是 PREFLUSH，`W` 后面的 `F` 是 FUA，单独的 `FF` 是一次冲刷。按时间顺序读：

1. 回写线程先把 256 KiB 数据作为一个请求写下去。
2. 然后 `jbd2`（`fs/jbd2/commit.c`）写日志：一个描述块加六个元数据块的副本，七个 4 KiB 的 bio 合成一个 56 扇区的请求。
3. 最后是提交块。bio 带着 PREFLUSH 和 FUA（`FWFSM`）；这块虚拟盘不支持 FUA，块层把它拆成三步：冲刷盘缓存（`FF`），写（`WSM`，`F` 没了），再冲刷一次（`FF`）。

数据先到，提交记录最后。这次的先后首先是 `sync` 自己安排的（先回写数据，再提交日志）；没人调 `sync`、由 `jbd2` 定时提交时，靠的是第 8 节的两个办法。

清掉缓存再 `cat`，一次读了 256 KiB，`RA` 表示预读：

```
cat-84  [000] .....  1.719927: block_bio_queue: 253,0 RA 16520 + 512 [cat]
```

只改 4 KiB 再 `fsync`（`dd conv=fsync`），照样走完「数据、日志、冲刷、提交记录」：

```
dd-87          [000] .....  1.802572: block_rq_issue: 253,0 WS 4096 () 16520 + 8 be,0,4 [dd]
jbd2/vda-8-69  [001] .....  1.804662: block_rq_issue: 253,0 WSM 4096 () 192 + 8 be,0,3 [jbd2/vda-8]
jbd2/vda-8-69  [001] .....  1.806589: block_bio_queue: 253,0 FWFSM 216 + 8 [jbd2/vda-8]
```

最后是缓存命中时的 `read()`，ftrace 的 `function_graph`（[第 24 章](../ch24_oops_ftrace/README.md)）只画了四层，没有任何块层函数：

```
 0)               |  vfs_read() {
 0)               |    rw_verify_area() {
 0) ! 177.136 us  |      security_file_permission();
 0) ! 395.584 us  |    }
 0)               |    ext4_file_read_iter() {
 0)               |      generic_file_read_iter() {
 0) # 1121.328 us |        filemap_read();
 0) # 1204.224 us |      }
 0) # 1255.184 us |    }
 0) # 1870.768 us |  }
```

时间大得离谱，是因为整台机器是模拟的，又开着跟踪。只看调用关系。

---

## 16. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `write` 成功就当数据安全了 | 掉电丢数据 | `fsync` 并检查返回值；新文件连目录一起 |
| `fsync` 失败后再调一次，成功就放心 | 失败的页可能已经不是脏页 | 按数据没写进去处理，重写 |
| 以为 `O_DIRECT` 就是落盘 | 盘缓存和元数据还没写 | 再加 `fdatasync` 或 `O_DSYNC` |
| 目录操作里拿 `inode` 找名字 | 硬链接时拿错 | 名字在 `dentry->d_name`，inode 没有名字 |
| 块驱动把扇区当 4 KiB | 数据写错位置 | `blk_rq_pos()` 的单位固定是 512 字节 |
| `queue_rq` 里 `msleep` 或 `GFP_KERNEL` 分配 | 睡眠告警或死锁 | 交给工作队列，或设 `BLK_MQ_F_BLOCKING` |
| `bi_end_io` 里直接做会睡眠的事 | 它可能在中断上下文 | `queue_work()` |
| 内存文件系统指望 dentry 一直在 | 回收后文件「消失」 | 自己存名字，`->lookup()` 找回来 |

---

## 17. Labs

| Lab | 做什么 | 难度 |
|---|---|---|
| [27/1　自己读一个 ext4 镜像](labs/lab1_ext4/README.md) | 用户程序：超级块、inode、extent 树、目录，按路径打印文件 | ★★ |
| [27/2　RAM disk 与 RAID1](labs/lab2_raid1/README.md) | 写一个 blk-mq 内存盘，再在两块盘上做镜像，坏一块照常读写 | ★★★ |
| [27/3　最小文件系统](labs/lab3_lkdfs/README.md) | 能挂载、建文件、读写、删除的内存文件系统 | ★★★ |

<!-- labs -->

---

## 18. 面试常见问题

<details><summary>inode、dentry、file 各是什么？为什么要分开？</summary>

`inode` 是文件本身：权限、大小、数据位置，没有名字。`dentry` 是一个名字到 inode 的缓存项。`file` 是一次打开，记着偏移和打开方式。分开之后，硬链接只是多一个 dentry，两次打开只是多一个 file，改名不碰数据。

</details>

<details><summary>一次缓冲 read() 从系统调用到磁盘经过什么？</summary>

fd 表找到 `file`，`vfs_read` 调它的 `read_iter`，多数磁盘文件系统走到 `filemap_read`。页缓存命中就复制给用户，结束。没命中则分配 folio、预读，文件系统把文件偏移换成扇区，构造 bio 交给块层，合并成 request 后到驱动。设备完成发中断，folio 置为 uptodate，睡着的读者被唤醒，再复制。

</details>

<details><summary>write() 返回后数据安全吗？fsync 做了什么？</summary>

不安全，通常只在页缓存里，最长几十秒后才回写。`fsync` 写出该文件的脏页并等完，提交它的元数据所在的日志事务，并保证盘的易失缓存被冲刷。返回错误时要当作数据没有写成功。

</details>

<details><summary>ext4 的 data=ordered 是什么意思？日志能保证什么？</summary>

日志只记元数据，但提交事务之前先把相关的新数据写到最终位置，所以崩溃后元数据不会指向没写过的块。日志保证文件系统结构一致、一个事务要么全有要么全无。它不保证最近的写入还在。

</details>

<details><summary>blk-mq 解决了什么问题？</summary>

旧块层一个队列一把锁，快设备上多核争这把锁，成了瓶颈。blk-mq 给每个 CPU 软件队列，按设备能力建多个硬件队列，用 tag 标识在途请求，完成时不用查找。NVMe 这类设备可以做到 CPU 与硬件队列一一对应。

</details>

<details><summary>bio 和 request 有什么区别？</summary>

bio 是上层提交的 I/O 描述：设备、扇区、一组内存段、完成回调。request 是块层交给驱动的工作单，带 tag，可以包含若干扇区相邻的 bio。叠在别的盘上的驱动（镜像、device mapper）直接处理 bio，不经过 request。

</details>

<details><summary>删掉一个正在被写的日志文件，df 为什么没变化？</summary>

`unlink` 只删了名字。进程还开着它，`inode` 的引用不为零，数据块不能释放。用 `lsof | grep deleted` 找到进程，让它关闭或重启；也可以通过 `/proc/<pid>/fd/<n>` 把它清空。

</details>

---

## 19. 练习

1. 块大小 4 KiB，每组 8192 个 inode，inode 大小 256 字节。inode 20000 在第几组、组内第几个、在该组 inode 表的第几块？

<details><summary>答案</summary>

组 = 19999 / 8192 = 2；组内号 = 19999 − 16384 = 3615。一块放 16 个 inode，3615 / 16 = 225，即第 225 块（从 0 数）里的第 15 个。

</details>

2. 一个 1 GiB 的文件在盘上完全连续。至少要几个 extent？inode 里装得下吗？

<details><summary>答案</summary>

1 GiB = 262144 块（4 KiB），一个 extent 最多 32768 块，至少 8 个。根节点只装 4 个，所以树的深度至少是 1。

</details>

3. 用 `data=writeback` 挂载，日志不再保证哪条顺序？按第 8 节，6.18 默认配置下掉电后会读到别人的旧数据吗？

<details><summary>答案</summary>

不再保证「数据先写完，再提交元数据」，所以文件大小可能已经变大而数据还没到。默认配置下，回写新分配的块在数据到盘前标着「未写入」，读到的是零；不走这条路时（如 `nodelalloc`），才可能露出那些块上原来的内容。

</details>

---

## 本章小结

- VFS 用几种对象和函数表把不同文件系统装进同一套系统调用。
- `inode` 是文件，`dentry` 是名字（缓存），`file` 是一次打开，`super_block` 是一次挂载。
- 读写默认经过页缓存；`write` 返回不代表落盘。
- 回写按时间和脏页比例触发；要确定性就用 `fsync` 并检查错误。
- 日志保证结构一致，不保证最近的数据还在。
- 块层收 bio，经合并和调度变成 request，blk-mq 按队列分发给驱动。
- 写文件系统就是填表；写块驱动是填 `queue_rq` 或 `submit_bio`。

---

上一章：[第 26 章 宕机分析：kdump 与 crash](../ch26_kdump_crash/README.md)　｜　下一章：[第 28 章 网络：从 socket 到网卡](../ch28_net/README.md)
