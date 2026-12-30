# 第 06 章　内核模块与 Kbuild：把代码装进正在运行的内核

> **这一章你会得到**：会用 Kbuild 编译树外模块；说得清 `insmod` 在内核里做了哪些事；会用模块参数、导出符号和引用计数；看到 `invalid module format`、`Unknown symbol`、`Key was rejected` 知道去哪里找原因。  
> **内核源码**：`kernel/module/{main.c,version.c,signing.c}`、`include/linux/{module.h,moduleparam.h,export.h}`、`scripts/mod/modpost.c`  
> **Labs**：[Lab 06/1　参数、多文件、导出符号](labs/lab1_stats/README.md)、[Lab 06/2　模块签名与版本不符](labs/lab2_signature/README.md)

---

## 1. 为什么需要模块？

内核是一个程序。最直接的做法是把所有驱动都编进这个程序里。那样的话，改一行驱动代码就要重新链接内核、重启机器；发行版要支持几千种硬件，内核会大得装不下；而你的板子上只插着其中十来种。

**内核模块（loadable kernel module）** 解决这个问题：一段编译好的内核代码放在磁盘上（`.ko` 文件），需要时装进正在运行的内核，不需要时卸掉。写驱动的人几乎天天和它打交道。

装进去之后，模块和内核本体没有区别：同样的特权级、同一个地址空间、同样能改任何内存。它不是插件沙盒。模块里的空指针一样是内核 oops（内核打印的出错报告，[第 24 章](../ch24_oops_ftrace/README.md)细讲怎么读）。

学它要回答三个问题，这一章按顺序回答：

1. 一个 `.ko` 里面是什么，怎么编出来？
2. 内核凭什么敢执行一个外来文件？装载时查些什么？
3. 装进去以后，别的模块怎么用它，什么时候能安全地卸掉？

---

## 2. 类比：商场里的快闪店

![商场里的快闪店](images/ch06_shop.svg)

商场（内核）里有固定店铺，也允许快闪店临时进场。快闪店在仓库里先打包好；进场要过审核；按清单接上商场的水电；开业当天办一次开业仪式，仪式用的东西办完就撤；店里有客人时，不许拆。

| 商场里的东西 | 内核里的东西 |
|---|---|
| 打包好的摊位 | `.ko` 文件 |
| 进场审核 | 签名、vermagic、CRC、重名检查 |
| 总服务台的登记簿 | 导出符号表 |
| 按清单接水电 | 符号解析和重定位 |
| 开业仪式，办完撤掉 | `init` 函数，`.init` 段随后释放 |
| 撤场 | `exit` 函数，`rmmod` |
| 店里的客人数 | 引用计数 |
| 「本店使用了某某的专柜」 | 模块依赖 |

和真商场不同：这里的快闪店没有隔墙。它起火，整栋楼一起停业。

---

## 3. 写出一个 .ko：Kbuild

模块不能用普通的 `gcc hello.c` 编译。它要和目标内核用同样的编译选项、同样的头文件、同样的配置，否则结构体的布局可能不一样。所以模块是借内核自己的构建系统 **Kbuild** 来编的。

你只需要写一个叫 `Kbuild`（或 `Makefile`）的小文件，说明要什么：

```make
obj-m += lkdstat.o lkduser.o
lkdstat-y := lkdstat_main.o lkdstat_table.o
```

- `obj-m`：要编成模块的目标。[第 01 章](../ch01_lab_setup/README.md)见过的 `obj-$(CONFIG_X)`，当值为 `m` 时就落到这里。
- `名字-y`：一个模块由多个源文件组成时，列出各个目标文件。这时**不能**再有一个同名的 `lkdstat.c`。

然后在任意目录执行：

```bash
make -C <内核编译目录> M=<你的目录> ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
```

`-C` 让 make 进到内核编译目录，用那里的 `.config` 和规则；`M=` 告诉它去编你那个目录。这叫**树外编译（out-of-tree build）**。在发行版上，内核编译目录通常是 `/lib/modules/$(uname -r)/build`，由 `linux-headers` 包提供。

![Kbuild 的流程](images/ch06_kbuild.svg)

中间的 **modpost** 值得认识。它扫描所有目标文件里「用到了但没定义」的符号，对照内核的 `Module.symvers`（每行一个导出符号：CRC、名字、来自谁、是否仅限 GPL、名字空间），然后生成一个 `模块名.mod.c`。很多错误在编译期就被它挡下，例如：

```
ERROR: modpost: GPL-incompatible module lkduser.ko uses GPL-only symbol 'lkd_source_register'
ERROR: modpost: module lkduser uses symbol lkd_source_register from namespace LKD_STATS, but does not import it.
```

编好的 `.ko` 里除了代码和数据，还有一节 `.modinfo`，是给内核和工具看的说明书。在电脑上用 `modinfo` 读它：

```
filename:       /tmp/ch06/whereami.ko
description:    Chapter 06: where a module lives
license:        GPL
depends:        
name:           whereami
vermagic:       6.18.71 SMP preempt mod_unload aarch64
parm:           times:how often to say hello (uint)
```

`.ko` 是一个 **ELF 可重定位文件**，和普通的 `.o` 是同一种东西：里面的地址还没定。定地址这一步，由内核在装载时完成。

---

## 4. insmod 到底做了什么

`insmod` 本身很小。它打开文件，调用系统调用 `finit_module()`（或者把内容读进内存后调用 `init_module()`），剩下的全在内核里。调用者需要 `CAP_SYS_MODULE` 权限，普通用户不行。

内核里的主角是 `kernel/module/main.c` 的 `load_module()`：

```c
static int load_module(struct load_info *info, const char __user *uargs,
		       int flags)
{
	/* ... */
	err = module_sig_check(info, flags);		/* signature first */
	/* ... */
	err = elf_validity_cache_copy(info, flags);	/* is it a sane ELF? */
	/* ... */
	err = early_mod_check(info, flags);		/* blacklist, CRC, vermagic */
	/* ... */
	mod = layout_and_allocate(info, flags);		/* memory for sections */
	/* ... */
	err = simplify_symbols(mod, info);		/* find every symbol */
	/* ... */
	err = apply_relocations(mod, info);		/* patch the addresses */
	/* ... */
	after_dashes = parse_args(mod->name, mod->args, mod->kp, mod->num_kp,
				  -32768, 32767, mod,
				  unknown_module_param_cb);
	/* ... */
	return do_init_module(mod);			/* call init() */
}
```

每一步都可能失败，而且失败的样子不一样。下图是排错时最有用的一张表：

![装载的关卡](images/ch06_load.svg)

顺序是有道理的：签名最先查，因为它只需要文件的字节，越早拒绝，恶意文件能碰到的代码越少。参数在 `init` 之前解析，所以参数的回调函数运行时，模块还没有初始化。

`init` 返回负的错误码，装载就整个撤销，`insmod` 收到这个错误码。返回正数只会得到一个警告，模块照样装上。约定很简单：成功返回 0，失败返回 `-Exxx`。

---

## 5. 在内存里：节、重定位、被扔掉的 init

`.ko` 里的内容按**节（section）** 存放。内核按权限把节分组，每组单独占若干整页：代码只读可执行，只读数据不可写，可写数据不可执行。这样，一个写飞的指针改不掉代码。

![模块在内存里](images/ch06_memory.svg)

标了 `__init` 的函数和 `__initdata` 的数据放在单独的 `.init.*` 节。`init` 返回后它们再也用不到，内核把这些页还回去。demo 里可以看到：装载后 `/proc/kallsyms` 里查不到 `whereami_init` 了。所以从 `init` 之外调用 `__init` 函数会跳进已经释放的内存；modpost 看到这种引用会报 section mismatch。

`__exit` 的函数在模块里会保留（卸载时要用）；编进内核的代码永远不会卸载，它的 `__exit` 部分就直接丢掉了。

### 5.1 重定位，手算一次

编译时谁也不知道 `_printk` 在哪里，所以目标文件里的调用是一条偏移为 0 的指令，旁边记一条**重定位项**：

```
  38:	94000000 	bl	0 <_printk>
			38: R_AARCH64_CALL26	_printk
```

ARM64 的 `bl` 指令（[第 03 章](../ch03_arm64_asm/README.md)）高 6 位是操作码，低 26 位是「跳多少条指令」。内核装载时算出真实距离填进去。demo 里同一条指令在内存中变成了 `0x95ca2c38`：

- 低 26 位是 `0x1ca2c38`，最高位（bit 25）是 0，所以是正数。
- 指令固定 4 字节，跳转距离是 `0x1ca2c38 × 4 = 0x728b0e0` 字节。
- 这条指令在 `0xffff800078e10038`。加起来：`0xffff800078e10038 + 0x728b0e0 = 0xffff80008009b118`，正是 `_printk`。

26 位有符号数乘 4，`bl` 最远跳 ±128 MiB。内核优先把模块放在离内核镜像足够近的区域。放不下时放远一些（2 GiB 范围内），这时 `bl` 先跳到模块自带的跳板（PLT），由跳板用完整地址跳过去。

---

## 6. 模块参数

同一个模块，装载时可以给不同的设置：

```c
static unsigned int times = 1;
module_param(times, uint, 0644);
MODULE_PARM_DESC(times, "how often to say hello");
```

```bash
insmod whereami.ko times=2
cat /sys/module/whereami/parameters/times
```

每个参数会变成 sysfs 里的一个文件。sysfs 是挂在 `/sys` 下的一组虚拟文件，内核用它把自己的对象和设置摆给用户态看（[第 07 章](../ch07_chardev/README.md)细讲）。`module_param()` 的第三个参数就是这个文件的权限。`0444` 只读；`0644` 表示 root 运行时可以改；`0` 表示不在 sysfs 里出现。可写意味着你的代码**随时**可能看到新值，读它时要想清楚。

其他常用形式：

| 写法 | 用途 |
|---|---|
| `module_param(name, charp, 0444)` | 字符串 |
| `module_param_array(values, int, &n, 0444)` | `values=1,2,3`，个数写进 `n` |
| `module_param_cb(x, &ops, &x, 0644)` | 自己提供 `.set`／`.get`，用来做范围检查或触发动作 |

两件容易想错的事：

- **写错参数名不会失败。** `insmod whereami.ko speed=9` 成功返回，日志里只有一行 `unknown parameter 'speed' ignored`。
- **`.set` 可能在 `init` 之前运行**（装载时给了这个参数就会），里面不能用还没初始化的东西。

---

## 7. 导出符号与依赖

模块之间默认互相看不见。想让别的模块调用你的函数，要**导出**它：

| 宏（`include/linux/export.h`） | 谁能用 |
|---|---|
| `EXPORT_SYMBOL(f)` | 任何模块 |
| `EXPORT_SYMBOL_GPL(f)` | 只有声明了 GPL 兼容许可证的模块 |
| `EXPORT_SYMBOL_NS(f, "NS")` | 还要写 `MODULE_IMPORT_NS("NS")` |
| `EXPORT_SYMBOL_NS_GPL(f, "NS")` | 两个条件都要 |

`MODULE_LICENSE()` 因此不只是一句声明。`"GPL"`、`"GPL v2"`、`"Dual BSD/GPL"`、`"Dual MIT/GPL"` 等几个字符串算 GPL 兼容（`include/linux/license.h`），其他的一律按专有处理：用不了 `_GPL` 符号，装载还会给内核打上标记（第 10 节）。内核里大量接口只以 `_GPL` 形式导出。

**名字空间（symbol namespace）** 是一道「我知道我在用什么」的门槛：一组内部接口放进一个名字空间，使用者必须显式写出 `MODULE_IMPORT_NS`，审查代码的人一眼能看到。

`lkduser` 用了 `lkdstat` 导出的函数，就**依赖**它：

- 先装 `lkduser` 会失败：`Unknown symbol lkd_source_register (err -2)`。
- 装好之后，`lkdstat` 的引用计数是 1，`rmmod lkdstat` 被拒绝；`/sys/module/lkdstat/holders/` 里能看到是谁在用。

手工按顺序 `insmod` 很烦。`depmod` 扫描 `/lib/modules/$(uname -r)/` 下的所有模块，把依赖写进 `modules.dep`；`modprobe 名字` 照着它先装依赖，`modprobe -r` 反过来卸：

```
# depmod -a; cat /lib/modules/6.18.71/modules.dep
extra/lkdstat.ko:
extra/lkduser.ko: extra/lkdstat.ko
```

`modprobe` 还读 `/etc/modprobe.d/*.conf`，可以写固定参数（`options lkduser scale=7`）。开机时硬件驱动能自动装上，靠的也是它：驱动用 `MODULE_DEVICE_TABLE()` 声明认识哪些设备，`depmod` 汇总成 `modules.alias`，设备出现时用户态按别名 `modprobe`（[第 10 章](../ch10_device_model/README.md)）。

---

## 8. 引用计数与安全卸载

卸载模块就是释放它的代码所在的内存。如果这时还有 CPU 在里面执行，或者别处还留着指向它的函数指针，下一次跳过去就是 oops。

内核给每个模块一个**引用计数**。`rmmod` 时（`delete_module` 系统调用）只有计数为 0、也没有别的模块依赖它，才允许继续；否则返回 `EWOULDBLOCK`（`Resource temporarily unavailable`）。它不会等。

依赖关系带来的引用是装载时自动加的。**运行时的引用要靠代码自己加**。典型场景：模块 B 把一组回调函数注册给模块 A。这时是 B 依赖 A，A 调用 B 时 B 的计数还是 0。所以调用者必须这样做：

```c
if (!try_module_get(src->owner))	/* is it on its way out? */
	return -ENODEV;
value = src->sample();			/* safe: rmmod is refused now */
module_put(src->owner);
```

![没有引用时卸载](images/ch06_unload.svg)

`try_module_get()` 在模块正在卸载时返回假，这时就当它不存在。字符设备的 `.owner = THIS_MODULE`（第 07 章）就是让内核的文件层在 `open` 时替你做这件事。

引用计数只管「能不能开始卸载」。一旦开始，`exit` 函数要负责收回模块留在外面的一切：注销注册过的接口、`free_irq`、停定时器、`cancel_work_sync()`、停内核线程；用过 `call_rcu()` 且回调在模块里的，还要 `rcu_barrier()`（这几样东西后面的章节讲，这里记住原则就够）。漏一样，就是一颗定时炸弹。

没有 `exit` 函数的模块装上就卸不掉。`rmmod -f` 需要 `CONFIG_MODULE_FORCE_UNLOAD`，本书的内核不开；就算内核开了，强行卸掉正在被使用的模块多半也是 oops。

---

## 9. 版本检查：vermagic 与 CRC

内核内部没有稳定的接口。结构体加一个字段，旧模块按旧偏移去读，读到的就是别的东西，而且多半不会立刻崩。所以装载时要确认：这个模块是照着**这个内核**编的。有两层检查。

**vermagic** 是一个描述编译配置的字符串：版本号、`SMP`、`preempt`、`mod_unload`、`modversions`、架构。模块里的必须和内核的一致：

```
hello: version magic '6.18.71 SMP preempt mod_unload modversions aarch64' should be '6.18.71 SMP preempt mod_unload aarch64'
```

**modversions**（`CONFIG_MODVERSIONS`）更细：为每个导出符号算一个 **CRC**，输入是它的原型以及涉及到的类型定义。模块把自己用到的每个符号的 CRC 记在 `__versions` 节里，装载时逐个比较。原型或结构体变了，CRC 就变：

```
report: disagrees about version of symbol lkd_sum
report: Unknown symbol lkd_sum (err -22)
```

有了 CRC，内核比 vermagic 时就**跳过版本号**那一段（`version.c` 的 `same_magic()`），只比后面的配置标志。

两个容易踩的坑，Lab 06/2 会让你亲手踩：

- 开了 modversions 的内核遇到一个完全没有 CRC 的模块，直接返回 `invalid module format`，**日志里什么也没有**。
- CRC 来自编译时读的 `Module.symvers`，**不是**来自你代码里写的原型。头文件是旧的、symvers 是新的，检查照样通过，结果照样错。CRC 只能发现「换了内核没重编」，发现不了你拿错了头文件。

---

## 10. 签名与 taint

模块能做任何事，所以有些系统（开了 Secure Boot 的发行版、Android、很多嵌入式产品）要求模块必须有可信的签名。

开了 `CONFIG_MODULE_SIG` 的内核在编译时生成一对密钥，公钥编进内核，私钥在编译目录的 `certs/signing_key.pem`。签名就是把一段数据**追加在 `.ko` 末尾**：

```bash
$KDIR/scripts/sign-file sha256 $KDIR/certs/signing_key.pem $KDIR/certs/signing_key.x509 hello.ko
```

装载时内核遇到不同情况的处理（`kernel/module/signing.c`）：

| 情况 | 不强制时 | 强制时（`module.sig_enforce=1` 或 `CONFIG_MODULE_SIG_FORCE`） |
|---|---|---|
| 签名有效 | 装载 | 装载 |
| 没签名 | 装载，打 `E` 标记 | 拒绝：`Loading of unsigned module is rejected` |
| 签名的密钥内核不认识 | 装载，打 `E` 标记 | 拒绝：`Loading of module with unavailable key is rejected` |
| 签了名但内容被改过 | 拒绝 | 拒绝 |

`insmod` 在三种拒绝上说的都是 `Key was rejected by service`。最后一种内核不打印任何日志。签名之后不能再 `strip`，那会把签名弄丢。

**taint** 是内核给自己记的「污点」。出过某类事件后，对应的位置 1，直到重启都不清除。`oops` 报告的开头会带上它，内核开发者看到专有模块的标记，通常会请你先在干净的内核上复现。

```
cat /proc/sys/kernel/tainted
```

和模块最相关的几位（全表见 `Documentation/admin-guide/tainted-kernels.rst`）：

| 位 | 字母 | 值 | 含义 |
|---|---|---|---|
| 0 | P | 1 | 装过专有许可证的模块（没有时显示 G） |
| 1 | F | 2 | 强制装载过 |
| 9 | W | 512 | 出过 `WARN` |
| 12 | O | 4096 | 装过树外模块 |
| 13 | E | 8192 | 装过没有有效签名的模块 |

手算：读到 12288 = 4096 + 8192，就是 `OE`：树外、未签名。你自己编的模块在开了签名校验的内核上几乎总是这样。单个模块的标记在 `/sys/module/<名字>/taint`。

---

## 11. 版本差异

| 旧写法（书、网上文章） | 6.18 |
|---|---|
| `EXPORT_SYMBOL_NS(f, NS)`、`MODULE_IMPORT_NS(NS)`，不带引号 | 名字空间是字符串：`"NS"`（6.13 起） |
| `init_module()`／`cleanup_module()` 当函数名 | 用 `module_init()`／`module_exit()` |
| 用 `kallsyms_lookup_name()` 找未导出的函数 | 5.7 起它不再导出 |
| `symbol_get()` 能拿任何导出符号 | 只给 `_GPL` 导出的 |
| `EXTRA_CFLAGS` | `ccflags-y` |
| modversions 只有 genksyms（从源码算） | 还可以选 `gendwarfksyms`（从调试信息算） |

---

## 12. 跑起来

环境由第 01 章准备好。demo 模块 `whereami` 打印自己各部分的地址，并解码自己的一条 `bl` 指令。在仓库根目录执行：

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}
rm -rf /tmp/ch06 && cp -r steps/ch06_modules/demo /tmp/ch06
make -C $LKD_WORK/build-base M=/tmp/ch06 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
aarch64-linux-gnu-objdump -dr /tmp/ch06/whereami.ko | grep -B1 -m1 CALL26
env/vm shell /tmp/ch06
```

`objdump` 那一行给出 5.1 节里装载前的指令。进了虚拟机依次输入：

```bash
insmod whereami.ko times=2 speed=9
dmesg | grep whereami
lsmod
cat /sys/module/whereami/sections/.text
grep -c whereami_init /proc/kallsyms
cat /proc/sys/kernel/tainted
rmmod whereami
```

`insmod` 时内核日志会直接打到这个终端上，`dmesg | grep` 是再看一遍。下面是 `dmesg | grep` 到 `tainted` 这几条命令的输出（时间戳会不同；最后的 `rmmod` 只会多打一行 `whereami: exit`）：

```
[    0.946242] whereami: loading out-of-tree module taints kernel.
[    0.953948] whereami: unknown parameter 'speed' ignored
[    0.955238] whereami: init function  ffff800078e16008 (.init.text)
[    0.955310] whereami: init data      ffff800078e18000 (.init.data) = 42
[    0.955328] whereami: say()          ffff800078e10008 (.text)
[    0.955340] whereami: greeting       ffff800078e14218 (.rodata)
[    0.955351] whereami: counter        ffff800078e12010 (.data)
[    0.955362] whereami: zeroed         ffff800078e12500 (.bss)
[    0.955372] whereami: _printk        ffff80008009b118 (in the kernel)
[    0.955409] whereami: hello, counter=1 zeroed=0
[    0.955437] whereami: hello, counter=1 zeroed=0
[    0.955481] whereami: say+0x30: insn 95ca2c38, offset 120107232 bytes, target _printk+0x0/0x60
Module                  Size  Used by    Tainted: G  
whereami               12288  0 
0xffff800078e10000
0
4096
```

本书的虚拟机带 `nokaslr` 启动，内核镜像的地址固定。真实系统上地址每次开机都不同。

---

## 13. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| 用别的内核的头文件编模块 | `invalid module format`，或更糟：装上了但行为错乱 | 用目标内核自己的编译目录 |
| 漏写 `MODULE_LICENSE` | modpost 报错 `missing MODULE_LICENSE()` | 写 `MODULE_LICENSE("GPL")` |
| `insmod` 失败只看它那一行 | 原因看不到 | 接着看 `dmesg` |
| 注册回调时不记 `owner`，调用前不 `try_module_get` | 执行中被 `rmmod`，oops | 见第 8 节 |
| `init` 中途失败直接 `return` | 已经注册的东西指向被释放的代码 | 用 `goto` 按相反顺序撤销 |
| `exit` 里不停定时器、work、线程 | 卸载几秒后崩溃 | 逐个停掉并等待它们结束 |
| 给普通函数加 `__init` | section mismatch；装载后调用就崩 | 只给 `init` 路径上的代码加 |
| 参数可写，却假设它装载后不变 | 运行中被改，数组越界等 | 权限设 `0444`，或读到局部变量后检查 |

---

## 14. Labs

| Lab | 内容 |
|---|---|
| [06/1](labs/lab1_stats/README.md) | 两个配合工作的模块：参数、多文件、导出符号、引用计数、`modprobe` |
| [06/2](labs/lab2_signature/README.md) | 一台要求版本和签名的内核：查出装不上的原因，写一个装载前的检查工具 |

<!-- labs -->

---

## 15. 面试常见问题

<details><summary>insmod 之后内核做了哪些事？</summary>

`finit_module` 进入 `load_module()`：查签名，检查 ELF，查黑名单、CRC 和 vermagic，按权限给各节分配内存并拷贝，解析未定义符号（同时记录依赖），做重定位，解析参数，建 sysfs 目录，调用 `init`。`init` 成功后释放 `.init` 部分；返回错误则全部撤销。

</details>

<details><summary>insmod 和 modprobe 有什么区别？</summary>

`insmod` 装你指定的那一个文件，缺依赖就失败。`modprobe` 按模块名到 `/lib/modules/$(uname -r)/` 里找，根据 `depmod` 生成的 `modules.dep` 先装依赖，并读取 `modprobe.d` 里的参数和黑名单。`modprobe -r` 按相反顺序卸载。

</details>

<details><summary>EXPORT_SYMBOL 和 EXPORT_SYMBOL_GPL 的区别？</summary>

前者任何模块都能链接，后者只给声明 GPL 兼容许可证的模块。检查发生在两处：编译时 modpost 报错，装载时内核对专有模块不解析 GPL-only 符号。`MODULE_LICENSE` 决定模块属于哪一类。

</details>

<details><summary>模块正在被使用时能卸载吗？靠什么保证？</summary>

靠引用计数和依赖链表。计数非 0 或有模块依赖它时，`delete_module` 返回 `EWOULDBLOCK`。调用另一个模块的回调之前要 `try_module_get(owner)`，之后 `module_put()`。定时器、中断、work 这类异步入口不靠计数保护，`exit` 函数必须自己停掉。

</details>

<details><summary>加载模块报 invalid module format，怎么查？</summary>

先看 `dmesg`。有 `version magic ... should be ...` 就比较两个字符串。什么也没有，在开了 modversions 的内核上可能是模块根本不带 CRC：用 `modinfo` 看 vermagic 里有没有 `modversions`。也要确认架构对不对（`file xx.ko`）。根本解法是用目标内核的编译目录重新编译。

</details>

<details><summary>modversions 的 CRC 能保证 ABI 兼容吗？</summary>

它能发现导出符号的原型或相关类型定义变了。它发现不了语义变化（参数含义、加锁规则变了而类型没变），也发现不了模块编译时用错了头文件，因为 CRC 是从 `Module.symvers` 抄来的。

</details>

<details><summary>__init 有什么用？</summary>

把只在初始化时用的代码和数据放进单独的节，`init` 返回后（编进内核的部分则在启动结束时）释放这些页。从常驻代码引用它们是错误的，modpost 会检查并警告。

</details>

---

## 16. 练习

1. `/proc/sys/kernel/tainted` 读出 4609。哪些位置 1 了？分别是什么意思？
2. 模块 A 导出函数 `a_register()`，模块 B 调用它注册回调。`lsmod` 里 A 和 B 的 `Used by` 各是多少？A 正在调用 B 的回调、又没有拿引用时，能卸掉哪一个？
3. 目标文件里有一条 `bl`，装载后它在地址 `0xffff800078e20000`，目标在 `0xffff800078e1f000`。这条指令编码成什么？
4. 你把模块给 `times` 参数的权限写成了 `0644`，`init` 里按 `times` 分配了一个数组，别处用 `times` 做循环上限。问题在哪？

<details><summary>答案</summary>

1. 4609 = 4096 + 512 + 1：位 12（O，树外模块）、位 9（W，出过 WARN）、位 0（P，专有模块）。按位从低到高写是 `PWO`。
2. A 是 1（`Used by` 里写着 B），B 是 0。A 卸不掉（B 依赖它），B 能卸掉，于是正在执行的回调代码被释放。所以要 `try_module_get`。
3. 距离是 −0x1000 字节 = −1024 条指令。26 位补码是 `0x3fffc00`，加上操作码 `0x94000000` 得 `0x97fffc00`。
4. root 可以在运行中把 `times` 改大，循环就越过了数组末尾。改成 `0444`，或者在 `init` 里把用到的大小另存一份。

</details>

---

## 本章小结

- 模块是装进内核的代码，和内核同权限、同地址空间，没有隔离。
- Kbuild 借目标内核的配置编译；modpost 在编译期检查符号、许可证和名字空间。
- `.ko` 是 ELF 可重定位文件；`load_module()` 依次查签名和版本、分配内存、解析符号、重定位、解析参数、调用 `init`。
- `__init` 的部分用完就释放；权限相同的节归组占页。
- 导出符号产生依赖；`depmod` 记下依赖，`modprobe` 照着装。
- 调别的模块的函数指针前先 `try_module_get`；`exit` 要收回留在外面的一切。
- 装不上时看 `dmesg`：vermagic、CRC、签名各有各的说法，有几种情况什么也不说。

上一章：[第 05 章　Cache、伪共享、内存屏障](../ch05_cache_barriers/README.md)　｜　下一章：[第 07 章　字符设备、proc/sysfs/debugfs](../ch07_chardev/README.md)
