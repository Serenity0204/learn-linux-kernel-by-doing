# Lab 07/1　写一根自己的管道 /dev/fifo0

> **你会做出**：一个 64 字节的「小管道」设备，一头写进去，另一头按顺序读出来，多个进程同时用也不会乱。  
> **难度**：★★☆  
> **需要先会**：加载内核模块（上一章）、[第 07 章](../../README.md)

两种用法：照着本页一步步写、看懂；想自己挑战，就只看每步的「要解决什么」到「怎么想」，自己填 `starter/` 里的 `TODO`，卡住再看代码。

---

## 目标

做完之后，`/dev/fifo0` 用起来像这样（虚拟机里的真实输出）：

```
# insmod fifo_drv.ko
# echo hi > /dev/fifo0
# echo there > /dev/fifo0
# cat /sys/class/misc/fifo0/len
9
# cat /dev/fifo0
hi
there
# cat /dev/fifo0
# cat /sys/class/misc/fifo0/len
0
```

测试全部通过是这样：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
✓ 第 5 步：ioctl：取长度、清空、ENOTTY
✓ 第 6 步：sysfs：len 与 capacity
```

它和真正的管道有一处不同：空的时候 `read` 返回 0，满的时候 `write` 返回 `-ENOSPC`，**不让进程睡着等**。睡着等是[第 08 章](../../../ch08_waiting/README.md)的内容。

![fifo0 的零件和数据走向](images/ch07_lab1_parts.svg)

整个驱动只有四样东西：一个设备节点、一张函数表、几个函数、一块 64 字节的内存。分六步做，每一步做完都能编译、加载、测试：

| 步 | 做什么 | 为什么排在这里 |
|---|---|---|
| 1 | 让 `/dev/fifo0` 出现，`open`、`release` 被调用 | 先接通线路。之后出问题，就不用怀疑线路 |
| 2 | 用普通数组实现 `read`、`write` | 只学一件事：和用户内存打交道、返回值怎么给 |
| 3 | 换成环形缓冲区（KFIFO） | 先看到数组哪里不对，才知道环形缓冲区解决什么 |
| 4 | 加锁 | 单个进程已经正确了，再考虑多个进程 |
| 5 | `ioctl` | 读写之外的控制命令 |
| 6 | sysfs 属性 | 不写程序也能看状态 |

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch07/1 1     # builds your code and tests step 1: it fails for now
```

第一次运行会把 `starter/` 复制到 `my/`。**你只改 `my/fifo_drv.c`。**

| 文件 | 内容 |
|---|---|
| `my/fifo_drv.c` | 驱动。现在只有头文件、`#define FIFO_SIZE 64`、空的 `fifo_init()` 和 `fifo_exit()`，外加六个 `TODO(n)` 注释 |
| `my/fifo_ioctl.h` | ioctl 命令号，已经写好，第 5 步要读懂它 |
| `my/user/fifotest.c` | 测试程序，不用改。看不懂失败原因时读它 |
| `my/Kbuild` | 一行：`obj-m += fifo_drv.o`（见[第 06 章](../../../ch06_modules/README.md)） |

常用命令：`env/lab test ch07/1 3` 跑第 1 到 3 步；`env/lab shell ch07/1` 进虚拟机手动试（你的文件在 `/mnt`）；卡住了，`env/lab reset ch07/1 --step 3` 直接给你「做完第 3 步」的 `my/`（原来的 `my/` 会改名保留）。

**怎么读本页的 `diff` 代码块**：`-` 开头的行删掉，`+` 开头的行加上（开头的 `+`、`-` 不要抄进文件），空格开头的行本来就在文件里，只用来指明位置；`@@` 表示跳到文件里的另一处。

---

## 第 1 步　让设备节点出现

### 要解决什么

现在加载模块，只会在日志里多一行 `fifo0: loaded`，`/dev` 里什么也没有。用户程序没有任何办法叫到你的代码：

```
# insmod fifo_drv.ko
# ls -l /dev/fifo0
ls: /dev/fifo0: No such file or directory
```

这一步要让 `/dev/fifo0` 出现，并且每次打开、关闭它，内核都调用你的函数。

### 概念

**文件描述符（file descriptor）** 是 `open()` 返回的那个小整数，例如 3。它只是当前进程一张表里的下标，表里指向一个内核对象 `struct file`。一次 `open` 产生一个 `struct file`；`dup` 和 `fork` 让几个描述符指向同一个。之后的 `read(3, …)`，内核先用 3 查到 `struct file`。

**`struct file_operations`** 是一张函数指针表：`.read` 放读函数，`.write` 放写函数。`struct file` 里的 `f_op` 指向某张这样的表，系统调用就照表调用。写驱动，主要就是填这张表。

还差一环：内核怎么知道打开 `/dev/fifo0` 时该用你的表？靠设备节点里记的设备号。第 07 章第 4、8 节讲过两条路，这里用简单的那条，**misc 设备**：所有 misc 设备共用主设备号 10，你给一个名字和一张表，内核分一个次设备号、自动在 `/dev` 建节点。要填的结构只有三个成员：

```
struct miscdevice { .minor = 要哪个次设备号, .name = "/dev 下的名字", .fops = 那张表 }
```

### 怎么想

要做的事从外往里推：

1. 节点要出现：模块加载时 `misc_register()`，卸载时 `misc_deregister()`。
2. 打开、关闭要让我们知道：写 `open` 和 `release` 两个函数，填进表里。
3. 测试要看到「现在开着几个」：放一个计数器。`open` 加一，`release` 减一。

计数器有个小陷阱。两个 CPU 上的两个进程可能同时 `open`，普通的 `users++` 是「读、加、写」三个动作：两边都读到 0，都写回 1，丢了一次。所以用 `atomic_t`：`atomic_inc_return()` 把加一和取结果做成**一个不可分割的动作**，返回加完后的值。

### 写代码

**计数器和两个函数**，放在原来第一个 `TODO(1)` 注释的位置：

<!-- code: fifo_drv.c todo 1#1 -->
```c
static atomic_t users = ATOMIC_INIT(0);

static struct miscdevice fifo_misc;

static int fifo_open(struct inode *inode, struct file *file)
{
	dev_info(fifo_misc.this_device, "opened, users=%d\n",
		 atomic_inc_return(&users));
	return 0;
}

static int fifo_release(struct inode *inode, struct file *file)
{
	dev_info(fifo_misc.this_device, "closed, users=%d\n",
		 atomic_dec_return(&users));
	return 0;
}
```

- `static struct miscdevice fifo_misc;` 只是先声明名字，内容在后面给。因为函数里要用它，而它的内容又要引用函数表。
- `dev_info()` 和 `pr_info()` 一样往日志里写，多带一个设备名作前缀。第一个参数是 `struct device *`；`this_device` 由 `misc_register()` 填好。它没有要处理的返回值。
- `open` 返回 0 表示允许打开，返回负的错误码则 `open()` 失败。`release` 的返回值没人看。
- `release` 不等于 `close()`：这个 `struct file` 的**最后一个引用**消失时才调用。

**函数表和设备**，放在 `fifo_init()` 前面：

<!-- code: fifo_drv.c before "static int __init fifo_init" -->
```c
static const struct file_operations fifo_fops = {
	.owner		= THIS_MODULE,
	.open		= fifo_open,
	.release	= fifo_release,
};

static struct miscdevice fifo_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "fifo0",
	.fops	= &fifo_fops,
};
```

- `MISC_DYNAMIC_MINOR`：随便给我一个空的次设备号。
- `.owner = THIS_MODULE`：告诉内核这张表里的函数住在哪个模块里。有人打开设备时，内核给这个模块加一个引用；引用不为零，`rmmod` 就被拒绝。下面会看到漏掉它的后果。

**加载和卸载**，整个换掉原来的两个函数：

<!-- code: fifo_drv.c func fifo_init -->
```c
static int __init fifo_init(void)
{
	int ret;

	ret = misc_register(&fifo_misc);
	if (ret)
		return ret;
	pr_info("fifo0: loaded\n");
	return 0;
}
```

<!-- code: fifo_drv.c func fifo_exit -->
```c
static void __exit fifo_exit(void)
{
	misc_deregister(&fifo_misc);
	pr_info("fifo0: unloaded\n");
}
```

`misc_register()` 返回 0 或负的错误码（例如名字已被占用是 `-EEXIST`），会睡眠，在 `init` 里调用没问题。失败时把错误码原样返回，`insmod` 就会报错；要是忽略它返回 0，模块「加载成功」而设备不存在。它一返回，用户就能打开设备，所以要用到的东西必须在它之前准备好。

**漏掉 `.owner` 会怎样**。删掉那一行，在虚拟机里开着设备卸载模块，再关闭：

```
# insmod fifo_drv.ko
# exec 3<>/dev/fifo0            # the shell keeps the device open as descriptor 3
# rmmod fifo_drv               # succeeds, it should not
Unable to handle kernel paging request at virtual address ffff800079064148
...
Internal error: Oops: 0000000096000007 [#1]  SMP
CPU: 1 UID: 0 PID: 75 Comm: rmmod Tainted: G           O        6.18.71 #1 PREEMPT
pc : filp_flush+0x6c/0xb0
Call trace:
 filp_flush+0x6c/0xb0 (P)
 filp_close+0x1c/0x40
 put_files_struct+0xb0/0x130
 exit_files+0x44/0x60
 do_exit+0x268/0x9f0
```

`rmmod` 成功了，模块的代码从内存里撤走。可是描述符 3 还开着（`rmmod` 进程从 shell 继承了它），`rmmod` 退出时关闭它，内核照 `f_op` 去读那张表，表所在的内存已经不在，于是 oops。有 `.owner` 时，`rmmod` 会被拒绝（下面的「跑一跑」里能看到）。

### 跑一跑

```bash
env/lab test ch07/1 1
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
```

测试做的事：看节点是否存在、主设备号是否为 10；打开两次再全部关掉，在日志里找 `users=2` 和 `users=0`；卸载再加载一次。想亲眼看，`env/lab shell ch07/1` 后进到 `/mnt` 输入下面的命令（`exec 3<>文件` 让 shell 自己打开它、一直占着描述符 3，`exec 3>&-` 才关掉）：

```
# insmod fifo_drv.ko
# ls -l /dev/fifo0
crw-------    1 root     0          10, 258 Dec 30 20:18 /dev/fifo0
# exec 3<>/dev/fifo0
# lsmod
Module                  Size  Used by    Tainted: G
fifo_drv               12288  1
# rmmod fifo_drv
rmmod: can't unload module 'fifo_drv': Resource temporarily unavailable
# exec 3>&-
# rmmod fifo_drv
# dmesg
...
[    1.752725] fifo0: loaded
[    1.795733] misc fifo0: opened, users=1
[    1.834729] misc fifo0: closed, users=0
[    1.845054] fifo0: unloaded
```

---

## 第 2 步　一个普通缓冲区

### 要解决什么

设备能打开了，但表里没有 `.read` 和 `.write`：

```
# echo hi > /dev/fifo0
sh: write error: Invalid argument
# cat /dev/fifo0
cat: read error: Invalid argument
```

VFS 查表发现没有写函数，直接回 `-EINVAL`。这一步让数据能进能出。

### 概念

**用户指针不能直接用。** `write` 的参数 `buf` 是进程给的一个地址，标着 `__user`。它可能是坏的，可能故意指向内核内存，它指向的页也可能暂时不在内存里。所以内核提供两个专门的函数：

| 函数 | 方向 | 返回值 |
|---|---|---|
| `copy_from_user(内核地址, 用户地址, n)` | 用户 → 内核 | **没复制成功**的字节数，0 是全部成功 |
| `copy_to_user(用户地址, 内核地址, n)` | 内核 → 用户 | 同上 |

两个都会检查地址范围，缺页时能处理并继续；因为要处理缺页，它们**可能睡眠**。

**返回值是合约。** `cat`、`cp`、shell 都靠它决定下一步：

| 返回 | `read` 的意思 | `write` 的意思 |
|---|---|---|
| 正数 n | 给了 n 字节，可以比要的少 | 收了 n 字节，可以比给的少 |
| 0 | 文件结束（EOF），别再读了 | 只在 `count` 为 0 时用 |
| 负数 | 出错 | 出错 |

**`*ppos`** 是这次打开的当前位置，VFS 传进来，函数返回后存回 `struct file`。新打开的文件从 0 开始；我们读了、写了多少，就要自己把它往前推多少。

### 怎么想

最直觉的做法：`char data[64]` 加一个「里面有多少字节」的 `data_len`。

- `read`：位置到了 `data_len` 就返回 0。否则给「剩下的」和「要的」里较小的那个。
- `write`：位置到了 64 就是满了，返回 `-ENOSPC`。装不下就只收装得下的部分（短写）。写完，数据到哪里为止，`data_len` 就是哪里。

规矩只有一条最要紧：**先把长度裁到缓冲区以内，再复制**。长度是用户给的，反过来写就是溢出。

手算一次：缓冲区 64，位置 0，程序一次要写 100 字节。裁成 64，返回 64，位置变 64。程序发现没写完，再写剩下的 36：位置已是 64，返回 `-ENOSPC`。

### 写代码

**缓冲区**，加在 `users` 那一行上面（第 3 步会换掉它）：

<!-- code: fifo_drv.c diff -->
```diff
+static char data[FIFO_SIZE];
+static size_t data_len;
 static atomic_t users = ATOMIC_INIT(0);
```

**读和写**，放在 `TODO(2)` 注释的位置：

<!-- code: fifo_drv.c todo 2 -->
```c
static ssize_t fifo_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	if (*ppos >= data_len)
		return 0;			/* end of file */
	count = min_t(size_t, count, data_len - *ppos);
	if (copy_to_user(buf, data + *ppos, count))
		return -EFAULT;
	*ppos += count;
	return count;
}

static ssize_t fifo_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	unsigned long left;

	if (!count)
		return 0;
	if (*ppos >= FIFO_SIZE)
		return -ENOSPC;
	count = min_t(size_t, count, FIFO_SIZE - *ppos);
	left = copy_from_user(data + *ppos, buf, count);
	if (left == count)
		return -EFAULT;
	count -= left;
	*ppos += count;
	data_len = *ppos;
	return count;
}
```

- `ssize_t` 是带符号的长度：正数是字节数，负数是错误码。
- `min_t(size_t, a, b)` 把两边都当 `size_t` 比较后取小的。两边类型不同（`size_t` 和 `loff_t`），用它指明按哪种比。
- 前面的 `if` 保证了 `data_len - *ppos` 和 `FIFO_SIZE - *ppos` 不会是负数。负数当成无符号数会变得极大，`min_t` 就挡不住了。
- `write` 里 `left` 是没搬成功的量。一个都没搬到，报 `-EFAULT`；搬到一部分，报实际数量（合约允许短写）。`read` 这边简单处理，只要有缺就报 `-EFAULT`。

**填进表里**：

<!-- code: fifo_drv.c diff -->
```diff
 	.release	= fifo_release,
+	.read		= fifo_read,
+	.write		= fifo_write,
 };
```

**三种常见错法**，都实际跑过：

第一种，`write` 写成一行 `return copy_from_user(data, buf, count);`。成功时返回 0：

```
# timeout 3 sh -c 'echo hi > /dev/fifo0'; echo "exit status $?"
Terminated
exit status 143
```

`echo` 被告知「写进去 0 个字节」，以为还得接着写，于是一遍一遍重试，永远写不完（3 秒后被 `timeout` 杀掉，143 = 128 + SIGTERM）。反过来，复制失败时这一行返回一个正数，用户以为写成功了。

第二种，`read` 忘了看 `*ppos`，每次都从头给：

```
# echo hi > /dev/fifo0
# cat /dev/fifo0 | head -n 5
hi
hi
hi
hi
hi
```

`read` 永远不返回 0，`cat` 就永远认为还有数据。

第三种，嫌麻烦用 `memcpy(buf, data, count)` 代替 `copy_to_user`：

```
# echo hi > /dev/fifo0
# cat /dev/fifo0
Unable to handle kernel access to user memory outside uaccess routines at virtual address 0000ffff86e87000
...
Internal error: Oops: 0000000096000044 [#1]  SMP
CPU: 1 UID: 0 PID: 94 Comm: cat Tainted: G           O        6.18.71 #1 PREEMPT
pc : __pi_memcpy_generic+0x7c/0x230
lr : fifo_read+0x58/0x80 [fifo_drv]
...
Segmentation fault
```

本书的内核打开了 `CONFIG_ARM64_SW_TTBR0_PAN`：平时内核根本碰不到用户内存，只有 `copy_*_user` 里面临时放开。直接访问就是 oops。在没有这层保护的机器上，它碰巧能用，漏洞就留下了。

还有一个更危险的：忘了裁长度，直接 `copy_from_user(data, buf, count)`。写 100 字节进 64 字节的数组：

```
# printf '%0100d' 0 > /dev/fifo0
------------[ cut here ]------------
Buffer overflow detected (64 < 100)!
WARNING: CPU: 0 PID: 66 at mm/maccess.c:234 __copy_overflow+0x24/0x30
...
 __copy_overflow+0x24/0x30 (P)
 fifo_write+0x190/0x1c8 [fifo_drv]
 vfs_write+0xe0/0x2a8
```

内核这次拦住了它：编译器知道 `data` 是 64 字节，`copy_from_user()` 发现要复制 100 字节，打一个警告、一个字节也不复制（`include/linux/ucopysize.h` 的 `check_copy_size()`），用户得到 `EFAULT`。这是最后一道网，编译器不知道目标多大时它帮不了你。

### 跑一跑

```bash
env/lab test ch07/1 2
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
```

---

## 第 3 步　换成环形缓冲区

### 要解决什么

在虚拟机里用第 2 步的驱动试试：

```
# insmod fifo_drv.ko
# echo first > /dev/fifo0
# cat /dev/fifo0
first
# cat /dev/fifo0
first
# echo 2 > /dev/fifo0
# cat /dev/fifo0
2
```

两个毛病：读过的数据还在（管道应该读一次就没了）；第二次 `echo` 从位置 0 写起，盖掉了上一次没读走的东西。测试也这么说：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✗ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
    read after two writes: expected 6, got 3
```

### 概念

管道要的是**队列**：从尾巴放，从头拿，拿走就腾出位置。用数组做队列，如果每次读完都把剩下的字节往前搬，白花时间。**环形缓冲区（ring buffer）** 不搬数据，只记两个位置：写到哪（`in`）、读到哪（`out`），走到数组末尾就绕回开头。

内核现成的实现叫 **KFIFO**。它的 `in`、`out` 只增不减，下标是 `in & 63`，里面有多少是 `in - out`。用一个容量 8 的小例子手算：

| 动作 | `in` | `out` | 里面几个（`in - out`） | 下一个写到下标（`in & 7`） |
|---|---|---|---|---|
| 写 `ABCDE` | 5 | 0 | 5 | 5 |
| 读 3 个 | 5 | 3 | 2 | 5 |
| 写 `FGHIJ` | 10 | 3 | 7 | 2 |

第三行里 `FGH` 写在下标 5、6、7，`IJ` 绕回 0、1。容量必须是 2 的幂，`& (容量 - 1)` 才等于取余数（[第 07 章](../../README.md)第 9 节）。

要用到的三样：

| 名字 | 作用 |
|---|---|
| `DEFINE_KFIFO(名字, 类型, 个数)` | 定义并初始化；个数不是 2 的幂，编译不过 |
| `kfifo_from_user(&f, 用户地址, n, &copied)` | 从用户搬进队尾，最多搬到满 |
| `kfifo_to_user(&f, 用户地址, n, &copied)` | 从队头搬给用户，最多搬到空，并移动 `out` |

后两个返回 0 或 `-EFAULT`；**实际搬了几个看 `copied`**。它们里面就是 `copy_*_user`，所以同样可能睡眠。

### 怎么想

KFIFO 自己记着读写位置，`*ppos` 从此用不到。难点只剩返回值：现在有两个信息（`ret` 和 `copied`），要合成一个数。

| `copied` | `ret` | 场景 | `read` 返回 | `write` 返回 |
|---|---|---|---|---|
| > 0 | 0 | 正常 | `copied` | `copied` |
| > 0 | `-EFAULT` | 缓冲区后半段是坏地址 | `copied`：数据已经搬走了 | `copied` |
| 0 | `-EFAULT` | 全是坏地址 | `-EFAULT` | `-EFAULT` |
| 0 | 0 | 读：空；写：满 | **0**（EOF） | **`-ENOSPC`**，不能是 0 |

最后一行是关键：同样是「一个都没搬」，读返回 0 是正常的「读完了」，写返回 0 却让调用者摸不着头脑。

### 写代码

**头文件和容量注释**：

<!-- code: fifo_drv.c diff -->
```diff
 #include <linux/fs.h>
+#include <linux/kfifo.h>
 #include <linux/miscdevice.h>
@@
-#define FIFO_SIZE	64
+#define FIFO_SIZE	64	/* KFIFO needs a power of two */
```

**缓冲区换成 KFIFO**，顺手删掉 `TODO(3)` 注释：

<!-- code: fifo_drv.c diff -->
```diff
-static char data[FIFO_SIZE];
-static size_t data_len;
+static DEFINE_KFIFO(fifo, unsigned char, FIFO_SIZE);
 static atomic_t users = ATOMIC_INIT(0);
@@
-/* TODO(3): replace the buffer with a KFIFO */
-
 /* TODO(4): a mutex around every access to the KFIFO */
```

**`fifo_read()` 整个换掉**：

<!-- code: fifo_drv.c func fifo_read -->
```c
static ssize_t fifo_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	ret = kfifo_to_user(&fifo, buf, count, &copied);

	/* bytes that did arrive are reported, even if a fault came later */
	if (copied)
		return copied;
	return ret;	/* 0: empty, or -EFAULT */
}
```

**`fifo_write()` 整个换掉**：

<!-- code: fifo_drv.c func fifo_write -->
```c
static ssize_t fifo_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (!count)
		return 0;

	ret = kfifo_from_user(&fifo, buf, count, &copied);

	if (copied)
		return copied;
	return ret ? ret : -ENOSPC;
}
```

`count` 为 0 要单独处理，否则会落到最后一行，把「写 0 个字节」报成「满了」。长度不用自己裁了：两个函数内部按空位、按存量裁（`lib/kfifo.c` 的 `__kfifo_from_user()`、`__kfifo_to_user()`）。坏地址时它们也只把 `in`、`out` 前移实际搬走的量，所以一次失败的 `read` 不会吃掉数据，测试专门查这一点。

**错法：满了返回 0。** 把最后两行写成 `return copied;`，填满 64 字节后再写一个：

```
# printf '%064d' 0 > /dev/fifo0; echo "exit status $?"
exit status 0
# timeout 3 sh -c 'echo x > /dev/fifo0'; echo "exit status $?"
Terminated
exit status 143
```

缓冲区满了以后 `echo` 拿到 0，当作「还没写进去，再来」，死循环。返回 `-ENOSPC`，它会报错退出。

### 跑一跑

```bash
env/lab test ch07/1 3
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
```

手动重做刚才的实验，现在是队列了：

```
# echo first > /dev/fifo0
# echo 2 > /dev/fifo0
# cat /dev/fifo0
first
2
# cat /dev/fifo0
```

---

## 第 4 步　加锁

### 要解决什么

单个进程用着没问题。测试第 4 步开 4 个写者线程、4 个读者线程，写者 i 只写字母 `'A' + i`，最后核对总字节数、每个字母的个数和校验和。**先别改代码**，直接跑：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✗ 第 4 步：多个读者和写者同时操作
    read far more bytes than were written
```

读出来的比写进去的还多，多到测试直接放弃。我们对这份没有锁的代码跑了 6 次，6 次都是这个结果。

### 概念

`kfifo_from_user()` 里面是三个分开的动作：看空位、把数据复制到下标 `in & 63` 处、`in += n`。两个写者交错起来（开始时 `in` = 0，A 写 `aaa`，B 写 `bb`）：

![两个写者交错](images/ch07_lab1_race.svg)

| 时刻 | 写者 A | 写者 B | `in` | 下标 0–4 的内容 |
|---|---|---|---|---|
| 1 | 读到 `in` = 0 | | 0 | `·····` |
| 2 | 开始复制到下标 0（复制中可能缺页、睡眠、被换下） | 读到 `in` = 0 | 0 | |
| 3 | | 复制 `bb` 到下标 0 | 0 | `bb···` |
| 4 | 复制 `aaa` 到下标 0 | | 0 | `aaa··` |
| 5 | `in += 3` | | 3 | `aaa··` |
| 6 | | `in += 2` | 5 | `aaa??` |

两边都得到「写成功」，可是 `bb` 整个没了，`in` 却说里面有 5 个字节，下标 3、4 是从没写过的旧内容。读者同理：两个读者读到同一个 `out`，拿走同一份数据（读者拿到的字节重复），然后 `out` 被加两次，可能越过 `in`。`in - out` 是无符号数，一越过就变成四十亿，KFIFO 以为里面塞满了东西，于是读者读个没完。这就是上面「读的比写的多」的一种来路。

`include/linux/kfifo.h` 开头写得很清楚：只有「一个读者加一个写者」时不用锁。

需要的是：「看位置、搬数据、改位置」这一整段，同一时间只让一个进程做。这就是**互斥锁（mutex）**：`mutex_lock()` 拿锁，拿不到就睡着等；`mutex_unlock()` 放锁。

### 怎么想

- **mutex 还是 spinlock？** 锁里面要做 `copy_*_user`，它可能睡眠。持有 spinlock 时睡眠是错的（[第 20 章](../../../ch20_spinlock/README.md)起细讲）。所以只能用 mutex。
- **几把锁？** 读、写用同一把最简单。两把也可以（一把管多个写者，一把管多个读者），但第 5 步的「清空」同时改 `in` 和 `out`，就得两把一起拿。
- **等锁时能不能按 Ctrl-C？** `mutex_lock_interruptible()` 等待中收到信号就返回非 0（此时**没有**拿到锁）。驱动返回 `-ERESTARTSYS`，内核据此决定让系统调用重来还是给用户 `EINTR`（[第 08 章](../../../ch08_waiting/README.md)）。
- **每条路径都要放锁。** 最省事的写法：锁只包住搬数据那一句，判断返回值放在解锁之后。

### 写代码

<!-- code: fifo_drv.c diff -->
```diff
 #include <linux/module.h>
+#include <linux/mutex.h>
 #include <linux/uaccess.h>
@@
 static DEFINE_KFIFO(fifo, unsigned char, FIFO_SIZE);
+static DEFINE_MUTEX(fifo_lock);		/* protects fifo */
 static atomic_t users = ATOMIC_INIT(0);
@@
-/* TODO(4): a mutex around every access to the KFIFO */
-
 /* TODO(5): unlocked_ioctl() */
```

`DEFINE_MUTEX()` 定义一个已经初始化好的锁。注释写明它保护什么。然后把两处搬数据的语句包起来，先是 `fifo_read()`：

<!-- code: fifo_drv.c diff -->
```diff
+	if (mutex_lock_interruptible(&fifo_lock))
+		return -ERESTARTSYS;
 	ret = kfifo_to_user(&fifo, buf, count, &copied);
+	mutex_unlock(&fifo_lock);
```

再是 `fifo_write()`：

<!-- code: fifo_drv.c diff -->
```diff
+	if (mutex_lock_interruptible(&fifo_lock))
+		return -ERESTARTSYS;
 	ret = kfifo_from_user(&fifo, buf, count, &copied);
+	mutex_unlock(&fifo_lock);
```

`copied` 和 `ret` 是各自栈上的局部变量，别人改不到，所以解锁后再看没问题。

**错法：提前返回忘了放锁。** 例如在锁里先查 `if (kfifo_is_full(&fifo)) return -ENOSPC;`。写满一次以后：

```
# printf '%064d' 0 > /dev/fifo0
# echo x > /dev/fifo0
sh: write error: No space left on device
# timeout 3 cat /dev/fifo0 & sleep 1; grep State /proc/$(pidof cat)/status
State:	S (sleeping)
```

`echo` 带着锁回到了用户态。之后任何人读写都睡在 `mutex_lock_interruptible()` 里，只能杀掉。换成 debug 内核（开了 lockdep），`echo x` 那一刻就直接指名道姓：

```
WARNING: lock held when returning to user space!
sh/67 is leaving the kernel with locks still held!
1 lock held by sh/67:
 #0: ffff80007b9d2128 (fifo_lock){+.+.}-{4:4}, at: fifo_write+0xa8/0x160 [fifo_drv]
```

### 跑一跑

```bash
env/lab test ch07/1 4
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
```

竞争条件的测试，通过一次不能证明没有 bug。多跑几次；也可以用 debug 内核跑（`env/build-kernel.sh debug` 之后 `CONFIG=debug env/lab test ch07/1 4`），它会额外检查加锁顺序和放锁。

---

## 第 5 步　ioctl：读写之外的命令

### 要解决什么

想知道缓冲区里现在有几个字节，或者想把它清空。这两件事都不是「传数据」：用 `read` 只能把数据拿走才知道有多少。测试现在的结果：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
✗ 第 5 步：ioctl：取长度、清空、ENOTTY
    GET_LEN ioctl: expected 0, got -1 (Inappropriate ioctl for device)
```

### 概念

`ioctl(fd, cmd, arg)` 是给「控制命令」用的系统调用。驱动在表里放 `.unlocked_ioctl`，收到原样的 `cmd` 和一个 `unsigned long arg`。`arg` 是什么由命令决定：可以是一个数，也可以是用户空间的指针。

`cmd` 不是随便编的号，它把四个字段打包进 32 位，好让不同驱动的命令不容易撞号。`my/fifo_ioctl.h` 里：

```c
#define FIFO_IOC_MAGIC		0xE9
#define FIFO_IOC_GET_LEN	_IOR(FIFO_IOC_MAGIC, 1, int)
#define FIFO_IOC_CLEAR		_IO(FIFO_IOC_MAGIC, 2)
```

手算 `FIFO_IOC_GET_LEN`（字段布局见 `include/uapi/asm-generic/ioctl.h`）：

| 字段 | 位置 | 值 | 放到位上 |
|---|---|---|---|
| 方向：用户**读** | 30–31 位 | 2 | `0x80000000` |
| 参数大小：`sizeof(int)` | 16–29 位 | 4 | `0x00040000` |
| 魔数 | 8–15 位 | `0xE9` | `0x0000E900` |
| 序号 | 0–7 位 | 1 | `0x00000001` |

加起来是 `0x8004E901`。`FIFO_IOC_CLEAR` 不传数据，方向和大小都是 0，就是 `0x0000E902`。这个头文件驱动和用户程序**共用**，两边的号才对得上。

`put_user(x, ptr)` 把一个整数写到用户指针处，是 `copy_to_user` 的单个变量版：成功返回 0，坏指针返回 `-EFAULT`，可能睡眠。

### 怎么想

一个 `switch`：

- `GET_LEN`：`arg` 当 `int __user *`。长度用 `kfifo_len()` 取（就是 `in - out`）。
- `CLEAR`：`kfifo_reset()` 把 `in`、`out` 归零。它两个都改，必须和读写用同一把锁，否则正在搬数据的读者随后又给 `out` 加上几，`out` 跑到 `in` 前面。
- 其他：返回 `-ENOTTY`，意思是「这个设备没有这个命令」。名字是历史遗留（"not a typewriter"）。

`GET_LEN` 先在锁里把长度存进局部变量，解锁后再 `put_user`。`put_user` 可能缺页很久，没必要让别人等着。长度本来就只是「那一刻」的快照。

### 写代码

放在 `TODO(5)` 注释的位置：

<!-- code: fifo_drv.c todo 5 -->
```c
static long fifo_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int len;

	switch (cmd) {
	case FIFO_IOC_GET_LEN:
		mutex_lock(&fifo_lock);
		len = kfifo_len(&fifo);
		mutex_unlock(&fifo_lock);
		return put_user(len, (int __user *)arg);
	case FIFO_IOC_CLEAR:
		mutex_lock(&fifo_lock);
		kfifo_reset(&fifo);
		mutex_unlock(&fifo_lock);
		return 0;
	default:
		return -ENOTTY;
	}
}
```

<!-- code: fifo_drv.c diff -->
```diff
 	.write		= fifo_write,
+	.unlocked_ioctl	= fifo_ioctl,
 };
```

- 返回类型是 `long`，这是表里 `.unlocked_ioctl` 规定的。`unlocked` 是说内核调用前不替你拿任何锁。
- 这里用不可中断的 `mutex_lock()`：少一条错误路径，持锁的一方通常很快放手。想让等锁的进程能被 Ctrl-C 叫走，换成 interruptible 版本也对。
- `(int __user *)arg`：把整数当成用户指针。`__user` 标记让静态检查工具知道它不能直接解引用。

**错法**：`default` 返回 `-EINVAL`。命令能用，但用户程序分不清「参数错」和「不支持」：

```
    unknown command: expected ENOTTY, got -1 (Invalid argument)
```

### 跑一跑

```bash
env/lab test ch07/1 5
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
✓ 第 5 步：ioctl：取长度、清空、ENOTTY
```

---

## 第 6 步　sysfs 属性

### 要解决什么

`ioctl` 要写 C 程序才能用。想在 shell 里直接看缓冲区状态：

```
# printf hello > /dev/fifo0
# ls /sys/class/misc/fifo0/
dev        subsystem  uevent
```

### 概念

**sysfs** 是挂在 `/sys` 的虚拟文件系统，按设备组织，规矩是**一个文件一个值**。你的 misc 设备已经有一个目录 `/sys/class/misc/fifo0/`。往里面加一个文件叫「设备属性」：有人读它时，内核调用你的 `show` 函数，函数把文字写进内核给的一页缓冲区，返回写了多少字节。

三个宏各做一层打包：

| 写法 | 生成 |
|---|---|
| `DEVICE_ATTR_RO(len)` | 变量 `dev_attr_len`：文件名 `len`，权限 0444，读函数必须叫 `len_show` |
| `ATTRIBUTE_GROUPS(fifo)` | 从数组 `fifo_attrs`（以 `NULL` 结尾）生成 `fifo_groups` |
| `.groups = fifo_groups` | 让 `misc_register()` 在创建设备时一起建文件 |

### 怎么想

文件要和设备**同时**出现：如果等 `misc_register()` 返回后再一个个手动建，用户空间可能在设备出现的瞬间就去找文件，找不到。所以走 `.groups`。顺带的好处：卸载时文件跟着设备消失，不用写清理代码。

容量不要再写一个 `64`，用 `kfifo_size()` 问 KFIFO，以后改大小只改一处。`show` 里用 `sysfs_emit()`：像 `sprintf`，但知道缓冲区只有一页，不会写出界。数字后面带换行，`cat` 出来才整齐。

### 写代码

<!-- code: fifo_drv.c diff -->
```diff
 #include <linux/mutex.h>
+#include <linux/sysfs.h>
 #include <linux/uaccess.h>
@@
-/* TODO(6): sysfs attributes "len" and "capacity" */
-
 static const struct file_operations fifo_fops = {
```

属性放在 `miscdevice` 定义的前面，因为后者要引用 `fifo_groups`：

<!-- code: fifo_drv.c before "static struct miscdevice fifo_misc = {" -->
```c
static ssize_t len_show(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	unsigned int len;

	mutex_lock(&fifo_lock);
	len = kfifo_len(&fifo);
	mutex_unlock(&fifo_lock);
	return sysfs_emit(buf, "%u\n", len);
}
static DEVICE_ATTR_RO(len);

static ssize_t capacity_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	return sysfs_emit(buf, "%u\n", kfifo_size(&fifo));
}
static DEVICE_ATTR_RO(capacity);

static struct attribute *fifo_attrs[] = {
	&dev_attr_len.attr,
	&dev_attr_capacity.attr,
	NULL
};
ATTRIBUTE_GROUPS(fifo);
```

<!-- code: fifo_drv.c diff -->
```diff
 	.fops	= &fifo_fops,
+	.groups	= fifo_groups,
 };
```

`show` 的三个参数：哪个设备、哪个属性、要写进去的那一页。这里只有一个设备，前两个用不到。`capacity` 不用加锁，它加载后不变。

### 跑一跑

```bash
env/lab test ch07/1
```

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
✓ 第 5 步：ioctl：取长度、清空、ENOTTY
✓ 第 6 步：sysfs：len 与 capacity
```

```
# ls /sys/class/misc/fifo0/
capacity   dev        len        subsystem  uevent
# printf hello > /dev/fifo0
# cat /sys/class/misc/fifo0/len /sys/class/misc/fifo0/capacity
5
64
# cat /dev/fifo0; echo
hello
# cat /sys/class/misc/fifo0/len
0
```

---

## 完整答案

六步合起来就是 [`solution/fifo_drv.c`](solution/fifo_drv.c)，和照本页抄出来的文件一字不差。从上到下的顺序：

| 部分 | 内容 | 来自 |
|---|---|---|
| 头文件、`FIFO_SIZE` | | 起始码，第 3、4、6 步各加一个 |
| 全局状态 | `fifo`、`fifo_lock`、`users`、`fifo_misc` 的声明 | 第 1、3、4 步 |
| 操作 | `fifo_open`、`fifo_release`、`fifo_read`、`fifo_write`、`fifo_ioctl` | 第 1–5 步 |
| 函数表 | `fifo_fops` | 每步加一行 |
| sysfs | `len_show`、`capacity_show`、`fifo_groups` | 第 6 步 |
| 设备 | `fifo_misc` 的定义 | 第 1、6 步 |
| 加载卸载 | `fifo_init`、`fifo_exit` | 第 1 步 |

顺序由一条规则决定：C 语言里，用到的名字要先出现。函数先于引用它们的表，表和属性先于引用它们的设备结构。

现在跟着两条命令走一遍。用内核的 kprobe 事件（[第 24 章](../../../ch24_oops_ftrace/README.md)）在你的函数入口和返回处各记一笔，不用改驱动：

```
# cd /sys/kernel/tracing
# echo 'p:open fifo_drv:fifo_open' >> kprobe_events
# echo 'p:release fifo_drv:fifo_release' >> kprobe_events
# echo 'p:write fifo_drv:fifo_write count=$arg3:u64' >> kprobe_events
# echo 'r:write_ret fifo_drv:fifo_write ret=$retval:s64' >> kprobe_events
# echo 'p:read fifo_drv:fifo_read count=$arg3:u64' >> kprobe_events
# echo 'r:read_ret fifo_drv:fifo_read ret=$retval:s64' >> kprobe_events
# echo 1 > events/kprobes/enable
# sh -c 'echo hi > /dev/fifo0'
# cat /dev/fifo0
hi
# grep -v '^#' trace
      sh-70   [001] d....   1.652133: open: (fifo_open+0x0/0x88 [fifo_drv])
      sh-70   [001] d....   1.654932: write: (fifo_write+0x0/0xc8 [fifo_drv]) count=3
      sh-70   [001] d..1.   1.656014: write_ret: (vfs_write+0xe0/0x2a8 <- fifo_write) ret=3
      sh-70   [001] d....   1.657720: release: (fifo_release+0x0/0x90 [fifo_drv])
     cat-71   [001] d....   1.681898: open: (fifo_open+0x0/0x88 [fifo_drv])
     cat-71   [001] d....   1.683210: read: (fifo_read+0x0/0x90 [fifo_drv]) count=65536
     cat-71   [001] d..1.   1.684045: read_ret: (vfs_read+0xbc/0x220 <- fifo_read) ret=3
     cat-71   [001] d....   1.684593: read: (fifo_read+0x0/0x90 [fifo_drv]) count=65536
     cat-71   [001] d..1.   1.684807: read_ret: (vfs_read+0xbc/0x220 <- fifo_read) ret=0
     cat-71   [001] d....   1.687085: release: (fifo_release+0x0/0x90 [fifo_drv])
```

**`echo hi > /dev/fifo0`**

1. shell `open("/dev/fifo0", …)`。VFS 看到主设备号 10，进 `misc_open()`，按次设备号找到 `fifo_misc`，把 `struct file` 的函数表换成 `fifo_fops`，调用 `fifo_open`。
2. shell 把这个描述符接到 `echo` 的标准输出。同一个 `struct file`，不会再调用 `open`。
3. `echo`（shell 的内置命令，所以跟踪里进程名是 `sh`）调 `write(1, "hi\n", 3)`。VFS 检查可写、地址范围，调 `fifo_write(file, buf, 3, ppos)`。
4. `count` 不是 0；拿 `fifo_lock`；`kfifo_from_user` 把 3 个字节复制到下标 0、1、2，`in` 从 0 变 3，`copied` = 3；放锁；返回 3。`echo` 看到全写完了。
5. shell 关掉描述符。这是这个 `struct file` 的最后一个引用，调 `fifo_release`。数据留在内核的 `fifo` 里，和谁打开过没有关系。

**`cat /dev/fifo0`**

1. 又一次 `open`，新的 `struct file`。
2. `cat` 用一个大缓冲区调 `read`。`fifo_read` 拿锁，`kfifo_to_user` 按存量裁到 3，复制给用户，`out` 从 0 变 3，返回 3。
3. `cat` 把 3 个字节打印出来，再 `read` 一次。`in - out` = 0，`copied` = 0，`ret` = 0，返回 0。
4. `cat` 把 0 当作文件结束，`close`，`fifo_release`。

跟踪里的 `count`、`ret` 和这个叙述一一对得上（`count=65536` 是这个 `cat` 用的缓冲区大小；两个 `sh`、`cat` 的进程号每次不同）。如果 `fifo_read` 在空的时候返回别的东西，第 4 步就不会发生，`cat` 停不下来。

---

## 做完了？

```bash
env/lab test ch07/1                 # all six steps
env/lab test ch07/1                 # once more: step 4 is about timing
$LKD_WORK/linux/scripts/checkpatch.pl --no-tree --strict -f steps/ch07_chardev/labs/lab1_fifo/my/fifo_drv.c
```

合上本页，试着回答：`write` 在满的时候为什么不能返回 0？锁为什么不能是 spinlock？`CLEAR` 为什么要拿锁？

## 想更进一步

1. 用 `module_param` 让容量可以在加载时指定。要改用 `kfifo_alloc()`，并想清楚失败时的清理顺序。非 2 的幂会怎样？先读 `lib/kfifo.c` 的 `__kfifo_alloc()` 再试。
2. 做 4 个设备 `fifo0` 到 `fifo3`。每个设备一个结构体（含 FIFO 和锁），在函数里用 `container_of()` 从 `file->private_data` 找回来（`misc_open()` 把它指向你的 `struct miscdevice`）。
3. 现在任何能打开设备的人都能 `CLEAR`。要求以写方式打开才行：检查 `file->f_mode & FMODE_WRITE`。
4. 空的时候让 `read` 睡着等数据。这就是[第 08 章](../../../ch08_waiting/README.md)。

回到：[第 07 章](../../README.md)
