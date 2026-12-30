# Lab 08/2　抓出五个等待的 bug

> **你会做出**：修好一个有五个经典等待 bug 的模块 `buggy.c`，每个都能从看到的现象一路推到出错的那一行。  
> **难度**：★★★  
> **需要先会**：[Lab 08/1](../lab1_pipe/README.md)、[第 08 章](../../README.md)

两种用法：跟着本页一步步查；想自己抓，就只看每步的「要解决什么」和「概念」，动手改 `my/buggy.c`，卡住再往下看。

---

## 目标

`/dev/bug1` 到 `/dev/bug5` 是五个「信箱」：`write` 留下一条短消息，`read` 取走；没有消息时 `read` 应该睡着等。信箱里有消息时再写会得到 `-EAGAIN`。起始代码五项全部失败（虚拟机里的真实输出）：

```
✗ 第 1 步：/dev/bug1：消息到了，读者照睡
    the message is there, but the reader sleeps on
✗ 第 2 步：/dev/bug2：有人在读，就写不进去
    write() to /dev/bug2 did not return
✗ 第 3 步：/dev/bug3：一条消息叫回两个读者
    read returned 0, expected the message
    one message, but the second reader returned too
✗ 第 4 步：/dev/bug4：按了 Ctrl-C，程序以为读完了
    read interrupted by a signal: expected EINTR, got 0
✗ 第 5 步：/dev/bug5：信箱空了，poll 不知道
    the box is empty again, but poll(POLLOUT) sleeps on
```

修好后全部是 `✓`。

五个信箱用同一个结构，只是 `read`（第 5 个是 `.poll`）各写各的：

```c
struct box {
	struct mutex lock;		/* protects data and len */
	wait_queue_head_t readq;	/* waiting for a message */
	wait_queue_head_t writeq;	/* waiting for an empty box */
	char data[MSG_MAX];
	size_t len;			/* 0: empty */
	struct miscdevice misc;
};
```

`box_write()` 在锁里放下消息，然后 `wake_up_interruptible(&b->readq)`；`take()` 在锁里取走消息，然后 `wake_up_interruptible(&b->writeq)`。`box_write()`、`take()`、`bug5_read()` 是对的。

**怎么读本页的 `diff` 代码块**：`-` 开头的行删掉，`+` 开头的行加上（开头的 `+`、`-` 不要抄进文件），空格开头的行本来就在文件里，只用来指明位置；`@@` 表示跳到文件里的另一处。

每一步都用同一套查法：**看现象 → 找任务停在哪里 → 想是谁本该叫醒它 → 画出两个进程的先后**。

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/lab test ch08/2          # all five fail
env/lab shell ch08/2         # a VM with your module and test program in /mnt
```

虚拟机里 `cd /mnt; insmod buggy.ko` 之后就能动手。`user/bugtest N` 只跑第 N 个信箱的测试。**每查一个 bug 用一台新的虚拟机**：`poweroff -f` 退出，再 `env/lab shell ch08/2`。这样上一步卡住的进程、装过的探针和过滤条件都不会混进来（同名探针再装一次会报 `File exists`）。

查的时候要用两样工具：

| 工具 | 回答什么 |
|---|---|
| `cat /proc/<pid>/status`、`/proc/<pid>/stack` | 任务是什么状态、停在哪个函数里 |
| kprobe 事件（`/sys/kernel/tracing`，[第 24 章](../../../ch24_oops_ftrace/README.md)） | 某个内核函数什么时候、被谁调用，参数和返回值是什么，不用改代码 |

改 `my/buggy.c`。文件里的 `slow_work()` 代表驱动里真实存在的慢操作（例如隔着 I2C 读一个寄存器），用来让竞争每次都出现。**不要删掉它**：正确的代码不在乎它要多久。规则：在原来的函数里改，每个 bug 只动几行。某一步失败，后面照样测。

---

## 第 1 步　消息到了，读者照睡

### 要解决什么

在虚拟机里开一个读者，稍后写一条消息：

```
# cat /dev/bug1 &
# sleep 0.1; echo hi > /dev/bug1
# sleep 1
# grep State /proc/$!/status
State:	S (sleeping)
# cat /proc/$!/stack
[<0>] bug1_read+0x94/0x108 [buggy]
[<0>] vfs_read+0xbc/0x220
[<0>] ksys_read+0x60/0xf0
...
# echo x > /dev/bug1
sh: write error: Resource temporarily unavailable
```

读者没有醒。第二次写得到 `Resource temporarily unavailable`，说明第一条消息**就在信箱里**。数据在，人在睡。

### 概念

读者睡觉靠的是**等待队列**：一张「谁在等这件事」的名单。写者 `wake_up_interruptible(&queue)` 时，只叫名单上、并且状态是睡眠的任务。手写等待要用四样东西：

| 代码 | 作用 |
|---|---|
| `DEFINE_WAIT(wait)` | 在栈上定义一个名单条目，记着当前任务 |
| `prepare_to_wait(&q, &wait, TASK_INTERRUPTIBLE)` | 把条目挂上队列，把任务状态设成「睡眠」。**它本身不睡** |
| `schedule()` | 让出 CPU。状态是睡眠就一直不被调度，直到有人唤醒；状态已经是 `RUNNING` 就很快返回 |
| `finish_wait(&q, &wait)` | 状态改回 `RUNNING`，从队列摘下 |

所以睡觉分两步：**先登记（改状态），再交出 CPU**。唤醒只对登记过的人有效，之前喊的没人记得。

### 怎么想

**读者停在哪里？** 上面的 `stack` 说停在 `bug1_read`，状态 `S`。在主机上另开一个终端，把偏移换成行号。虚拟机里加载的就是 `env/lab shell` 刚编出来的那个 `buggy.ko`，它带调试信息（`faddr2line` 是内核自带的脚本；这时不要再跑 `env/lab build`，它会一直等虚拟机退出）：

```
$ CROSS_COMPILE=aarch64-linux-gnu- $LKD_WORK/linux/scripts/faddr2line \
      $LKD_WORK/labs/base/ch08-2-my/buggy.ko bug1_read+0x94/0x108
bug1_read+0x94/0x108:
bug1_read at /home/you/lkd-work/labs/base/ch08-2-my/buggy.c:94
```

第 94 行是 `finish_wait`。栈里记的是函数**返回后**要执行的地址，所以任务实际停在它前一行，第 93 行的 `schedule()`。它睡得没错，错在没人再叫它。

**本该谁叫它？** `box_write()` 里的 `wake_up_interruptible(&b->readq)`。可是第二次写的结果说明 `box_write()` 早就跑过了，所以问题是**什么时候**叫的。打开 `bug1_read()`，`schedule()` 前面依次是：看 `len`、放锁、`slow_work()`、`prepare_to_wait()`。叫得太早，读者还没进名单，就听不见。要证实它，用 kprobe 记下四件事：读者进 `msleep`（`slow_work` 里面）、写者进 `box_write`、`__wake_up`、读者 `prepare_to_wait`：

```
# cd /sys/kernel/tracing
# echo 'p:slow msleep ms=$arg1:u32' >> kprobe_events
# echo 'p:write buggy:box_write' >> kprobe_events
# echo 'p:wake __wake_up' >> kprobe_events
# echo 'p:register prepare_to_wait' >> kprobe_events
# echo 'comm == "cat" || comm == "sh"' > events/kprobes/filter
# echo 1 > events/kprobes/enable
# cat /dev/bug1 &
# sleep 0.1; echo hi > /dev/bug1
# sleep 1
# echo 0 > events/kprobes/enable
# grep -v '^#' trace
  cat-74   [000] d....   3.056739: slow: (msleep+0x0/0x78) ms=300
   sh-65   [001] d....   3.143883: write: (box_write+0x0/0x1d0 [buggy])
   sh-65   [001] d....   3.144376: wake: (__wake_up+0x0/0x78)
  cat-74   [000] d....   3.379506: register: (prepare_to_wait+0x0/0x138)
```

看时间戳的顺序：写和唤醒发生在 `3.14` 秒，读者 `3.38` 秒才登记进队列。那一次 `wake_up` 面对的是空队列，读者当时在 `msleep` 里（状态 `D`，`wake_up_interruptible` 也不会动它）。等它登记完、`schedule()`，再不会有人喊了。

![bug1 的时间线](images/ch08_lab2_lost.svg)

对照代码：

```c
if (b->len)                      /* 1. look: empty */
	break;
mutex_unlock(&b->lock);
slow_work(300);                  /* 2. the writer runs here */
prepare_to_wait(&b->readq, &wait, TASK_INTERRUPTIBLE);
schedule();                      /* 3. sleep without looking again */
```

**根因**：「看条件」在「登记」之前，登记之后又没有再看。这就是**丢失的唤醒（lost wake-up）**。`slow_work` 只是把缝撑到 300 毫秒；没有它，缝只有几条指令宽，测几万次都可能碰不到。

### 写代码

登记之后、睡之前，**再看一次**：

<!-- code: buggy.c diff -->
```diff
 		prepare_to_wait(&b->readq, &wait, TASK_INTERRUPTIBLE);
-		schedule();
+		/* the state is set: a wake-up from here on cannot be lost */
+		if (!READ_ONCE(b->len))
+			schedule();
 		finish_wait(&b->readq, &wait);
```

现在写者不论落在哪里都没事：

| 写者写在… | 结果 |
|---|---|
| `prepare_to_wait` 之前 | 这次检查看到 `len` 不为 0，不睡 |
| 检查之后、`schedule` 之前 | 读者已在队列里，`wake_up` 把状态改回 `RUNNING`，`schedule` 很快返回 |
| `schedule` 之后 | 正常唤醒 |

`READ_ONCE()` 让编译器老老实实读一次内存：这里没拿锁，别的 CPU 随时在改 `len`。

**看起来也对的错法**：把 `prepare_to_wait` 挪到 `slow_work` **上面**。`user/bugtest 1` 会通过，可是照上面的命令看睡着的读者（还没写消息时）：

```
# grep State /proc/$!/status
State:	D (disk sleep)
# cat /proc/$!/stack
[<0>] msleep+0x4c/0x78
[<0>] bug1_read+0x90/0x108 [buggy]
```

`msleep` 自己要设任务状态，醒来时状态是 `RUNNING`，你先前设的被盖掉了。于是 `schedule()` 立刻返回，循环每 300 毫秒空转一次，读者一直在轮询。规矩是：**设状态和 `schedule()` 之间，不能放任何可能睡眠的东西**。

**通则**：永远按「登记 → 检查条件 → 睡」的顺序。实际写驱动直接用 `wait_event_interruptible(queue, 条件)`，它展开出来就是这个顺序（第 08 章第 4 节）。写唤醒方则反过来：先改条件，再 `wake_up`。

### 跑一跑

```bash
env/lab test ch08/2 1
```

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
```

---

## 第 2 步　有人在读，就写不进去

### 要解决什么

读者在等，这时来一个写者：

```
# cat /dev/bug2 &
# R=$!
# sleep 0.2
# sh -c 'echo hi > /dev/bug2' &
# W=$!
# sleep 0.5
# grep State /proc/$R/status /proc/$W/status
/proc/79/status:State:	S (sleeping)
/proc/80/status:State:	S (sleeping)
# head -n 1 /proc/$R/stack /proc/$W/stack
==> /proc/79/stack <==
[<0>] bug2_read+0x74/0xf0 [buggy]

==> /proc/80/stack <==
[<0>] box_write+0x34/0x1d0 [buggy]
```

两个进程都停在 `S`，日志里什么也没有，整个信箱卡死。

### 概念

**互斥锁（mutex）** 同一时间只有一个持有者。`mutex_lock_interruptible()` 拿不到就睡着等，任务状态也是 `S`：所以光看 `ps` 分不清「在等消息」和「在等锁」，要看栈。

持锁者如果去睡觉，锁**不会**自动放开。等待队列和锁是两套互不知情的东西。

### 怎么想

看两个栈最上面一行，像第 1 步那样换成代码行（偏移以你看到的为准）：

```
$ CROSS_COMPILE=aarch64-linux-gnu- $LKD_WORK/linux/scripts/faddr2line \
      $LKD_WORK/labs/base/ch08-2-my/buggy.ko bug2_read+0x74/0xf0 box_write+0x34/0x1d0
bug2_read+0x74/0xf0:
bug2_read at /home/you/lkd-work/labs/base/ch08-2-my/buggy.c:111 (discriminator 1)

box_write+0x34/0x1d0:
box_write at /home/you/lkd-work/labs/base/ch08-2-my/buggy.c:63 (discriminator 1)
```

| 进程 | 栈顶 | 那一行 |
|---|---|---|
| 读者 | `bug2_read+0x74` | `wait_event_interruptible(b->readq, b->len)`：等消息 |
| 写者 | `box_write+0x34` | `mutex_lock_interruptible(&b->lock)`：等锁 |

把两边「手里有什么、缺什么」写出来：

| | 手里有 | 在等 | 谁能给 |
|---|---|---|---|
| 读者 | `b->lock` | `len != 0` | 只有写者 |
| 写者 | 一条消息 | `b->lock` | 只有读者 |

两个互相等，谁也走不动，这是**死锁（deadlock）**。往上看读者的代码：第一句就 `mutex_lock_interruptible()`，下一句就睡。锁一路拿着睡着了。

**根因**：睡眠时持有唤醒方需要的锁。

怎么修？睡之前放锁。放了锁以后，醒来要重新拿；而从醒来到拿到锁之间别人可能已经把消息取走，所以要放在循环里，拿到锁再看一次。

### 写代码

<!-- code: buggy.c diff -->
```diff
-	if (wait_event_interruptible(b->readq, b->len)) {
-		mutex_unlock(&b->lock);
-		return -ERESTARTSYS;
+	while (!b->len) {
+		mutex_unlock(&b->lock);	/* the writer needs it */
+		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
+			return -ERESTARTSYS;
+		if (mutex_lock_interruptible(&b->lock))
+			return -ERESTARTSYS;
 	}
```

- `while (!b->len)` 在**锁里**判断，这次判断才算数。
- `wait_event_interruptible` 的条件在锁外，只回答「值得起来看看吗」。条件里不能去拿 mutex：这时任务状态已经设成睡眠，拿锁可能再睡一次，把状态冲掉。
- 三个 `return` 处都没有持锁，不需要 `unlock`。进出循环时都持锁，和原来循环后面的 `take()`、`mutex_unlock()` 接得上。

`bug5_read()` 就是这个形状，可以对照。

**只改一半的错法**：放锁、等待、重新拿锁，但是不要 `while`。`user/bugtest 2` 会通过。可是这正是第 3 步的 bug：两个读者可能都被叫醒。第 3 步的读者在醒来和拿锁之间有 `slow_work`，缝很宽；这里缝窄，测不出来。我们在这个错法的拿锁之前加一句 `slow_work(100)` 把缝撑开，两个读者、一条消息（本步和后面几段错法的输出，来自我们另写的小测试程序，每行是一个读者的 `read` 结果）：

```
A: read returned 2 hi
B: read returned 0
```

**通则**：睡眠（`wait_event*`、`msleep`、可能缺页的 `copy_*_user`）之前问一句「叫醒我的人需要我手里的哪把锁」。在这个驱动里，拿着 mutex 做 `copy_*_user` 是可以的：它睡着时等的是缺页处理，缺页处理不需要这把锁。

### 跑一跑

```bash
env/lab test ch08/2 2
```

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
✓ 第 2 步：/dev/bug2：有人在读，就写不进去
```

---

## 第 3 步　一条消息叫回两个读者

### 要解决什么

两个读者在等，只写一条消息。`dd ... count=1` 只调一次 `read`，能看清每个读者拿到了什么：

```
# dd if=/dev/bug3 bs=16 count=1 > /tmp/a.out 2>&1 &
# dd if=/dev/bug3 bs=16 count=1 > /tmp/b.out 2>&1 &
# sleep 0.3
# echo hi > /dev/bug3
# sleep 1
# cat /tmp/a.out
0+0 records in
0+0 records out
# cat /tmp/b.out
hi
0+1 records in
0+1 records out
```

一个拿到了 `hi`，另一个**也返回了**，读到 0 字节（`0+0 records in`）。哪个赢每次可能不同。`read` 返回 0 的意思是文件结束：`cat`、`cp` 会就此收工，以为数据流完了。

### 概念

`wake_up_interruptible()` 叫醒队列上**所有**非独占的等待者（`wait_event*` 默认非独占）。被叫醒只表示「条件刚才成立过」，不表示「轮到你了」：等你真正跑起来，别人可能已经拿走了。

### 怎么想

输了的读者拿到 0。`bug3_read()` 里没有 `return 0`，能给出 0 的只有最后的 `take()`：它返回 `min(count, len)`。也就是说，有个读者**在信箱已经空了的时候走到了 `take()`**。它凭什么认为信箱不空？读 `bug3_read()`，一行一行问「这里别人能做什么」：

```c
if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))   /* len != 0 */
	return -ERESTARTSYS;
slow_work(100);                                              /* anybody can run */
if (mutex_lock_interruptible(&b->lock))
	return -ERESTARTSYS;
ret = take(b, buf, count);                                   /* is len still != 0? */
```

两个读者的先后（消息长度 2）：

| 时刻 | 读者 A | 读者 B | `len` |
|---|---|---|---|
| 1 | 睡在 `readq` | 睡在 `readq` | 0 |
| 2 | 被叫醒，条件成立 | 被叫醒，条件成立 | 2 |
| 3 | `slow_work` | `slow_work` | 2 |
| 4 | 拿锁，取走，返回 2 | | 0 |
| 5 | | 拿锁，`take()` 取 `min(count, 0)` 字节 | 0 |
| 6 | | 返回 **0** | 0 |

**根因**：唯一的条件检查在锁外面。锁外看到的结果，拿到锁时已经过期了（检查和使用分开，time of check to time of use）。

### 写代码

拿到锁以后再查一次；空了就放锁，回去接着睡：

<!-- code: buggy.c diff -->
```diff
-	if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
-		return -ERESTARTSYS;
-	slow_work(100);
-	if (mutex_lock_interruptible(&b->lock))
-		return -ERESTARTSYS;
+	for (;;) {
+		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
+			return -ERESTARTSYS;
+		slow_work(100);
+		if (mutex_lock_interruptible(&b->lock))
+			return -ERESTARTSYS;
+		if (b->len)
+			break;
+		mutex_unlock(&b->lock);	/* somebody was faster */
+	}
 	ret = take(b, buf, count);
```

`break` 出循环时持着锁，正好接 `take()`。输的那个读者 `continue` 到下一圈，`len` 是 0，安安静静睡下。

**看起来很聪明的错法**：换成 `wait_event_interruptible_exclusive()`，一次只叫醒一个，不就没人抢了？`user/bugtest 3` 通过。但是再让读者 B 在 A 醒来之后、拿锁之前**才**调用 `read`：

```
A: read returned 2 hi
B: read returned 0
```

B 根本不用睡：它进来时 `len` 不为 0，直接往下走，和 A 抢。独占唤醒只能减少白叫的次数（避免惊群），不能代替锁里的检查。

**通则**：等到条件成立 → 拿锁 → **在锁里再查** → 不成立就放锁回去等。用 `while` 或 `for`，不要用 `if`。

### 跑一跑

```bash
env/lab test ch08/2 3
```

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
✓ 第 2 步：/dev/bug2：有人在读，就写不进去
✓ 第 3 步：/dev/bug3：一条消息叫回两个读者
```

---

## 第 4 步　按了 Ctrl-C，程序以为读完了

### 要解决什么

读者在等的时候收到一个信号（测试程序装了处理函数再发 `SIGUSR1`）：

```
# user/bugtest 4
    read interrupted by a signal: expected EINTR, got 0
```

程序拿到的是返回值 0，和第 3 步一样的含义：文件结束。一个正在复制数据的程序会把它当成成功，留下一个不完整的文件。

### 概念

`wait_event_interruptible()` 有两种返回：**0** 是条件成立；**`-ERESTARTSYS`** 是被信号打断，条件不一定成立。

`-ERESTARTSYS` 不会原样交给用户程序。内核在回到用户态处理信号时决定：处理函数设了 `SA_RESTART`，就自动重新执行这个系统调用；没设，用户看到 `-1`、`errno` 是 `EINTR`。驱动只管返回它，选择权在程序手里。

### 怎么想

先确认驱动返回了什么。给 `bug4_read` 挂一个返回探针（kretprobe），再跑测试：

```
# cd /sys/kernel/tracing
# echo 'r:ret4 buggy:bug4_read ret=$retval:s64' >> kprobe_events
# echo 1 > events/kprobes/enable
# /mnt/user/bugtest 4
    read interrupted by a signal: expected EINTR, got 0
# grep -v '^#' trace
  bugtest-95   [000] d..1.   6.249327: ret4: (vfs_read+0xbc/0x220 <- bug4_read) ret=0
```

`ret=0` 是 `bug4_read` 自己给的。0 有两个可能的出处：`take()` 碰上空信箱（第 3 步那种），或者某个 `return` 直接写了 0。这里的 `while (!b->len)` 是拿着锁检查的，能走到 `take()` 时信箱一定不空，排除前者。再看每个 `return`，只有一处返回常数 0：

```c
while (!b->len) {
	mutex_unlock(&b->lock);
	if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
		return 0;	/* nothing to give */
```

走到这一行只有一种可能：`wait_event_interruptible` 返回非 0，也就是被打断了。作者的想法写在注释里：「没东西可给」。可是对调用者，0 不是「暂时没有」，是「永远没有了」。

**根因**：把「被打断」翻译成了 EOF。

### 写代码

<!-- code: buggy.c diff -->
```diff
-			return 0;	/* nothing to give */
+			return -ERESTARTSYS;	/* never 0: that means EOF */
```

**差一点对的错法**：`return -EINTR;`。`user/bugtest 4` 通过，因为测试没设 `SA_RESTART`。换一个设了 `SA_RESTART` 的程序：读者在等 → 发信号 → 稍后写 `hi`。

```
# 正确版本（return -ERESTARTSYS）
A: read returned 2 hi
# 错法（return -EINTR）
A: read returned -1 Interrupted system call
```

设了 `SA_RESTART` 的程序本来指望系统调用自己接着等，结果收到一个它没料到的错误。

**通则**：`read` 的返回值只有三类意思：拿到了 n 字节、到头了（0）、出错（负数）。「现在还没有」要么继续睡，要么（`O_NONBLOCK`）返回 `-EAGAIN`，绝不是 0。被信号打断返回 `-ERESTARTSYS`。

### 跑一跑

```bash
env/lab test ch08/2 4
```

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
✓ 第 2 步：/dev/bug2：有人在读，就写不进去
✓ 第 3 步：/dev/bug3：一条消息叫回两个读者
✓ 第 4 步：/dev/bug4：按了 Ctrl-C，程序以为读完了
```

---

## 第 5 步　信箱空了，poll 不知道

### 要解决什么

信箱满着，一个进程用 `poll` 等「可以写了」（`POLLOUT`）。另一个把消息读走。信箱空了，等的人却不醒：

```
# user/bugtest 5
    the box is empty again, but poll(POLLOUT) sleeps on
```

事件循环写的服务器遇到这个，会从此不再发送。单独测 `read`、`write` 全是好的。

### 概念

`poll` 进内核后，对每个 fd 调一次驱动的 `.poll`。`.poll` 做两件事，**从不睡觉**：

1. `poll_wait(file, &queue, wait)`：把当前任务登记到这个队列上。
2. 返回现在的状态：`EPOLLIN`（读不会阻塞）、`EPOLLOUT`（写不会阻塞）。

如果没有想要的事件，`poll` 系统调用去睡。**只有登记过的队列上的 `wake_up` 能叫醒它**。醒来后把 `.poll` 再调一遍，看状态。

### 怎么想

先分清是哪一半坏了。`.poll` 报告的状态坏了吗？空信箱上新发起一次 `poll(POLLOUT)` 会立刻返回（`box_poll` 在 `len` 为 0 时返回 `EPOLLOUT`），所以**状态是对的**；问题在已经睡下的那个没被叫醒：要么没登记对，要么没人唤醒。

读走消息的 `take()` 确实调用了 `wake_up_interruptible(&b->writeq)`。那就记下两件事：`poll` 登记了哪个队列（`__pollwait` 是 `poll_wait` 实际调到的函数，第 2 个参数是队列），后来哪些队列被唤醒（`__wake_up` 的第 1 个参数）：

```
# cd /sys/kernel/tracing
# echo 'p:reg __pollwait queue=$arg2:x64' >> kprobe_events
# echo 'p:wake __wake_up queue=$arg1:x64' >> kprobe_events
# echo 'comm == "bugtest"' > events/kprobes/filter
# echo 1 > events/kprobes/enable
# /mnt/user/bugtest 5
    the box is empty again, but poll(POLLOUT) sleeps on
# grep 'queue=0xffff800079' trace
  bugtest-101   [000] d....   6.769296: wake: (__wake_up+0x0/0x78) queue=0xffff800079062840
  bugtest-102   [000] d....   6.791769: reg: (__pollwait+0x0/0x148) queue=0xffff800079062840
  bugtest-100   [001] d....   6.868720: wake: (__wake_up+0x0/0x78) queue=0xffff800079062858
```

（系统里别的唤醒很多，`grep` 只留模块内存里的地址，在本书的内核上以 `0xffff800079` 开头。）要对上进程号，得知道测试做了什么（`user/bugtest.c` 的 `t5()`）：先让一个子进程写一条消息，再让第二个子进程 `poll(POLLOUT)`，最后自己把消息读走。按时间读这三行：

| 进程 | 动作 | 队列地址 | 是哪个队列 |
|---|---|---|---|
| 101（写消息的） | 唤醒 | `…2840` | `box_write` 唤醒的是 `readq` |
| 102（`poll` 的） | 登记 | `…2840` | 所以它登记的也是 `readq` |
| 100（读消息的） | 唤醒 | `…2858` | `take` 唤醒的是 `writeq` |

登记在 `2840`，唤醒打在 `2858`，相差 `0x18`：正好是 `struct box` 里挨着的两个队列头。

![两个队列](images/ch08_lab2_queues.svg)

回到代码，`box_poll()` 只有一句 `poll_wait`：

```c
poll_wait(file, &b->readq, wait);
if (READ_ONCE(b->len))
	return EPOLLIN | EPOLLRDNORM;
return EPOLLOUT | EPOLLWRNORM;
```

**根因**：`.poll` 会返回 `EPOLLOUT`，却没有登记让 `EPOLLOUT` 成立时会被唤醒的那个队列。

### 写代码

<!-- code: buggy.c diff -->
```diff
 	poll_wait(file, &b->readq, wait);
+	poll_wait(file, &b->writeq, wait);
 	if (READ_ONCE(b->len))
```

`poll_wait` 只登记、不睡，两个都登记没有代价上的顾虑。登记要在读 `len` **之前**，理由和第 1 步一样：先进名单，再看条件。

**换错队列的错法**：把原来那句改成 `writeq`，而不是加一句。`user/bugtest 5` 通过，可是这回 `POLLIN` 的等待者永远不醒：

```
message written
poll(POLLIN) is still asleep 3 s later
```

**通则**：列出 `.poll` 可能返回的每一个事件位，问「让它从假变真的代码唤醒哪个队列」，这些队列一个都不能漏。

### 跑一跑

```bash
env/lab test ch08/2 5
```

```
✓ 第 1 步：/dev/bug1：消息到了，读者照睡
✓ 第 2 步：/dev/bug2：有人在读，就写不进去
✓ 第 3 步：/dev/bug3：一条消息叫回两个读者
✓ 第 4 步：/dev/bug4：按了 Ctrl-C，程序以为读完了
✓ 第 5 步：/dev/bug5：信箱空了，poll 不知道
```

---

## 完整答案

五处修改都在 [`solution/buggy.c`](solution/buggy.c)，和照本页改出来的文件一字不差：

| 函数 | 修了什么 | 属于哪一类 |
|---|---|---|
| `bug1_read` | 登记之后再看一次条件 | 丢失的唤醒 |
| `bug2_read` | 睡之前放锁，拿回锁后循环检查 | 抱着锁睡，死锁 |
| `bug3_read` | 锁里再查，空了回去睡 | 锁外检查的结果过期 |
| `bug4_read` | 返回 `-ERESTARTSYS` | 错误当成 EOF |
| `box_poll` | 补登记 `writeq` | 漏登记队列 |

把它们合起来，就是一个正确的阻塞 `read`，也就是 `bug5_read()` 和第 08 章第 5 节的形状：

```c
if (mutex_lock_interruptible(&b->lock))          /* interruptible everywhere */
	return -ERESTARTSYS;                     /* bug 4: never 0 */
while (!b->len) {                                /* bug 3: recheck under the lock */
	mutex_unlock(&b->lock);                  /* bug 2: never sleep with it */
	if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))  /* bug 1 */
		return -ERESTARTSYS;
	if (mutex_lock_interruptible(&b->lock))
		return -ERESTARTSYS;
}
ret = take(b, buf, count);                       /* wakes writeq; bug 5: poll must know */
mutex_unlock(&b->lock);
return ret;
```

---

## 做完了？

连跑几次 `env/lab test ch08/2`。然后合上本页，为每个 bug 用一句话说出「现象、怎么查到的、原因、规矩」。面试时能直接讲。

## 想更进一步

- 把某一个修复撤销，重跑测试，看失败信息能不能让你直接想到原因。
- 在 debug 内核上跑起始代码：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch08/2 --starter`。想一想：这几个 bug 里，有哪个是 lockdep 或 KASAN 能报出来的？

回到：[第 08 章](../../README.md)
