# Lab 07/2　留言板：cdev、misc 和 seq_file

> **你会做出**：`/dev/board0` 到 `/dev/board3` 四个窗口收留言，`/dev/boardctl` 管理它们，`/proc` 和 debugfs 把整张留言列表读出来。  
> **难度**：★★★  
> **需要先会**：[Lab 07/1](../lab1_fifo/README.md)、[第 07 章](../../README.md)第 8 节和第 11 节

## 目标

Lab 07/1 用 misc 设备，一行就有了节点。这次走完整的路，亲手把 cdev、设备类、设备节点一样样建出来，再和 misc 对比。然后解决另一个问题：列表可能有上千条，`/proc` 文件怎么一段一段地读给用户？

做完之后，虚拟机里是这样的：

```
# insmod board_drv.ko
# ls -l /dev/board*
crw-------    1 root     0         250,   0 Dec 29 02:32 /dev/board0
crw-------    1 root     0         250,   1 Dec 29 02:32 /dev/board1
crw-------    1 root     0         250,   2 Dec 29 02:32 /dev/board2
crw-------    1 root     0         250,   3 Dec 29 02:32 /dev/board3
crw-------    1 root     0          10, 257 Dec 29 02:32 /dev/boardctl
# echo hello > /dev/board0
# echo "apple pie" > /dev/board3
# cat /proc/board
0 board0 hello
1 board3 apple pie
# cat /sys/kernel/debug/board/records
id minor len text
0 0 5 hello
1 3 9 apple pie
# cat /dev/boardctl
count 2
```

前四个节点共用一个动态申请的主设备号（这里是 250），只靠次设备号区分。`boardctl` 是 misc 设备，主设备号固定是 10。

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch07/2 1     # fails for now
```

**你只改 `my/board_drv.c`。** 起始代码能编译、能加载，什么都不做。里面给了头文件、常量和一条留言的结构 `struct record`。测试会加载模块，所以每一步都要同时写好 `board_exit()` 里对应的撤销代码：漏掉一样，下一次 `insmod` 多半失败。

---

## 第 1 步　申请号码，登记 cdev

**做什么**：用 `alloc_chrdev_region()` 申请名为 `board` 的 4 个次设备号（0–3），用一个 `struct cdev` 对象把它们都接到同一张 `file_operations` 上。

**为什么**：这是 `misc_register()` 在背后帮你省掉的部分。一个驱动要管几块相同的硬件时，常见做法就是一个主设备号、一段连续的次设备号。

**动手**：

- 先 `alloc_chrdev_region(&base, 0, BOARD_NR, "board")`。
- 再用 `cdev_alloc()` 分配 cdev，填 `->ops` 和 `->owner`，然后 `cdev_add()`。它的最后一个参数是次设备号的个数。
- 这一步 `file_operations` 只要有 `.owner`。
- 别用静态的 `struct cdev` 加 `cdev_init()`，原因见第 07 章第 8.1 节：清理可能发生在 `rmmod` 之后。
- 撤销用 `cdev_del()`。`cdev_add()` 失败时改用 `kobject_put(&cdev->kobj)` 释放。
- `board_init` 里后面的调用失败时，要用 `goto` 按相反顺序撤销前面已经做成的。

**你应该看到**：

```
✓ 第 1 步：cdev：申请号码，登记 4 个次设备号
```

这时 `/dev` 里还没有节点，测试自己用 `mknod` 建临时的。它还确认次设备号 4 打不开。

---

## 第 2 步　让节点自己出现

**做什么**：建一个名为 `board` 的设备类，给每个次设备号建一个设备：`/dev/board0` 到 `/dev/board3`。

**为什么**：节点是 devtmpfs 在“设备模型里多了一个设备”时建的（第 07 章第 8.2 节）。光有 cdev 没有设备，所以没有节点。

**动手**：

- `class_create("board")`。6.18 只要一个名字参数，老文章里的 `class_create(THIS_MODULE, "board")` 编译不过。
- 循环里 `device_create(cls, NULL, base + i, NULL, "board%d", i)`。
- 这两个函数失败时返回错误指针，用 `IS_ERR()` 和 `PTR_ERR()`。
- 撤销用 `device_destroy()`、`class_destroy()`。第 3 个设备建失败时，只撤销前面建好的。

**你应该看到**：

```
✓ 第 2 步：class 和 device：节点自动出现
```

---

## 第 3 步　留言链表和控制设备

**做什么**：往 `/dev/boardN` 每 `write` 一次就是一条留言，挂到一张链表的末尾。再用 misc 设备 `/dev/boardctl`：读它得到 `count N`，写 `clear` 删掉全部留言。

**为什么**：后两步要读的就是这张链表。同时你能直接比较两条路：`boardctl` 只要一个 `misc_register()`。

**动手**：

- 规则：一条留言最多 63 字节（`count >= BOARD_TEXT` 返回 `-EINVAL`）；去掉末尾的换行，中间还有换行也是 `-EINVAL`；最多 `BOARD_MAX` 条，再多返回 `-ENOSPC`。
- 次设备号用 `iminor(file_inode(file))` 取。
- 定义链表、一个 `mutex` 和计数器。链表、条数、下一个编号都在锁里访问。`kzalloc` 和 `copy_from_user` 可能睡眠，放在拿锁之前做。
- 读 `boardctl`：拼好一行，交给 `simple_read_from_buffer()`，它会处理 `ppos`。
- 写 `clear`：`sysfs_streq()` 比较字符串时不在乎末尾的换行。删链表用 `list_for_each_entry_safe()`。
- 卸载时也要清空链表。

**你应该看到**：

```
✓ 第 3 步：消息链表、锁和 misc 控制设备
```

---

## 第 4 步　/proc/board：真正的迭代器

**做什么**：`cat /proc/board` 每条留言一行：`编号 board次设备号 内容`。用 `struct seq_operations` 的四个函数实现，不用 `single_open`。

**为什么**：`single_open` 在第一次 `read` 时把整个文件生成到一块内存里，列表越长，这块内存越大。迭代器一次只生成够这次 `read` 用的几条，记住位置，下次接着来。

| 函数 | 什么时候调用 | 你做什么 |
|---|---|---|
| `start(m, pos)` | 每次 `read` 开始生成时 | 拿锁，返回第 `*pos` 条；没有就返回 `NULL` |
| `show(m, v)` | 每一条 | 用 `seq_printf()` 打印 `v` |
| `next(m, v, pos)` | 取下一条 | `*pos` 加 1，返回下一条或 `NULL` |
| `stop(m, v)` | 这一轮结束时 | 放锁 |

关键在两次 `read` 之间：**锁放开了**，别人可以增删。所以不能保存上一条的指针，下次 `start` 要按位置号从链表头重新数。

**动手**：

- 链表有现成的帮手：`seq_list_start()`、`seq_list_next()`，返回值是 `struct list_head *`。
- `start` 即使返回 `NULL`，`stop` 也会被调用。锁在 `start` 里无条件拿，在 `stop` 里无条件放。
- 用 `proc_create_seq("board", 0444, NULL, &ops)` 建文件，`remove_proc_entry()` 删除。

**你应该看到**：

```
✓ 第 4 步：/proc/board：seq_file 迭代器
```

测试先只读 8 个字节，再发一条新留言，然后读完剩下的：迭代器能看到新留言，一次性生成的文件看不到。然后它在读到一半时清空列表，保存了指针的写法会访问到已经释放的内存。

<details><summary>提示：这几种失败是什么意思</summary>

- `a message posted during the read is missing`：用了 `single_open`，或在第一次 `read` 时自己拼好了全部内容。
- `the file does not end`：`next` 没有让 `*pos` 增加。
- `超过 30 秒没结束`：`stop` 没放锁，下一个要锁的进程永远等着。

</details>

---

## 第 5 步　debugfs 里带表头的版本

**做什么**：建 `/sys/kernel/debug/board/records`，第一行是表头 `id minor len text`，之后每条留言一行。

**为什么**：调试文件经常要表头。表头占一个“位置”，这是迭代器里容易写错的地方：位置 0 是表头，第 n 条留言在位置 n+1。

**动手**：

- `start` 改用 `seq_list_start_head()`：位置 0 时它返回链表头本身。`show` 里看到 `v == &records`（你的链表头）就打印表头。
- `next` 和 `stop` 可以直接用第 4 步的。
- `DEFINE_SEQ_ATTRIBUTE(records)` 会用名为 `records_sops` 的操作表生成 `records_fops`，交给 `debugfs_create_file()`。
- 卸载用 `debugfs_remove_recursive()`。

**你应该看到**：

```
✓ 第 5 步：debugfs：带表头的迭代器，并发读写
```

最后 4 个写者、2 个读者和一个清空者同时跑。建议再用 debug 内核跑一遍，锁用错时 KASAN 或 lockdep 更可能报出来：先 `env/build-kernel.sh debug`，再 `CONFIG=debug env/lab test ch07/2`。

---

## 做完了？

`env/lab test ch07/2` 五行全是 `✓`。对照 `solution/board_drv.c`，重点看 `board_init()` 的错误路径：每个标签撤销了什么？为什么 `err_region` 后面还要清链表？

## 想更进一步

- 让 `cat /dev/board2` 只读出 2 号窗口的留言。`open` 里可以用 `seq_open_private()`，把次设备号记在私有数据里，迭代时跳过别的。
- 现在每次 `start` 都从头数，读完 n 条一共要走约 n² 步。想想能记住什么，又怎样知道记住的指针还有效。
- 设备节点的权限是 0600。查一查 `struct class` 的 `devnode` 回调，让普通用户也能留言。

回到：[第 07 章](../../README.md)
