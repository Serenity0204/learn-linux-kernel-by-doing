# Lab 10/1　自制一条总线

> **你会做出**：一条叫 `lkd` 的总线。用 `echo` 往它上面添删设备，驱动模块来了自动认领，能用 `driver_override` 指定驱动。  
> **难度**：★★★  
> **需要先会**：[第 06 章](../../../ch06_modules/README.md)、[Lab 07/1](../../../ch07_chardev/labs/lab1_fifo/README.md)、[第 10 章](../../README.md) 第 2–5 节

真实的总线（PCI、I2C）也是这几个回调，只是设备由硬件扫描或固件描述产生。这里由你手动产生，整个过程都看得见。

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：注册总线，用 sysfs 增删设备
✓ 第 2 步：match、probe、remove：设备与驱动相认
✓ 第 3 步：属性 type 与 uevent 的 MODALIAS
✓ 第 4 步：driver_override：指定驱动
✓ 第 5 步：引用计数与卸载总线
```

在虚拟机里手动玩是这样的（只装总线和 `lkdecho`；屏幕上还会插进几行以 `[时间]` 开头的内核日志，这里省略了）：

```
# insmod lkdbus.ko; insmod lkdecho.ko
# echo "dev0 echo" > /sys/bus/lkd/add_device
# ls /sys/bus/lkd /sys/bus/lkd/devices /sys/bus/lkd/drivers/lkdecho
/sys/bus/lkd:
add_device         devices            drivers_autoprobe  released
del_device         drivers            drivers_probe      uevent

/sys/bus/lkd/devices:
dev0

/sys/bus/lkd/drivers/lkdecho:
bind    dev0    module  uevent  unbind
# cat /sys/bus/lkd/devices/dev0/uevent
DRIVER=lkdecho
MODALIAS=lkd:echo
# echo dev0 > /sys/bus/lkd/del_device
# cat /sys/bus/lkd/released
1
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
env/lab test ch10/1 1     # fails for now
env/lab shell ch10/1      # a VM with your modules in /mnt
```

**只改 `my/lkdbus.c`。** 给好的文件：

| 文件 | 是什么 |
|---|---|
| `lkdbus.h` | 总线的接口：`struct lkd_device`、`struct lkd_driver`、注册函数 |
| `lkdecho.c` | 一个驱动，ID 表里只有类型 `echo` |
| `lkdgeneric.c` | 一个没有 ID 表的驱动，只能靠 `driver_override` 绑定 |
| `lkdholder.c` | 测试工具：拿住一个设备的引用，卸载时才放 |

起始代码里 `add_device`、`del_device`、`released` 三个 sysfs 文件和字符串解析已经写好。

---

## 第 1 步　总线和设备

**做什么**：注册总线；实现 `lkd_add()`、`lkd_del()` 和设备的 `release`。

**为什么**：设备是设备模型里最小的单位。`release` 是它生命的终点。

**动手**：`TODO(1)`。
- `bus_register()` / `bus_unregister()`。
- add：`kzalloc` 一个 `struct lkd_device`，填 `type`、`dev.bus`、`dev.release`，`device_initialize()`、`dev_set_name()`、`device_add()`。出错用 `put_device()`。
- 重名要先查（`bus_find_device_by_name()`，记得 `put_device()`）并返回 `-EEXIST`。想想两个 `echo` 同时来怎么办（`lkd_lock`）。
- del：找到、`device_unregister()`、归还查找拿的引用。
- release：`pr_info("lkdbus: release %s\n", ...)`、`kfree`、`released` 加一。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：注册总线，用 sysfs 增删设备
    /sys/bus/lkd is missing: is the bus registered?
```

改对后是 `✓ 第 1 步：注册总线，用 sysfs 增删设备`。

<details><summary>提示</summary>

重名直接交给 `device_add()` 的话，内核会打出一大段 `sysfs: cannot create duplicate filename` 和调用栈，测试会认为日志不干净。

</details>

---

## 第 2 步　match、probe、remove

**做什么**：让装上的驱动认领类型相同的设备。

**为什么**：这就是第 5 节的相遇过程：设备先到、驱动先到都要成立。

**动手**：`TODO(2)`。
- `match(dev, drv)`：遍历 `drv` 外层结构的 `id_table`，类型相同返回 1。
- bus 的 `probe` 和 `remove`：找到 `lkd_driver`，调它的 `probe`、`remove`（可能为空）。
- `__lkd_register_driver()`：填 `driver.bus`、`owner`、`mod_name`，`driver_register()`。

**你应该看到**：`✓ 第 2 步：match、probe、remove：设备与驱动相认`。`dmesg` 里有 `lkdecho dev0: lkdecho: probe`。

<details><summary>提示</summary>

核心只认 `struct device_driver`。从它找回外层用 `container_of_const()`，头文件里的 `to_lkd_driver()` 就是。

</details>

---

## 第 3 步　属性和 uevent

**做什么**：每个设备有一个只读属性 `type`；uevent 带上 `MODALIAS=lkd:<类型>`。

**为什么**：`MODALIAS` 是自动装模块的钥匙。`lkdecho.c` 里的 `MODULE_ALIAS("lkd:echo")` 是另一半。

**动手**：`TODO(3)`。`DEVICE_ATTR_RO(type)` 加进 `.dev_groups`；bus 的 `uevent` 回调用 `add_uevent_var()`。

**你应该看到**：`✓ 第 3 步：属性 type 与 uevent 的 MODALIAS`。

---

## 第 4 步　driver_override

**做什么**：让管理员能指定某个设备由某个驱动管。

**为什么**：`vfio-pci` 就这么接管设备（第 5 节）。

**动手**：`TODO(2)` 里的 `match` 再加几行，总线结构里设一个字段。`bus_type.driver_override = true` 会让内核为每个设备建 `driver_override` 文件；匹配时用 `device_match_driver_override()`，它返回 `-1`（没设）、`0`（指定了别人）、`1`（就是它）。

**你应该看到**：`✓ 第 4 步：driver_override：指定驱动`。手动做一遍（`dev2` 类型是 `other`，没人认领）：

```bash
insmod lkdgeneric.ko                  # no ID table: nothing binds on its own
echo "dev2 other" > /sys/bus/lkd/add_device
echo lkdgeneric > /sys/bus/lkd/devices/dev2/driver_override
echo dev2 > /sys/bus/lkd/drivers_probe
```

---

## 第 5 步　引用与卸载

**做什么**：`rmmod lkdbus` 时把剩下的设备都删掉，并等所有 `release` 跑完。

**为什么**：`release` 的代码在你的模块里。模块卸掉后它才执行，就会跳进不存在的内存。

**动手**：`TODO(5)`。
- 卸载时先挡住新的 `add`（在锁下置一个标志，`lkd_add()` 检查它）。
- 用 `bus_find_device(&lkd_bus_type, NULL, NULL, device_match_any)` 循环，逐个 `device_unregister()` 再 `put_device()`。
- 数活着的设备（加一个 `atomic_t`，add 时加、release 时减），`bus_unregister()` 之后 `wait_event()` 到它为 0。

**你应该看到**：`✓ 第 5 步：引用计数与卸载总线`。测试先让 `lkdholder` 拿住 `dev1`，删掉它后 `released` 不变，`rmmod lkdholder` 后才加一。

在调试内核上（先 `env/build-kernel.sh debug`，再 `CONFIG=debug env/lab test ch10/1`），`release` 会被故意推迟几秒。漏了 `wait_event()` 的话，这里可能在卸载后崩溃。

<details><summary>提示</summary>

`wait_event()` 返回和模块代码卸掉之间，理论上 `release` 的最后几条指令还没走完，这个窗口极小。真实的子系统多半让总线代码常驻内核，或让每个设备持有模块引用。

</details>

---

## 做完了？

用调试内核再跑一遍。参考答案在 `solution/`。

## 想更进一步

- 给驱动加一个 `drv_groups` 属性，显示它绑过几次。
- 让 `lkd_device` 的 `probe` 返回 `-EPROBE_DEFER`，看 `/sys/kernel/debug/devices_deferred`。
- 让设备挂在一个父设备下（`dev.parent`），观察 `/sys/devices` 的层次。

回到：[第 10 章](../../README.md)
