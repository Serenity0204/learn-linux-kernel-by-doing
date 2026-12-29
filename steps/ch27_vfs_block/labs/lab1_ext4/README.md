# Lab 27/1　自己读一个 ext4 镜像

> **你会做出**：`ext4cat`，一个不挂载、不用任何库，只靠 `pread` 读出 ext4 镜像里文件的用户程序。  
> **难度**：★★  
> **需要先会**：C 的结构体和指针；[第 27 章](../../README.md)第 3、9 节

---

## 目标

```
$ ./ext4cat small.img ls /docs
12 .
2 ..
13 deep
16 numbers.txt
$ ./ext4cat small.img cat /docs/deep/er/bottom.txt
bottom
```

---

## 准备

这个 lab 不开虚拟机，程序在你的电脑上编译运行。需要 `e2fsprogs`（`mke2fs`、`debugfs`、`dumpe2fs`、`e2fsck`），Ubuntu 一般自带。在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch27/1 1     # fails for now
```

测试会现做两个镜像：`small.img`（块大小 1 KiB）和 `big.img`（4 KiB），里面有深目录、3000 个文件的大目录、500 段数据夹着空洞的稀疏文件、预分配但没写过的空间。结果和 `debugfs` 逐字节比较。跑过一次测试后，镜像就在 `$LKD_WORK/labs/base/ch27-1-my/`，可以进去手动试。

**你只改 `my/ext4cat.c`。** `ext4fmt.h` 已经写好了盘上结构（对照 `fs/ext4/ext4.h`）。命令行解析、`disk_read()`、`read_block()` 和打印函数也给了。盘上的数字都是小端，这个 lab 假设你的电脑也是小端（x86、ARM 都是）。

---

## 第 1 步　超级块与块组描述符

**做什么**：在 `open_fs()` 里读超级块、检查 magic、算出 `block_size`、`inode_size`、`desc_size`、`groups`；写 `inode_table(组号)`。

**为什么**：盘上所有位置都从这几个数推出来。

**动手**：`TODO(1)`。超级块从镜像第 1024 字节开始。块大小是 `1024 << s_log_block_size`。组描述符表在超级块所在块的下一块；`s_first_data_block` 在 1 KiB 块时是 1，别写死。开了 `64bit` 特性时描述符是 `s_desc_size` 字节，inode 表块号还有高 32 位。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：超级块与块组描述符
ext4cat: TODO(1): the superblock is not read yet
```

改对后是 `✓ 第 1 步：超级块与块组描述符`。手动看：

```
$ ./ext4cat small.img info | head -8
block size: 1024
inode size: 256
inodes: 16384
blocks: 65536
inodes per group: 2048
groups: 8
group 0: inode table at 275
group 1: inode table at 787
```

对照 `dumpe2fs small.img | grep 'Inode table'`。

---

## 第 2 步　按编号读 inode

**做什么**：写 `read_inode()`。

**为什么**：ext4 里没有按名字找文件这回事，一切从 inode 号开始。

**动手**：`TODO(2)`。inode 从 1 编号。步长是 `inode_size`（通常 256），而 `struct ext4_inode` 只有前 128 字节，两者别混。

**你应该看到**：`✓ 第 2 步：按编号读 inode`。手动：`./ext4cat small.img stat 2` 是根目录。

<details><summary>提示</summary>

先算组和组内号（各要先减 1），再用第 1 步的 `inode_table()`。字节偏移用 `uint64_t`，否则大镜像会溢出。

</details>

---

## 第 3 步　沿 extent 树读内容

**做什么**：写遍历 extent 树的函数和 `read_file()`。

**为什么**：这是「文件内偏移 → 盘上块号」的翻译，内核里由 `ext4_map_blocks()` 做。

**动手**：`TODO(3)`。树根就在 `inode->i_block`：一个 `ext4_extent_header`，后面跟 `eh_entries` 项。`eh_depth > 0` 时是 `ext4_extent_idx`，读出子节点递归下去；等于 0 时是 `ext4_extent`。注意三件事：空洞没有任何项覆盖；`ee_len > 32768` 是「已分配、未写」，读出来也是零；最后一个 extent 可能超出文件大小。

**你应该看到**：`✓ 第 3 步：沿 extent 树读文件内容`。用 `debugfs -R "ex sparse" small.img | head` 能看到那个稀疏文件的树长什么样。

<details><summary>提示</summary>

先 `calloc` 出整个文件大小的缓冲区，每个 extent 只往 `ee_block * block_size` 处读。这样空洞和未写区域什么都不用做。

</details>

---

## 第 4 步　目录与路径

**做什么**：遍历目录项；实现 `resolve()` 和 `ls`。

**为什么**：路径查找就是「在目录里找名字，拿到 inode 号」反复做。

**动手**：`TODO(4)`。目录内容用第 3 步的 `read_file()` 读出来，是一串 `struct ext4_dirent`，靠 `rec_len` 跳到下一项。`inode == 0` 的项是空位。`name` 不以 `\0` 结尾，长度在 `name_len`。输出格式是每行 `inode号 名字`。找不到要以非 0 退出。

**你应该看到**：

```
✓ 第 1 步：超级块与块组描述符
✓ 第 2 步：按编号读 inode
✓ 第 3 步：沿 extent 树读文件内容
✓ 第 4 步：目录与路径查找
```

大目录带 htree 索引，为什么从头线性扫也对？索引节点被伪装成 `inode == 0` 的目录项，扫的时候自然跳过。

---

## 做完了？

`diff -u ../solution/ext4cat.c ext4cat.c`（在 `my/` 里）。想一想：这个程序对坏掉的镜像够不够小心？它不校验 metadata checksum，`eh_entries` 也没有检查上限。内核面对不可信的盘必须查。

## 想更进一步

- 支持符号链接：短于 60 字节的目标直接放在 `i_block` 里。
- 用自己的 Linux 分区镜像试一试（只读打开）。
- 按需读，而不是整个文件放进内存。

回到：[第 27 章](../../README.md)
