# Lab 23/2　时间轮和高精度定时器

> **你会做出**：量出 `timer_list` 和 `hrtimer` 迟到多少，写出两种不漂移的周期定时器，并安全停掉一对互相启动的定时器和 work。  
> **难度**：★★☆  
> **需要先会**：[第 23 章第 7 节](../../README.md)

---

## 目标

做完之后，全部测试是这样的（迟到的数字每次不同）：

```
✓ 第 1 步：一次性 timer_list
    10 ms 的 timer_list：迟到中位数 4278 us，最小 2685 us
✓ 第 2 步：一次性 hrtimer，和时间轮比
    10 ms 的 hrtimer   ：迟到中位数 206 us，最小 100 us
    1 s 一次：timer_list 迟到 15737 us，hrtimer 迟到 452 us
✓ 第 3 步：周期 timer_list 不漂移
✓ 第 4 步：周期 hrtimer 不漂移
✓ 第 5 步：定时器和 work 互相重启，卸载干净
```

---

## 准备

不需要额外硬件。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch23/2 1     # fails for now
```

**你只改 `my/tm.c`。** `my/core.c` 提供 `/proc/tmlab`：收命令，记时间。命令和要实现的函数一一对应：

| 写进 `/proc/tmlab` | 调你的 | 你的回调要调 |
|---|---|---|
| `timer 10` | `tm_timer_once(10)` | `tm_fired()` |
| `hr 10` | `tm_hr_once(10)` | `tm_fired()` |
| `ptimer 20 100` | `tm_timer_periodic(20)` | `tm_tick(到期 jiffy)` |
| `phr 5 100` | `tm_hr_periodic(5)` | `tm_tick(到期纳秒)` |
| `poll 5` | `tm_poll_start(5)` | `tm_poll_once()`（会睡） |

`tm_tick()` 返回 `false` 表示次数够了，别再启动。`cat /proc/tmlab` 看结果。

---

## 第 1 步　一次性 timer_list

**做什么**：`tm_timer_once(ms)` 在 ms 毫秒后让回调调 `tm_fired()`。

**为什么**：先认识最常用的内核定时器，看它有多粗。

**动手**：`TODO(1)`：声明 `struct timer_list`，在 `tm_setup()` 里 `timer_setup()`，用 `mod_timer()` 启动；`tm_teardown()` 里停掉。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：一次性 timer_list
    "timer 10": the timer never called tm_fired()
```

改对后给出 21 次 10 ms 定时的迟到。为什么是几毫秒？10 ms 向上取整到 3 个 jiffy（12 ms），时间轮再进一格才到期。

---

## 第 2 步　一次性 hrtimer

**做什么**：同样的事用 `hrtimer`，用 `HRTIMER_MODE_REL` 启动。

**为什么**：量出差距。

**动手**：`TODO(2)`：`hrtimer_setup()`、`hrtimer_start()`，回调返回 `HRTIMER_NORESTART`；卸载时 `hrtimer_cancel()`。

**你应该看到**：`✓`，外加 10 ms 和 1 s 的对比。记下你机器上的数，和上面目标里的比。

测试要求 21 次里最好的一次迟到不到 2 ms。不比中位数，是因为宿主机很忙时模拟器本身会被耽搁：4 核宿主机上另外塞 8 个死循环，我们量到过 hrtimer 中位数 5 ms、`timer_list` 单次迟到 -7 ms（节拍没按时处理，`jiffies` 落后了，定时器按它算就提前了），而 hrtimer 最好的一次一直不到 0.1 ms。

---

## 第 3 步　周期 timer_list 不漂移

**做什么**：每 20 ms 调一次 `tm_tick(t->expires)`，100 次。每次到期时间必须正好比第一次晚整数个周期。

**为什么**：心跳、采样都是周期任务，误差不能累积。

**动手**：`TODO(3)`：回调里重新启动自己。想想新的到期时间该从哪里算起。

**你应该看到**：`✓`。如果写 `mod_timer(t, jiffies + period)`：

```
✗ 第 3 步：周期 timer_list 不漂移
    after 100 periods the expiry has drifted by 115 jiffies
```

回调运行时 `jiffies` 已经比到期时间晚了一格多，每个周期都多送一点。

---

## 第 4 步　周期 hrtimer 不漂移

**做什么**：同样，每 5 ms 一次，传 `ktime_to_ns(hrtimer_get_expires(t))`。

**为什么**：hrtimer 有现成的办法。机器卡顿超过一个周期时它会跳过错过的几次，但节拍的相位不变，测试查的正是相位。

**动手**：`TODO(4)`：查 `hrtimer_forward_now()`，回调返回 `HRTIMER_RESTART`。

**你应该看到**：`✓`。如果用「现在加周期」设下次到期：

```
✗ 第 4 步：周期 hrtimer 不漂移
    the expiry is off the 5 ms grid by: 3102080 ns
```

---

## 第 5 步　定时器和 work 互相重启

**做什么**：`poll N`：N ms 后做一次 `tm_poll_once()`（要睡，所以不能在定时器回调里直接调），做完再等 N ms，周而复始。卸载时停干净，测试会在 work 正睡着时 `rmmod`，其他定时器也还挂着。

**为什么**：定时器启动 work，work 又启动定时器，是驱动里常见的轮询写法，停起来最容易错。

**动手**：`TODO(5)`：定时器回调只 `schedule_work()`；work 里调 `tm_poll_once()` 再 `mod_timer()`。`tm_teardown()` 里想清楚：先停哪个，用哪个函数？

**你应该看到**：`✓`。如果用 `timer_delete_sync()` 再 `cancel_work_sync()`，虚拟机会崩溃：

```
Unable to handle kernel paging request at virtual address ffff8000790209dc
pc : 0xffff8000790209dc
```

程序计数器指在一个已经不存在的函数上：正在睡的 work 醒来后又装上了定时器。

<details><summary>提示</summary>

有一个停定时器的函数，保证它之后再装也装不上。先用它，再取消 work。

</details>

---

## 做完了？

用调试内核再跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch23/2`。参考答案在 `solution/`。

## 想更进一步

- 把第 2 步改成 `HRTIMER_MODE_REL_SOFT`，看 `ctx` 变成什么、迟到多了多少。
- 让虚拟机里跑 `while :; do :; done &` 之后再测一次，比较两种定时器。
- 试 100 ms、10 s 的 `timer_list`，对照时间轮的层。

回到：[第 23 章](../../README.md)
