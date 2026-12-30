# 第 08 章　等待：阻塞、poll 与异步通知

> **这一章你会得到**：让你的驱动在没数据时睡觉、有数据时叫醒人，并支持 `poll`、`epoll` 和 `SIGIO`。  
> **内核源码**：`include/linux/wait.h`、`kernel/sched/wait.c`、`fs/select.c`、`fs/eventpoll.c`、`fs/fcntl.c`、`include/linux/completion.h`  
> **Labs**：[Lab 08/1　让 /dev/pipe0 会等人](labs/lab1_pipe/README.md)、[Lab 08/2　抓出五个等待的 bug](labs/lab2_bughunt/README.md)、[Lab 08/3　内核线程和 completion](labs/lab3_worker/README.md)

---

## 1. 为什么需要等待？

上一章的 FIFO 空了就返回 0，满了就返回 `-ENOSPC`。想读到数据的程序只能这样写：

```c
while (read(fd, buf, sizeof(buf)) <= 0)
	;				/* nothing yet: ask again */
```

这叫**忙轮询（busy polling）**。功能是对的，代价是一个 CPU 从头到尾在问「好了没」。第 10 节的实测：等 2 秒，忙轮询调用了 9 万多次 `read`，用掉 2.03 秒 CPU；会睡觉的版本调用 1 次，CPU 时间 0.00 秒。

更好的办法是让 `read` **不返回**：进程睡下去，数据来了再被叫醒。这叫**阻塞（blocking）**，也是 Unix 里 `read` 的默认行为。

---

## 2. 类比：美食街取餐

![四种等法](images/ch08_pager.svg)

| 美食街里的东西 | 内核里的东西 |
|---|---|
| 你 | 进程（任务） |
| 店家 | 驱动 |
| 「菜好了」 | 条件成立（缓冲区非空） |
| 呼叫器登记处 | 等待队列 |
| 震一下呼叫器 | `wake_up()` |
| 守在柜台前问 | 忙轮询 |
| 拿呼叫器坐下 | 阻塞 `read` |
| 一个呼叫器管三家 | `poll` / `epoll` |
| 留电话号码 | `SIGIO` |

---

## 3. 任务状态：它现在在哪里

![任务状态](images/ch08_states.svg)

每个任务有一个状态字段。和等待有关的是这几个（`include/linux/sched.h`）：

| 状态 | ps | 能被什么叫醒 |
|---|---|---|
| `TASK_RUNNING` | R | 不用叫：正在跑，或在运行队列里排队 |
| `TASK_INTERRUPTIBLE` | S | `wake_up` 或任何信号 |
| `TASK_UNINTERRUPTIBLE` | D | 只有 `wake_up` |
| `TASK_KILLABLE` | D | `wake_up` 或致命信号 |
| `TASK_IDLE` | I | 只有 `wake_up`。内核线程闲着时用：和 D 一样不理信号，但不计入系统负载 |

`ps` 里看到 **D**，意思是「在内核里等一件事，现在不理会信号」。磁盘读写常常短暂地处于 D，很正常。长时间停在 D，`kill -9` 也杀不掉，一般说明硬件或驱动有问题。

驱动等的东西可能永远不来（没人写、设备拔了），所以默认用**可中断**的睡眠，让用户能按 Ctrl-C。

---

## 4. 等待队列

**等待队列（wait queue）**就是一张「谁在等这件事」的名单。6.18 里两个结构都很小：

```c
struct wait_queue_head {
	spinlock_t		lock;
	struct list_head	head;
};

struct wait_queue_entry {
	unsigned int		flags;
	void			*private;	/* usually the task */
	wait_queue_func_t	func;		/* what to do on wake-up */
	struct list_head	entry;
};
```

驱动里通常只碰三样：

```c
static DECLARE_WAIT_QUEUE_HEAD(readq);	/* or init_waitqueue_head() */

/* reader */
if (wait_event_interruptible(readq, len > 0))
	return -ERESTARTSYS;

/* writer */
len = n;				/* 1. make the condition true */
wake_up_interruptible(&readq);		/* 2. then wake */
```

`wait_event_interruptible` 是宏。条件已经成立时它什么都不做；否则展开成一个循环（`include/linux/wait.h`，`___wait_event`，有删节）：

```c
init_wait_entry(&__wq_entry, exclusive ? WQ_FLAG_EXCLUSIVE : 0);
for (;;) {
	/* join the queue and set the task state */
	long __int = prepare_to_wait_event(&wq_head, &__wq_entry, state);

	if (condition)
		break;

	if (___wait_is_interruptible(state) && __int) {
		__ret = __int;		/* -ERESTARTSYS */
		goto __out;
	}

	cmd;				/* schedule() */

	if (condition)
		break;
}
finish_wait(&wq_head, &__wq_entry);	/* running again, off the queue */
```

顺序是这里的全部学问：**先进队列、设状态，再看条件，最后才睡**。

### 4.1 丢失的唤醒

如果自己写成「先看、再睡」，看起来很自然：

```c
if (!len) {				/* wrong */
	set_current_state(TASK_INTERRUPTIBLE);
	schedule();
}
```

![丢失的唤醒](images/ch08_lost_wakeup.svg)

两个 CPU 同时跑，按时间一步步走（开始时 `len` = 0）：

| 时刻 | CPU 0（读者） | CPU 1（写者） | len | 读者状态 |
|---|---|---|---|---|
| 1 | 看到 `len` 是 0 | | 0 | RUNNING |
| 2 | | `len = 5` | 5 | RUNNING |
| 3 | | `wake_up()`：没有要叫的人 | 5 | RUNNING |
| 4 | 状态设为 INTERRUPTIBLE | | 5 | 睡眠 |
| 5 | `schedule()` | | 5 | 一直睡 |

数据在缓冲区里，读者却不醒，这就是**丢失的唤醒（lost wake-up）**。缝可能只有几条指令宽，测试一万次都碰不到，上线后偶尔「卡住」。

按正确顺序再走一遍：读者在时刻 1 先进队列、设成 INTERRUPTIBLE，时刻 2 才看 `len`。写者的 `wake_up()` 不论落在哪里，都能在队列里找到读者，把状态改回 RUNNING。随后的 `schedule()` 不会让它睡着。

对应地，写者的顺序是**先改条件，再 `wake_up`**。反过来写，读者可能被叫醒、发现条件还是假、又睡回去，之后再也没人叫。

### 4.2 醒了要再看一次

被叫醒只表示「可能好了」。两个读者睡在同一个队列上，写者放进一条数据，`wake_up` 把两个都叫醒；快的那个拿走数据，慢的那个醒来什么都没有。所以 `wait_event` 本身是循环，而你拿到锁之后还要**再查一次**（下一节）。

### 4.3 一次叫几个

`wake_up()` 叫醒所有**非独占**等待者，外加最多一个**独占（exclusive）**等待者。`wait_event*` 默认非独占。一百个进程等同一件事、每次只够一个人用时，全部叫醒再让九十九个睡回去很浪费，这叫**惊群（thundering herd）**。用 `wait_event_interruptible_exclusive()` 登记成独占即可。

### 4.4 返回值

| 宏 | 返回值 |
|---|---|
| `wait_event` | 无。不可中断睡眠，驱动很少用 |
| `wait_event_interruptible` | 0：条件成立；`-ERESTARTSYS`：被信号打断 |
| `wait_event_timeout` | 0：超时且条件仍是假；≥1：条件成立（剩余 jiffies，恰好超时也给 1） |
| `wait_event_interruptible_timeout` | 同上，另加 `-ERESTARTSYS` |

`-ERESTARTSYS` 不会原样交给用户。信号处理函数设了 `SA_RESTART`，系统调用自动重来；没设，用户看到 `EINTR`。驱动只管返回它。

---

## 5. 一个正确的阻塞 read

现在把互斥锁、等待队列、非阻塞放到一起。`p` 是这个设备的结构体：

```c
if (mutex_lock_interruptible(&p->lock))
	return -ERESTARTSYS;
while (kfifo_is_empty(&p->fifo)) {
	mutex_unlock(&p->lock);		/* the writer needs it */
	if (file->f_flags & O_NONBLOCK)
		return -EAGAIN;
	if (wait_event_interruptible(p->readq,
				     !kfifo_is_empty(&p->fifo)))
		return -ERESTARTSYS;
	if (mutex_lock_interruptible(&p->lock))
		return -ERESTARTSYS;
}
ret = kfifo_to_user(&p->fifo, buf, count, &copied);
mutex_unlock(&p->lock);
if (copied)
	wake_up_interruptible(&p->writeq);	/* there is room now */
```

逐条看为什么：

- **睡觉前必须解锁**。写者要拿同一把锁才能放数据；抱着锁睡，两边永远互等。
- 等待条件在锁外检查，只是「值得起来看看」。真正的判断是拿到锁之后的 `while`。
- 条件里不要去拿 mutex：这时任务状态已经设成睡眠，拿锁本身又可能睡眠，会把状态改掉。
- `O_NONBLOCK` 的意思是「宁可失败也别睡」，返回 `-EAGAIN`。
- 读走数据后唤醒写者。阻塞 `write` 是它的镜像：满就睡在 `writeq`，写完唤醒 `readq`。

**EOF 规则**：`read` 返回 0 表示「结束了，不会再有」。阻塞设备暂时没数据时应该睡，不能返回 0。真正的管道在**所有写端都关掉**之后才返回 0（`fs/pipe.c`）。设备要不要有 EOF，由你定义：比如硬件拔掉后返回 0 或错误，同时叫醒所有睡着的人。

---

## 6. poll：一个进程等很多个

读键盘的同时还要读串口，阻塞在任何一个 `read` 上就顾不到另一个。`poll`、`select`、`epoll` 让你说：「这些 fd 里任何一个好了就叫我」。

### 6.1 驱动要做的事

```c
static __poll_t pipe_poll(struct file *file, poll_table *wait)
{
	__poll_t mask = 0;

	poll_wait(file, &p->readq, wait);	/* does not sleep */
	poll_wait(file, &p->writeq, wait);

	if (!kfifo_is_empty(&p->fifo))
		mask |= EPOLLIN | EPOLLRDNORM;	/* read would not block */
	if (!kfifo_is_full(&p->fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;	/* write would not block */
	return mask;
}
```

只有两件事：**登记**会唤醒你的队列，**报告**现在的状态。`poll_wait` 的名字容易误导，它从不睡觉。会改变结果的队列一个都不能漏。不提供 `.poll` 的文件，内核当它永远可读可写。

### 6.2 系统调用做的事

![poll 三个设备](images/ch08_poll.svg)

`fs/select.c` 的 `do_poll()`（大幅删节）：

```c
for (;;) {
	/* for every pollfd: */
		mask = do_pollfd(pfd, pt, &can_busy_loop, busy_flag); /* calls .poll */
		if (mask) {
			count++;
			pt->_qproc = NULL;	/* no more registering */
		}
	/* ... */
	pt->_qproc = NULL;		/* everything is registered now */
	/* ... signals ... */
	if (count || timed_out)
		break;
	/* ... */
	if (!poll_schedule_timeout(wait, TASK_INTERRUPTIBLE, to, slack))
		timed_out = 1;
}
```

第一圈里 `poll_wait` 通过 `_qproc` 把当前任务挂到每个队列上。之后睡一次。任何一个队列被 `wake_up`，任务醒来，**把所有 fd 再问一圈**。返回前把钩子全部摘掉。

### 6.3 水平触发和边沿触发

缓冲区来了 100 字节，你只读走 30，再去等：

| 模式 | 结果 |
|---|---|
| 水平触发（level，`poll`、`select`、`epoll` 默认） | 马上返回：还有 70 字节可读 |
| 边沿触发（edge，`EPOLLET`） | 继续睡，直到有**新的**动静 |

用边沿触发时，要用非阻塞 fd 一直读到 `EAGAIN`。驱动不用区分，只要每次状态变化都 `wake_up`。

### 6.4 select、poll、epoll 的代价

手算：一个服务器盯着 10000 个 fd，每次醒来只有 3 个就绪，每秒醒 1000 次。

- `poll`：每次传入 10000 个 `struct pollfd`（各 8 字节，共 80000 字节），对 10000 个文件各调一次 `.poll`。每秒约 80 MB 复制、1000 万次 `.poll`。
- `select`：同样逐个扫描，参数是位图，glibc 的 `fd_set` 只装得下编号小于 1024 的 fd。
- `epoll`：`epoll_ctl` 时登记**一次**。之后 `epoll_wait` 只处理就绪的 3 个，每秒只有几千次 `.poll`。

`epoll` 在内核里为每个实例维护一个**就绪链表**（`rdllist`，`fs/eventpoll.c`）。登记时挂在驱动队列上的钩子带着一个回调 `ep_poll_callback`：设备一 `wake_up`，回调就把这一项放进链表。`epoll_wait` 只看链表。水平触发的项处理完如果还就绪，会被放回链表。

fd 只有几个时，`poll` 简单够用。

---

## 7. 异步通知：fasync 和 SIGIO

前面都是进程主动来等。也可以反过来：进程去干别的，驱动有数据时发一个**信号**。

用户程序：

```c
sigaction(SIGIO, &sa, NULL);		/* default action: kill the process */
fcntl(fd, F_SETOWN, getpid());		/* who gets the signal */
fcntl(fd, F_SETSIG, SIGIO);		/* optional: fills in si_band */
fcntl(fd, F_SETFL, flags | O_ASYNC);	/* calls the driver's .fasync */
```

驱动：

```c
struct fasync_struct *fasync;		/* must start as NULL */

static int pipe_fasync(int fd, struct file *file, int on)
{
	return fasync_helper(fd, file, on, &p->fasync);
}

/* after new data arrived */
kill_fasync(&p->fasync, SIGIO, POLL_IN);
```

`fasync_helper` 维护一个「想收信号的打开文件」链表，`kill_fasync` 沿着链表逐个发。空间空出来时发 `POLL_OUT`。文件关闭时，内核自动调用 `.fasync(-1, file, 0)` 摘掉它（`fs/file_table.c`）。

信号只说「有事」，带的信息很少，多个事件可能合并，处理函数里能安全调用的函数又有限。所以新程序基本都用 `epoll`；`SIGIO` 主要在老代码和一些很小的嵌入式程序里见到。

---

## 8. completion：只等一件事

「固件下载完了吗」「那个线程退出了吗」这类事只需要回答一次。用 **completion**，不用自己定义条件变量：

```c
DECLARE_COMPLETION_ONSTACK(done);

t = kthread_run(demo_worker, &done, "waitdemo_worker");
/* ... */
wait_for_completion(&done);		/* demo_worker() calls complete(&done) */
```

它内部是一个计数加一个等待队列，所以 `complete()` 比 `wait_for_completion()` 先发生也不会丢。要反复等「缓冲区非空」这类状态，用等待队列；等「一件事做完」，用 completion。

放在栈上时注意：函数返回前必须确定对方已经 `complete` 过。用了可中断或超时版本、提前返回，对方之后会写进一块已经作废的栈。这时要把它和数据一起放到堆上，用引用计数决定谁释放。

内核线程的停止是另一种等待：`kthread_stop(t)` 设置停止标志、叫醒线程，再等它退出。它不会强行杀掉线程，线程要自己在循环里和睡眠条件里检查 `kthread_should_stop()`。Lab 08/3 把这两件事放在一起练。

想批量提交大量 I/O、连系统调用次数都省掉，现代的答案是 **io_uring**；它对没有专门支持的设备文件，同样靠 `.poll` 知道何时能读写。

![该用哪一种](images/ch08_choose.svg)

---

## 9. 版本差异

| 旧写法 | 6.18 |
|---|---|
| `wait_queue_t`、`__wait_queue_head`、成员 `task_list` | `struct wait_queue_entry`、`struct wait_queue_head`，成员 `entry`、`head`（4.13 起） |
| `interruptible_sleep_on()` | 已删除，它天生有丢失唤醒的问题；用 `wait_event_interruptible` |
| `.poll` 返回 `unsigned int`，用 `POLLIN` | 返回 `__poll_t`，用 `EPOLLIN` |
| `complete_and_exit()` | `kthread_complete_and_exit()` |
| `fasync_struct` 里的锁是 spinlock | 是 `rwlock_t`；驱动不直接碰它 |

---

## 10. 跑起来

[`demo/wait_demo.c`](demo/wait_demo.c) 是一个阻塞读的小设备，加载时顺便用了一次 completion。[`demo/user/cputime.c`](demo/user/cputime.c) 比较两种等法的 CPU 时间。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/ch08 && cp -r steps/ch08_waiting/demo /tmp/ch08
make -C $LKD_WORK/build-base M=/tmp/ch08 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
aarch64-linux-gnu-gcc -static -O2 -Wall -o /tmp/ch08/user/cputime /tmp/ch08/user/cputime.c
env/vm shell /tmp/ch08
```

在虚拟机的 `/mnt` 里：

```bash
insmod wait_demo.ko
dmesg | grep waitdemo
dmesg -c > /dev/null
head -n 1 /dev/waitdemo &
sleep 1
ps -o pid,stat,comm | grep -E "PID|head"
echo hello > /dev/waitdemo
wait
dmesg -c
./user/cputime
```

输出：

```
[    0.787558] waitdemo: init waits for the worker
[    0.891641] waitdemo: worker finished
[    0.892120] waitdemo: init goes on
PID   STAT COMMAND
   66 S    head
hello
[    0.978944] waitdemo: head sleeps
[    2.029359] waitdemo: head woke up
busy      state while waiting: R
busy      read() calls: 97599
busy      CPU time: 2.03 s
blocking  state while waiting: S
blocking  read() calls: 1
blocking  CPU time: 0.00 s
```

- `init` 在 worker 调 `complete()` 之前停了约 0.1 秒。
- `head` 在 `read` 里睡着，状态是 `S`。两条日志之间那 1 秒它没有用 CPU。
- 这里用 `head -n 1` 而不是 `cat`：这个设备没有 EOF，`cat` 读完一条会接着睡。
- 忙轮询的状态是 `R`，次数和时间每次略有不同。

---

## 11. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 先 `wake_up`，后改条件 | 被叫醒的人看到旧条件，又睡回去 | 先改条件，再唤醒 |
| 抱着 mutex 睡 | 能唤醒你的人拿不到锁，两边都卡住 | 解锁再睡，醒来重新加锁 |
| 自己写「检查，然后 `schedule()`」 | 偶尔丢唤醒 | 用 `wait_event*` |
| 内核线程的睡眠条件里没写 `kthread_should_stop()` | `kthread_stop()` 叫醒后又睡回去，`rmmod` 卡住 | 条件里同时写「该停了」和「有活干」 |
| 被信号打断时返回 0 | 程序以为文件结束了 | 返回 `-ERESTARTSYS` |
| 醒来用 `if` 而不是循环 | 多个读者时，读到 0 字节或旧数据 | 拿锁后 `while` 重查 |
| `.poll` 只登记了读队列 | 等 `POLLOUT` 的人睡死 | 两个队列都 `poll_wait` |
| 队列或缓冲区放在**每次打开**的结构里 | 读者和写者各有一份，`echo` 唤醒的是自己的队列，`cat` 永远不醒 | 按**设备**放；`private_data` 只指向它 |
| `kmalloc` 出设备结构，没清 `fasync` | `O_ASYNC` 时遍历垃圾链表，oops | 用 `kzalloc` |
| 有信号处理需求却用 `wait_event` | 进程停在 D，杀不掉 | 用 `_interruptible` 或 `_killable` |

倒数第三行很值得记住：日志里两边都打印「设备 0」，看起来像同一个对象。用 `%p` 打印队列地址，立刻能看出是两个。

---

## 12. Labs

| Lab | 内容 |
|---|---|
| [Lab 08/1　让 /dev/pipe0 会等人](labs/lab1_pipe/README.md) | 非阻塞、阻塞读写、信号、`poll`、`SIGIO`，六步 |
| [Lab 08/2　抓出五个等待的 bug](labs/lab2_bughunt/README.md) | 从症状出发，一步步查到出错的那一行；想自己抓也行 |
| [Lab 08/3　内核线程和 completion](labs/lab3_worker/README.md) | 每请求一个 completion、超时与信号、引用计数、`kthread_stop`，四步 |

<!-- labs -->

---

## 13. 面试常见问题

<details><summary>wait_event 是怎样避免丢失唤醒的？</summary>

它在检查条件之前先把自己挂进等待队列并设置任务状态。唤醒方先改条件再 `wake_up`。唤醒落在检查之后、`schedule()` 之前时，状态已被改回 RUNNING，任务不会睡着。条件在循环里反复检查。

</details>

<details><summary>TASK_INTERRUPTIBLE 和 TASK_UNINTERRUPTIBLE 有什么区别？</summary>

前者会被信号叫醒，`ps` 显示 S；后者只认显式唤醒，显示 D。驱动等外部事件应该可中断。只有中途退出会破坏一致性的短暂等待才用不可中断；`TASK_KILLABLE` 是折中。

</details>

<details><summary>poll_wait 会让进程睡眠吗？</summary>

不会。它只把调用者登记到驱动的等待队列上。睡眠发生在 `do_poll` 里，问完所有 fd 且都没就绪之后。`.poll` 会被调用多次，不能在里面消费数据。

</details>

<details><summary>epoll 为什么比 poll 快？</summary>

`poll` 每次调用都传入全部 fd，扫描并重新登记，代价随总数增长。`epoll` 只在 `epoll_ctl` 时登记一次，设备唤醒时回调把该项放进就绪链表，`epoll_wait` 的代价随就绪数增长。fd 很少时差别不大。

</details>

<details><summary>水平触发和边沿触发的区别？</summary>

水平触发只要条件还成立就一直报告。边沿触发只在有新事件时报告，所以必须一次读到 `EAGAIN`，否则剩下的数据可能长期没人处理。

</details>

---

## 14. 练习

1. `wait_event_interruptible_timeout(q, cond, HZ)` 返回 0、1、`-ERESTARTSYS` 分别是什么意思？
2. 三个读者用非独占方式睡在队列上，写者放入 1 个字节后 `wake_up_interruptible`。几个任务被叫醒？几个 `read` 返回？
3. 丢失唤醒的时间线里，如果写者的 `wake_up()` 落在读者「设状态」和「检查条件」之间，会发生什么？
4. 动手：给 demo 的设备加 `.poll`，写一个同时等标准输入和 `/dev/waitdemo` 的程序。

<details>
<summary>答案</summary>

1. 0：过了 1 秒条件仍是假。1：条件成立（到期时才发现，或只剩 1 个 jiffy）。`-ERESTARTSYS`：被信号打断。
2. 三个都被叫醒；一个拿到字节返回，另外两个重查后睡回去。
3. `wake_up` 把状态改回 RUNNING；随后检查条件时（写者先改条件再唤醒）看到真，直接跳出循环。
4. `.poll` 里 `poll_wait(file, &readq, wait)`，`len` 非 0 时返回 `EPOLLIN | EPOLLRDNORM`。用户端两个 `pollfd`，一个 fd 是 0。

</details>

---

## 本章小结

- 忙轮询烧 CPU；阻塞让进程睡觉，数据来了再叫。
- 驱动默认用可中断睡眠，被打断返回 `-ERESTARTSYS`。
- 睡的一方：进队列、设状态、查条件、睡。叫的一方：改条件、唤醒。`wait_event*` 已经帮你做对。
- 睡前解锁，醒后拿锁重查。
- `.poll` 只做登记和报告；`poll`、`select`、`epoll` 共用它。
- `SIGIO` 靠 `fasync_helper` 和 `kill_fasync`，新程序多用 `epoll`。
- 只等一件事用 completion。
- `kthread_stop` 只是提出请求：线程要在睡眠条件里检查 `kthread_should_stop()`，自己返回。

上一章：[第 07 章　字符设备](../ch07_chardev/README.md)　｜　下一章：[第 09 章　系统调用](../ch09_syscall/README.md)
