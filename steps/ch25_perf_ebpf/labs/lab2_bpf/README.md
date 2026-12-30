# Lab 25/2　bpftrace 与第一个 libbpf 程序

> **你会做出**：两个 bpftrace 脚本；一个 CO-RE 的 eBPF 程序，用 map 计数、用 ring buffer 把事件送到用户态；再修好一个被验证器拒绝的程序。  
> **难度**：★★★  
> **需要先会**：[第 25 章](../../README.md)、[第 24 章](../../../ch24_oops_ftrace/README.md)的 tracepoint 和 kprobe

---

## 目标

```
✓ 第 1 步：work 调了 500 次 write，一共 23000 字节
✓ 第 2 步：直方图里正好 500 次
✓ 第 3 步：map 里记着 true 被执行了 5 次
✓ 第 4 步：ring buffer 里收到 5 个事件，父进程都是 97
✓ 第 5 步：程序通过了验证器，数到 500 次 write
```

被观察的程序是 `user/work.c`：`work io` 向 `/dev/null` 写 300 次 10 字节和 200 次 100 字节；`work spawn` 启动 5 次 `/bin/true`。数字固定，所以测试可以精确核对。

---

## 准备

虚拟机是 `bpf` 配置的内核加 Ubuntu 根文件系统（见 `vm.conf`）。和 lab 25/1 一样，在仓库根目录做一次：

```bash
sudo apt install dwarves clang mmdebstrap e2fsprogs qemu-user-static fakeroot   # part of env/setup.sh
env/build-kernel.sh bpf
env/make-ubuntu-rootfs.sh
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch25/2 1     # fails for now
```

eBPF 程序在**你的电脑上**编译，虚拟机里不需要编译器。`Makefile`（已给好）做四件事：

```
vmlinux.h       bpftool 从 build-bpf/vmlinux 的 BTF 生成
x.bpf.o         clang -target bpf -g
x.skel.h        bpftool gen skeleton：给用户态用的打开、加载、挂载函数
x               交叉编译的加载器，链接根文件系统里的 libbpf
```

`bpftool` 和 `libbpf` 都直接用根文件系统里的 arm64 版本（`bpftool` 靠 `qemu-aarch64-static` 在电脑上运行），电脑上不用另装。

---

## 第 1 步　第一个单行脚本

**做什么**：写 `writes.bt`，对名为 `work` 的进程，在 `@calls` 里数 `write` 次数，在 `@bytes` 里累加请求的字节数，都用 `comm` 作下标。

**为什么**：过滤和汇总都在内核里做，这是 eBPF 和“全记下来再筛”的区别。

**动手**：`TODO(1)`。挂载点是系统调用的 tracepoint；`bpftrace -lv '名字'` 列出参数。用得到 `comm`、`args.count`、`count()`、`sum()`。在虚拟机里试：

```bash
bpftrace writes.bt -c './user/work io'
```

**你应该看到**：

```
✓ 第 1 步：work 调了 500 次 write，一共 23000 字节
```

---

## 第 2 步　配对两个探针量延迟

**做什么**：写 `latency.bt`，给 `work` 的每次 `vfs_write` 计时，得到直方图 `@ns`，别的 map 不能留下。

**为什么**：“进入时记时间，返回时相减”是量延迟的基本招式，off-CPU、调度延迟、块设备延迟都是它。

**动手**：`TODO(2)`。进入处用 `nsecs`，以 `tid` 为下标存起来；返回处只处理存过的线程，用 `hist()`，然后 `delete()`。用 `kprobe` 和 `kretprobe`，或 `kfunc` 和 `kretfunc` 都行。

<details><summary>提示</summary>

返回探针的过滤条件写 `/@start[tid]/`。为什么键用 `tid` 而不是 `pid`：同一进程的多个线程可能同时在 `vfs_write` 里。
</details>

**你应该看到**：

```
✓ 第 2 步：直方图里正好 500 次
```

---

## 第 3 步　libbpf 程序：在 map 里计数

**做什么**：`spawnwatch.bpf.c` 在每次 exec 之后运行。建一个 hash map `execs`，按新程序的名字计数；在 `spawnwatch.c` 的 `print_counts()` 里遍历它，每项打印 `count <名字> <次数>`。

**为什么**：bpftrace 适合临时查问题；要做成工具，需要自己控制 map、输出和生命周期。

**动手**：两个文件里的 `TODO(3)`。内核侧：map 定义用 `SEC(".maps")`、`__uint(type, ...)`、`__type(key, ...)`；名字用 `bpf_get_current_comm()` 取，缓冲区先清零（键按整个数组比较）；计数用 `bpf_map_lookup_elem()`、`bpf_map_update_elem()`、`__sync_fetch_and_add()`。新名字要先用 `BPF_NOEXIST` 插入 0、再查找、再加：两个 CPU 可能同时遇到它，直接插入 1 会丢掉一次。用户侧：`bpf_map__get_next_key()` 和 `bpf_map__lookup_elem()`，map 是 `skel->maps.execs`。

`spawnwatch <命令>` 先挂载，再启动命令，等它结束后读结果，所以不会漏事件，也不靠睡眠对时。

**你应该看到**：

```
✓ 第 3 步：map 里记着 true 被执行了 5 次
```

---

## 第 4 步　ring buffer 和 CO-RE

**做什么**：每次 exec 把 `struct event`（进程号、父进程号、名字）经 ring buffer `events` 送到用户态，打印 `exec pid=.. ppid=.. comm=..`。

**为什么**：map 适合汇总；要逐个事件的细节用 ring buffer。父进程号只能从 `task_struct` 里读，这就用上了 CO-RE。

**动手**：两个文件里的 `TODO(4)`。内核侧：`BPF_MAP_TYPE_RINGBUF`，`max_entries` 是字节数（页大小的 2 的幂倍）；`bpf_ringbuf_reserve()`、判空、`bpf_ringbuf_submit()`；父进程号是 `p->real_parent->tgid`，用 `BPF_CORE_READ()`。用户侧：`ring_buffer__new()` 要在命令运行**之前**建好，命令结束后 `ring_buffer__consume()`，最后 `ring_buffer__free()`。

**你应该看到**（父进程号每次可能不同）：

```
✓ 第 4 步：ring buffer 里收到 5 个事件，父进程都是 97
```

---

## 第 5 步　和验证器打交道

**做什么**：`reject.bpf.c` 编译得过，加载时被拒。读日志，改好它。

**为什么**：写 eBPF 时大部分调试时间花在这里。

**动手**：先在虚拟机里跑 `./reject ./user/work io`，libbpf 会打印完整日志。从最后的结论往上读：哪条指令、哪个寄存器、它的类型从哪来。只改出错的地方，`TODO(5)`。

**你应该看到**（改之前）：

```
26: (85) call bpf_map_lookup_elem#1   ; R0=map_value_or_null(id=1,map=writes,ks=4,vs=8)
; *n += 1; @ reject.bpf.c:32
27: (79) r1 = *(u64 *)(r0 +0)
R0 invalid mem access 'map_value_or_null'
processed 25 insns (limit 1000000) max_states_per_insn 0 total_states 2 peak_states 2 mark_read 0
✗ 第 5 步：reject.bpf.o 没能通过验证器（完整日志：./reject ./user/work io）
```

改好以后：

```
✓ 第 5 步：程序通过了验证器，数到 500 次 write
```

---

## 做完了？

```bash
env/lab test ch25/2
```

## 想更进一步

- 把第 3 步的计数换成每 CPU 的 hash map，对比 `reject.c` 里读每 CPU 值的写法。
- 给 `spawnwatch` 加一个 `const volatile` 变量，只报告某个父进程的子进程（加载前经 `skel->rodata` 设置）。
- 用 `bpftool prog dump xlated`、`dump jited` 看同一个程序的 BPF 指令和 ARM64 指令。后者要求 `bpftool` 编进了反汇编库；本书 Ubuntu 根文件系统里的那个没有，输出是 `Error: No JIT disassembly support`，这时只能从 `bpftool prog show` 的 `jited` 一栏看编译后有多少字节。

回到：[第 25 章](../../README.md)
