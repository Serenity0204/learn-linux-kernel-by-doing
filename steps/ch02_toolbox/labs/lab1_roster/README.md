# Lab 02/1　一份数据，三个索引

> **你会做出**：一个模块 `roster`：记录（名字、分数）只存一份，同时能按加入顺序列出、按名字查找、按分数排名。  
> **难度**：★★  
> **需要先会**：[第 01 章](../../../ch01_lab_setup/README.md) 的第一个模块、[第 02 章](../../README.md) 第 4、6—8 节

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：链表：按插入顺序列出，卸载时全部释放
✓ 第 2 步：哈希表：按名字查找和删除
✓ 第 3 步：红黑树：按分数排名
✓ 第 4 步：边遍历边删除
```

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch02/1 1     # fails for now
```

**你只改 `my/index.c`。** 其余文件是给定的：

| 文件 | 内容 |
|---|---|
| `roster.h` | `struct person`（嵌着 `node`、`hnode`、`rb` 三个成员）、`struct roster`、函数原型 |
| `main.c` | debugfs 文件、加锁、`person_alloc()` / `person_free()` |
| `check.c` | 检查三个索引内部是否一致 |

debugfs 是内核专门用来暴露调试文件的地方（[第 07 章](../../../ch07_chardev/README.md)），这里当它是给定的：往 `/sys/kernel/debug/roster/cmd` 写命令就会调到你的函数。想手动玩，用 `env/lab shell ch02/1`：

```
# insmod roster.ko; cd /sys/kernel/debug/roster
# echo "add bob 70" > cmd; echo "add alice 90" > cmd
# cat list
bob 70
alice 90
```

所有调用都在一把锁下，本 lab 不用考虑并发。

---

## 第 1 步　链表

**做什么**：`roster_add` 分配记录并接到链表尾；`roster_show_list` 按顺序打印；`roster_destroy` 释放全部。

**为什么**：嵌入式节点和 `container_of` 是后面一切的基础。

**动手**：三个 `TODO(1)`。打印时**先不用** `list_for_each_entry`，用 `list_for_each` 拿到 `struct list_head *`，再自己写 `container_of`，体会一下第 4.1 节那次减法。释放时边走边删，该用哪个遍历宏？分配和释放必须用给定的 `person_alloc()`、`person_free()`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：链表：按插入顺序列出，卸载时全部释放
sh: write error: Operation not supported
    add bob 70 failed
```

改对后是 `✓ 第 1 步：链表：按插入顺序列出，卸载时全部释放`。卸载时 `main.c` 会打印还有几条记录没释放，测试要求是 0。

---

## 第 2 步　哈希表

**做什么**：`add` 拒绝重名（返回 `-EEXIST`）并放进哈希表；`roster_find` 查哈希表；`roster_del` 从链表和哈希表里摘掉并释放。

**为什么**：按名字查找不该扫整条链表。

**动手**：`TODO(2)`。键用给定的 `name_hash(name)`，它把字符串变成整数。用 `hash_add`、`hash_for_each_possible`、`hash_del`。同一个桶里可能有别的名字。

**你应该看到**：`✓ 第 2 步：哈希表：按名字查找和删除`。`roster_find` 还没写时是：

```
✗ 第 2 步：哈希表：按名字查找和删除
    cat find: expected 'bob 70', got 'bob not found'
```

检查程序会暂时把链表和树藏起来再调 `roster_find()`，所以扫链表过不了：

```
    check2: roster_find(bob) needs more than the hash table
```

<details><summary>提示</summary>

`hash_for_each_possible(r->by_name, p, hnode, key)` 的第三个参数是 `struct person` 里 `hlist_node` 成员的名字。循环里还要 `strcmp`。

</details>

---

## 第 3 步　红黑树

**做什么**：记录按（分数从低到高，同分按名字）插入红黑树；`roster_show_rank` 中序遍历打印；删除时也从树上摘下。

**为什么**：哈希表没有顺序。

**动手**：`TODO(3)`，三处。插入要自己写查找循环，然后 `rb_link_node()` 加 `rb_insert_color()`。遍历用 `rb_first()`、`rb_next()`、`rb_entry()`。删除用 `rb_erase()`。

**你应该看到**：`✓ 第 3 步：红黑树：按分数排名`。检查程序会按升序插入 1000 条，再查颜色规则。漏了 `rb_insert_color` 时是：

```
✗ 第 3 步：红黑树：按分数排名
    check3: tree: two red nodes in a row, or a red root (not rebalanced?)
```

漏了 `rb_erase` 会更难看：树上留着指向已释放记录的节点，下次 `cat rank` 直接崩。

---

## 第 4 步　边遍历边删除

**做什么**：`purge N` 删掉所有分数小于 N 的记录，返回删了几条。

**为什么**：「一边走一边删」是内核代码里常见的释放后使用（use-after-free）来源。

**动手**：`TODO(4)`。每条要删的记录从**三个**索引摘下再释放。想一想：把第 2、3 步的删除代码提成一个小函数，`del`、`purge`、`destroy` 都能用。

`person_free()` 在 `kfree` 前先把整块内存填成 `0x6b`。这样「释放后还去读」不再靠运气出错，而是当场崩。

**先做一个实验**：用不带 `_safe` 的 `list_for_each_entry` 写一次，然后跑测试：

```
✗ 第 4 步：边遍历边删除
Segmentation fault
    the kernel crashed in purge: what did the loop read after person_free()?
✗ the kernel log has a warning or an oops, see dmesg
```

崩掉的是执行 `echo` 的那个进程。它手里还拿着模块的锁，所以这台虚拟机里的 roster 不能再用了，重开一台。

**你应该看到**（改用 `_safe` 版本后）：`✓ 第 4 步：边遍历边删除`

---

## 做完了？

用调试内核（KASAN、lockdep、kmemleak 等）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch02/1`。参考答案在 `solution/`。

## 想更进一步

- 把 `roster_show_rank` 改成只打印某个分数区间：先在树上找到第一个不小于下界的节点，再用 `rb_next()`。
- 插入改用 `rb_add()`，只写一个比较函数。
- 把 `DEFINE` 的桶数改成 2，感受一下查找变慢；再看看 `rhashtable` 的接口。

回到：[第 02 章](../../README.md)
