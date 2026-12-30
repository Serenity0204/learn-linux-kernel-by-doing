# Lab 29/1　手工做一个容器

> **你会做出**：`minibox`，一个用户态程序：新的 namespace、自己的根文件系统、自己的网卡、CPU／内存／进程数限额。  
> **难度**：★★★☆（约 200 行 C，只用系统调用和 `ip` 命令）  
> **需要先会**：`fork`／`exec`（[第 18 章](../../../ch18_process/README.md)）、本章第 3–6 节

## 目标

```
✓ 第 1 步：PID 1、主机名 box、/proc 只看得到自己，宿主机不受影响
✓ 第 2 步：只有新的根和 /proc；经典的 chroot 逃逸走不出去，旧根已经卸掉
✓ 第 3 步：eth0 在容器里，两边互相 ping 通，退出后网卡消失
✓ 第 4 步：只起得了 14 个子进程，pids.events 记下了撞限额
✓ 第 5 步：超内存的进程在组内被杀，邻居没事；忙 3 秒只用了 648 ms CPU，被节流 32 次
```

测试通过前，每一项都要**真的生效**：根没换掉会被逃逸程序发现，限额写了但进程没搬进组也会被发现。

## 准备

```sh
env/build-kernel.sh virt        # 4 核机器上约 8 分钟，build-virt 占 1.9 GB
env/make-ubuntu-rootfs.sh       # 约半分钟，约 0.8 GB（提供 ip 命令和磁盘上的根）
./env/lab test ch29/1           # 第一次会把 starter/ 复制到 my/
```

程序的用法（参数解析已经写好）：

```
minibox [-h 主机名] [-r 根目录] [-n] [-c cgroup名] [-p pids.max] [-m memory.max] [-q "配额 周期"] -- 命令
```

`user/boxtool.c` 是测试在容器里跑的小工具，不用改。全部实验在虚拟机里跑，弄坏了也伤不到你的电脑。

## 第 1 步　新的 namespace

**做什么**：让命令跑在新的 UTS、PID、mount、IPC namespace 里：主机名是 `-h` 给的，它是 PID 1，`/proc` 只有自己的进程。

**为什么**：这是“看起来像另一台机器”的第一层。

**动手**：`main()` 里决定 `clone()` 的标志；`box_main()` 里 `sethostname()`，然后把 `/` 设成 private（`mount()` 带 `MS_REC | MS_PRIVATE`），再在 `/proc` 上挂一个新的 proc。顺序反了会怎样？想一想再看提示。

<details><summary>提示</summary>

测试先执行 `mount --make-rshared /`，和装了 systemd 的发行版一样。shared 挂载里做的挂载会传播回宿主，所以必须先改成 private 再挂 proc。
</details>

**你应该看到**：`✓ 第 1 步：PID 1、主机名 box、/proc 只看得到自己，宿主机不受影响`

## 第 2 步　换掉根

**做什么**：带 `-r DIR` 时，命令看到的 `/` 就是 `DIR`，宿主的任何挂载都不在了。

**为什么**：`chroot` 挡不住 root，见本章第 5 节的图。

**动手**：写 `enter_rootfs()`。可用：`mount(dir, dir, NULL, MS_BIND | MS_REC, NULL)`、`chdir()`、`syscall(SYS_pivot_root, new, put_old)`、`umount2(…, MNT_DETACH)`。`/proc` 要挂在新根里。

<details><summary>提示</summary>

`pivot_root(".", ".")` 是一个不用建临时目录的写法：旧根叠在新根上面，接着 `umount2(".", MNT_DETACH)` 卸掉的就是旧根。
</details>

测试还会在容器的挂载 namespace 里把最上面的根揭掉，看下面还有没有宿主的文件：只把新根盖在旧根上面（`MS_MOVE` 加 `chroot`）过不了。

**你应该看到**：`✓ 第 2 步：只有新的根和 /proc；经典的 chroot 逃逸走不出去，旧根已经卸掉`

## 第 3 步　一根虚拟网线

**做什么**：带 `-n` 时给容器自己的网络 namespace，和宿主之间连一对 veth：宿主端 `10.29.0.1`，容器端叫 `eth0`，地址 `10.29.0.2`。

**为什么**：新的网络 namespace 里只有一个没启动的 `lo`，什么都连不上。

**动手**：`main()` 加 `CLONE_NEWNET`；`setup_veth()` 在父进程里用 `run()` 执行 `ip link add … type veth peer …`、`ip link set … netns <pid> name eth0`、配地址、`up`。容器端在 `box_main()` 里配，注意要在换根**之前**（新根里不一定有 `ip` 命令，这时用的是宿主的）。父进程做完网线之前子进程不能往下跑，这个同步管道已经写好了。

**你应该看到**：`✓ 第 3 步：eth0 在容器里，两边互相 ping 通，退出后网卡消失`

退出后网卡为什么自己消失？net namespace 没人用了就销毁，veth 两端跟着一起没。

## 第 4 步　cgroup 和进程数限额

**做什么**：带 `-c NAME` 时建 `/sys/fs/cgroup/NAME`，把容器搬进去；`-p N` 写 `pids.max`。容器退出后删掉这个组。

**为什么**：namespace 只改变看得见什么，不限量。一个 `fork` 炸弹照样能拖垮整机。

**动手**：`setup_cgroup()`。先在根组的 `cgroup.subtree_control` 写 `+cpu +memory +pids`，再 `mkdir`，写限额，最后把子进程的 pid 写进 `cgroup.procs`。删组用 `rmdir`（`main()` 里已经写好）。要在放行子进程之前全部做完。

**你应该看到**：`✓ 第 4 步：只起得了 14 个子进程，pids.events 记下了撞限额`

## 第 5 步　内存和 CPU

**做什么**：`-m 32M` 写 `memory.max`，`-q "20000 100000"` 写 `cpu.max`。

**为什么**：这两个是线上最常见的两种故障：被 OOMKilled、被节流。

**动手**：还在 `setup_cgroup()` 里。如果机器有 swap，只设 `memory.max` 时超出的部分会被换出而不是杀进程，所以同时写 `memory.swap.max` 为 0（内核支持 swap 时才有这个文件，没开任何 swap 设备时写 0 也无害）。

**你应该看到**：

```
✓ 第 5 步：超内存的进程在组内被杀，邻居没事；忙 3 秒只用了 648 ms CPU，被节流 32 次
```

控制台上还会打出内核的 OOM 记录，里面有 `Memory cgroup out of memory: Killed process …`。（你的数字会有出入。）

## 做完了？

- `./env/lab shell ch29/1` 进虚拟机，`mount -t cgroup2 none /sys/fs/cgroup` 后手动跑几个容器，看 `/sys/fs/cgroup/NAME/` 里的文件。
- 对照 `solution/user/minibox.c`。

## 想更进一步

- 加 `CLONE_NEWUSER`，写 `uid_map`、`gid_map`（写 gid_map 前先写 `setgroups` 为 `deny`），做成 rootless。
- 根用 overlayfs：每个容器一个 upper，lower 共享。
- 丢掉不需要的 capability，装一个 seccomp 过滤器（[第 09 章](../../../ch09_syscall/README.md)）。

回到：[第 29 章](../../README.md)
