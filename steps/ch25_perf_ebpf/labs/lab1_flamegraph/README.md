# Lab 25/1　用 perf 和火焰图找热点

> **你会做出**：一份火焰图和一个自己写的调用链折叠脚本，用它们找出驱动里的热点并修掉。  
> **难度**：★★★  
> **需要先会**：[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 25 章](../../README.md)

---

## 目标

`/dev/hotlog` 是一个收日志记录的驱动：每次 `write` 一条记录，驱动把它的 CRC32 累加起来。结果是对的，可是太慢。做完之后全部测试是这样的：

```
✓ 第 1 步：load 5000 一共调了 5001 次 write
✓ 第 2 步：perf.data 带调用链；hotlog.c 里最费时间的是 record_describe
✓ 第 3 步：折叠好了 174 个样本，见 folded.txt
✓ 第 4 步：结果正确，格式化字符串占 0% 的样本（要求低于 10%）
```

---

## 准备

这台虚拟机和前面的 lab 不一样：内核是开了 BPF、BTF 的 `bpf` 配置，根文件系统是带 perf 的 Ubuntu（见 `vm.conf`，内存 1 GB）。CPU 型号用 `neoverse-n1`：默认的 `cortex-a72` 在模拟器里系统调用太贵，会盖住热点。在仓库根目录做一次：

```bash
sudo apt install dwarves clang mmdebstrap e2fsprogs qemu-user-static fakeroot   # part of env/setup.sh
env/build-kernel.sh bpf
env/make-ubuntu-rootfs.sh
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch25/1 1     # fails for now
```

你改 `my/` 里的 `count.sh`、`record.sh`、`hot.txt`、`fold.awk`、`hotlog.c`。`user/load.c` 是负载程序：`load N` 写 N 条 64 字节的记录，并核对校验和。

想自己动手看时：

```console
$ env/lab shell ch25/1
/mnt # cp -r /mnt /tmp/lab; cd /tmp/lab; insmod hotlog.ko
```

一定要先拷到 `/tmp`：`perf record` 往共享目录 `/mnt` 写会报 `Bad address`。改了电脑上的文件，退出虚拟机重进。

---

## 第 1 步　数一数

**做什么**：让 `sh count.sh N` 把 `user/load N` 进入 `write` 系统调用的次数写进 `count.txt`。

**为什么**：动手优化前先知道量级。计数是精确的，可以拿来核对你对程序的理解。

**动手**：`count.sh` 的 `TODO(1)`。用 `perf stat`，事件是一个 tracepoint（`perf list 'syscalls:*'` 能查到）。要两个选项：`-x,` 输出逗号分隔的格式，`-o 文件` 指定写到哪。

**你应该看到**（起始代码先失败）：

```
✗ 第 1 步：count.txt 里没有 syscalls:sys_enter_write 的计数（要用 perf stat 的 -x, 和 -o count.txt）
```

做完之后：

```
✓ 第 1 步：load 5000 一共调了 5001 次 write
```

多出来的 1 次是 `load` 最后打印结果。`count.txt` 里的那一行是 `5001,,syscalls:sys_enter_write,...`。

---

## 第 2 步　抽样，找热点

**做什么**：让 `sh record.sh N` 带调用链地抽样 `load N`，生成 `perf.data`。然后读报告，把 `hotlog.c` 里除入口 `hot_write` 外 Children 占比最大的函数名写进 `hot.txt`。

**为什么**：这是 perf 最常见的用法。只看 Self 会停在通用的库函数上，要看 Children 才能找到自己代码里的源头。

**动手**：`record.sh` 的 `TODO(2)`。事件用 `cpu-clock`，频率 999。然后在虚拟机里：

```
perf report -i perf.data --no-children -g none --sort sym | head -20
perf report -i perf.data --children -g none --sort sym | head -30
```

修之前第二条大致是这样（节选）：

```
# Children      Self  Symbol
    97.09%    20.61%  [.] __libc_write
    77.28%     2.91%  [k] el0_svc
    71.07%     1.06%  [k] hot_write
    66.71%     2.11%  [k] record_describe.constprop.0
    63.14%     6.61%  [k] scnprintf
    50.20%    31.18%  [k] vsnprintf
    15.19%    15.19%  [k] format_decode
     9.91%     9.91%  [k] number
```

`.constprop.0` 是编译器给“某个参数恒定、专门优化过的副本”加的后缀，`hot.txt` 里不用写。

**你应该看到**：

```
✓ 第 2 步：perf.data 带调用链；hotlog.c 里最费时间的是 record_describe
```

---

## 第 3 步　折叠调用链，画火焰图

**做什么**：写 `fold.awk`，把 `perf script -F comm,ip,sym` 的输出变成“每种调用链一行，后面是样本数”：

```
load;_start;...;vfs_write;record_checksum 1
```

**为什么**：这就是火焰图的全部输入。写一遍你就清楚火焰图里没有时间顺序：相同的链只剩一个计数。

**动手**：`TODO(3)`。输入里一个样本是一块：

```
load 
	ffff800079540028 record_checksum
	ffff80008034e8f0 vfs_write
	...
	          400ab0 _start

```

第一行是进程名，之后每行一帧（地址、函数名），**最里层在前**，空行结束。输出要最外层在前。测试先用固定样例 `sample.perf` 对照 `sample.folded`，再核对真实数据的总数。

<details><summary>提示</summary>

按行的样子分三种规则：空行、不以空白开头的行、其余。帧行里函数名是 `$2`。每读到一帧，把它接在已有字符串的**前面**。用一个以整条链为下标的数组计数，`END` 里打印。
</details>

**你应该看到**（样本数每次略有不同）：

```
✓ 第 3 步：折叠好了 174 个样本，见 folded.txt
```

画图在电脑上做。测试把 `folded.txt` 留在运行目录里：

```bash
cd $LKD_WORK/labs/bpf/ch25-1-my        # where the last test ran
python3 flame.py folded.txt > flame.svg
```

用浏览器打开 `flame.svg`，鼠标停在格子上看占比。要画修之前的图，这一步要在改 `hotlog.c` 之前做。你应该看到一座很宽的塔：`hot_write` 上面是 `record_describe`、`scnprintf`、`vsnprintf`。

顺便找一找 `record_checksum` 那条链：里面没有 `hot_write`。原因见第 25 章第 5 节。

---

## 第 4 步　修掉热点

**做什么**：改 `hotlog.c`，让 `record_describe` 的份额低于 5%，`vsnprintf` 低于 10%，校验和仍然正确。

**为什么**：找到热点只是一半。要问“这段工作有没有人需要”。

**动手**：`TODO(4)`。看看格式化出来的字符串最后给了谁，`pr_debug()` 在没打开时做什么。内核里有现成的办法打印一段缓冲区的十六进制，而且没打开时不花格式化的钱。

<details><summary>提示</summary>

`pr_debug()` 没打开时只是不打印；在它之前你自己做的格式化照样执行。看 `include/linux/printk.h` 里的 `print_hex_dump_debug()`。直接删掉也可以。
</details>

**你应该看到**：

```
✓ 第 4 步：结果正确，格式化字符串占 0% 的样本（要求低于 10%）
```

对比修前修后：`perf record` 同样 20000 条记录，样本从约 750 个降到约 160 个，也就是总 CPU 时间只剩两成左右。剩下的绝大部分记在 `__libc_write` 上：那是进出内核本身的开销，在模拟器里尤其大。下一个优化方向是少做系统调用（一次写多条），而不是改驱动里的计算。

---

## 做完了？

```bash
env/lab test ch25/1
```

## 想更进一步

- 用 `-e cycles` 代替 `cpu-clock` 再画一次，比较两张图。
- 把 `record.sh` 的 `-g` 去掉，看 `perf report` 还能告诉你什么。
- Brendan Gregg 的 [FlameGraph](https://github.com/brendangregg/FlameGraph) 和 Rust 写的 [inferno](https://github.com/jonhoo/inferno) 也吃这种折叠格式。

回到：[第 25 章](../../README.md)
