# 第 07 章　字符设备：让用户程序和内核说话

> **这一章你会得到**：自己写一个驱动，让 `cat`、`echo` 和你的 C 程序直接跟内核代码对话。  
> **内核源码**：`fs/char_dev.c`、`fs/read_write.c`、`drivers/char/misc.c`、`include/linux/kfifo.h`  
> **Labs**：[Lab 07/1　写一根自己的管道 /dev/fifo0](labs/lab1_fifo/README.md)、[Lab 07/2　留言板：cdev、misc 和 seq_file](labs/lab2_seqfile/README.md)

---

## 1. 为什么需要字符设备？

上一章的模块只能在加载和卸载时做事，想看结果要翻 `dmesg`。用户程序没有办法叫它。

可是用户程序也不能直接调用内核函数：两边的权限和地址空间都不同，唯一的入口是系统调用。那么，每写一个驱动就要新增一个系统调用吗？

Unix 的答案是：**把设备装扮成文件**。系统调用还是 `open`、`read`、`write`、`close`、`ioctl` 这几个，只是打开的文件换成 `/dev` 里的一个节点，内核就把调用转给对应的驱动。

好处马上就有：`cat`、`echo`、重定向、文件权限全部能用，不用为你的设备写任何专门的工具。

设备大致分三类：

| 类型 | 怎么访问 | 例子 |
|---|---|---|
| 字符设备（character device） | 一串字节 | 串口、键盘、GPU 和各种传感器的控制接口 |
| 块设备（block device） | 按块随机读写，前面有缓存 | 磁盘、SSD |
| 网络设备（network device） | 收发数据包，用 socket，没有 `/dev` 节点 | 网卡 |

这一章只讲第一类。它最简单，做嵌入式和固件时也最常写。

---

## 2. 类比：服务窗口

![服务窗口类比](images/ch07_counter.svg)

想像一个政务大厅。你（用户程序）站在玻璃外面，办事员（驱动）坐在里面。

| 大厅里的东西 | 内核里的东西 |
|---|---|
| 窗口号 | 设备号（主设备号 + 次设备号） |
| 门口的指示牌 | `/dev` 里的设备节点 |
| 窗口的业务清单 | `struct file_operations` |
| 办事员 | 你的驱动代码 |
| 你手上的号码单 | `struct file`（每次 `open` 一张） |
| 递物口 | `copy_to_user()` / `copy_from_user()` |
| 里面的仓库 | 内核缓冲区 |

两条规矩记住就好：顾客进不了柜台里面；办事员也不会照着顾客写的地址直接伸手去拿。

---

## 3. 设备号：窗口号

设备节点里没有数据，只记着「类型」和「设备号」。用 `ls -l` 看，大小的位置换成了两个数字：

```
crw-------    1 root     0          10, 257 Dec 28 15:09 /dev/hello
```

开头的 `c` 表示字符设备。`10` 是**主设备号（major number）**，决定交给哪个驱动。`257` 是**次设备号（minor number）**，由那个驱动自己解释，通常用来区分第几个设备。

内核把两个号码放进一个 32 位的 `dev_t`：高 12 位是主设备号，低 20 位是次设备号（`include/linux/kdev_t.h`）。

![dev_t 的位](images/ch07_dev_t.svg)

**手算**：`/dev/hello` 是 10 : 257。

1. 主设备号左移 20 位：10 × 1048576 = 10485760。
2. 加上次设备号：10485760 + 257 = 10486017，也就是 `0x00A00101`。
3. 反过来：`0x00A00101 >> 20` 得 10；`0x00A00101 & 0xFFFFF` 得 `0x101` = 257。

代码里用 `MKDEV()`、`MAJOR()`、`MINOR()`，不要自己移位。用户态程序看到的设备号位排法和内核里不一样，那边要用 `major()`、`minor()`。

---

## 4. 从 open() 到你的函数

![open 时接线](images/ch07_open_path.svg)

三个结构体要分清楚：

- `struct inode`：代表磁盘（或内存文件系统）上的**那个节点**。一个节点只有一个。
- `struct file`：代表**一次打开**。打开三次就有三个，各有自己的读写位置 `f_pos`。
- `struct cdev`：代表内核里登记过的**字符设备**。

`open("/dev/xxx")` 时，VFS 发现这是字符设备节点，先给 `struct file` 装上通用的 `def_chr_fops`。它只有一个有用的动作：`chrdev_open`。

`fs/char_dev.c` 的 `chrdev_open()`：

```c
p = inode->i_cdev;
if (!p) {
	/* ... */
	kobj = kobj_lookup(cdev_map, inode->i_rdev, &idx);
	if (!kobj)
		return -ENXIO;
	new = container_of(kobj, struct cdev, kobj);
	/* ... cache it in inode->i_cdev ... */
}
/* ... */
fops = fops_get(p->ops);
if (!fops)
	goto out_cdev_put;

replace_fops(filp, fops);
if (filp->f_op->open) {
	ret = filp->f_op->open(inode, filp);
	/* ... */
}
```

读法：用设备号在 `cdev_map` 里找到你的 `cdev`，把 `file` 的操作表**整个换成你的**，再调用你的 `open`。找不到就返回 `-ENXIO`。

之后的 `read()` 就很短了。`fs/read_write.c` 的 `vfs_read()`：

```c
if (!(file->f_mode & FMODE_READ))
	return -EBADF;
/* ... */
if (unlikely(!access_ok(buf, count)))
	return -EFAULT;
/* ... */
if (file->f_op->read)
	ret = file->f_op->read(file, buf, count, pos);
else if (file->f_op->read_iter)
	ret = new_sync_read(file, buf, count, pos);
else
	ret = -EINVAL;
```

VFS 先检查打开模式和用户缓冲区的地址范围，然后直接调用你的函数。你的返回值就是用户拿到的返回值（负数会变成 `-1` 加 `errno`）。

---

## 5. file_operations：业务清单

驱动要做的事，就是填一张函数指针表：

```c
static const struct file_operations my_fops = {
	.owner          = THIS_MODULE,
	.open           = my_open,
	.release        = my_release,
	.read           = my_read,
	.write          = my_write,
	.unlocked_ioctl = my_ioctl,
};
```

| 成员 | 什么时候被调用 | 不填会怎样 |
|---|---|---|
| `open` | 每次 `open()` | 打开直接成功 |
| `release` | 这个 `struct file` 的**最后一个引用**消失时 | 什么都不做 |
| `read` / `write` | `read()` / `write()` | 返回 `-EINVAL` |
| `unlocked_ioctl` | `ioctl()` | 返回 `-ENOTTY` |
| `llseek` | `lseek()` | 这个文件不能 seek（`-ESPIPE`） |

两个容易弄错的地方：

- `release` 不等于 `close()`。`dup()` 或 `fork()` 之后，几个 fd 指向同一个 `struct file`，全部关掉才调用一次。
- `.owner = THIS_MODULE` 让内核在设备打开期间给模块加引用计数，这时 `rmmod` 会被拒绝，不会把正在执行的代码卸掉。

阻塞、`poll`、`fasync` 留到[第 08 章](../ch08_waiting/README.md)。

---

## 6. read 和 write 的返回值

这是和用户程序的合约，`cat`、`cp`、libc 全都依赖它。

| 返回值 | `read` 的意思 | `write` 的意思 |
|---|---|---|
| 正数 n | 给了你 n 字节，可以比你要的少 | 收下了 n 字节，可以比你给的少 |
| 0 | **文件结束（EOF）** | 只应该在 `count` 为 0 时出现 |
| 负数 | 出错，例如 `-EFAULT` | 出错，例如 `-ENOSPC` |

比要求的少叫**短读（short read）**和**短写（short write）**，是正常现象。好的用户程序会用循环把剩下的处理完。

`ppos` 指向这次打开的当前位置。「像普通文件」的设备靠它记住读到哪里，读完要返回 0：

```c
if (*ppos >= len)
	return 0;			/* end of file */
count = min_t(size_t, count, len - *ppos);
if (copy_to_user(buf, text + *ppos, count))
	return -EFAULT;
*ppos += count;
return count;
```

**手算**：`len` 是 22，程序每次要 10 字节。

| 第几次 | 进来时 `*ppos` | 返回 | 出去时 `*ppos` |
|---|---|---|---|
| 1 | 0 | 10 | 10 |
| 2 | 10 | 10 | 20 |
| 3 | 20 | 2（短读） | 22 |
| 4 | 22 | 0（EOF） | 22 |

如果忘了检查和推进 `*ppos`，每次都返回数据，`cat` 会永远印下去。内核提供的 `simple_read_from_buffer()` 做的就是上面这几行。

像管道那样的设备不需要位置：数据读走就没了。lab 里两种都会写到。

---

## 7. copy_to_user 和 copy_from_user

`read` 收到的 `buf` 是**用户给的地址**。它标着 `__user`，意思是：不要直接用。

```c
memcpy(buf, text, count);		/* wrong: never do this */
```

原因有三个：

1. 地址可能是坏的。内核代码直接访问它，结果是 oops，而不是给用户一个错误码。
2. 地址可能故意指向内核内存。照着写，就等于让任何用户改内核。这是安全漏洞。
3. 那一页可能暂时不在内存里，要先处理缺页。

`copy_to_user()` 和 `copy_from_user()` 会检查范围，也能从缺页里正确地回来。

危险的是：在没有保护的机器上，直接解引用**碰巧能用**，测试全过，漏洞却留了下来。本书的内核打开了 ARM64 的用户访问保护（PAN，`CONFIG_ARM64_SW_TTBR0_PAN`），一碰就 oops：

```
Unable to handle kernel access to user memory outside uaccess routines at virtual address 0000ffffb7da4000
```

这两个函数的返回值是**还没复制成功的字节数**，不是错误码。0 表示全部成功。

```c
if (copy_from_user(kbuf, buf, count))
	return -EFAULT;			/* turn it into an errno yourself */
```

它们可能睡眠，所以不能在持有 spinlock 时调用（[第 20 章](../ch20_spinlock/README.md)起会讲）。mutex 可以。

---

## 8. 注册设备：两条路

### 8.1 完整的路：cdev 三步

```c
ret = alloc_chrdev_region(&devno, 0, 1, "cdev_demo");	/* 1. number */
if (ret)
	return ret;

my_cdev = cdev_alloc();					/* 2. object */
if (!my_cdev) {
	ret = -ENOMEM;
	goto err_region;
}
my_cdev->ops = &my_fops;
my_cdev->owner = THIS_MODULE;

ret = cdev_add(my_cdev, devno, 1);			/* 3. go live */
if (ret)
	goto err_cdev;
return 0;

err_cdev:
	kobject_put(&my_cdev->kobj);	/* never added: just drop it */
err_region:
	unregister_chrdev_region(devno, 1);
	return ret;
```

- `alloc_chrdev_region` 动态申请一个主设备号，不会和别人撞。
- `cdev_add` **一返回，用户就可能打开设备**。要用的数据必须在这之前准备好。
- 出错时用 `goto` 跳到清理标签，按**相反顺序**撤销已经做完的步骤。卸载函数做的是同样的事。

完整代码在 [`demo/cdev_dev.c`](demo/cdev_dev.c)。加载它，你会发现一件事：**`/dev` 里什么都没有**。

```
# insmod cdev_dev.ko
# grep cdev_demo /proc/devices
250 cdev_demo
# ls /dev/cdev_demo
ls: /dev/cdev_demo: No such file or directory
# mknod /dev/cdev_demo c 250 0
# cat /dev/cdev_demo
via cdev
# rmmod cdev_dev
# cat /dev/cdev_demo
cat: can't open '/dev/cdev_demo': No such device or address
```

号码登记好了（`/proc/devices` 里有），节点没有。手动 `mknod` 之后才能 `cat`。`rmmod` 之后，手动建的节点还在，背后已经没人，得到 `ENXIO`。

**为什么用 `cdev_alloc()`，不用静态变量？** 很多书和现有驱动定义一个 `static struct cdev`，再用 `cdev_init()` 初始化。问题出在卸载时：`struct cdev` 里嵌着一个带引用计数的 `kobject`，`cdev_del()` 只是撤销登记、放掉一个引用；清理工作要等最后一个引用放掉才做，接口并不保证它在 `cdev_del()` 返回前做完。

在普通内核上，这样一个单独的 cdev 会当场清理完，因为别的引用只来自打开着的文件，而它们同时让 `rmmod` 失败。debug 内核开了 `CONFIG_DEBUG_KOBJECT_RELEASE`，专门打破「当场」这个假设：最后一次放手后，清理推迟 1–4 秒才做（`lib/kobject.c` 的 `kobject_release()`）。推迟用的定时器就放在 `kobject` 里面，对静态变量来说就是模块的内存。`rmmod` 把这块内存收回了，定时器还挂着。把 demo 改回静态写法，在 debug 内核上反复装卸几次，就撞上了：

```
BUG: KASAN: vmalloc-out-of-bounds in __run_timers+0x92c/0x958
...
Kernel panic - not syncing: Oops: Fatal exception in interrupt
```

记住这条规矩：**带引用计数的对象，内存什么时候释放要由引用计数决定**。`cdev_alloc()` 分配的 cdev 在堆上，最后一次放手时内核自己 `kfree`。如果想把 `cdev` 嵌进自己的设备结构，要让它跟着一个 `struct device` 的引用计数走（`cdev_device_add()`，设备模型在[第 10 章](../ch10_device_model/README.md)）。

### 8.2 简单的路：misc 设备

如果你只要一个设备，用 **misc device**。所有 misc 设备共用主设备号 10，各拿一个次设备号：

```c
static struct miscdevice hello_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "hello",
	.fops	= &hello_fops,
};

ret = misc_register(&hello_misc);
/* ... */
misc_deregister(&hello_misc);
```

为什么节点会自己出现？`misc_register()` 调用 `device_create_with_groups()`，在设备模型里建了一个**设备**。设备模型加入设备时，会请 **devtmpfs**（挂在 `/dev` 上的内存文件系统）建节点。前面的 cdev 三步只登记了号码和操作表，从没创建「设备」，所以没有节点。

`misc_open()` 还顺手做了一件事：调用你的 `open` 之前，把 `file->private_data` 指向你的 `struct miscdevice`。

| | cdev | misc |
|---|---|---|
| 主设备号 | 自己申请 | 固定 10 |
| 设备节点 | 另外 `device_create()` 或 `mknod` | 自动 |
| 适合 | 一个驱动管很多个设备 | 一个模块一两个设备 |

---

## 9. KFIFO：内核现成的环形缓冲区

一个写、一个读、先进先出，这种需求太常见了。内核提供 **KFIFO**。

```c
static DEFINE_KFIFO(fifo, unsigned char, 64);	/* size: a power of two */

ret = kfifo_from_user(&fifo, buf, count, &copied);	/* write() */
ret = kfifo_to_user(&fifo, buf, count, &copied);	/* read() */
```

返回值是 0 或 `-EFAULT`，实际搬了几个字节看 `copied`。装不下时只装得下多少装多少，空的时候 `copied` 是 0。

它的内部只有两个无符号整数 `in` 和 `out`。写入时 `in` 增加，读出时 `out` 增加，**两个都从不绕回**。要用的时候才算下标。

![KFIFO 的环](images/ch07_kfifo.svg)

**手算**（容量 8，掩码是 7）：

1. 写 `ABCDE`：`in` = 5，`out` = 0。已用 = 5 − 0 = 5。
2. 读 3 个：`out` = 3。已用 = 2，空位 = 6。
3. 写 `FGHIJ`：从下标 5 & 7 = 5 开始，写到 7 后接着写 0、1。`in` = 10。
4. 现在已用 = 10 − 3 = 7，下一个写入的下标是 10 & 7 = 2。

为什么大小一定要是 2 的幂？因为这样「除以 8 取余数」等于 `& 7`，而且 32 位计数器溢出时下标依然连续。减法同理：`in` 绕过了最大值变成 2，`out` 还是 4294967294，`in - out` 在无符号运算里仍然是 4。

**什么时候要加锁？** `include/linux/kfifo.h` 开头写得很清楚：

| 情况 | 需要的锁 |
|---|---|
| 一个读者 + 一个写者 | 不用 |
| 多个写者 | 写的那一侧 |
| 多个读者 | 读的那一侧 |
| 有人调用 `kfifo_reset()` | 读写两侧都要挡住 |

驱动没法限制用户开几个进程，所以实际上几乎都要加锁。lab 第 4 步会让你亲眼看到不加锁的后果。

---

## 10. ioctl：读写之外的业务

「清空缓冲区」「查询还有多少字节」不适合用 `read`、`write` 表达。`ioctl(fd, cmd, arg)` 就是给这类控制命令用的。

`cmd` 不是随便编的数字，而是四个字段打包成的 32 位整数（`include/uapi/asm-generic/ioctl.h`）。

![ioctl 命令号](images/ch07_ioctl.svg)

| 宏 | 数据方向（**从用户看**） |
|---|---|
| `_IO(type, nr)` | 不传数据 |
| `_IOR(type, nr, T)` | 用户从内核**读** |
| `_IOW(type, nr, T)` | 用户向内核**写** |
| `_IOWR(type, nr, T)` | 双向 |

**手算**：拆开 `0x8004E901`。最高两位是 `10`，即读。接下来 14 位是 4，即参数 4 字节。然后是魔数 `0xE9`，最后是序号 `01`。

命令定义放在一个**驱动和用户程序共用的头文件**里：

```c
#define FIFO_IOC_MAGIC		0xE9
#define FIFO_IOC_GET_LEN	_IOR(FIFO_IOC_MAGIC, 1, int)
#define FIFO_IOC_CLEAR		_IO(FIFO_IOC_MAGIC, 2)
```

驱动里是一个 `switch`：

```c
switch (cmd) {
case FIFO_IOC_GET_LEN:
	/* ... */
	return put_user(len, (int __user *)arg);
case FIFO_IOC_CLEAR:
	/* ... */
	return 0;
default:
	return -ENOTTY;
}
```

`arg` 如果是指针，同样是用户地址，要用 `put_user`、`get_user` 或 `copy_*_user`。

不认识的命令返回 **`-ENOTTY`**。名字是历史遗留（「这不是终端」），意思是「这个设备不支持这个命令」。

魔数只是为了减少撞号。正式驱动要查 `Documentation/userspace-api/ioctl/ioctl-number.rst`。

---

## 11. 另外三扇门：/proc、sysfs、debugfs

不是所有东西都该从 `/dev` 走。

![四种接口](images/ch07_interfaces.svg)

| 你想给出的东西 | 用哪个 | 能不能改格式 |
|---|---|---|
| 大量数据、二进制、要 `mmap` 或 `ioctl` | `/dev` | 不能，程序依赖它 |
| 一个设备属性或开关 | sysfs | 不能，是稳定 ABI |
| 进程相关信息，或维护老接口 | `/proc` | 不能乱改 |
| 调试计数器、内部状态 | debugfs | 随便改 |

下面三段都来自 [`demo/hello_dev.c`](demo/hello_dev.c)。

### 11.1 /proc 和 seq_file

`/proc` 文件用 `struct proc_ops`。自己处理 `ppos` 很烦，**seq_file** 帮你做掉：你只管「打印」。

```c
static int hello_proc_show(struct seq_file *m, void *v)
{
	seq_printf(m, "minor: %d\n", hello_misc.minor);
	seq_printf(m, "times: %u\n", READ_ONCE(times));
	seq_printf(m, "reads: %u\n", reads);
	return 0;
}

static int hello_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, hello_proc_show, NULL);
}

static const struct proc_ops hello_proc_ops = {
	.proc_open	= hello_proc_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

proc_create("hello", 0444, NULL, &hello_proc_ops);
```

`single_open` 适合「一次印完」的小文件。列表很长时要实现完整的 `seq_operations`，一段一段地生成：

| 函数 | 作用 |
|---|---|
| `start` | 拿锁，找到第 `*pos` 项 |
| `show` | 打印一项 |
| `next` | `*pos` 加 1，返回下一项 |
| `stop` | 放锁 |

用户的缓冲区装够了，就先 `stop`；下次 `read` 再从 `start` 开始。两次之间锁是放开的，所以只能记位置号，不能记指针。Lab 07/2 让你写一个。

### 11.2 sysfs 属性

sysfs 的规矩是**一个文件一个值**。`DEVICE_ATTR_RW(times)` 会去找名为 `times_show` 和 `times_store` 的两个函数，建出权限 0644 的文件。

```c
static ssize_t times_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	return sysfs_emit(buf, "%u\n", READ_ONCE(times));
}
/* times_store(): kstrtouint(), check the range, return count */
static DEVICE_ATTR_RW(times);

static struct attribute *hello_attrs[] = {
	&dev_attr_times.attr,
	NULL
};
ATTRIBUTE_GROUPS(hello);
```

把 `hello_groups` 填进 `miscdevice` 的 `.groups`，文件会和设备**同时**出现在 `/sys/class/misc/hello/`。不要在 `misc_register()` 之后再手动建：用户空间可能在设备出现的瞬间就去找它。

### 11.3 debugfs

最省事，一行一个变量：

```c
debug_dir = debugfs_create_dir("hello", NULL);
debugfs_create_u32("reads", 0444, debug_dir, &reads);
/* on unload */
debugfs_remove_recursive(debug_dir);
```

这两个创建函数的结果故意不检查：调试接口建不出来，驱动也应该照常工作。

---

## 12. 版本差异

书和网上文章常见的旧写法，在 6.18 上要改：

| 旧写法 | 6.18 |
|---|---|
| `class_create(THIS_MODULE, "x")` | `class_create("x")`（6.4 起） |
| `proc_create()` 传 `struct file_operations` | 传 `struct proc_ops`（5.6 起） |
| `.llseek = no_llseek` | 整行删掉，`no_llseek` 已移除（6.12 起） |
| misc 动态次设备号从 127 往下数 | 从 256 往上分配（6.16 起） |
| sysfs `show` 里用 `sprintf` | 用 `sysfs_emit` |

`file_operations` 的 `.owner = THIS_MODULE` 仍然要写；`proc_ops` 里没有这个成员。

---

## 13. 跑起来

环境由[第 01 章](../ch01_lab_setup/README.md)准备好（内核编译在 `$LKD_WORK/build-base`）。在仓库根目录执行：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/ch07 && cp -r steps/ch07_chardev/demo /tmp/ch07
make -C $LKD_WORK/build-base M=/tmp/ch07 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
env/vm shell /tmp/ch07
```

进了虚拟机（你的文件在 `/mnt`），依次输入：

```bash
insmod hello_dev.ko
ls -l /dev/hello
cat /dev/hello
echo 3 > /sys/class/misc/hello/times
cat /dev/hello
cat /proc/hello
cat /sys/kernel/debug/hello/reads
echo 9 > /sys/class/misc/hello/times
rmmod hello_dev
```

输出：

```
crw-------    1 root     0          10, 257 Dec 28 15:13 /dev/hello
hello from the kernel
hello from the kernel
hello from the kernel
hello from the kernel
minor: 257
times: 3
reads: 4
4
sh: write error: Invalid argument
```

对照着看：

- 节点自己出现了，主设备号 10。你机器上的次设备号可能不同。
- 写 `3` 之后，同一个 `/dev/hello` 给出三行。一个驱动内部的变量，从 sysfs 改，从 `/dev` 看到效果。
- `reads: 4`：只 `cat` 了两次，却调用了四次 `read`。每个 `cat` 都是一次拿数据，一次拿到 0 才停。
- 写 `9` 超出范围，`times_store` 返回 `-EINVAL`，shell 印出 `Invalid argument`。

8.1 节那段实验用的是同一个目录里的 `cdev_dev.ko`。

---

## 14. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `p = cdev_alloc(); cdev_init(p, &fops);` | `cdev_init` 清零整个结构，换掉了会 `kfree` 它的释放函数，内存泄漏 | 用 `cdev_alloc` 时只设 `p->ops`、`p->owner`；`cdev_init` 只用在自己提供内存的 `cdev` 上 |
| `p = cdev_alloc(); if (!p) goto fail;` 而 `ret` 还是 0 | `init` 返回 0，模块「加载成功」，设备却不存在 | 跳转前先 `ret = -ENOMEM` |
| `return copy_to_user(...);` | 返回正数，用户以为读到了这么多字节 | 非 0 就返回 `-EFAULT`，或返回已复制的数量 |
| `read` 不看 `*ppos` | `cat` 停不下来 | 到结尾返回 0 |
| 直接 `memcpy` 到 `buf` | 坏指针让内核 oops；安全漏洞 | `copy_to_user` |
| 写长度超过缓冲区不检查 | 覆盖别的内核内存，之后在无关的地方崩 | 先 `min_t()` 再复制 |
| `cdev_add` 之后才初始化数据 | 早到的 `open` 读到垃圾 | 全部准备好才登记 |
| 卸载时漏了某个 `remove` | 文件还在，指向已卸载的代码，一碰就 oops | `exit` 按 `init` 的相反顺序撤销 |
| 不认识的 ioctl 返回 `-EINVAL` 或 0 | 用户分不清是参数错还是不支持 | 返回 `-ENOTTY` |

---

## 15. Labs

| Lab | 内容 |
|---|---|
| [Lab 07/1　写一根自己的管道 /dev/fifo0](labs/lab1_fifo/README.md) | misc 设备、读写、KFIFO、mutex、ioctl、sysfs，六步，每步可单独测试 |
| [Lab 07/2　留言板：cdev、misc 和 seq_file](labs/lab2_seqfile/README.md) | cdev 四个次设备号、设备类、misc 对照、`/proc` 和 debugfs 的迭代器，五步 |

<!-- labs -->

---

## 16. 面试常见问题

<details><summary>用户调用 read()，是怎么走到驱动函数的？</summary>

系统调用进内核，用 fd 找到 `struct file`，`vfs_read` 检查模式和缓冲区后调用 `file->f_op->read`。`f_op` 是在 `open` 时换上的：`chrdev_open` 用设备号在 `cdev_map` 里找到 `cdev`，把它的操作表装到 `file` 上。所以查表只在打开时做一次。

</details>

<details><summary>为什么不能在内核里直接解引用用户指针？</summary>

指针由用户控制，可能无效，也可能指向内核内存。直接访问会 oops，或让用户读写任意内核数据。那一页也可能还没调入。`copy_*_user` 会做范围检查和缺页处理，返回没复制成功的字节数。

</details>

<details><summary>inode 和 file 有什么区别？</summary>

`inode` 代表文件系统里的对象，一个节点一个，记着设备号。`file` 代表一次打开，记着当前位置、打开标志和 `private_data`。同一节点打开两次，有两个 `file`、一个 `inode`。`dup` 和 `fork` 则是多个 fd 共享同一个 `file`。

</details>

<details><summary>misc 设备和自己注册 cdev 怎么选？</summary>

只要一两个设备节点时用 misc：主设备号固定 10，节点自动出现，代码少很多。需要一段连续的次设备号、管理很多同类设备，或属于某个子系统的 class 时，用 `alloc_chrdev_region` 加 `cdev`，再自己创建设备。

</details>

<details><summary>KFIFO 为什么要求大小是 2 的幂？什么时候可以不加锁？</summary>

`in` 和 `out` 只增不减，下标用 `& (size - 1)` 得到，已用量用无符号减法得到，计数器溢出也正确。只有一个读者和一个写者时不用锁，因为各自只改一个计数器，内部有内存屏障。多个读者或写者时，对应那一侧要加锁。

</details>

<details><summary>sysfs、procfs、debugfs 有什么区别？</summary>

sysfs 按设备模型组织，一个文件一个值，是稳定 ABI。procfs 原本放进程信息，历史上也塞了很多杂项。debugfs 只用于调试，没有格式和兼容性承诺，生产系统可能根本不挂载。

</details>

---

## 17. 练习

1. 设备号 250 : 3 对应的 `dev_t` 是多少（十六进制）？
2. 容量 16 的 KFIFO，`in` = 35，`out` = 28。里面有几个字节？还能写几个？下一个字节写到哪个下标？
3. `0x4004E903` 是哪个宏产生的？参数多大？
4. 一个 `read` 实现每次都返回 `count`，从不返回 0。`cat` 它会怎样？
5. 动手：给 demo 加一个 `write`，让 `echo 2 > /dev/hello` 也能修改 `times`。

<details>
<summary>答案</summary>

1. 250 × 1048576 + 3 = 262144003 = `0x0FA00003`。
2. 已用 35 − 28 = 7，空位 9，下标 35 & 15 = 3。
3. `_IOW(0xE9, 3, int)` 这样的写法：方向位 `01` 是写，大小 4 字节。
4. 永远读不到 EOF，一直输出，直到你按 Ctrl-C。
5. 在 `write` 里先确认 `count` 小于本地数组大小，`copy_from_user` 进来并补上 `'\0'`，然后照 `times_store` 解析和检查范围，成功返回 `count`。别忘了把节点权限和 `fops` 的 `.write` 补上。

</details>

---

## 本章小结

- 设备装扮成文件，用户程序用普通系统调用就能和驱动说话。
- 设备号 = 12 位主 + 20 位次。`open` 时用它找到驱动，把操作表换上。
- `read` 返回 0 是 EOF；短读短写正常；错误是负的 errno。
- 用户指针只能交给 `copy_*_user`，它返回的是**没复制成功**的字节数。
- 一两个节点用 misc；要管很多设备用 cdev 三步。错误路径反向清理。
- KFIFO 的 `in`、`out` 只增不减；多读者或多写者要加锁。
- 数据走 `/dev`，设置走 sysfs，调试走 debugfs。

上一章：[第 06 章　内核模块与 Kbuild](../ch06_modules/README.md)　｜　下一章：第 08 章　阻塞与异步 I/O
