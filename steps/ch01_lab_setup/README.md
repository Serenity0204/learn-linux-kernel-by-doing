# 第 01 章　搭实验室：编译、启动、调试自己的内核

> **这一章你会得到**：一个自己编出来的 ARM64 Linux 内核，在虚拟机里启动它，再用 GDB 让它停在任意一行。  
> **内核源码**：`arch/arm64/kernel/head.S`、`init/main.c`、`init/initramfs.c`、`kernel/exit.c`  
> **Labs**：[Lab 01/1　自己写第一个进程 /init](labs/lab1_init/README.md)、[Lab 01/2　用 GDB 看内核启动](labs/lab2_gdb/README.md)

---

## 1. 为什么需要虚拟机？

学内核就要改内核、插模块、写会出错的代码。普通程序写错了，进程被杀掉，改完再跑。内核写错了，整台机器可能直接停住，没保存的东西全丢，严重时连文件系统都被写坏。

所以我们不在自己的电脑上试，而是另开一台假的电脑。它坏了就关掉，几秒后又是全新的一台。

还有两个好处：

- 可以从 CPU 的第一条指令开始用调试器盯着它。
- 不管你的电脑是什么配置，大家跑的都是同一台机器，输出能互相对照。

---

## 2. 类比：发动机试车台

![试车台类比](images/ch01_bench.svg)

想改发动机的人，不会拿每天上班开的车来改。他把发动机装到试车台上：台架供油、接仪表，炸了也只是台架上的事。

| 试车台上的东西 | 我们实验室里的东西 |
|---|---|
| 试车台 | QEMU：用软件模拟出一台 ARM64 电脑 |
| 发动机 | 内核镜像 `Image` |
| 随车工具箱 | 根文件系统（initramfs） |
| 第一个接手的人 | `/init`，内核启动的第一个程序 |
| 启动前拨的开关 | 内核命令行（`console=ttyAMA0` 等） |
| 诊断仪 | GDB |
| 台架旁的传递窗 | 共享目录：主机的文件夹出现在虚拟机的 `/mnt` |

记住三样东西缺一不可：**内核、根文件系统、QEMU**。只有内核，启动到一半就找不到可运行的程序；只有文件系统，没有东西去读它。

![谁装在谁里面](images/ch01_nesting.svg)

图里有两个词以后一直用：**主机（host）**是你的电脑，**客户机（guest）**是 QEMU 里面那台。

---

## 3. 从零搭起来

你需要 Ubuntu 24.04。装在实体机上、虚拟机里都可以；WSL2 理论上也行（`env/setup.sh` 的注释这么写，未在本环境验证）。

```bash
sudo apt-get install -y git
git clone https://github.com/Serenity0204/learn-linux-kernel-by-doing
cd learn-linux-kernel-by-doing
export LKD_WORK=$HOME/lkd-work    # where the source and the builds go
env/setup.sh                      # install the tools (needs sudo)
env/build-kernel.sh               # download and build the kernel
env/make-rootfs.sh                # build the small root file system
env/vm shell                      # boot
```

| 脚本 | 做什么 | 时间 |
|---|---|---|
| `env/setup.sh` | 用 apt 装交叉编译器、QEMU、`gdb-multiarch` 和编内核要的工具 | 看网速（未计时） |
| `env/build-kernel.sh` | 第一次时 `git clone --depth 1` 下载 6.18.71 源码；配置；编译 | 编译约 7 分钟（4 核），下载另计 |
| `env/make-rootfs.sh` | 下载静态链接的 busybox，打成 initramfs | 本环境约 3 秒 |
| `env/vm shell [目录]` | 启动虚拟机，把目录（默认当前目录）挂到 `/mnt` | 内核启动约一秒 |

所有生成的东西都在 `$LKD_WORK`（不设就是 `~/lkd-work`），仓库里保持干净。建议把 `export` 那行写进 `~/.bashrc`。本环境用 `du -sh` 量到的大小：

```
2.0G	linux                 # kernel source
1.7G	build-base            # build folder
988K	initramfs.cpio.gz
```

`env/vm shell` 之后你会在虚拟机的 root 命令行里：

```
# uname -a
Linux lkd 6.18.71 #7 SMP PREEMPT Tue Dec 29 07:10:27 UTC 2026 aarch64 GNU/Linux
```

`aarch64` 表示这是一台 ARM64 机器，哪怕你的主机是 x86。**离开虚拟机**：输入 `poweroff -f`；卡死时先按 `Ctrl-A`，松开，再按 `X`。

---

## 4. 内核配置：决定编哪些代码

Linux 源码支持几十种 CPU 和数不清的硬件，你只需要一小部分。**Kconfig** 系统负责挑选：每个子目录里的 `Kconfig` 文件声明有哪些选项、谁依赖谁；你的选择存在构建目录的 `.config` 里。

每个选项有三种状态：

| `.config` 里的样子 | 意思 |
|---|---|
| `CONFIG_X=y` | 编进内核镜像 |
| `CONFIG_X=m` | 编成**模块（module）**，`.ko` 文件，用的时候再加载（[第 06 章](../ch06_modules/README.md)） |
| `# CONFIG_X is not set` | 不编 |

Makefile 直接拿这个值挑文件，例如 `fs/9p/Makefile` 里是 `obj-$(CONFIG_9P_FS) := 9p.o`：值为 `y` 时进内核，为 `m` 时成模块，没设就跳过。

本书不用发行版那种大配置。`build-kernel.sh` 的做法是：

1. `make allnoconfig`：先把能关的都关掉。
2. `scripts/kconfig/merge_config.sh`：把**配置片段（fragment）**`env/configs/base.config` 合进去。片段只列你关心的几十行。
3. `make olddefconfig`：按依赖关系补齐其余选项。

本环境得到的 `.config` 有 936 项 `=y`，0 项 `=m`。以后片段里加了选项，这个数和下一节的大小、地址都会跟着变，以你自己看到的为准。

### 依赖不满足会怎样

![配置到目标文件](images/ch01_config.svg)

做个实验：片段里写 `CONFIG_9P_FS=y`，但不开它依赖的 `CONFIG_NET_9P`。`fs/9p/Kconfig` 里写着：

```
config 9P_FS
	tristate "Plan 9 Resource Sharing Support (9P2000)"
	depends on NET_9P
```

合并、`olddefconfig` 之后，`grep` 结果只有：

```
CONFIG_NET=y
# CONFIG_NET_9P is not set
```

`CONFIG_9P_FS` 整行没了，Kconfig 一个字也没说。后果要到很久以后才出现：这里会是「挂不上共享目录」。所以 `build-kernel.sh` 最后会逐行核对，丢了的选项印 `warning: ... was dropped`。

想改配置，最稳的办法是改片段再运行 `env/build-kernel.sh`。注意脚本每次从 `allnoconfig` 重来，手工改过的 `.config` 会被覆盖。

---

## 5. 编译出了什么

| 文件（在 `$LKD_WORK/build-base/`） | 大小 | 是什么 | 谁用 |
|---|---|---|---|
| `vmlinux` | 208 MB | ELF 格式的完整内核，带调试信息 | GDB |
| `arch/arm64/boot/Image` | 16 MB | 去掉 ELF 外壳和调试信息的纯内存映像 | QEMU 启动它 |
| `System.map` | 2.7 MB | 一张「地址　类型　名字」的符号表 | 人查地址 |
| `*.ko` | 第 07 章 lab 的 starter 是 152 KB | 可加载模块 | `insmod` |

`vmlinux` 里大部分是调试信息：用 `strip` 去掉后本环境只剩 16 MB。`System.map` 里能直接查到启动路上的函数：

```
$ grep -w start_kernel $LKD_WORK/build-base/System.map
ffff800080b50a28 T start_kernel
```

### 交叉编译

在 x86 主机上生成 ARM64 代码叫**交叉编译（cross compile）**。靠两个变量，`env/common.sh` 已经设好：

```bash
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
```

`ARCH` 选 `arch/` 下的哪个目录；`CROSS_COMPILE` 是加在 `gcc`、`ld` 前面的前缀。自己手动 `make` 时漏掉它们，编的就是主机架构的内核。

为什么要绕这一圈？嵌入式和固件工作里，目标板常常又小又慢，甚至还没有能跑编译器的系统，交叉编译是日常。

---

## 6. 从 QEMU 启动到命令行

![启动时间轴](images/ch01_timeline.svg)

### 6.1 QEMU 做的事

真机上要靠固件和引导程序。`-kernel` 让 QEMU 自己兼任这个角色：

1. 把 `Image` 和 initramfs 放进客户机内存。
2. 生成一份**设备树（device tree）**：描述有几个 CPU、内存在哪、串口在哪的数据结构。
3. 让 CPU 从内存起点 `0x40000000` 的几条引导指令开始，它们把设备树地址放进寄存器 `x0`，再跳到内核。

日志里的 `Machine model: linux,dummy-virt` 就是从设备树读出来的。

### 6.2 汇编到 C

内核最先跑的是 `arch/arm64/kernel/head.S` 的 `primary_entry`。这时 MMU 通常还没开，C 代码没法跑。它建好最初的页表、设置 CPU，打开 MMU，然后在 `__primary_switched` 的末尾：

```
	bl	start_kernel
	ASM_BUG()
```

`start_kernel()`（`init/main.c`）是一长串初始化调用：内存、调度器、中断、控制台……它永远不返回，最后一行是 `rest_init()`。

### 6.3 第一个进程怎么来

`init/main.c` 的 `rest_init()`：

```c
pid = user_mode_thread(kernel_init, NULL, CLONE_FS);
/* ... pin it to the boot CPU ... */
pid = kernel_thread(kthreadd, NULL, NULL, CLONE_FS | CLONE_FILES);
```

先建的拿到 PID 1，后建的 `kthreadd` 拿到 PID 2，它以后负责创建内核线程。当前这条执行流自己变成 0 号的 idle 任务。

PID 1 此时还在内核里跑 `kernel_init()`。它跑完各个驱动的初始化、等 initramfs 解包完，然后找程序执行：

```c
if (ramdisk_execute_command) {          /* "/init" unless rdinit= says otherwise */
	ret = run_init_process(ramdisk_execute_command);
	if (!ret)
		return 0;
	/* ... report the failure ... */
}
/* ... init=, CONFIG_DEFAULT_INIT ... */
if (!try_to_run_init_process("/sbin/init") ||
    !try_to_run_init_process("/etc/init") ||
    !try_to_run_init_process("/bin/init") ||
    !try_to_run_init_process("/bin/sh"))
	return 0;

panic("No working init found. " /* ... */);
```

执行成功时，这个内核线程**变成**用户进程，从此在用户态运行。日志上是这一行：

```
[    0.990734] Run /init as init process
```

---

## 7. initramfs：放在内存里的根文件系统

内核启动后需要一个 `/`。磁盘要驱动、要文件系统，步骤多。**initramfs** 简单得多：它是一个压缩过的 cpio 归档，内核启动时解到内存文件系统里（`init/initramfs.c`，本书内核的日志里是 `Trying to unpack rootfs image as initramfs...`）。

`env/make-rootfs.sh` 的做法：

1. 从 Ubuntu 的 ARM64 软件源下载 `busybox-static`。**busybox** 是一个程序顶几百个命令。
2. 建 `bin proc sys dev mnt` 等目录，为每个命令做一个指向 busybox 的链接。
3. 把 `env/init` 复制成 `/init`。
4. `find . | cpio -o -H newc | gzip`。

必须静态链接：这个文件系统里没有 C 库。

`/init` 是一段 shell 脚本：挂载 `proc`、`sysfs`、`devtmpfs`，把共享目录挂到 `/mnt`，然后在循环里启动 shell。shell 退出了就再开一个。

### PID 1 退出会怎样

PID 1 是所有孤儿进程的归宿，内核不允许它消失。`kernel/exit.c`：

```c
if (unlikely(is_global_init(tsk)))
	panic("Attempted to kill init! exitcode=0x%08x\n",
		tsk->signal->group_exit_code ?: (int)code);
```

亲手试一下：加命令行参数 `rdinit=/bin/true`，让第一个程序立刻结束。本环境的输出：

```
[    0.949272] Run /bin/true as init process
[    1.021214] Kernel panic - not syncing: Attempted to kill init! exitcode=0x00000000
[    1.021747] CPU: 0 UID: 0 PID: 1 Comm: true Not tainted 6.18.71 #1 PREEMPT 
[    1.022031] Hardware name: linux,dummy-virt (DT)
[    1.022248] Call trace:
[    1.022417]  show_stack+0x1c/0x30 (C)
...
[    1.023741]  panic+0x50/0x58
[    1.023869]  do_exit+0x870/0x9f0
```

### 第一次看 panic，按这个顺序

1. `Kernel panic - not syncing:` 后面那句：直接原因。
2. `PID:` 和 `Comm:`：出事时谁在跑。
3. `Call trace:`：从下往上是调用顺序。`do_exit+0x874/0x9a0` 表示在 `do_exit` 里偏移 `0x874` 处，函数总长 `0x9a0`。
4. 往上翻：真正的线索常常在 panic **之前**几行。

---

## 8. 用 GDB 调试内核

![GDB 和 QEMU](images/ch01_gdb.svg)

GDB 通过网络协议指挥 QEMU，客户机里什么都不用装。开两个终端：

```bash
env/vm gdb        # terminal 1: QEMU, frozen at power-on
# terminal 2
gdb-multiarch -iex "add-auto-load-safe-path $LKD_WORK" \
  $LKD_WORK/build-base/vmlinux -ex 'target remote :1234'
```

在终端 2 里：

```
(gdb) break start_kernel
(gdb) continue
Thread 1 hit Breakpoint 1, start_kernel () at .../linux/init/main.c:884
(gdb) bt
#0  start_kernel () at .../linux/init/main.c:884
#1  0xffff800080b59738 in __primary_switched () at .../linux/arch/arm64/kernel/head.S:246
(gdb) print init_task.comm
$1 = "swapper\000\000\000\000\000\000\000\000"
```

`Backtrace stopped: ... (corrupt stack?)` 这样的提示出现在最底层时不用担心，上面是启动汇编，没有更多栈帧。

### 两种断点

`break` 是普通（软件）断点，`hbreak` 用 CPU 的硬件断点单元。在真实硬件上，软件断点要改写内存里的指令，代码还没映射好或在只读存储器里时就设不上，而硬件断点数量很少。QEMU 的纯模拟模式下两者在本环境都能用，包括开机瞬间就对 `start_kernel` 下 `break`。

### `<optimized out>`

停在 `run_init_process` 看调用栈，会见到：

```
#1  0xffff800080878798 in kernel_init (unused=<optimized out>) at .../linux/init/main.c:1482
```

内核用 `-O2` 编译（`CONFIG_CC_OPTIMIZE_FOR_PERFORMANCE=y`），有些变量只活在寄存器里，用完就被覆盖了。单步时行号前后跳也是同一个原因。主线内核**没有 `-O0` 选项**。对策：往上下层栈帧找同一个值、打印全局结构体，或看反汇编 `disassemble`。

### nokaslr

KASLR 会让内核每次启动放在随机地址，GDB 按 `vmlinux` 里的地址下断点就全错了。命令行加 `nokaslr` 关掉它。本书的 base 配置没开 `CONFIG_RANDOMIZE_BASE`，所以现在加不加一样；换成发行版配置时就少不了。

### lx- 辅助命令

`CONFIG_GDB_SCRIPTS=y` 让内核带一套 Python 脚本，上面的 `add-auto-load-safe-path` 允许 GDB 加载它。本环境可用：

| 命令 | 作用 |
|---|---|
| `lx-dmesg` | 从内存里读内核日志。串口还没输出时特别有用 |
| `lx-ps` | 列出所有任务 |
| `lx-cmdline`、`lx-version` | 内核命令行、版本 |
| `$lx_current()` | 当前 CPU 上的 `task_struct` |

---

## 9. 后面每一章的日常命令

| 命令 | 做什么 |
|---|---|
| `env/lab build ch07/1` | 编译你的 lab 代码 |
| `env/lab shell ch07/1` | 编译，进虚拟机，代码在 `/mnt` |
| `env/lab test ch07/1 3` | 测试第 1 到 3 步 |
| `env/lab test ch07/1 --solution` | 用参考答案跑测试 |
| `env/lab reset ch07/1` | 丢掉你的代码，从 starter 重来 |

本章两个 lab 直接在主机上测试，只支持 `test` 和 `reset`。

`env/build-kernel.sh debug` 会另编一个打开 KASAN、lockdep 等检查器的内核，放在 `build-debug/`，用 `CONFIG=debug env/vm shell` 启动。

---

## 10. 版本差异

| 书和网上文章常见 | 6.18 的情况 |
|---|---|
| `b _do_fork` | 函数叫 `kernel_clone` |
| 调用栈里有 `arch_call_rest_init` | 没有了，`start_kernel` 直接调用 `rest_init` |
| 改顶层 Makefile 用 `-O0` 编内核 | 主线不支持，那是打过补丁的树 |
| `noinintrd` | 笔误，参数是 `noinitrd` |
| `rdinit=/linuxrc` 加 `inittab` | 可以，本书直接放一个 `/init` 脚本 |
| 手工 `make config` 一项项答 | 仍然存在；常用 `defconfig`、`menuconfig` 或片段合并 |

---

## 11. 跑起来

环境搭好后，用一条命令在虚拟机里执行并拿到输出：

```bash
env/vm run 'uname -a; cat /proc/cmdline; ls /'
```

```
Linux lkd 6.18.71 #7 SMP PREEMPT Tue Dec 29 07:10:27 UTC 2026 aarch64 GNU/Linux
console=ttyAMA0 nokaslr panic=-1 quiet loglevel=4
bin      etc      linuxrc  proc     sbin     tmp
dev      init     mnt      root     sys      usr
```

`panic=-1` 让 panic 后立刻重启，配合 QEMU 的 `-no-reboot` 就是直接退出，脚本不会卡住。`env/vm shell` 不带 `quiet`，能看到完整启动日志。CPU 数和内存可以改：`SMP=4 MEM=1G env/vm shell`。

---

## 12. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 没跑前两个脚本就 `env/vm shell` | 提示 `no kernel yet` 或 `no root file system yet` | 按顺序执行 |
| 换了终端忘了 `LKD_WORK` | 脚本去 `~/lkd-work` 找，可能重新下载源码 | 写进 `~/.bashrc` |
| 手改 `.config` 后运行 `build-kernel.sh` | 改动被覆盖 | 改配置片段 |
| 开了选项却没检查依赖 | 选项被悄悄丢掉 | 看 `warning: ... was dropped`，回 `.config` 确认 |
| 手动 `make` 漏了 `ARCH`／`CROSS_COMPILE` | 编成主机架构 | 两个都设 |
| GDB 打开的是 `Image` | 没有符号 | 打开 `vmlinux` |
| 重编内核后 GDB 还开着旧的 `vmlinux` | 断点停在奇怪的地方 | 重新启动 GDB |
| 自己的 `/init` 动态链接 | 找不到解释器，启动失败 | `gcc -static` |

---

## 13. Labs

| Lab | 做什么 |
|---|---|
| [01/1　自己写第一个进程 /init](labs/lab1_init/README.md) | 不用 busybox，写 PID 1：挂载、启动子进程、回收孤儿、关机 |
| [01/2　用 GDB 看内核启动](labs/lab2_gdb/README.md) | 写 GDB 脚本：断点、调用栈、读 `task_struct`、侦探题 |

<!-- labs -->

---

## 14. 面试常见问题

<details><summary>vmlinux 和 Image 有什么区别？</summary>

`vmlinux` 是链接出来的 ELF 文件，带段信息、符号，开了调试选项还带 DWARF。`Image` 是用 `objcopy` 从它抽出的纯二进制内存映像，引导程序直接放进内存就能跳过去执行。调试用前者，启动用后者。arm64 上还常见压缩过的 `Image.gz`。
</details>

<details><summary>Linux 启动时第一个用户进程是怎么产生的？</summary>

`start_kernel()` 最后调用 `rest_init()`，它用 `user_mode_thread()` 建出 PID 1，入口是内核函数 `kernel_init()`。`kernel_init()` 完成剩余初始化后执行 `/init`（或 `/sbin/init` 等），同一个任务从内核线程变成用户进程。PID 0 成为 idle 任务，PID 2 是 `kthreadd`。
</details>

<details><summary>initramfs 解决什么问题？</summary>

挂载真正的根分区可能需要磁盘驱动、RAID、解密等，这些未必编进了内核。initramfs 是内核启动时就能解到内存里的小根文件系统，里面的程序和模块把真正的根准备好，再切换过去。很多嵌入式系统和本书的实验室干脆一直用它。
</details>

<details><summary>=y 和 =m 怎么选？</summary>

启动过程中挂上根文件系统之前就要用的东西，要么 `=y`，要么放进 initramfs。可有可无或随硬件变化的做成 `=m`，镜像更小，还能不重启就换掉。固件类产品硬件固定，常常全部 `=y`。
</details>

<details><summary>内核启动时卡住、串口没有任何输出，怎么查？</summary>

先确认命令行的 `console=` 指向对的串口。控制台起来之前的问题可以加 `earlycon`。在 QEMU 或有 JTAG 的板子上，用调试器连上去看 PC 停在哪里，再用 `lx-dmesg` 读内存里的日志缓冲区。
</details>

---

## 15. 练习

1. `System.map` 里 `_text` 是 `ffff800080000000`，`start_kernel` 是 `ffff800080b50a28`。它离内核开头多远？约多少 MB？
2. 片段里写了 `CONFIG_9P_FS=m`，`CONFIG_NET_9P=y`。`9p` 的代码最后在哪里？
3. `/init` 里最后一行如果是 `exec sh`，在 shell 里输入 `exit` 会怎样？
4. 不加 `-S` 只加 `-s` 启动 QEMU，连上 GDB 后对 `start_kernel` 下断点，会停住吗？

<details><summary>答案</summary>

1. `0xb50a28` = 11864616 字节，约 11.3 MiB。
2. 编成模块 `9p.ko`。要先加载它（根文件系统里也得有它），才能挂共享目录。本书片段没有这样做。
3. `exec` 让 shell 顶替了 PID 1，`exit` 就是 PID 1 退出，内核 panic。`env/init` 用循环启动 shell 就是为了避免这个。
4. 通常不会。启动只要约一秒，等你连上时 `start_kernel` 早已执行过，而它只执行一次。
</details>

---

## 本章小结

- 改内核在虚拟机里做。实验室三件套：`Image`、initramfs、QEMU。
- 配置的结果在 `.config`；依赖不满足的选项会被悄悄丢掉。
- `vmlinux` 给 GDB，`Image` 给 QEMU；ARM64 代码靠 `ARCH` 和 `CROSS_COMPILE` 编出来。
- 启动路线：QEMU → `primary_entry` → `start_kernel` → `rest_init` → `kernel_init` → `/init`。
- PID 1 一退出，内核就 panic。
- `env/vm gdb` 加 `gdb-multiarch vmlinux`：断点、调用栈、读内核数据；`-O2` 下看到 `<optimized out>` 是正常的。
- panic 先看第一句、`Comm`、`Call trace`，再往前翻。

上一章：[第 00 章](../ch00_map/README.md)　｜　下一章：[第 02 章](../ch02_toolbox/README.md)
