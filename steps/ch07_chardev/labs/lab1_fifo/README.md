# Lab 07/1　写一根自己的管道 /dev/fifo0

> **你会做出**：一个 64 字节的「小管道」设备，一头写进去，另一头按顺序读出来，多个进程同时用也不会乱。  
> **难度**：★★☆  
> **需要先会**：加载内核模块（上一章）、[第 07 章](../../README.md)

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
✓ 第 5 步：ioctl：取长度、清空、ENOTTY
✓ 第 6 步：sysfs：len 与 capacity
```

和真正管道的区别：空的时候 `read` 返回 0，满的时候 `write` 返回 `-ENOSPC`，**不会让进程睡着等**。阻塞是[第 08 章](../../../ch08_waiting/README.md)的内容。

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
| `my/fifo_drv.c` | 驱动，里面有 `TODO(1)` 到 `TODO(6)` |
| `my/fifo_ioctl.h` | ioctl 命令号，已经写好，第 5 步要读懂它 |
| `my/user/fifotest.c` | 测试程序。看不懂失败原因时，读它 |

常用命令：`env/lab test ch07/1 3` 跑第 1 到 3 步；`env/lab test ch07/1` 跑全部；`env/lab shell ch07/1` 进虚拟机手动玩；`env/lab reset ch07/1` 从头再来。

---

## 第 1 步　让设备节点出现

**做什么**：注册一个名叫 `fifo0` 的 misc 设备。记录当前有几个打开的文件，`open` 和 `release` 各印一行日志。

**为什么**：先把「接线」打通。能看到自己的 `open` 被调用，后面出问题才知道问题在哪一层。

**动手**：

1. 写 `fifo_open()` 和 `fifo_release()`。
2. 计数器会被多个进程同时改，用 `atomic_t`：`atomic_inc_return()`、`atomic_dec_return()`。
3. 填一个 `struct file_operations`（别忘了 `.owner`）和一个 `struct miscdevice`。
4. 在 `fifo_init()` 里 `misc_register()`，检查返回值；在 `fifo_exit()` 里 `misc_deregister()`。

日志格式要和测试一致：`opened, users=N` 和 `closed, users=N`。可以用 `dev_info(你的miscdevice.this_device, ...)`。

<details><summary>提示</summary>

- 头文件是 `<linux/miscdevice.h>`。
- `.minor = MISC_DYNAMIC_MINOR`，`.name` 决定 `/dev` 下的文件名。
- `release` 里要用**减一之后**的值。

</details>

**你应该看到**：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
```

---

## 第 2 步　一个普通缓冲区

**做什么**：用 `static char` 的 64 字节数组加一个「目前有多少数据」的变量，实现 `read` 和 `write`。位置用 `*ppos`。

**为什么**：先用最直觉的做法，练熟 `copy_*_user` 和返回值合约。下一步你会看到它哪里不够用。

**动手**：

`read`：

- `*ppos` 已经到了数据末尾，返回 0。
- 只能给「剩下的」和「要求的」两者中较小的。
- `copy_to_user()` 失败返回 `-EFAULT`，成功后推进 `*ppos`。

`write`：

- `count` 是 0，返回 0。
- `*ppos` 已经到 64，返回 `-ENOSPC`。
- 装不下就只收一部分（短写）。
- 新的数据长度是写完后的 `*ppos`。

可能用到：`min_t()`、`copy_from_user()`。记住它返回**没复制成功**的字节数：全部失败回 `-EFAULT`，部分成功回成功的数量。

<details><summary>提示</summary>

- 先算好 `count`，再调用复制函数。顺序反了就是缓冲区溢出。
- `ppos` 的类型是 `loff_t *`，`min_t()` 里要指定 `size_t`。
- 测试里的「坏指针」是一页不可访问的内存。你不需要特别处理它，只要检查复制函数的返回值。

</details>

**你应该看到**：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
```

---

## 第 3 步　换成 KFIFO

**做什么**：先体验缺陷，再用 KFIFO 换掉数组。

**为什么**：进虚拟机（`env/lab shell ch07/1`），用第 2 步的驱动试试：

```
# insmod fifo_drv.ko
# echo hi > /dev/fifo0
# cat /dev/fifo0
hi
# cat /dev/fifo0
hi
```

管道里的数据应该**读一次就没了**。而且普通缓冲区写到第 64 字节就再也写不进去；新打开的写者从位置 0 开始，直接盖掉别人还没读的数据。跑 `env/lab test ch07/1 3`，会看到：

```
✗ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
    read after two writes: expected 6, got 3
```

你可以自己用 `head`、`tail` 两个下标改成环形缓冲区，但内核已经有现成的。

**动手**：

- `DEFINE_KFIFO()` 定义一个 `unsigned char`、64 个元素的 FIFO。
- `read` 用 `kfifo_to_user()`，`write` 用 `kfifo_from_user()`。
- `ppos` 从此用不到了。
- 这两个函数返回 0 或 `-EFAULT`，搬了几个字节在 `copied` 里。想清楚：`copied` 是 0 时，该返回什么？`read` 和 `write` 的答案不一样。

<details><summary>提示</summary>

- 头文件是 `<linux/kfifo.h>`。`copied` 的类型是 `unsigned int`。
- `write`：有 `copied` 就返回它；否则如果函数报错就返回那个错；否则就是满了。
- `read`：有 `copied` 就返回它；否则返回函数的返回值（空的时候正好是 0）。

</details>

**你应该看到**：

```
✓ 第 1 步：设备节点、open/release、卸载再加载
✓ 第 2 步：read/write、短读短写、EOF、EFAULT、ENOSPC
✓ 第 3 步：先进先出、绕回缓冲区开头、读过就消失
```

同样的手动实验，第二次 `cat` 现在什么都没有。

---

## 第 4 步　加锁

**做什么**：用一个 mutex 保护所有对 KFIFO 的访问。

**为什么**：测试开 4 个写者线程、4 个读者线程，写者 i 只写字母 `'A' + i`，最后核对总字节数、每个字母的个数和校验和。KFIFO 只保证「一个读者 + 一个写者」不用锁。两个写者可能同时看到同一个 `in`，把数据写到同一个地方，再各自把 `in` 加上去。

**先别改代码**，直接跑 `env/lab test ch07/1 4`。下面是参考答案去掉锁之后某一次的输出，你的数字会不一样：

```
✗ 第 4 步：多个读者和写者同时操作
    total bytes read: expected 262144, got 262624
```

读到的比写入的还多。我们跑了 10 次，10 次都失败，但失败的样子不固定。竞争条件就是这样：**一次通过不代表没有 bug**。

**动手**：

- `DEFINE_MUTEX()`。
- 在每个 `kfifo_*` 调用前后加锁、解锁。`copy_*_user` 在 KFIFO 函数里面，可能睡眠，所以要用 mutex，不能用 spinlock。
- `read` 和 `write` 里用 `mutex_lock_interruptible()`，被信号打断时返回 `-ERESTARTSYS`。这样用户按 Ctrl-C 时，等锁的进程能退出来。

<details><summary>提示</summary>

- 读和写用**同一把**锁最简单。两把锁也对，但第 5 步的清空要两把一起拿。
- 解锁之后才 `return`。检查每一条返回路径。

</details>

**你应该看到**：

```
✓ 第 4 步：多个读者和写者同时操作
    4 writers, 4 readers: 262144 bytes, checksum 17432576
```

---

## 第 5 步　ioctl

**做什么**：实现两个命令：取得目前长度、清空。其他命令返回 `-ENOTTY`。

**为什么**：这两件事都不是「传数据」。打开 `my/fifo_ioctl.h`，先手算一下 `FIFO_IOC_GET_LEN` 的数值，对照[第 10 节](../../README.md)的图。

```c
#define FIFO_IOC_GET_LEN	_IOR(FIFO_IOC_MAGIC, 1, int)
#define FIFO_IOC_CLEAR		_IO(FIFO_IOC_MAGIC, 2)
```

**动手**：

- 写 `fifo_ioctl(struct file *file, unsigned int cmd, unsigned long arg)`，返回 `long`，填进 `.unlocked_ioctl`。
- `GET_LEN`：`arg` 是用户空间的 `int *`。用 `kfifo_len()` 和 `put_user()`。
- `CLEAR`：`kfifo_reset()`。它会同时改 `in` 和 `out`，一定要在锁里。

<details><summary>提示</summary>

- `put_user(value, (int __user *)arg)` 成功返回 0，坏指针返回 `-EFAULT`，可以直接 `return`。
- 先在锁里把长度取到局部变量，解锁后再 `put_user`。

</details>

**你应该看到**：

```
✓ 第 5 步：ioctl：取长度、清空、ENOTTY
```

---

## 第 6 步　sysfs 属性

**做什么**：加两个只读属性 `len` 和 `capacity`。

**为什么**：`ioctl` 要写程序才能用。放到 sysfs，`cat` 一下就知道状态，shell 脚本也能读。

**动手**：

- 写 `len_show()`、`capacity_show()`，用 `sysfs_emit()`，数字后面加换行。
- 用 `DEVICE_ATTR_RO()`，再用 `ATTRIBUTE_GROUPS()` 打包。
- 挂到 `miscdevice` 的 `.groups`。
- 容量用 `kfifo_size()`，不要再写一次 64。

<details><summary>提示</summary>

- `DEVICE_ATTR_RO(len)` 会找名为 `len_show` 的函数，生成变量 `dev_attr_len`。
- `ATTRIBUTE_GROUPS(fifo)` 需要一个叫 `fifo_attrs` 的数组，以 `NULL` 结尾，生成 `fifo_groups`。

</details>

**你应该看到**：

```
✓ 第 6 步：sysfs：len 与 capacity
```

手动试一下：

```
# ls /sys/class/misc/fifo0/
capacity   dev        len        subsystem  uevent
# printf hello > /dev/fifo0
# cat /sys/class/misc/fifo0/len /sys/class/misc/fifo0/capacity
5
64
```

---

## 做完了？

```bash
env/lab test ch07/1                 # all six steps
env/lab test ch07/1                 # once more: step 4 is about timing
$LKD_WORK/linux/scripts/checkpatch.pl --no-tree --strict -f steps/ch07_chardev/labs/lab1_fifo/my/fifo_drv.c
```

然后对照 `solution/`。看看你的错误路径和它有什么不同。

## 想更进一步

1. 用 `module_param` 让容量可以在加载时指定。要改用 `kfifo_alloc()`，并想清楚失败时的清理顺序。非 2 的幂会怎样？先读 `lib/kfifo.c` 的 `__kfifo_alloc()` 再试。
2. 做 4 个设备 `fifo0` 到 `fifo3`。每个设备一个结构体（含 FIFO 和锁），在 `open` 里用 `container_of()` 从 `file->private_data` 找回来。
3. 现在任何能打开设备的人都能 `CLEAR`。要求以写方式打开才行：检查 `file->f_mode & FMODE_WRITE`。
4. 空的时候让 `read` 睡着等数据。这就是[第 08 章](../../../ch08_waiting/README.md)。

回到：[第 07 章](../../README.md)
