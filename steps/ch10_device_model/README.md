# 第 10 章　设备模型、设备树与 platform 驱动

> **这一章你会得到**：看懂内核怎样把「硬件」和「驱动」配对，会写 platform 驱动和设备树节点，会查 probe 为什么没被调用。  
> **内核源码**：`drivers/base/`（`core.c`、`bus.c`、`dd.c`、`devres.c`、`platform.c`）、`lib/kobject.c`、`drivers/of/`  
> **Labs**：[10/1 自制总线](labs/lab1_bus/README.md)、[10/2 platform 驱动与设备树](labs/lab2_platform/README.md)、[10/3 串口驱动](labs/lab3_uart/README.md)

---

## 1. 为什么需要设备模型？

[第 07 章](../ch07_chardev/README.md)的字符设备驱动，加载时就直接建出 `/dev` 节点。硬件驱动不能这么写。设想你给一块板子上的串口写驱动：

- 寄存器在哪个地址、用哪个中断？写死在代码里，换一块板子就得改代码重编。
- 板子上有两个这样的串口呢？
- USB 设备随时插拔，PCI 设备开机时扫出来，谁来告诉驱动「你要管的东西到了」？
- 休眠时必须先停子设备再停父设备（先停 USB 上的网卡，再停 USB 控制器），谁记着父子关系？
- 用户态的 udev 怎么知道该建哪个节点、装哪个模块？

内核的答案是**设备模型**（device model）：把「有哪些硬件」和「哪段代码会管它」分开登记，由一套公共代码（driver core）来配对、建 sysfs 目录、发通知、管生命周期。你写驱动时，多半只是在填几个结构体，剩下的事它做。嵌入式和固件岗位的面试，这一章问得最多。

---

## 2. 类比：职业中介所

![中介所](images/ch10_agency.svg)

| 中介所 | 内核 | 例子 |
|---|---|---|
| 中介所 | 总线 `bus_type` | platform、pci、i2c |
| 等人来管的岗位 | `struct device` | 一个串口、一个传感器 |
| 会干某种活的人 | `struct device_driver` | 串口驱动 |
| 名片和岗位要求对照 | `bus->match()` | 比较 `compatible` 或厂商/设备号 |
| 上岗试用 | `probe()` | 映射寄存器、申请中断 |
| 离职交接 | `remove()` | 停设备、还资源 |
| 公告栏 | sysfs | `/sys/bus/...` |
| 广播「来新人了」 | uevent | udev 收到后装模块、建节点 |

关键在于**岗位和人互不认识**。设备带着地址和中断号（资源），驱动只声明自己会管哪些型号。同一个驱动可以服务两块板子、三个实例。

---

## 3. kobject、kset、ktype 与引用计数

设备可能正被打开着的文件、另一个驱动引用着，这时硬件却拔掉了。结构体什么时候能 `kfree`？答案是引用计数（reference count）：谁拿着指针就记一次，归零才释放。

设备模型里这件事由 **kobject** 做。它很少单独用，而是嵌在别的结构体里（像 `list_head`，见[第 02 章](../ch02_toolbox/README.md)），再用 `container_of` 找回外层：

![kobject 的嵌套](images/ch10_kobject.svg)

```c
/* include/linux/kobject.h（节选） */
struct kobject {
	const char		*name;
	struct kobject		*parent;
	struct kset		*kset;
	const struct kobj_type	*ktype;
	struct kernfs_node	*sd; /* sysfs directory entry */
	struct kref		kref;
	/* ... */
};
```

- `kref`：引用计数。`kobject_get()` 加一，`kobject_put()` 减一。
- `ktype`（`struct kobj_type`）：这一类对象的共同行为，最要紧的是 `release`，计数到 0 时调用。
- `kset`：一组 kobject 的集合，在 sysfs 里常常对应一个父目录，还能过滤 uevent。`/sys/bus`、`/sys/class` 背后都是 kset。

你几乎不会直接操作 kobject，而是用 `struct device` 的包装函数：`get_device()`、`put_device()`。手算一遍一个设备的计数（lab 10/1 里会做）：

| 事件 | 计数 |
|---|---|
| `device_initialize()` | 1（创建者的） |
| `device_add()`：driver core 自己的各处链表也各拿引用 | >1 |
| 别人 `bus_find_device_by_name()` 找到它 | +1 |
| `device_unregister()`：从 sysfs 消失，退掉创建者和 core 的引用 | 只剩查找者那 1 |
| 查找者 `put_device()` | 0，调 `release`，这里 `kfree` |

三条规矩：

1. **`release` 必须有**。没有的话删除设备时内核报 `does not have a release() function`。
2. `device_initialize()` 之后，出错路径用 `put_device()`，不能直接 `kfree`。
3. 「从 sysfs 消失」和「内存被释放」是两个时刻，中间可以隔很久。调试内核的 `CONFIG_DEBUG_KOBJECT_RELEASE` 故意把释放推迟几秒，逼出「以为 `unregister` 返回就没人引用了」的错误。

---

## 4. bus、device、driver、class

| 结构体 | 回答的问题 | sysfs |
|---|---|---|
| `struct bus_type` | 怎么连上、怎么配对 | `/sys/bus/<总线>/` |
| `struct device` | 有哪个硬件 | `/sys/devices/...`（真身） |
| `struct device_driver` | 哪段代码会管 | `/sys/bus/<总线>/drivers/<名>/` |
| `struct class` | 它提供什么功能 | `/sys/class/<类>/` |

`bus` 按「怎么接线」分，`class` 按「做什么用」分。同一个网卡在 `/sys/bus/pci` 和 `/sys/class/net` 里都有，都只是指向 `/sys/devices/` 下同一个目录的符号链接。第 07 章的 `misc_register()` 就是在 `misc` 这个 class 里造一个设备，devtmpfs 随即建出 `/dev` 节点。

具体总线用「嵌套」扩展通用结构体：`pci_dev`、`platform_device`、`i2c_client` 里面都有一个 `struct device dev`，`*_driver` 里面都有一个 `struct device_driver driver`。

---

## 5. match 和 probe 是怎么相遇的

两个方向都要处理，因为设备和驱动谁先到都可能：

- 新设备：`device_add()` → `bus_probe_device()` → 对总线上每个驱动调 `__device_attach_driver()`。
- 新驱动：`driver_register()` → `bus_add_driver()` → `driver_attach()` → 对总线上每个还没主人的设备试一遍。

```c
/* drivers/base/dd.c : __device_attach_driver()（节选） */
	ret = driver_match_device(drv, dev);
	if (ret == 0) {
		/* no match */
		return 0;
	} else if (ret == -EPROBE_DEFER) {
		/* ... */
	}
	/* ... */
	/*
	 * Ignore errors returned by ->probe so that the next driver can try
	 * its luck.
	 */
	ret = driver_probe_device(drv, dev);
```

`driver_match_device()` 就是 `bus->match`。匹配成功后走到 `really_probe()`，里面依次：检查依赖的设备是否就绪、设定 `dev->driver`、绑引脚（pinctrl）、建 sysfs 链接、调总线或驱动的 `probe`。`probe` 返回非 0，绑定作废，`devres`（下一节）全部归还。所以要分清两件事：

- **match 成功**：只说明名片对得上。
- **绑定成功**：`probe` 返回 0。失败的话设备仍然没有驱动，`dmesg` 里有 `probe with driver ... failed with error -22`（`-ENODEV`、`-ENXIO` 只在调试日志里）。

每种总线的 `match` 规则不同。platform 总线的顺序是：

```c
/* drivers/base/platform.c : platform_match()（节选） */
	/* When driver_override is set, only bind to the matching driver */
	ret = device_match_driver_override(dev, drv);
	if (ret >= 0)
		return ret;

	/* Attempt an OF style match first */
	if (of_driver_match_device(dev, drv))
		return 1;
	/* Then try ACPI style match */
	if (acpi_driver_match_device(dev, drv))
		return 1;
	/* Then try to match against the id table */
	if (pdrv->id_table)
		return platform_match_id(pdrv->id_table, pdev) != NULL;
	/* fall-back to driver name match */
	return (strcmp(pdev->name, drv->name) == 0);
```

`driver_override` 是管理员的后门：写进一个驱动名，这个设备就只认它，哪怕驱动的 ID 表里没有它。`vfio-pci`（把网卡交给虚拟机）就靠这个。写完要让内核重新试：`echo <设备名> > /sys/bus/<总线>/drivers_probe`。

### 延后 probe（deferred probe）

驱动要用的 GPIO 控制器、时钟、传感器，可能还没有自己的驱动。模块装载顺序和设备树里的节点顺序都不能保证。内核的办法是让 `probe` 返回 `-EPROBE_DEFER`，意思是「现在不行，过会儿再来」：设备进延后名单，以后任何一个驱动绑定成功，名单里的都重试一次。

![延后 probe 的时间轴](images/ch10_defer.svg)

写法是 `return dev_err_probe(dev, ret, "原因\n");`：遇到 `-EPROBE_DEFER` 它不刷屏，而是把原因记到 `/sys/kernel/debug/devices_deferred`。

另外，从设备树里能看出的依赖（`clocks`、`*-gpios`、`interrupts` 等属性），现在的内核会提前建**设备链接**（device link，`fw_devlink`，默认开启）：供应者没绑定时，消费者的 `probe` 根本不会被调用。症状一样，去 `devices_deferred` 里找。

---

## 6. devres：让内核帮你记账

`probe` 一般要拿五六样资源，任何一步失败都要把前面的倒着还回去，这种 `goto` 链最容易写漏。**devres**（managed device resources）把「怎么还」记在设备上，绑定解除时自动按相反顺序执行：

![devres 账本](images/ch10_devres.svg)

```c
static int foo_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct foo *foo;

	foo = devm_kzalloc(dev, sizeof(*foo), GFP_KERNEL);
	if (!foo)
		return -ENOMEM;
	foo->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(foo->regs))
		return PTR_ERR(foo->regs);	/* 不用写任何释放代码 */
	/* ... */
}
```

常见的有 `devm_kzalloc`、`devm_request_irq`、`devm_gpiod_get`、`devm_clk_get_enabled`、`devm_add_action_or_reset`（把任意清理函数记上账），PCI 那边是 `pcim_` 开头。

两个陷阱：

- 释放发生在 `remove()` **返回之后**。如果你的 `remove` 里停了工作队列，而用 devm 申请的中断还开着，中断可能又把工作排进去。
- devm 资源的寿命跟着**绑定**走，不跟着打开的文件走。`/dev` 文件还开着时设备可能已经解绑，这时 `devm_kzalloc` 的结构体已经没了。给字符设备用的结构体要用引用计数（lab 10/3）。

---

## 7. sysfs、uevent、udev 与模块自动加载

第 07 章教过加 sysfs 属性。设备模型里再补一点：把属性放进 `dev_groups`（驱动或总线的字段），driver core 在设备出现、绑定时替你创建，解绑时删掉，没有「文件出现了但数据还没准备好」的竞争。

设备加入、删除、绑定时，内核通过 netlink 广播 **uevent**，内容是一组 `KEY=VALUE`。同样的内容可以直接读：

```
# cat /sys/bus/amba/devices/9030000.pl061/uevent
DRIVER=pl061_gpio
OF_NAME=pl061
OF_FULLNAME=/pl061@9030000
OF_COMPATIBLE_0=arm,pl061
OF_COMPATIBLE_1=arm,primecell
OF_COMPATIBLE_N=2
AMBA_ID=00041061
MODALIAS=amba:d00041061
```

**`MODALIAS` 是模块自动加载的钥匙**，一条链路：

1. 驱动里写 `MODULE_DEVICE_TABLE(of, ids)`（或 `pci`、`i2c`……）。
2. 编译时 `scripts/mod/file2alias.c` 把表翻成 `.ko` 里的 `alias=of:N*T*Clkd,panel` 这样的通配串。
3. `depmod` 把所有模块的 alias 收进 `modules.alias`。
4. 设备出现，uevent 带着 `MODALIAS=of:Nlkd-panelT(null)Clkd,panel`。
5. udev 执行 `modprobe "$MODALIAS"`，通配匹配到模块，装上；注册驱动时再走第 5 节的匹配。

忘了第 1 步，驱动 `insmod` 能用，但插上设备不会自动装。实验室的虚拟机没有 udev，lab 里手动 `insmod`，但能检查 alias。`/dev` 节点不靠 udev，内核的 devtmpfs 就会建；udev 改权限、建链接。

---

## 8. 设备树

PCI、USB 能自己报出厂商号和地址。焊在 SoC 上的串口、I2C 上的传感器问不出来，必须有人告诉内核。以前写在 C 代码里（board file），现在 ARM 和 RISC-V 用**设备树**（device tree）：一份描述硬件的数据，源文件 `.dts` 编译成二进制 `.dtb`，由引导程序交给内核。改板子只改数据，不改内核。

QEMU 的 `virt` 机器在启动时自己生成 dtb，可以导出来看（在装了 QEMU 和 `device-tree-compiler` 的电脑上）：

```bash
qemu-system-aarch64 -M virt,gic-version=3,dumpdtb=virt.dtb -cpu cortex-a72 -nographic
dtc -I dtb -O dts virt.dtb -o virt.dts
```

```dts
	pl061@9030000 {
		phandle = <0x8004>;
		clock-names = "apb_pclk";
		clocks = <0x8000>;
		interrupts = <0x00 0x07 0x04>;
		gpio-controller;
		#gpio-cells = <0x02>;
		compatible = "arm,pl061\0arm,primecell";
		reg = <0x00 0x9030000 0x00 0x1000>;
	};
```

语法只有几样：**节点** `名字@地址 { }` 可嵌套，**属性** `名 = 值;`，值可以是字符串、`<32 位整数...>`、或空（布尔）。逐项读上面这段：

- `compatible`：型号，从具体到通用。内核按它找驱动。格式是 `"厂商,型号"`。
- `reg`：地址和长度。每个数是 32 位，几个数拼一个值，由**父节点**的 `#address-cells`、`#size-cells` 决定。根节点两个都是 2，所以 `<0x00 0x9030000 0x00 0x1000>` 是基址 `0x9030000`、长度 `0x1000`。和 `/proc/iomem` 里的 `09030000-09030fff` 一致。
- `interrupts`：格式由中断控制器定。GIC 是三个数 `<类型 编号 触发>`：类型 0 表示 SPI，硬件中断号是编号加 32。所以串口节点的 `<0 1 4>` 是 33 号、高电平触发，对应 `/proc/interrupts` 里的 `33 Level uart-pl011`。上面 PL061 的 `<0 7 4>` 是 39 号。
- `phandle`、`clocks = <0x8000>`：节点间的引用。源文件里写标签 `&clk`，编译后变成数字。
- `gpio-controller`、`#gpio-cells = <2>`：「我能提供 GPIO，引用我时后面跟 2 个数（线号、标志）」。

设备树只描述硬件**是什么样**，不写「用哪个驱动」、不写软件策略。哪些属性合法，由 `Documentation/devicetree/bindings/` 里每种设备的 binding 规定。

### 节点怎么变成设备

启动时内核把 dtb 展开成 `struct device_node` 树（能在 `/proc/device-tree` 看到），然后 `of_platform_default_populate()` 遍历它：根下有 `compatible` 的节点变成 platform 设备；`compatible` 是 `simple-bus` 之类的节点，子节点也继续生成。例外是 `arm,primecell`，变成 amba 总线的设备（PL011、PL061 就在 `/sys/bus/amba`）。I2C、SPI 控制器的子节点不在这一步处理，由**控制器驱动注册时**由 I2C/SPI 核心扫描：

![节点变成设备](images/ch10_dt.svg)

### 写 platform 驱动

platform 总线是给「没法自己被发现」的设备用的虚拟总线。骨架：

```c
static const struct of_device_id foo_of_match[] = {
	{ .compatible = "lkd,panel" },
	{ }
};
MODULE_DEVICE_TABLE(of, foo_of_match);

static struct platform_driver foo_driver = {
	.probe = foo_probe,
	.driver = {
		.name = "foo",
		.of_match_table = foo_of_match,
	},
};
module_platform_driver(foo_driver);
```

在 `probe` 里拿资源：

| 要什么 | 函数 | 设备树里写 |
|---|---|---|
| 寄存器 | `devm_platform_ioremap_resource(pdev, 0)` | `reg` |
| 中断号 | `platform_get_irq(pdev, 0)` | `interrupts` |
| 一个数、一个字符串 | `device_property_read_u32()`、`_read_string()` | `vendor,xxx = <5>;` |
| GPIO | `devm_gpiod_get(dev, "led", flags)` | `led-gpios = <&gpio 0 1>;` |
| 时钟、供电 | `devm_clk_get_enabled()`、`devm_regulator_get_enable()` | `clocks`、`xxx-supply` |

`device_property_*` 比 `of_property_*` 通用：同样的代码在 ACPI 机器上也能读。

**GPIO** 用 `gpiod_` 接口。设备树里写了 `GPIO_ACTIVE_LOW`，驱动里 `gpiod_set_value(led, 1)` 的意思是「让它生效」，引脚实际拉低。驱动只管逻辑值，电路接法归设备树。

---

## 9. pinctrl、clock、regulator：嵌入式读者要知道的三样

SoC 上的外设开工前，往往还要三件事，各有一个子系统，写法都是「设备树里指向供应者，驱动里 `devm_*_get`」：

| 子系统 | 管什么 | 设备树 | 驱动里 |
|---|---|---|---|
| pinctrl | 一个引脚当 UART 用还是 GPIO 用、上下拉、驱动能力 | `pinctrl-0`、`pinctrl-names` | 默认状态由 core 在 probe 前自动切好 |
| clock | 外设的时钟开关和频率 | `clocks`、`clock-names` | `devm_clk_get_enabled()`，`clk_set_rate()` |
| regulator | 供电电压 | `vdd-supply = <&reg>` | `devm_regulator_get_enable()` |

调板子时最常见的现象：寄存器读出全 0 或总线挂死，多半是时钟没开或电源没上；信号不出来，查引脚复用。实验室内核没开 pinctrl 和 regulator，这一节没有上机验证。

## 10. ACPI

x86 电脑和 ARM 服务器用固件提供的 **ACPI** 表描述硬件，而不是设备树。表里的设备有 `_HID`（硬件 ID）和 `_CRS`（资源），内核同样把它们变成设备，驱动用 `.acpi_match_table` 匹配；用 `device_property_*`、`platform_get_irq()` 写的驱动常常两边通用。区别是 ACPI 还带可执行的 AML 代码，电源控制由固件的方法完成，而设备树只是数据。做固件的岗位会问这一点。实验室没有 ACPI，未在本环境验证。

---

## 11. 版本差异

| 旧写法（书和网上文章） | 6.18 |
|---|---|
| `.remove` 返回 `int` | 返回 `void`（6.11 起）；过渡用的 `.remove_new` 已不需要 |
| `i2c_driver` 的 `probe(client, id)`、`probe_new` | `probe(client)` |
| `class_create(THIS_MODULE, name)` | `class_create(name)`（6.4 起） |
| `gpio_request()`、`of_get_named_gpio()` 拿整数编号 | `devm_gpiod_get()` 拿描述符 |
| `bus->match(dev, drv)` 的 `drv` 可写 | `const struct device_driver *` |
| 每种总线自己实现 `driver_override` | 本书用的 6.18.71 里由 driver core 实现，总线设 `.driver_override = true`，匹配时调 `device_match_driver_override()` |
| 板级 C 文件里 `platform_device_register()` | 设备树或 ACPI |
| `/sbin/hotplug` 处理 uevent | netlink + udev |

---

## 12. 跑起来

用[第 01 章](../ch01_lab_setup/README.md)搭好的实验室，什么模块都不用装：

```bash
env/vm shell
```

```
# ls /sys/bus
amba            event_source    node            serial-base
clockevents     faux            nvmem           virtio
clocksource     gpio            nvmem-layout    workqueue
container       i2c             pci
cpu             memory_tiering  platform
# ls /sys/bus/amba/devices
9000000.pl011  9010000.pl031  9030000.pl061
# tr '\0' '\n' < /proc/device-tree/pl061@9030000/compatible
arm,pl061
arm,primecell
# hexdump -C /proc/device-tree/pl061@9030000/reg
00000000  00 00 00 00 09 03 00 00  00 00 00 00 00 00 10 00  |................|
00000010
# grep -E 'pl061|pl011' /proc/iomem
09000000-09000fff : pl011@9000000
  09000000-09000fff : 9000000.pl011 pl011@9000000
09030000-09030fff : pl061@9030000
  09030000-09030fff : 9030000.pl061 pl061@9030000
# cat /sys/bus/pci/devices/0000:00:01.0/modalias
pci:v00001AF4d00001009sv00001AF4sd00000009bc00sc02i00
```

`reg` 是大端序的 4 个 32 位数，正好是上一节手算的那两个值。`/sys/kernel/debug/devices_deferred` 现在是空的。

---

## 13. 常见错误

| 写法 | 会怎样 | 正确做法 |
|---|---|---|
| `release` 为空函数或不写 | 泄漏，或 `does not have a release()` 警告 | `release` 里 `kfree` 整个结构体 |
| `device_initialize` 后出错直接 `kfree` | 名字等内存泄漏，引用者访问已释放内存 | `put_device()` |
| `of_match_table` 忘了空结尾项 | 匹配时越界读 | 最后放 `{ }` |
| 漏了 `MODULE_DEVICE_TABLE` | 手动装可以，不会自动装 | 表后面紧跟它 |
| `compatible` 或属性名拼错 | `probe` 不调用，日志一个字没有 | 读设备的 `modalias`，对照驱动的表 |
| 把 `-EPROBE_DEFER` 当错误打印、吞掉 | 依赖晚到时驱动永远不工作 | 原样返回，用 `dev_err_probe()` |
| `remove` 之后打开的文件仍访问寄存器 | 访问已解除映射的地址，oops | 置「已死」标志，唤醒睡眠者（lab 10/3） |
| `int ret; unsigned int n; return ret ?: n;` | `-ENODEV` 变成一个很大的正数（开发 lab 10/3 时真的踩过） | 分两句 `return` |
| 卸载模块时不等 `release` 跑完 | `release` 的代码已经卸掉 | 卸载前等所有设备释放 |

---

## 14. Labs

| Lab | 做什么 | 难度 |
|---|---|---|
| [10/1 自制总线](labs/lab1_bus/README.md) | 自己写 `bus_type`：配对、sysfs、`driver_override`、引用计数 | ★★★ |
| [10/2 platform 驱动与设备树](labs/lab2_platform/README.md) | 改设备树，写 platform 驱动、用 GPIO、写 I2C 传感器驱动、处理延后 probe | ★★★ |
| [10/3 串口驱动](labs/lab3_uart/README.md) | 16550：中断、环形缓冲、阻塞读写、解绑 | ★★★★ |

<!-- labs -->

---

## 15. 面试常见问题

<details><summary>设备和驱动是怎么匹配上的？probe 什么时候调用？</summary>

两者都登记在某条总线上，不论谁后到，driver core 都拿它和对方逐个调 `bus->match`。platform 总线依次看 `driver_override`、设备树 `compatible`、ACPI ID、ID 表、名字。匹配成功后 `really_probe()` 调 `probe`，返回 0 才算绑定。
</details>

<details><summary>probe 没有被调用，你怎么查？</summary>

先看设备在不在：`/sys/bus/<总线>/devices`。不在就查设备树节点、`status`、父节点。在但没有 `driver` 链接，对比它的 `modalias` 和模块的 alias，看模块装了没有。再看 `devices_deferred` 和 `dmesg`，是否在等供应者，或 `probe` 返回了错误。
</details>

<details><summary>什么是 EPROBE_DEFER？为什么需要？</summary>

`probe` 依赖的时钟、GPIO 等供应者还没绑定时返回它。内核把设备放进延后名单，之后有驱动绑定成功就重试。这样不必靠链接顺序和模块装载顺序来保证依赖。
</details>

<details><summary>devm_ 函数做了什么？有什么限制？</summary>

把资源的释放动作记在设备上，`probe` 失败或解绑（`remove` 返回后）时按相反顺序执行。限制：释放时刻晚于 `remove`，要注意异步任务；寿命跟绑定走，不适合被打开文件引用的结构体。
</details>

<details><summary>设备树解决什么问题？reg 和 interrupts 怎么读？</summary>

把板级硬件描述从内核代码里拿出来，一个内核镜像可配多块板子。`reg` 按父节点的 `#address-cells`、`#size-cells` 分组成地址和长度。`interrupts` 的含义由中断父控制器的 `#interrupt-cells` 和 binding 决定，GIC 是类型、编号、触发方式。
</details>

<details><summary>kobject 的 release 为什么重要？</summary>

对象可能在从 sysfs 删除后仍被引用，只有计数归零时释放才安全，所以释放代码只能放在 `release` 里。常见错误是 `unregister` 后立即 `kfree`，造成释放后使用。
</details>

<details><summary>模块自动加载是怎么实现的？</summary>

`MODULE_DEVICE_TABLE` 让编译过程把 ID 表变成模块的 alias。设备出现时 uevent 带 `MODALIAS`，udev 用它调 `modprobe`，匹配 `modules.alias` 装上模块。
</details>

<details><summary>bus 和 class 有什么区别？</summary>

bus 表示设备怎么连接、怎么匹配驱动；class 表示设备提供什么功能，让用户态不必关心它接在哪。一个设备只在一条总线上，它的功能接口挂在某个 class 下。
</details>

---

## 16. 练习

1. 节点的父节点是 `#address-cells = <1>`、`#size-cells = <1>`，`reg = <0x10000 0x100 0x20000 0x40>` 表示什么？
2. 驱动的 `compatible` 写成 `"lkd,panel-v2"`，节点是 `compatible = "lkd,panel-v2", "lkd,panel";`，另一个驱动只支持 `"lkd,panel"`。哪个优先？
3. `probe` 里顺序是 `devm_request_irq` 在前、`devm_platform_ioremap_resource` 在后。有什么问题？

<details><summary>答案</summary>

1. 两段寄存器：`0x10000` 起 `0x100` 字节，`0x20000` 起 `0x40` 字节。
2. platform 总线的 `match` 只判断「匹配与否」，两个驱动都算匹配。谁绑定成功取决于谁先被尝试，已经绑定后不会换。所以通用驱动先装时会抢走设备。
3. 中断处理函数一注册就可能运行，这时寄存器还没映射。释放时反过来：先解除映射、后释放中断，又有一个窗口。应先映射、让设备安静，最后才申请中断。
</details>

---

## 本章小结

- 设备说「我是什么、在哪」，驱动说「我会管什么」，总线的 `match` 和 `probe` 把两者绑起来。
- `struct device` 里嵌着 kobject；释放只能在 `release` 里，`unregister` 返回不等于内存可以扔了。
- `probe` 返回 0 才算绑定；依赖没到齐返回 `-EPROBE_DEFER`。
- devres 按相反顺序归还资源，时刻是 `remove` 返回之后。
- 设备树描述问不出来的硬件：`compatible`、`reg`、`interrupts`、`*-gpios`；不同节点变成不同总线上的设备。
- `MODULE_DEVICE_TABLE` 加 uevent 的 `MODALIAS` 实现自动装模块。
- 查问题的三个地方：`/sys/bus/*/devices`、`devices_deferred`、`dmesg`。

---

上一章：[第 09 章　系统调用](../ch09_syscall/README.md)　｜　下一章：[第 11 章 MMIO、DMA、PCI 驱动](../ch11_pci_dma/README.md)
