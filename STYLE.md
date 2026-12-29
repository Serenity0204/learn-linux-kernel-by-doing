# 写作规范

读者：会一点 C，用 Ubuntu，想找系统软件、infra、嵌入式、固件的工作。没写过内核代码。

## 1. 一章的结构（顺序固定）

1. `# 第 07 章　标题`
2. 引用方块，每行结尾两个空格：
   `> **这一章你会得到**：…`、`> **内核源码**：…`（6.18 路径）、`> **Labs**：…`
3. `## 1. 为什么需要…？` 从读者会遇到的问题开始，不从定义开始。
4. 一个贯穿全章的生活类比，配主图。类比要能对应到每个零件（用表格写出对应）。
5. 概念小节。每节只讲一件事，都要有手算、具体数字或一小段代码。
6. 读内核源码：每段不超过 25 行，写明路径和函数，删掉的部分用 `/* ... */`。
7. `## N. 版本差异`：书和网上文章常见的旧写法，和 6.18 的写法。
8. `## N. 跑起来`：真实的命令与真实的输出。
9. `## N. 常见错误`：表格，三列「写法／会怎样／正确做法」。
10. `## N. Labs`：一行 `<!-- labs -->`（网站在这里放 lab 卡片），上面用表格列出 lab 链接，供 GitHub 阅读。
11. `## N. 面试常见问题`：`<details><summary>问题</summary>`，答案 3–6 句。
12. `## N. 练习`：答案放在 `<details>`。
13. `## 本章小结`：5–8 条。
14. 最后一段：`上一章：…　｜　下一章：…`（还没有的章不写链接）。

大节之间用 `---`。正文 8,000–18,000 字符。

## 2. 文字

- 简体，短句，直接对读者说话。术语第一次出现写英文：主设备号（major number）。
- 中文页里不放英文段落和英文标题（`Labs` 除外），图的标题用中文。英文只出现在 `projects/<name>/README.md`、
  代码注释、程序输出、标识符、提交说明里。关卡会查繁体字和英文段落。
- 先说结论再解释。不写「众所周知」「显而易见」「接下来我们将」。
- 解释「为什么这样设计」，不要只列函数。
- 自己写。不抄书、LKMPG、SO2 的句子、代码或图。
- 每个技术主张先在内核源码里找到再写。终端输出必须是真的跑出来的；没跑过的写「未在本环境验证」。

## 3. 插图

- 用 `images/src/<名字>.py` + `tools/draw.py` 产生 `images/<名字>.svg`。不用 mermaid、graphviz、ASCII 图。
- 宽 1200，高 400–700。标题一句话说出图的重点，副标题一行，最下面 `footer` 是要记住的一句话。
- 颜色有固定意思：蓝=用户态，紫=内核，橘=硬件，绿=正确或快的路径，红=错误或慢的路径，灰=中性，金=备注。
- 每张图换一种画法：场景、时间轴、内存格子、状态分格、结构体关系。不要都是方块加箭头。
- 一张图只讲一件事。留白够，字不小于 12px，线不穿过文字。
- 画完转成 PNG，用眼睛看过才算完成：`node tools/check_figures.js <输出文件夹> 图.svg`。

## 4. Lab

```
labs/lab1_name/
  README.md   starter/   solution/   test.sh
  starter/{Kbuild, xxx.c, xxx.h, user/yyy.c}
```

- `README.md`：`# Lab 07/1　标题`；引用方块 `> **你会做出**：…`、`> **难度**：…`、`> **需要先会**：…`；
  目标（附最终效果的真实输出）→ 准备 → `## 第 1 步　…` … → 做完了？→ 想更进一步 → `回到：[第 07 章](../../README.md)`。
- 每一步都有四段：**做什么**、**为什么**、**动手**（写哪个函数、可能用到的 API、不直接给答案）、
  **你应该看到**（跑这一步的测试的真实输出）。需要时加一个 `<details><summary>提示</summary>`。
- 每一步做完都能单独测试：`./env/lab test ch07/1 3` 跑第 1 到 3 步。
- `starter/` 要能编译、能加载，用 `/* TODO(3): … */` 标出要写的地方，编号对应步骤。
- `test.sh` 在虚拟机的 busybox sh 里跑，第一个参数是最后一步的编号。每步印 `✓` 或 `✗`，失败时说明预期和实际；
  任何失败都以非 0 结束。测试不能靠运气（不能依赖睡多久）。
- **starter 必须失败，solution 必须全过。** solution 还要通过 `checkpatch.pl --no-tree --strict`（可忽略的写明原因）。
- 内核代码照内核风格：Tab 缩进，`pr_info`／`dev_info`，错误路径用 `goto` 反向清理，注释写英文。
- 要在主机上测试的 lab（编译内核、GDB）用 `host-test.sh` 代替 `test.sh`，可用变量 `ROOT WORK KBUILD LINUX IMAGE INITRD`。
- 需要 debug 内核（KASAN、lockdep、kmemleak）的 lab：在 lab 目录放一个文件 `config`，内容是 `debug`；README 的「准备」要写 `env/build-kernel.sh debug`。
- 需要特别硬件或更多 CPU 的 lab：在 lab 目录放 `vm.conf`（shell 语法），例如 `QEMU_ARGS='-device edu'`、`SMP=${SMP:-4}`、`KARGS='swiotlb=force'`（追加内核启动参数）；`env/lab shell` 和 `env/lab test` 都会用它。README 里写明这台虚拟机多了什么。

## 5. Project

```
projects/<name>/
  README.md              英文，给 GitHub 和面试官看；第一行 `# <name>: …`，有架构图，链接到每一步和 README.zh.md
  README.zh.md           简体，网站上的项目首页，写给学的人；第一行 `# <name>：…`
  images/  images/src/   图里有英文时做两份：`x.svg` 给 README.md，`x_zh.svg` 给中文页（同一个脚本生成）
  src/step00/            骨架：能编译、能加载
  src/stepNN/            做完第 NN 步的代码；第 NN 步从 src/step(NN-1) 开始
  tests/test.sh          参数 N：跑第 1 到 N 步；规则同 lab 的 test.sh
  docs/stepNN/README.md  简体教程；图放 docs/stepNN/images/（源文件在其中的 src/）
  vm.conf  config        可选，写法同 lab
```

- 步骤页：第一行 `# mynvme 第 1 步　标题`；引用方块 `> **你会做出**：…`；依次有 `## 背景`（含图）、`## 动手`、
  `## 测试`（写 `env/project test <name> N`）、`## 你应该看到` 四节（中间可以插别的节）。
- `./env/project build|shell|test|reset <name> [N] [--solution|--starter]`，读者的代码在 `my/`。
  第 N 步要发给读者的给定文件和 `TODO(N)` stub 放在 `src/startNN/`（`env/project start <name> N` 叠加到 `my/` 上，读者已有的
  同名 stub 文件不覆盖；`REMOVE` 列出要删的文件）。改读者已有文件的地方，在更早的代码里预先留 `TODO(N)` 注释。
- 每一步的起点必须测试失败（打印 `✗`，不是编译失败），所以 `tests/` 里的程序要能对着任何一步的代码编译。
- `vm.conf` 在构建目录 `$OUT` 建好之后才读，可以在里面建磁盘：
  `truncate -s 64M "$OUT/disk.img"; QEMU_ARGS="-drive file=$OUT/disk.img,if=none,id=d0,format=raw -device nvme,drive=d0,serial=lkd"`。
- `README.zh.md` 依次讲：做出什么、为什么值得做、架构图、10 步和各自的状态、怎么开始、测试查什么、局限。
  按中文读者重新写，不逐句翻译；两份 README 的事实和步骤状态保持一致。
- 收尾固定有：架构图、实测结果、面试问答、延伸题；英文简历条目（只写量到的数字）放在 `README.md`。

## 6. 关卡

交稿前 `tools/gate.sh ch11`（或 `ch11/1`、`mynvme 3`）必须通过。写的途中可加 `--static`（不开虚拟机，不能代替交稿检查）。
需要 `LKD_WORK`。它查结构和链接、checkpatch、图、网页宽度；lab 和 project 还要：起点失败、答案连过 3 次、
每个 `--solution N` 通过，内核模块再在 debug 内核上跑一次，日志里不能有 KASAN、lockdep、WARN。

- 故意触发这些报告的 lab：在 lab（或 project）目录放一个空文件 `expect-splats`。
- checkpatch 有理由忽略的项：在 lab（或 project 的 `src/`）目录放 `checkpatch.ignore`，每行「类型 原因」。
- 章节引用列在输出的 `refs.txt` 里，请人对照目录核对。图拼在 `figures.png` 里，一张张看过才算数。

## 全书目录（引用其他章节时以此为准）

00 全书地图｜01 搭实验室｜02 C 技巧、链表、哈希表、红黑树、git 与补丁｜03 ARM64 汇编｜04 异常、MMU、页表、TLB、线性映射｜05 Cache、伪共享、内存屏障｜06 内核模块与 Kbuild｜07 字符设备、proc/sysfs/debugfs｜08 等待：阻塞、poll、异步通知｜09 系统调用｜10 设备模型、设备树、platform 驱动｜11 MMIO、DMA、PCI 驱动｜12 物理内存与伙伴系统｜13 slab、kmalloc、vmalloc｜14 地址空间：VMA、mmap｜15 缺页与写时复制｜16 folio、LRU、回收、OOM｜17 内存诊断：KASAN、kmemleak、slub_debug、lockdep｜18 进程：fork、exec、信号、exit、上下文切换｜19 调度器、实时｜20 原子操作与自旋锁｜21 mutex、rwsem、RCU｜22 中断｜23 softirq、tasklet、workqueue、定时器｜24 printk、oops、ftrace｜25 perf 与 eBPF｜26 kdump 与 crash｜27 VFS、文件系统、块层｜28 网络｜29 容器与虚拟化

还没写的章节只写「第 NN 章」，不加链接。
