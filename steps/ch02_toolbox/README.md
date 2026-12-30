# 第 02 章　内核开发者的工具箱：找代码、读方言、用零件、交补丁

> **这一章你会得到**：能在几千万行源码里定位一个函数和它的历史；看得懂内核用的 GNU C、`ERR_PTR` 和 `goto`；会用链表、哈希表、红黑树、kfifo；会用 `checkpatch.pl`、sparse、KUnit 检查代码，并做出一组合格的补丁。  
> **内核源码**：`include/linux/{container_of.h,err.h,list.h,hashtable.h,rbtree.h,kfifo.h}`、`lib/{rbtree.c,kfifo.c}`、`Documentation/process/{coding-style.rst,submitting-patches.rst}`  
> **Labs**：[Lab 02/1　一份数据，三个索引](labs/lab1_roster/README.md)、[Lab 02/2　自己写一个 kfifo](labs/lab2_myfifo/README.md)、[Lab 02/3　做一组补丁](labs/lab3_patches/README.md)

---

## 1. 为什么需要这套工具箱？

你在[第 01 章](../ch01_lab_setup/README.md)写出了第一个模块。现在想看看别人的驱动是怎么写的，打开一个文件，很快就撞上这样的代码：

```c
list_for_each_safe(pos, n, &head) {
	dev = container_of(pos, struct foo, node);
	if (IS_ERR(dev->clk))
		goto err_free;
}
```

四行里有四样课本上的 C 不教的东西：不是函数的「循环语句」，从指针反推结构体的宏，藏在指针里的错误码，故意的 `goto`。

还有规模。本书用的 6.18.71 源码树有 91287 个文件，其中 `.c` 和 `.h` 有 62201 个，约 3600 万行。没人读得完。会干活的人靠的是**快速找到要读的那几百行**，认得常见写法，改完能按规矩交出去。

本章就是这套工具。它不要求你懂任何子系统，写过 hello world 模块就够。

---

## 2. 类比：第一天进工地

![进内核这个工地，先认五样东西](images/ch02_yard.svg)

你第一天到一个盖了三十年、还在加盖的大工地。老师傅不会让你从一楼逐间看起，他给你五样东西。

| 工地上的东西 | 内核里的东西 | 解决什么问题 |
|---|---|---|
| 工地地图和档案柜 | `git grep`、cscope、clangd、`git log -S`、`git blame` | 东西在哪，为什么这样盖 |
| 行话手册 | GNU C 扩展、`ERR_PTR`、`goto` 清理 | 看懂别人写的话 |
| 标准零件架 | list、hlist、rbtree、kfifo | 不自己造钉子 |
| 验收员 | 编码风格、`checkpatch.pl`、sparse、`W=1`、KUnit | 交工前挑毛病 |
| 图纸寄送处 | `format-patch`、`get_maintainer.pl`、`send-email` | 改动怎么进主线 |

和工地不同的一点：这里没有监工替你兜底。代码跑在内核里，一个野指针就可能让整台机器停下。

---

## 3. 在几千万行里找东西

### 3.1 git grep：第一件工具

`git grep` 只搜 git 管理的文件，比 `grep -r` 快，也不会搜进编译产物。内核的写法很规整，几个小技巧命中率很高：

```bash
git grep -n 'struct file_operations {'      # 定义：类型名后面跟 {
git grep -n '^SYSCALL_DEFINE3(read,'        # 系统调用：搜宏，不是搜 sys_read
git grep -n -p 'kfifo_from_user' -- samples/kfifo/   # -p 顺便打印所在函数
```

内核的函数定义从行首写起，调用则有缩进，所以 `git grep -n '^int misc_register'` 只给出定义那一行（`drivers/char/misc.c`）。末尾加 `-- 目录` 限定范围，结果会少很多。

### 3.2 cscope 和 clangd：按「语义」找

grep 分不清定义、调用和注释。两个工具能分清：

- **cscope** 先建索引，之后能回答「谁定义了它」「谁调用了它」。内核 Makefile 自带 `make ARCH=arm64 cscope` 目标，给整棵树建索引（本环境约 2 分钟，索引占两个多 GB）；第 13 节用手工办法给几个目录建索引。
- **clangd** 是编辑器背后的语言服务器，支持跳转、补全、查引用。它需要知道每个文件是用什么参数编译的，这份清单叫 `compile_commands.json`。内核自带脚本，从编译过的目录生成它。

clangd 只认得**编译过的那套配置**：`#ifdef` 掉的代码、没选中的驱动，它看不见。查「所有架构里谁实现了它」还得靠 grep。

### 3.3 git log -S 和 git blame：问历史

代码只告诉你「是什么」，提交说明才告诉你「为什么」。

| 问题 | 命令 |
|---|---|
| 这几行最后是谁、哪个提交改的？ | `git blame -L 100,120 文件` |
| 这个标识符是哪个提交引入或删掉的？ | `git log -S'标识符' --oneline` |
| 一个函数的改动史 | `git log -L :函数名:文件` |
| 这个提交最早进了哪个版本？ | `git describe --contains 提交号` |

`-S` 找的是「让该字符串出现次数发生变化」的提交，不是说明里提到它的提交。

**注意**：第 01 章的 `env/build-kernel.sh` 用 `git clone --depth 1` 下载源码，只有一个提交，上面的历史命令在这棵树上问不出东西。要历史得另取完整仓库（`git fetch --unshallow`，数据量很大，本环境没做）。Lab 02/3 的小仓库里可以先练熟这些命令。

---

## 4. 内核的方言：GNU C

内核用 `-std=gnu11` 编译，大量使用 GCC 和 Clang 支持的扩展。下面这几个最常见。

**`typeof`**：取一个表达式的类型，宏里声明临时变量用。

**语句表达式** `({ ... })`：一段语句，最后一个表达式是整段的值。两者合起来，能写出参数只求值一次的宏：

```c
#define max_of(a, b) ({		\
	typeof(a) _a = (a);		\
	typeof(b) _b = (b);		\
	_a > _b ? _a : _b; })
```

朴素写法 `((a) > (b) ? (a) : (b))` 遇到 `max(i++, j)` 会让 `i` 加两次。

**`likely()` / `unlikely()`**：就是 `__builtin_expect`，告诉编译器哪条分支常走，让常走的代码排在一起。只用在热路径上、确实极偏的分支。

**`__attribute__`**：给编译器附加要求，内核都包成了宏：`__packed`（不留对齐空隙）、`__aligned(n)`、`__maybe_unused`、`__must_check`（返回值不许忽略）、`__init`（初始化完就回收这段代码）。还有只给检查工具看的 `__user`、`__iomem`、`__rcu`，见第 10 节。

**指定初始化（designated initializer）**：按名字填结构体，没写到的成员是 0。

```c
static const struct file_operations fops = {
	.owner = THIS_MODULE,
	.write = cmd_write,
};
```

**柔性数组（flexible array member）**：结构体最后放一个不写长度的数组，头和数据一次分配。6.18 里的例子（`include/asm-generic/tlb.h`）：

```c
struct mmu_table_batch {
#ifdef CONFIG_MMU_GATHER_RCU_TABLE_FREE
	struct rcu_head		rcu;
#endif
	unsigned int		nr;
	void			*tables[];
};
```

算分配大小用 `struct_size(batch, tables, n)`，不要手写 `sizeof(*batch) + n * sizeof(void *)`：前者在乘加溢出时会饱和到最大值，让分配失败，而不是分到一块过小的内存。新代码还常加 `__counted_by(nr)`，告诉编译器数组长度记在哪个成员里；编译器支持并打开相应检查时，运行时能查越界。

### 4.1 container_of

内核最重要的一个宏。`include/linux/container_of.h`：

```c
#define container_of(ptr, type, member) ({				\
	void *__mptr = (void *)(ptr);					\
	static_assert(__same_type(*(ptr), ((type *)0)->member) ||	\
		      __same_type(*(ptr), void),			\
		      "pointer type mismatch in container_of()");	\
	((type *)(__mptr - offsetof(type, member))); })
```

已知「某个成员的地址」，求「整个结构体的地址」。中间那段是编译期的类型检查，剩下的只是一次减法。

![container_of 的减法](images/ch02_container.svg)

手算一遍。链表给你的指针 `pos` 指向某个 `struct person` 的 `node` 成员，地址末四位是 `0x1018`。`node` 在结构体里偏移 24 = `0x18`。所以结构体开头在 `0x1018 - 0x18 = 0x1000`。

注意这个宏会丢掉 `const`。同一个头文件里有保留 `const` 的 `container_of_const()`，注释建议新代码用它。

---

## 5. 出错怎么办：ERR_PTR 和 goto

### 5.1 指针里装错误码

返回指针的函数失败时，只返回 `NULL` 就说不清原因。内核的办法：地址空间最顶上的 4095 个值永远不会是合法指针，拿来装负的错误码。

| 写法 | 含义 |
|---|---|
| `return ERR_PTR(-ENOMEM);` | 把 -12 变成指针 `0xfffffffffffffff4` |
| `IS_ERR(p)` | `p` 是否落在 `0xfffffffffffff001` 到最大值之间 |
| `PTR_ERR(p)` | 取回 -12 |
| `IS_ERR_OR_NULL(p)` | 错误指针或 `NULL` |

```c
struct task_struct *t = kthread_run(fn, NULL, "worker");

if (IS_ERR(t))
	return PTR_ERR(t);
```

最容易错的是混用两种约定。`kmalloc()` 失败返回 `NULL`，`kthread_run()` 返回错误指针。用错了检查方式，错误就漏过去了，之后在解引用时崩。**每个函数返回哪种，看它的注释或实现，不要猜。**

### 5.2 goto 清理

初始化要做好几步，第三步失败时得撤销前两步。内核的标准写法是按相反顺序排标签：

```c
	a = kmalloc(64, GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	ret = register_b();
	if (ret)
		goto err_free_a;
	ret = register_c();
	if (ret)
		goto err_unregister_b;
	return 0;

err_unregister_b:
	unregister_b();
err_free_a:
	kfree(a);
	return ret;
```

代码里的 `kmalloc()`、`kfree()` 是内核版的 `malloc()`、`free()`，`GFP_KERNEL` 表示「内存不够时允许睡眠等待」，细节见[第 13 章](../ch13_slab_vmalloc/README.md)。

标签名说**跳过去要做什么**，不要叫 `err1`、`err2`。加一步初始化，只需在链条中插一个标签。

一个真实例子，`drivers/char/misc.c` 的 `misc_register()`：

```c
	misc->this_device =
		device_create_with_groups(&misc_class, misc->parent, dev,
					  misc, misc->groups, "%s", misc->name);
	if (IS_ERR(misc->this_device)) {
		misc_minor_free(misc->minor);
		/* ... */
		err = PTR_ERR(misc->this_device);
		goto out;
	}
	/* ... */
	list_add(&misc->list, &misc_list);
 out:
	mutex_unlock(&misc_mtx);
	return err;
```

---

## 6. 侵入式链表

教科书的链表节点里放一个指向数据的指针。内核反过来：**节点嵌在数据里**。

```c
struct person {
	char name[16];
	struct list_head node;	/* prev and next, nothing else */
};
static LIST_HEAD(people);

list_add_tail(&p->node, &people);
list_for_each_entry(p, &people, node)
	pr_info("%s\n", p->name);
```

好处有三个：少一次分配；链表代码只认识 `struct list_head`，一份代码服务所有类型；一个对象里放几个节点，就能同时挂在几条链上。要回到数据，靠 `container_of`，`list_entry()` 就是它的别名。

链表是带表头的双向循环链表：空链表是表头指向自己，插入删除不用判空。

### 6.1 边走边删

`list_del()` 摘下节点后，会把它的 `next` 和 `prev` 改成毒值（`LIST_POISON1`、`LIST_POISON2`），让误用立刻出错。所以在普通遍历里删当前节点，下一步就沿着毒指针走了。要删就用 `_safe` 版本：

```c
#define list_for_each_entry_safe(pos, n, head, member)			\
	for (pos = list_first_entry(head, typeof(*pos), member),	\
		n = list_next_entry(pos, member);			\
	     !list_entry_is_head(pos, head, member); 			\
	     pos = n, n = list_next_entry(n, member))
```

它在进循环体**之前**就把下一个记进 `n`，所以删掉、释放 `pos` 都没关系。注意 safe 只防「自己删当前节点」，防不了别的 CPU 同时改链表。那要靠锁（[第 20 章](../ch20_spinlock/README.md)）或 RCU（[第 21 章](../ch21_mutex_rcu/README.md)）。

---

## 7. hlist 和哈希表

链表查找要从头走到尾。按名字查一万条记录，平均比较 5000 次。分到 1024 个桶里，平均只要比较 5 次左右。

每个桶是一条链。桶很多、大多为空，所以内核给桶用了更省的 `hlist`：表头只有一个指针 `first`，节点是 `next` 加一个 `pprev`。`pprev` 指向「指着我的那个指针」，不管它在表头还是前一个节点里，所以删除时不用区分自己是不是第一个。

`include/linux/hashtable.h` 在上面包了一层固定大小的表：

```c
static DEFINE_HASHTABLE(by_name, 6);		/* 2^6 = 64 buckets */

key = jhash(name, strlen(name), 0);		/* string to integer */
hash_add(by_name, &p->hnode, key);

hash_for_each_possible(by_name, p, hnode, key) {
	if (!strcmp(p->name, name))		/* same bucket, check the name */
		return p;
}
hash_del(&p->hnode);
```

两点要记住。`hash_for_each_possible` 给你的是**同一个桶里的所有东西**，必须自己再比一次。表的大小编译时定死；元素数量变化很大时用 `rhashtable`。

---

## 8. 红黑树

要按顺序遍历，或要找「第一个不小于 x 的」，哈希表帮不上。需要有序结构。**红黑树**是自平衡二叉搜索树：靠给节点染色和旋转，保证树高不超过 2·log₂(n+1)。1000 个节点，最多 20 层；不平衡的二叉树在按升序插入时会退化成 1000 层的链。

内核的 `rbtree` 只管平衡，**比较和查找由你写**：

```c
struct rb_node **link = &root->rb_node, *parent = NULL;

while (*link) {
	struct person *p = rb_entry(*link, struct person, rb);

	parent = *link;
	link = new->score < p->score ? &parent->rb_left : &parent->rb_right;
}
rb_link_node(&new->rb, parent, link);	/* hang it there */
rb_insert_color(&new->rb, root);	/* then rebalance */
```

忘了第二步，树照样能查，只是慢慢歪成一条链。删除用 `rb_erase()`，顺序遍历用 `rb_first()`、`rb_next()`。经常要取最小值时用 `rb_root_cached`，它缓存最左节点。调度器的 `tasks_timeline` 就是它（[第 19 章](../ch19_scheduler/README.md)）。

![一份数据，三个索引](images/ch02_indexes.svg)

三种结构可以同时索引同一批对象，Lab 02/1 做的就是这件事。

| 要做什么 | 用什么 | 查找代价 |
|---|---|---|
| 保持顺序、队列、遍历全部 | list | O(n) |
| 按键精确查找 | hashtable | 平均接近 O(1) |
| 按键排序、范围查找 | rbtree | O(log n) |

另有两种以整数为键的结构：**XArray** 在 6.18 里做页缓存（留在内存里的文件内容）的索引（`address_space` 的 `i_pages`，[第 27 章](../ch27_vfs_block/README.md)），**maple tree** 保存一个进程的全部 VMA（地址空间里一段段的区域；`mm_struct` 的 `mm_mt`，[第 14 章](../ch14_vma_mmap/README.md)）。

---

## 9. kfifo：环形缓冲区

一边生产、一边消费的字节流，用固定大小的环。内核现成的是 `kfifo`，[第 07 章](../ch07_chardev/README.md)的管道用过它。这里看它为什么这样设计。

![kfifo 的下标](images/ch02_ring.svg)

三个决定：

1. **大小是 2 的幂**。取槽位用 `in & mask`，不用除法。`kfifo_alloc()` 把大小向上取整，`kfifo_init()`（用你给的缓冲区）向下取整。
2. **下标只增不减**。`in`、`out` 是 `unsigned int`，一直加，回绕到 0 也没事：`in - out` 按无符号算仍是长度。空是 `in == out`，满是 `in - out == size`，不必为了区分两者浪费一格。
3. **单生产者、单消费者可以不加锁**。`in` 只有生产者写，`out` 只有消费者写。多个生产者时给生产者一侧加锁；消费者同理。

手算回绕：32 位下 `out = 0xfffffffe`，放进 5 个字节后 `in = 3`。`3 - 0xfffffffe` 按无符号 32 位算等于 5，长度没错。

### 9.1 为什么要有屏障

不加锁，意味着两个 CPU 直接通过内存交接。编译器和弱序 CPU（ARM64 就是）都可能调换访问顺序。生产者「写数据，再改 `in`」，如果消费者先看到新的 `in`、后看到数据，读到的就是旧内容。

成对的两个原语解决它：

| 一侧 | 写法 | 保证 |
|---|---|---|
| 发布自己的下标 | `smp_store_release(&f->in, v)` | 之前的读写都完成后，别人才看得到新值 |
| 读对方的下标 | `smp_load_acquire(&f->in)` | 读到它之后，后面的访问才开始 |

两个方向各配一对：`in` 保护「数据已经写好」，`out` 保护「这块空间已经读完、可以覆盖」。`Documentation/core-api/circular-buffers.rst` 讲环形缓冲区用的也是这两个原语（它的生产者用 `READ_ONCE()` 读对方下标，靠生产者之间的锁补上顺序）。

6.18 的 `include/linux/kfifo.h` 写得不一样：

```c
			)[__kfifo->in & __tmp->kfifo.mask] = \
				*(typeof(__tmp->type))&__val; \
			smp_wmb(); \
			__kfifo->in++; \
```

`kfifo_get` 那一侧读完数据后也是 `smp_wmb()`。它只约束写与写的顺序。按内存模型的写法推理，这不如上表严格；本章没有在任何硬件上复现出问题，不下「它有 bug」的结论。自己写新代码时用 acquire/release。屏障的道理和查错方法在[第 05 章](../ch05_cache_barriers/README.md)细讲。

---

## 10. 风格与自动检查

**编码风格**（`Documentation/process/coding-style.rst`）的要点：缩进用 8 列宽的 Tab；函数的左大括号另起一行，其他的跟在行尾；建议每行不超过 80 列（`checkpatch.pl` 默认到 100 列才报）；函数短、只做一件事；标识符小写加下划线；少用 `typedef`。改已有文件时，跟着文件原来的样子走。

风格不是洁癖：几千人改同一棵树，写法一致，评审才能只看逻辑。

| 工具 | 查什么 | 怎么跑 |
|---|---|---|
| `scripts/checkpatch.pl` | 风格和常见坏写法，可查文件或补丁 | `--strict -f 文件`；查补丁去掉 `-f` |
| `W=1` | 打开更多编译器警告 | `make ... W=1` |
| **sparse** | 类型标注：`__user` 指针被直接用、字节序混用、锁标注 | `make ... C=1`（只查重新编译的文件），`C=2` 全查 |
| **smatch** | 沿代码路径分析：漏查错误、解锁不配对 | `make ... C=1 CHECK="smatch -p=kernel"`（未在本环境验证） |
| **KUnit** | 在内核里跑单元测试 | `tools/testing/kunit/kunit.py run` |

这些工具只做静态或单元层面的检查。跑起来才出现的内存和锁错误，靠 KASAN、lockdep（[第 17 章](../ch17_memory_debug/README.md)）。

**KUnit** 的测试就是内核代码里的函数，用 `KUNIT_EXPECT_EQ(test, 实际, 期望)` 断言。`kunit.py` 默认编一个 UML 内核（把内核编成宿主机上的普通程序）来跑，不需要虚拟机。链表的测试在 `lib/tests/list-test.c`，读它也是学链表 API 的好办法。

---

## 11. 从提交到主线

内核不用网页上的合并请求，用**邮件**收补丁。

![补丁的路](images/ch02_flow.svg)

### 11.1 一个提交只做一件事

改动要拆成小的逻辑单元，每个提交单独能编译、能工作（`git bisect` 靠这一点）。提交说明的格式：

```
子系统: 组件: 一句话做了什么

为什么要改：现在有什么问题，改了之后怎样。用祈使语气，
每行不超过 75 列。

Signed-off-by: Your Name <you@example.com>
```

`Signed-off-by` 是**法律声明**：你有权按这个许可证提交（开发者来源证书，DCO）。`git commit -s` 自动加上。修某个提交引入的 bug 时加 `Fixes: 12 位提交号 ("原标题")`，方便回移到稳定版。子系统前缀的写法看 `git log --oneline 文件`，照着邻居写。

### 11.2 成系列、寄出去

```bash
git format-patch --cover-letter -o outgoing base..HEAD   # 一个提交一个文件
scripts/checkpatch.pl --strict outgoing/000[1-9]*.patch
scripts/get_maintainer.pl outgoing/000[1-9]*.patch       # 收件人
git send-email --dry-run --to=... outgoing/*.patch       # 演练，不发
```

`--cover-letter` 多生成一封 `0000`，说明整组补丁做什么。评审意见回来后，把修正**合进原提交**（不是在后面追加「修复评审意见」），用 `-v2` 重新生成，并写清和上一版的区别。

维护者把补丁收进自己的树，经 linux-next 和别人的改动一起测，在合并窗口发给 Linus。一次发版后约两周是合并窗口，之后的几轮 `-rc` 只收修复。

---

## 12. 版本差异

旧书和网上文章里常见的写法，读得懂即可，新代码用右边的：

| 旧写法 | 现在（6.18） |
|---|---|
| `printk(KERN_INFO ...)` | `pr_info(...)`，驱动里用 `dev_info(...)` |
| `hlist_for_each_entry(tpos, pos, head, member)` 四个参数 | 三个参数，游标就是数据指针（3.9 起） |
| 结尾数组写 `data[0]` 或 `data[1]` | 柔性数组 `data[]`，配 `struct_size()` |
| `container_of` 不查类型 | 带 `static_assert`；另有 `container_of_const()` |
| `strncpy()` | `strscpy()`，保证以 `\0` 结尾 |
| 手写 `rb_link_node` 查找循环 | 仍然常见；也可用 `rb_add()`、`rb_find()` 传比较函数 |
| 满是 `goto` 的清理 | `goto` 仍是主流；`linux/cleanup.h` 提供 `__free(kfree)`、`guard(mutex)`，离开作用域自动释放 |
| VMA 用红黑树加链表管理 | maple tree |

---

## 13. 跑起来

先按第 01 章设好 `LKD_WORK`。下面在内核源码目录 `$LKD_WORK/linux` 里执行。

**找定义**：

```
$ git grep -n 'struct file_operations {'
Documentation/filesystems/vfs.rst:1050:	struct file_operations {
include/linux/fs.h:2356:struct file_operations {
tools/testing/vma/vma_internal.h:352:struct file_operations {
$ git grep -n '^SYSCALL_DEFINE3(read,'
fs/read_write.c:724:SYSCALL_DEFINE3(read, unsigned int, fd, char __user *, buf, size_t, count)
$ git grep -n -p 'kfifo_from_user' -- samples/kfifo/bytestream-example.c
samples/kfifo/bytestream-example.c=113=static ssize_t fifo_write(struct file *file, const char __user *buf,
samples/kfifo/bytestream-example.c:122:	ret = kfifo_from_user(&test, buf, count, &copied);
```

**cscope**（`sudo apt-get install -y cscope`）。给四个目录建索引，在本环境约 2 秒；`-L -3` 是「谁调用它」，`-L -1` 是「定义在哪」：

```
$ find kernel mm include/linux lib -name '*.[ch]' > $LKD_WORK/cscope.files
$ cscope -b -q -k -i $LKD_WORK/cscope.files -f $LKD_WORK/cscope.out
$ cscope -d -f $LKD_WORK/cscope.out -L -1 __kfifo_alloc
lib/kfifo.c __kfifo_alloc 25 int __kfifo_alloc(struct __kfifo *fifo, unsigned int size,
$ cscope -d -f $LKD_WORK/cscope.out -L -3 __kfifo_alloc
include/linux/kfifo.h kfifo_alloc 367 __kfifo_alloc(__kfifo, size, sizeof(*__tmp->type), gfp_mask) : \
```

**给 clangd 的编译清单**：

```bash
python3 scripts/clang-tools/gen_compile_commands.py -d $LKD_WORK/build-base -o $LKD_WORK/compile_commands.json
```

本书的内核得到 1431 个条目。用 `clangd --compile-commands-dir=$LKD_WORK`，或把文件放到源码根目录（编辑器里的效果未在本环境验证）。

**sparse**。新建一个目录，`Kbuild` 写 `obj-m += spdemo.o`，`spdemo.c` 里故意把用户指针当内核指针用：

```c
// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/uaccess.h>

static int peek(const void __user *ubuf)
{
	return *(const int *)ubuf;
}

static int __init spdemo_init(void)
{
	return peek(NULL) ? -EINVAL : 0;
}
module_init(spdemo_init);
MODULE_DESCRIPTION("sparse demo");
MODULE_LICENSE("GPL");
```

```
$ make -C $LKD_WORK/build-base M=$PWD ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- C=2 modules
...
  CHECK   spdemo.c
spdemo.c:7:18: warning: cast removes address space '__user' of expression
...
```

编译器一声不吭，sparse 指出了问题。正确做法是 `copy_from_user()`（[第 07 章](../ch07_chardev/README.md)）。这个模块不要加载。

**KUnit**。跑名字以 `list` 开头的测试集。要先去掉交叉编译变量：

```
$ env -u ARCH -u CROSS_COMPILE ./tools/testing/kunit/kunit.py run --jobs=2 --build_dir=$LKD_WORK/kunit 'list*'
...
============== list-kunit-test (39 subtests) ===============
================= [PASSED] list-kunit-test =================
================== list_sort (1 subtest) ===================
==================== [PASSED] list_sort ====================
============================================================
Testing complete. Ran 40 tests: passed: 40
```

（逐条的 `[PASSED]` 行和时间戳略去。首次要编一个 UML 内核，本环境用 2 个任务编了约 3.5 分钟。）

---

## 14. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `if (!t)` 检查 `kthread_run()` 的返回值 | 失败时拿到错误指针，检查通过，随后崩溃 | `IS_ERR(t)` / `PTR_ERR(t)` |
| `list_for_each_entry` 里 `list_del` 加 `kfree` | 顺着毒指针或已释放内存走 | `list_for_each_entry_safe` |
| 对象还挂在链表或哈希表上就 `kfree` | 下一个遍历的人访问已释放内存 | 先从**每个**索引摘下，再释放 |
| `rb_link_node` 后忘了 `rb_insert_color` | 树不平衡，越用越慢 | 两个总是一起调用 |
| `hash_for_each_possible` 里不比较键 | 返回同桶的别人 | 命中后再比一次 |
| kfifo 两个写者不加锁 | 数据互相覆盖，下标错乱 | 写者一侧加锁 |
| 一个提交里又改逻辑又调格式 | 评审看不出改了什么，被打回 | 拆成两个提交 |

---

## 15. Labs

| Lab | 做什么 | 练到什么 |
|---|---|---|
| [02/1　一份数据，三个索引](labs/lab1_roster/README.md) | 模块里用链表、哈希表、红黑树索引同一批记录 | `container_of`、安全删除 |
| [02/2　自己写一个 kfifo](labs/lab2_myfifo/README.md) | 单生产者单消费者字节环，和内核版对照 | 回绕、acquire/release |
| [02/3　做一组补丁](labs/lab3_patches/README.md) | 三个提交、v1、评审、v2、收件人、演练 | 补丁流程 |

<!-- labs -->

---

## 16. 面试常见问题

<details><summary>container_of 是怎么工作的？</summary>

它用 `offsetof` 得到成员在结构体里的字节偏移，再从成员指针里减去这个偏移，得到结构体起始地址。偏移在编译期确定，运行时只有一次减法。6.18 的版本还用 `static_assert` 检查指针类型和成员类型一致。前提是指针确实指向那种结构体的那个成员，否则结果是一个无意义的地址，运行时没有任何检查。

</details>

<details><summary>内核链表为什么把节点嵌进数据，而不是让节点指向数据？</summary>

节点嵌进去后，一个对象只需分配一次，遍历时少一次指针跳转。链表操作只处理 `struct list_head`，不需要知道数据类型。一个对象里放多个节点，就能同时属于多个链表或索引。代价是对象能同时在几条链上是静态决定的。

</details>

<details><summary>什么时候选哈希表，什么时候选红黑树？</summary>

只按键做精确查找，用哈希表，平均接近常数时间。需要有序遍历、找最小值或范围查询，用红黑树，对数时间。哈希表桶数固定时，元素远多于桶数会退化；红黑树的最坏情况有保证。

</details>

<details><summary>ERR_PTR 为什么不会和正常指针混淆？</summary>

它只用地址空间最高的 4095 个值，内核不会在那里放对象。`IS_ERR` 就是判断指针是否落在这个区间。错误码都小于 4096，所以装得下。注意 `NULL` 不在这个区间，需要时用 `IS_ERR_OR_NULL`。

</details>

<details><summary>无锁的单生产者单消费者环需要哪些屏障？</summary>

生产者写完数据后用 release 写 `in`，消费者用 acquire 读 `in` 后再读数据，保证看到的数据是完整的。反方向，消费者读完后用 release 写 `out`，生产者用 acquire 读 `out` 后再覆盖，保证不覆盖还没读完的格子。各自读自己的下标不需要屏障。

</details>

<details><summary>评审者让你改第一个补丁，你怎么做？</summary>

在本地用 `git commit --fixup` 加 `git rebase -i --autosquash` 把修改合进第一个提交，需要时更新提交说明。检查每个提交仍能编译，再 `format-patch -v2`，在 cover letter 里写明相对 v1 改了什么。回信逐条回应意见。不要在系列末尾追加一个「修评审意见」的补丁。

</details>

---

## 17. 练习

1. `struct s { u32 a; struct list_head l; }`，arm64 上拿到 `&x.l == 0x...2040`，`x` 在哪？
2. `size = 16` 的 kfifo，`in = 2`，`out = 0xfffffff6`。里面有几个元素？还能放几个？下一个写入的槽位是几号？
3. 下面的代码有什么问题？

   ```c
   hash_for_each(table, bkt, p, hnode) {
           hash_del(&p->hnode);
           kfree(p);
   }
   ```

<details><summary>答案</summary>

1. `a` 占 4 字节，链表节点按 8 字节对齐，偏移是 8。`x` 在 `0x...2038`。
2. `2 - 0xfffffff6` 按无符号 32 位是 12。还能放 4 个。下一个槽位是 `2 & 15 = 2`。
3. 循环靠 `p` 找下一个，而 `p` 已经释放。要用 `hash_for_each_safe(table, bkt, tmp, p, hnode)`，`tmp` 是 `struct hlist_node *`。

</details>

---

## 本章小结

- 找代码先用 `git grep` 加路径限定；cscope、clangd 按语义找；历史问 `git log -S` 和 `git blame`，浅克隆里问不到。
- 内核是 GNU C：`typeof`、语句表达式、属性、指定初始化、柔性数组。
- `container_of` 是一次减法，让链表、树、哈希表的节点可以嵌在数据里。
- 错误走 `ERR_PTR` 或负返回值，清理用 `goto` 按相反顺序撤销。
- 要顺序用 list，要精确查找用 hashtable，要排序用 rbtree；删对象前从每个索引摘下。
- kfifo：2 的幂、下标自由增长、单对单免锁，但两端要用 acquire/release 交接。
- 交出去之前跑 `checkpatch.pl`、`W=1`、sparse；补丁小而独立，说明写「为什么」。

上一章：[第 01 章](../ch01_lab_setup/README.md)　｜　下一章：[第 03 章](../ch03_arm64_asm/README.md)
