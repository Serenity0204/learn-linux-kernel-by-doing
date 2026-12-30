# Lab 26/1　从一份内存镜像里破案

> **你会做出**：一套能用的 kdump：让内核带着一个埋好的 bug 崩溃，把整机内存存成 `vmcore`，再只靠这份镜像说清谁、在哪个函数、用了哪个对象、谁释放的、谁还拿着锁。  
> **难度**：★★★  
> **需要先会**：[第 26 章](../../README.md)、[第 24 章](../../../ch24_oops_ftrace/README.md) 的 oops 阅读

---

## 目标

做完以后：

```
✓ 第 1 步：拿到了 vmcore（278M）：.../ch26-1-my.dump/vmcore
✓ 第 2 步：谁在哪里崩溃
✓ 第 3 步：是哪个对象
✓ 第 4 步：谁释放了它
✓ 第 5 步：谁拿着锁
```

有 bug 的模块是 `bug/lkdstore.c`。**查完之前不要打开它**：真实的事故里，你常常先拿到镜像，后找到代码。

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
env/build-kernel.sh bpf                       # 带 kexec 和调试信息的内核：约 2.1 GB，3 个编译任务约 9 分钟
python3 -m venv $LKD_WORK/drgn                # 分析工具 drgn：约 150 MB
$LKD_WORK/drgn/bin/pip install drgn
env/lab test ch26/1 1                         # 第一次会把 starter/ 复制到 my/
```

编译 `bpf` 内核需要 `pahole`（`sudo apt install dwarves`）。[第 25 章](../../../ch25_perf_ebpf/README.md)编译过的话不用重编。

虚拟机有 384 MiB 内存，其中 128 MiB 留给捕获内核。一份 `vmcore` 约 280 MB，放在 `$LKD_WORK/labs/bpf/ch26-1-my.dump/`。

**第 26 章里贴的 pid、地址是别人那次现场的**，每份现场都不一样，只能从你自己的镜像里读。

**同一份镜像会一直用下去**：只有你改了 `capture.sh` 或 `user/kload.c`，测试才重新崩一次。这样你在 `analyze.py` 里查到的地址和 pid 一直对得上。想换一份新现场：`NEW_DUMP=1 env/lab test ch26/1`。

---

## 第 1 步　抓到现场

**做什么**：补完两个文件。`my/user/kload.c`：用系统调用把捕获内核装进预留内存。`my/capture.sh`：在捕获内核里把旧内存存到 `/mnt/vmcore`。

**为什么**：这就是 kdump 的全部机关。`kexec` 命令和发行版的 kdump 服务做的也是这两件事（见第 26 章第 4 节）。

**动手**：`kload` 里调用 `kexec_file_load`，C 库没有封装，用 `syscall(SYS_kexec_file_load, ...)`。想清楚两点：哪个标志表示“崩溃后启动它”；命令行长度算不算结尾的 NUL。`capture.sh` 会运行两次，靠 `/proc/vmcore` 在不在来分辨自己处在哪个内核。

**你应该看到**（改之前）：

```
✗ 第 1 步：没有得到 vmcore。虚拟机控制台的最后几行（全部在 .../ch26-1-my.dump/serial.log）：
    kload: nothing is loaded yet
```

改好后：

```
✓ 第 1 步：拿到了 vmcore（278M）：.../ch26-1-my.dump/vmcore
```

`serial.log` 里能看到先后两个内核：第一个打出 oops 和 `Starting crashdump kernel...`，接着是 `Bye!`。

<details><summary>提示</summary>

`man 2 kexec_file_load`。标志是 `KEXEC_FILE_ON_CRASH`。保存镜像时先写到别的名字再改名，半截文件就不会被当成完整的。
</details>

---

## 第 2 步　谁在哪里崩溃

### 先打开镜像

第 2 到 5 步都在镜像上做。先交互着查：

```bash
D=$LKD_WORK/labs/bpf/ch26-1-my.dump
$LKD_WORK/drgn/bin/drgn -c $D/vmcore -s $LKD_WORK/build-bpf/vmlinux -s $D/lkdstore.ko
```

进去是一个 Python 提示符，`prog` 代表这台死掉的机器。查清楚一项，就把取值的代码写进 `my/analyze.py`，测试会用同样的参数运行它，拿你的输出和镜像里的事实比对。

反汇编用 `aarch64-linux-gnu-objdump -dr --no-show-raw-insn --disassemble=函数名 $D/lkdstore.ko`。

### 本步的问题

**做什么**：填 `crash_pid`、`crash_comm`、`crash_func`、`crash_addr`（oops 里那个出错的虚拟地址）。

**为什么**：这是每次分析的起点。

**动手**：`get_dmesg(prog)` 取日志；`prog.crashed_thread()` 是崩溃的线程，它的 `.object` 是 `task_struct`，`.stack_trace()` 是调用栈。

**你应该看到**：

```
✓ 第 2 步：谁在哪里崩溃
```

---

## 第 3 步　是哪个对象

**做什么**：填 `object_addr`（被用坏的那个对象的地址）、`slab_cache`（它属于哪个缓存）、`freed_id`（它原来的会话号）。

**为什么**：日志只告诉你指针坏了，对象是谁要自己找。

**动手**：看出错指令附近的反汇编和寄存器，或直接看 `trace[0]["s"]`。对象的内容是什么样子？既然它自己的 `id` 已经读不出来，还有谁记得现存的会话？（`prog["store"]`，`list_for_each_entry`。）

**你应该看到**：

```
✓ 第 3 步：是哪个对象
```

<details><summary>提示</summary>

会话号是连续的四个，从 `store.first_id` 开始。链表上少了哪个？缓存用 `find_slab_cache(prog, "lkd_session")`。
</details>

---

## 第 4 步　谁释放了它

**做什么**：填 `free_pid`、`free_comm`、`free_func`。

**为什么**：use-after-free 里，崩溃的那个线程常常是受害者。

**动手**：这个缓存开了“记录使用者”（`SLAB_STORE_USER`，等于启动参数 `slub_debug=U`）。SLUB 在每个对象后面放两个 `struct track`：第 0 个记最后一次分配，第 1 个记最后一次释放。自己算出它们在哪里：从对象起偏移 `cache.inuse` 字节；如果空闲指针放在对象外面（`cache.offset >= cache.inuse`），再加一个指针的大小。对应的源码是 `mm/slub.c` 的 `get_info_end()` 和 `get_track()`。

**你应该看到**：

```
✓ 第 4 步：谁释放了它
```

<details><summary>提示</summary>

`Object(prog, "struct track *", 地址)[1]` 就是释放记录。`pid` 用 `find_task` 换成任务，`addr` 用 `prog.symbol` 换成函数名。
</details>

---

## 第 5 步　谁拿着锁

**做什么**：除了崩掉的线程，还有两个线程停在 D 状态。填 `waiter_pid`（在等锁的那个）、`owner_pid`（拿着锁的那个）、`owner_waits_in`（拿锁者睡在模块的哪个函数里）。

**为什么**：生产环境里“一堆进程卡住”的镜像，做的就是这件事：顺着锁找到源头。

**动手**：`for t in prog.threads()` 配 `task_state_to_char(t.object)` 找 D 状态；`prog.stack_trace(pid)` 看它们停在哪；`mutex_owner(...)` 问锁在谁手里。

**你应该看到**：

```
✓ 第 5 步：谁拿着锁
```

<details><summary>提示</summary>

锁是 `store.lock`。`task_struct` 里的 `blocker` 成员记着这个任务正在等哪把锁（低 2 位是锁的种类）。
</details>

---

## 做完了？

用三句话写出事故经过：两个线程各做错了什么？然后打开 `bug/lkdstore.c` 对照。想想怎么修（提示：引用计数，以及别拿着锁等别人）。

## 想更进一步

- 把模块改对，再跑 `NEW_DUMP=1 env/lab test ch26/1 1`：不再崩溃，所以拿不到镜像，这是预期的结果。
- 在 `analyze.py` 里不用 `store`，改用 `slab_cache_for_each_allocated_object` 列出还活着的会话。
- 去掉 `SLAB_POISON`，重新抓一份。崩溃还会发生吗？对象里是什么？

回到：[第 26 章](../../README.md)
