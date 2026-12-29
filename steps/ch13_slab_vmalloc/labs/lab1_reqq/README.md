# Lab 13/1　自己的 cache 与 mempool

> **你会做出**：字符设备 `/dev/reqq`，一个小消息队列。每条消息是一个从你自己的 slab cache 里拿的结构体；内存分配失败时，靠 mempool 仍能收消息。  
> **难度**：★★  
> **需要先会**：[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 13 章](../../README.md)

---

## 目标

`write` 放进一条消息（最多 128 字节），`read` 按先后顺序取走一条。做完之后：

```
✓ 第 1 步：自己的 cache：消息进出，只有 data 能拷给用户
    slabinfo: objsize 192, 21 objects per slab of 1 page(s)
✓ 第 2 步：构造函数：只在新 slab 上运行，归还时保持原状
    ctor: req_ctor+0x0/0x40 [reqq]
    1000 allocations, 42 constructor calls
✓ 第 3 步：卸载时一个对象都不落下
✓ 第 4 步：mempool：分配失败时照样能收消息
    cache allocations fail: 4 writes still work, the 5th gets EAGAIN
    a blocking 5th write waited for a read()
```

（构造函数的次数每次运行可能不同。）

---

## 准备

在仓库根目录：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch13/1 1     # fails for now
```

**你只改 `my/reqq.c`。** 起始代码给好了：设备注册、`read`/`write` 和队列、计数器、`/sys/class/misc/reqq/stats`、模块参数 `fail_alloc`。你要写的是这个结构体从哪来、回哪去：

```c
struct lkd_req {
	struct list_head node;	/* on reqq while queued */
	u32 len;		/* bytes used in data[] */
	char data[REQ_DATA];	/* the only part user space may touch */
};
```

---

## 第 1 步　自己的 cache

**做什么**：模块加载时建一个叫 `lkd_req` 的 cache，声明只有 `data` 能和用户态互相拷贝；`req_alloc()` 从里面拿，`req_free()` 还回去，卸载时销毁。

**为什么**：结构体比 `data` 多了几个字段，大小是 152。走 `kmalloc` 要占 192 字节的档，自己建 cache 按实际大小切。代价是要多说一句话：本书内核开着 `CONFIG_HARDENED_USERCOPY`，`copy_to_user`/`copy_from_user` 只许碰 slab 对象里声明过的**用户拷贝区**。`kmalloc` 来的对象整个都算，自己建的 cache 默认一个字节也不算。

**动手**：三处 `TODO(1)`。用 `kmem_cache_create()`、`kmem_cache_alloc()`、`kmem_cache_free()`、`kmem_cache_destroy()`。创建时传一个 `struct kmem_cache_args`，这一步只填 `useroffset` 和 `usersize`（`offsetof()`、`sizeof_field()`）。

**你应该看到**：

```
✓ 第 1 步：自己的 cache：消息进出，只有 data 能拷给用户
    slabinfo: objsize 152, 26 objects per slab of 1 page(s)
```

在 `env/lab shell ch13/1` 里可以自己看：`insmod reqq.ko; echo hi > /dev/reqq; ls /sys/kernel/slab/lkd_req/`。

**试一试漏掉拷贝区会怎样**：把 `usersize` 和 `useroffset` 那两行删掉，在 `env/lab shell ch13/1` 里执行 `insmod reqq.ko; echo hi > /dev/reqq`。第一次 `write` 就被拦下：

```
[    1.468736] usercopy: Kernel memory overwrite attempt detected to SLUB object 'lkd_req' (offset 20, size 3)!
...
[    1.472599] kernel BUG at mm/usercopy.c:102!
...
[    1.483440]  reqq_write+0xb0/0x2a8 [reqq]
...
Segmentation fault
```

`offset 20` 正是 `data` 在结构体里的位置。这是一次 `BUG()`：退出这台虚拟机（按 `Ctrl-A`，再按 `X`），把两行加回来。

---

## 第 2 步　构造函数

**做什么**：给 cache 加构造函数（初始化链表节点、`len = 0`，并给 `ctor_calls` 加一），并按缓存行对齐。

**为什么**：构造函数只在新 slab 切对象时跑。`read` 取消息时用的是 `list_del()`，节点里留下毒值。对象不复原就还回去，下一个使用者拿到的不是「构造好的」对象。起始代码里的 `check_fresh()` 会数这种对象。

**动手**：`TODO(2)`。在参数结构里加 `.ctor`，标志用 `SLAB_HWCACHE_ALIGN`。然后想清楚 `req_free()` 要先做什么。

**你应该看到**：

```
✓ 第 2 步：构造函数：只在新 slab 上运行，归还时保持原状
    ctor: req_ctor+0x0/0x40 [reqq]
    1000 allocations, 21 constructor calls
```

1000 次分配只构造了几十次。再看 `objsize`：从 152 变成 192。有 `ctor` 时空闲指针放到对象后面，再按缓存行补齐。

<details><summary>提示</summary>

失败信息 `... objects were not in the constructed state` 说明 `req_free()` 没有 `INIT_LIST_HEAD(&req->node)` 和清 `len`。

</details>

---

## 第 3 步　卸载时一个对象都不落下

**做什么**：队列里还有没读走的消息时 `rmmod`，也要干净。

**为什么**：这是模块最常见的泄漏。cache 里还有对象时销毁会失败，内核抱怨一大段，这个 cache 还留在系统里。

**动手**：`TODO(3)`：在 `reqq_exit()` 里先注销设备，再把队列清空，最后销毁 cache。顺序为什么不能反？

**你应该看到**：`✓ 第 3 步：卸载时一个对象都不落下`。忘了清队列时是：

```
✗ 第 3 步：卸载时一个对象都不落下
    kmem_cache_destroy: objects are still allocated (free the queue first)
[    3.509390] WARNING: CPU: 1 PID: 93 at mm/slub.c:1260 __slab_err+0x3c/0x50
...
```

---

## 第 4 步　mempool

**做什么**：在 cache 上面建一个保底 4 个对象的 mempool。`fail_alloc=1` 时模拟内存分配失败：此时非阻塞的 `write` 应当还能成功 4 次，第 5 次返回 `EAGAIN`；阻塞的 `write` 睡到有人 `read` 为止。

**为什么**：这就是「分配失败也要往前走」。用一个开关模拟失败，测试结果才是确定的。

**动手**：`TODO(4)`。写一个自己的分配函数（类型是 `mempool_alloc_t`：`void *fn(gfp_t gfp, void *pool_data)`）：`fail_alloc` 置位就返回 `NULL`，否则 `kmem_cache_alloc()`。然后 `mempool_create(4, 你的函数, mempool_free_slab, cache)`，`req_alloc`/`req_free` 改走 `mempool_alloc`/`mempool_free`。非阻塞用 `GFP_NOWAIT`，阻塞用 `GFP_KERNEL`。卸载时 pool 要在 cache 之前销毁。

想一想：起始代码的 `write` 调 `req_alloc()` 时手里没有任何锁。如果有，会发生什么？

**你应该看到**：

```
✓ 第 4 步：mempool：分配失败时照样能收消息
    cache allocations fail: 4 writes still work, the 5th gets EAGAIN
    a blocking 5th write waited for a read()
```

<details><summary>提示</summary>

失败信息里是 `got "100 none"`（100 次写全成功），说明你的分配函数没看 `fail_alloc`。`pool: expected 4 of 4` 说明有对象没经过 `mempool_free` 就还给了 cache。

</details>

---

## 做完了？

用调试内核（KASAN、lockdep）再跑一遍：先 `env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch13/1`。参考答案在 `solution/`。（KASAN 会把释放的对象扣住一阵，所以那里构造函数次数接近分配次数。）

## 想更进一步

- 在 `req_free()` 里故意越过 `data` 末尾多写 12 字节（`memset(req->data + REQ_DATA, 0x41, 12)`，前 4 个落在结构体的填充里），再 `KARGS='slab_debug=FZPU' env/lab shell ch13/1`，收发一条消息后看 `dmesg`：

  ```
  [Right Redzone overwritten] 0xffff0000027b95d8-0xffff0000027b95df @offset=1496. First byte 0x41 instead of 0xcc
  BUG lkd_req (Tainted: G           O       ): Object corrupt
  Allocated in req_pool_alloc+0x30/0x48 [reqq] age=4 cpu=0 pid=66
  ```

- 把池子的大小改成模块参数，想想多大才够。

回到：[第 13 章](../../README.md)
