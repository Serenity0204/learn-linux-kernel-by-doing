# Lab 06/1　参数、多文件、导出符号

> **你会做出**：两个配合工作的模块：`lkdstat.ko` 维护一张「数据来源」表，`lkduser.ko` 插进去提供数字。用 sysfs 控制它们，用 `modprobe` 装卸。  
> **难度**：★★  
> **需要先会**：C 的函数指针；[第 06 章](../../README.md)

---

## 目标

做完之后在虚拟机里是这样的：

```
# insmod lkdstat.ko
# insmod lkduser.ko name=dice values=4,5 scale=10
# echo dice > /sys/module/lkdstat/parameters/sample
# echo dice > /sys/module/lkdstat/parameters/sample
# cat /sys/module/lkdstat/parameters/report
dice count=2 sum=90
# rmmod lkdstat
rmmod: can't unload module 'lkdstat': Resource temporarily unavailable
```

全部测试通过时：

```
✓ 第 1 步：lkduser 的三个参数
✓ 第 2 步：scale 只接受 1..100
✓ 第 3 步：两个源文件、导出符号与名字空间
✓ 第 4 步：lkdstat 回头调用 lkduser
✓ 第 5 步：调用进行中，模块卸不掉
✓ 第 6 步：depmod 与 modprobe
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch06/1 1     # fails for now
```

代码在 `my/`（第一次运行时从 `starter/` 复制）。`lkdstat.h` 是两个模块之间的接口，已经写好，先读一遍。测试在虚拟机里装卸模块，想自己动手用 `env/lab shell ch06/1`。

第 2 步起，日志里会有一些 `invalid for parameter` 的行，那是测试故意传的坏值。

---

## 第 1 步　三个参数

**做什么**：让 `lkduser.ko` 接受 `name`（字符串）、`values`（最多 8 个整数）、`scale`（无符号整数），并能从 sysfs 读到。

**为什么**：参数是给模块传配置最简单的办法，而且 sysfs 里自动有对应的文件。

**动手**：`lkduser.c` 的 `TODO(1)`。变量已经声明好。用 `module_param()` 和 `module_param_array()`；数组的个数存进 `nvalues`。权限用 `0444`，`scale` 用 `0644`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：lkduser 的三个参数
    no /sys/module/lkduser/parameters/name: is the parameter declared (and readable)?
```

改对后是 `✓ 第 1 步：lkduser 的三个参数`。

---

## 第 2 步　拒绝不合理的值

**做什么**：`scale` 只接受 1 到 100。装载时给 0 要失败，运行中写 500 也要失败，原值不变。

**为什么**：参数是来自外面的输入。`module_param()` 只检查类型，不检查范围。

**动手**：`TODO(2)`。改用 `module_param_cb()`，提供自己的 `struct kernel_param_ops`：`.set` 做检查，`.get` 用现成的 `param_get_uint`。`include/linux/moduleparam.h` 里有一个带上下限的解析函数，找一找。

**你应该看到**：`✓ 第 2 步：scale 只接受 1..100`。没做时：

```
✗ 第 2 步：scale 只接受 1..100
    insmod lkduser.ko scale=0 succeeded, it should fail
```

<details><summary>提示</summary>

`param_set_uint_minmax(val, kp, 1, 100)`。

</details>

---

## 第 3 步　两个文件，导出两个函数

**做什么**：
- `lkdstat.ko` 由 `lkdstat_main.c` 和 `lkdstat_table.c` 链接而成；
- 在 `lkdstat_table.c` 里写 `lkd_source_register()`、`lkd_source_unregister()`，导出到名字空间 `LKD_STATS`（仅 GPL）；
- `lkduser` 在 `init` 里注册、`exit` 里注销；
- 读 `report` 参数列出所有来源。

**为什么**：这是内核里最常见的结构：核心模块提供注册接口，驱动模块插进来。

**动手**：所有 `TODO(3)`：`Kbuild`、`lkdstat_table.c`、`lkdstat_main.c`、`lkduser.c`。表最多 4 项，用 `table_lock` 保护：它是一把互斥锁（mutex，[第 21 章](../../../ch21_mutex_rcu/README.md)细讲），这里只需要会两个调用，读写 `slots[]` 之前 `mutex_lock(&table_lock)`，之后 `mutex_unlock(&table_lock)`，每条返回路径都不能漏掉解锁。重名返回 `-EEXIST`，满了返回 `-ENOSPC`。`report` 的每行格式写在注释里；往 sysfs 缓冲区追加用 `sysfs_emit_at()`。

**你应该看到**：`✓ 第 3 步：两个源文件、导出符号与名字空间`。起始代码是：

```
✗ 第 3 步：两个源文件、导出符号与名字空间
    lkduser.ko does not import the namespace LKD_STATS
```

忘了 `MODULE_IMPORT_NS` 时编译就过不去：

```
ERROR: modpost: module lkduser uses symbol lkd_source_register from namespace LKD_STATS, but does not import it.
```

<details><summary>提示</summary>

`EXPORT_SYMBOL_NS_GPL(lkd_source_register, "LKD_STATS");`，名字空间要带引号。`init` 直接 `return lkd_source_register(&source);`，这样注册失败时模块装不上。

</details>

---

## 第 4 步　核心回头调用驱动

**做什么**：往 `/sys/module/lkdstat/parameters/sample` 写一个来源名，`lkdstat` 调用它的 `sample()`，把结果累加进 `count` 和 `sum`。没有这个名字返回 `-ENOENT`。

**为什么**：到第 3 步为止只有 `lkduser` 调 `lkdstat`。回调是反方向的调用，下一步的问题就出在这里。

**动手**：`TODO(4)`：写 `lkd_table_sample()`，在 `lkdstat_main.c` 的 `sample_set()` 里调用它。注意 `echo` 送来的字符串末尾有换行（起始代码里的 `find_slot()` 已经用 `sysfs_streq()` 处理）。`sample()` 可能睡很久，**调用时不要拿着锁**。

注意还有一把不归你管的锁：sysfs 调参数的 `.set`、`.get` 时，拿着这个模块自己的参数互斥锁（`kernel/params.c:param_attr_store`、`param_attr_show`）。所以 `sample()` 睡着的时候，另一个进程读 `lkdstat` 的 `report` 或写 `sample` 照样会等它。不拿 `table_lock` 保证的是注册和注销不被挡住。真实驱动里会长时间睡眠的接口，应该做成字符设备或 debugfs 文件，不用模块参数。

**你应该看到**：`✓ 第 4 步：lkdstat 回头调用 lkduser`。没做时：

```
✗ 第 4 步：lkdstat 回头调用 lkduser
sh: write error: Operation not supported
    writing 'dice' to sample failed
```

---

## 第 5 步　别让人把正在运行的代码卸掉

**做什么**：`lkdstat` 调用 `sample()` 期间，`lkduser` 必须卸不掉。

**为什么**：依赖是 `lkduser` → `lkdstat`，所以 `lkduser` 的引用计数一直是 0。如果有进程正睡在 `user_sample()` 里时 `rmmod lkduser` 成功了，醒来就跳进了已经释放的内存。

测试怎么造出这个时机：把 `lkduser` 的 `hold` 参数设为 `Y`，`sample()` 就一直睡到有人写 `release`。

**动手**：`TODO(5)`。调用前对来源所在的模块拿引用，返回后放掉。拿引用失败说明它正在卸载。想清楚这两行放在锁的里面还是外面。

要在调用方 `lkdstat` 里拿引用。让 `lkduser` 在自己的 `user_sample()` 里给自己加引用也能骗过测试，但从进入函数到拿到引用之间仍可能被卸掉，不算做对。

**你应该看到**：`✓ 第 5 步：调用进行中，模块卸不掉`。没做时（测试只看引用计数，不会真的把内核弄崩）：

```
✗ 第 5 步：调用进行中，模块卸不掉
    while sample() runs, the reference count of lkduser is 0, expected 1.
    rmmod would free code that a process is executing
```

<details><summary>提示</summary>

`try_module_get(src->owner)` 要在持有 `table_lock` 时调用：`lkduser` 的 `exit` 注销时要拿这把锁，所以锁内 `src` 和它的模块一定还在。

</details>

---

## 第 6 步　交给 modprobe

**做什么**：写 `load.sh`：`load` 把两个 `.ko` 装进 `/lib/modules/$(uname -r)/`，然后**只用一条** `modprobe lkduser` 装载；`unload` 用一条命令卸掉两个。

**为什么**：真实系统上没有人按依赖顺序手敲 `insmod`。

**动手**：`load.sh` 的 `TODO(6)`。需要 `mkdir`、`cp`、`depmod -a`、`modprobe`。这是虚拟机里的 busybox，在内存文件系统上，随便改。

**你应该看到**：`✓ 第 6 步：depmod 与 modprobe`。起始代码：

```
✗ 第 6 步：depmod 与 modprobe
load.sh: not written yet
    sh load.sh load failed
```

做完后在虚拟机里试一下固定参数（`env/lab shell ch06/1`）。新开的虚拟机里什么都没装，先用你的脚本装一次再卸掉，文件会留在 `/lib/modules/` 里：

```
# sh load.sh load; sh load.sh unload
# mkdir -p /etc/modprobe.d
# echo "options lkduser scale=7" > /etc/modprobe.d/lkd.conf
# modprobe lkduser
# cat /sys/module/lkduser/parameters/scale
7
```

中间会夹着几行内核日志。

---

## 做完了？

用调试内核再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch06/1`。参考答案在 `solution/`。

## 想更进一步

- 把 `lkduser.c` 的许可证改成 `"Proprietary"` 编译，读一读 modpost 的报错。
- 支持同时装两个来源：把 `lkduser.c` 复制成 `lkduser2.c`，在 `Kbuild` 里加一项。只复制 `.ko` 文件、改个文件名为什么不行？（模块名记在 `.ko` 里面。）
- `cat /sys/module/lkduser/sections/.text`，再在 `/proc/kallsyms` 里找 `user_sample`。

回到：[第 06 章](../../README.md)
