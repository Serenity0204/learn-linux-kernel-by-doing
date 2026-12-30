# Lab 27/2　RAM disk 与 RAID1

> **你会做出**：两块 blk-mq 内存盘 `/dev/lkdrd0`、`/dev/lkdrd1`，再在上面叠一个镜像盘 `/dev/lkdm0`，任意一块盘出错时读写照常。  
> **难度**：★★★  
> **需要先会**：[第 27 章](../../README.md)第 10、11 节，[第 06 章](../../../ch06_modules/README.md)

---

## 目标

```
✓ 第 1 步：两块 RAM disk 出现，大小正确
✓ 第 2 步：queue_rq：读写数据
✓ 第 3 步：镜像：写到两条腿
✓ 第 4 步：镜像：读，坏一条腿时换另一条
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch27/2 1     # fails for now
```

代码在 `my/`：`lkdrd.c` 是内存盘（第 1、2 步），`lkdm.c` 是镜像（第 3、4 步）。内存盘里的故障开关 `/sys/block/lkdrdN/fail` 已经写好：写 1 后这块盘的请求全部返回 I/O 错误。镜像里的数据结构、打开下层设备、建盘和清理也给了。`user/blk.c` 用 `O_DIRECT` 读写，绕开页缓存，保证每次都真的到达驱动。

测试时终端里会夹着内核打印的 `I/O error, dev lkdrd0, ...`，那是故意注入的故障。

### 查错用的内核（可选，但值得编）

四步测试在默认内核上就能判对错。可是块驱动最常见的几类错误（用了已释放的请求、锁的顺序不对、忘了释放），要 KASAN、lockdep、kmemleak 才看得见。写完之后在这样的内核上再跑一遍。

这里**不能直接用 `debug` 内核**。它开着 `CONFIG_DEBUG_KOBJECT_RELEASE`：故意把 kobject 的清理推迟 1–4 秒，好抓出「还没清理完就释放了内存」的代码。6.18 的块层正好有这样一处：`disk_release()`（`block/genhd.c`）放掉 `gendisk` 里内嵌的 `queue_kobj` 之后，马上释放整个 `gendisk`，推迟用的定时器就留在已释放的内存里。另外，磁盘本身的释放也被推迟，如果这时模块已经卸载，内核读它的 `disk->fops` 会 Oops。这不是你的驱动写错了：任何块设备删盘都一样，树内的 `zram` 反复增删盘，KASAN 照样报 use-after-free。驱动绕不开它。

所以另编一个 `blkdebug` 内核：和 `debug` 完全一样，只去掉这一个选项（`env/configs/blkdebug.config`）。编一次约 20 分钟（4 核，同时还有别的任务在跑时测得），占 2 GB 磁盘：

```bash
env/build-kernel.sh blkdebug
CONFIG=blkdebug env/lab test ch27/2      # after you finish step 4
```

---

## 第 1 步　让盘出现

**做什么**：写 `lkdrd_create()` 和 `lkdrd_destroy()`。

**为什么**：一块盘 = 内存（存数据）+ tag set（队列有多少、多深）+ gendisk（名字、容量、能力）。

**动手**：`TODO(1)`。用到 `vzalloc`、`blk_mq_alloc_sq_tag_set`、`struct queue_limits`、`blk_mq_alloc_disk`、`set_capacity`（单位是 512 字节扇区）、`device_add_disk`。拆的顺序反过来：`del_gendisk`、`put_disk`、`blk_mq_free_tag_set`、`vfree`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：两块 RAM disk 出现，大小正确
    /dev/lkdrd0 is missing
```

改对后是 `✓ 第 1 步：两块 RAM disk 出现，大小正确`。

注意：`device_add_disk` 执行过程中请求就会到达（内核要读扇区 0 找分区表）。此时 `queue_rq` 还没写，所以会看到一条读错误。之后的字段赋值都要在它之前完成。

---

## 第 2 步　搬数据

**做什么**：在 `lkdrd_queue_rq()` 里处理读和写。

**为什么**：这就是块驱动的全部工作：把 request 里描述的内存和「介质」对上。

**动手**：`TODO(2)`。起始扇区 `blk_rq_pos(rq)`；`rq_for_each_segment` 一段段给出 `bio_vec`；`memcpy_from_bvec`、`memcpy_to_bvec` 负责映射页并复制。最后 `blk_mq_end_request(rq, BLK_STS_OK)`。别的操作返回 `BLK_STS_NOTSUPP`。

**你应该看到**：`✓ 第 2 步：queue_rq：读写数据`。

<details><summary>提示</summary>

一个 request 可能有很多段，段与段的内存不连续，但盘上位置连续。所以盘上指针每段往后移 `bvec.bv_len`。

</details>

---

## 第 3 步　镜像：写两份

**做什么**：让 `lkdm_submit_bio()` 处理写：给每条活着的腿发一个克隆 bio，全部完成后结束原始 bio。至少一条成功就算成功。

**为什么**：`lkdm` 不需要队列，它只改一改 bio 往下发，所以实现 `->submit_bio` 而不是 blk-mq。

**动手**：`TODO(3)`。给你的 `struct lkdm_io` 是每个原始 bio 的账本。`bio_alloc_clone()`（从 `mirror.bio_set` 分配）得到指向同一批数据页的新 bio；设 `bi_end_io`、`bi_private`，`submit_bio_noacct()` 发出。完成回调里看 `bi_status`，`bio_put()` 克隆，用 `atomic_dec_and_test()` 判断是不是最后一个。结束原始 bio 用 `lkdm_finish()`。

**你应该看到**：`✓ 第 3 步：镜像：写到两条腿`。

给你的 `bioset_init()` 带着 `BIOSET_NEED_RESCUER`，原因值得记住：在 `->submit_bio` 里发出的 bio 要等函数返回才真正下发，而你要连着分配两个克隆。内存紧张、预留的 bio 用完时，第二次分配可能一直等第一个，而第一个永远发不出去。这个标志让一个救援线程替你把它发出去。

<details><summary>提示</summary>

`pending` 要在发第一个克隆**之前**设成总数。下层可能在 `submit_bio_noacct` 返回前就完成了，边发边加会让计数提早归零。

</details>

---

## 第 4 步　镜像：读和故障切换

**做什么**：读只发给一条腿；失败了换另一条重试。任何一条腿出过错就不再使用它。

**为什么**：出过错的盘可能漏掉了后来的写。即使它「恢复」了，读它也可能拿到旧数据，这比返回错误更糟。

**动手**：`TODO(4)`。完成回调可能在中断里，重试要交给 `mirror.wq`（`INIT_WORK` 已经做好）。写一个函数把腿标记为 `dead`，写和读都用它。两条腿都死了返回 `BLK_STS_IOERR`。

**你应该看到**：

```
✓ 第 1 步：两块 RAM disk 出现，大小正确
✓ 第 2 步：queue_rq：读写数据
✓ 第 3 步：镜像：写到两条腿
✓ 第 4 步：镜像：读，坏一条腿时换另一条
```

手动试（`env/lab shell ch27/2`）：

```
# insmod lkdrd.ko; insmod lkdm.ko; cat /proc/partitions
major minor  #blocks  name

   1        0       4096 ram0
   1        1       4096 ram1
 259        0      16384 lkdrd0
 259        1      16384 lkdrd1
 259        2      16384 lkdm0
# ./user/blk write /dev/lkdm0 0 64 1
# echo 1 > /sys/block/lkdrd0/fail
# ./user/blk check /dev/lkdm0 0 64 1 && echo read ok
read ok
```

---

## 做完了？

对照 `solution/`。然后想想这个镜像离 `md` 的 RAID1 还差什么：它没有把「哪条腿坏了」记到盘上，重新加载模块就忘了；换上新盘后不会把数据同步过去；写到一半掉电，两条腿可能不一样，也没人发现。它也没有声明自己带写缓存，冲刷请求在它这一层就被块层去掉、到不了两条腿：内存盘没有缓存所以没事，拿带写缓存的真盘当腿就不安全。

## 想更进一步

- 读在两条腿之间轮流，量一量有没有变快（内存盘上多半看不出，为什么？）。
- 加一个 `rebuild`：把好腿整盘复制到换上来的腿，期间新的写怎么办？
- 把内存盘改成两个硬件队列，看 `/sys/block/lkdrd0/mq/`。

回到：[第 27 章](../../README.md)
