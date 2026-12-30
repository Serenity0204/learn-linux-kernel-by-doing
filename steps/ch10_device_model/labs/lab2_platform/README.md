# Lab 10/2　platform 驱动、设备树、GPIO 和 I2C

> **你会做出**：给虚拟机「焊」上一块面板：一段寄存器、两个属性、一盏接在 GPIO 上的 LED、一个 I2C 温度传感器。你改设备树描述它，再写两个驱动。  
> **难度**：★★★  
> **需要先会**：[Lab 10/1](../lab1_bus/README.md)、[第 10 章](../../README.md) 第 5–8 节

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：设备树节点与 compatible：probe 被调用
✓ 第 2 步：资源：映射寄存器
✓ 第 3 步：从设备树读属性
✓ 第 4 步：用 gpiod 控制 LED
✓ 第 5 步：I2C 传感器的驱动
✓ 第 6 步：probe 延后：等传感器就绪
```

---

## 准备

```bash
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # set up in chapter 01
sudo apt install device-tree-compiler          # for dtc; env/setup.sh installs it too
env/lab test ch10/2 1     # fails for now
```

**你改三个文件：`my/board.dtsi`、`my/lkdpanel.c`、`my/lkdtemp.c`。**

这台虚拟机和别的 lab 不一样：`vm.conf` 启动前先让 QEMU 导出它的设备树，拼上你的 `board.dtsi`，编译后用 `-dtb` 启动。`board.dtsi` 语法错了，在启动前就会报出行号。

硬件清单：

| 东西 | 怎么描述 | 驱动里怎么看 |
|---|---|---|
| 寄存器 | 物理地址 `0x0a000000`，长 `0x200`（原是一个空的 virtio 槽位，偏移 0 读出魔数 `0x74726976`） | `lkdpanel.c` |
| LED | PL061 的第 0 号线，低电平点亮 | `lkdpanel.c` |
| 传感器 | 软件模拟的 I2C 控制器（`fakei2c.c`，给好的）上地址 `0x48` | `lkdtemp.c` |

传感器寄存器见 `lkdtemp.h`：`0x00` 整数度，`0x01` 小数部分（1/256 度），`0x0f` 恒为 `0x5a`。

I2C 核心已经编进实验室内核（`CONFIG_I2C=y`），模块只有你写的和给好的这几个。装载顺序（测试也这么装）：`fakei2c.ko`、`lkdtemp.ko`、`lkdpanel.ko`。

---

## 第 1 步　让 probe 被调用

**做什么**：在 `board.dtsi` 里加 `lkd-panel@a000000` 节点；驱动里写匹配表。

**为什么**：设备树节点和驱动只靠 `compatible` 字符串认识彼此。

**动手**：`TODO(1)`。
- 节点里要有 `compatible = "lkd,panel";` 和 `reg`。根节点的 `#address-cells`、`#size-cells` 都是 2。
- `lkdpanel.c`：`of_device_id` 表、`MODULE_DEVICE_TABLE(of, ...)`、`.of_match_table`。

**你应该看到**（起始代码先是这样）：

```
✗ 第 1 步：设备树节点与 compatible：probe 被调用
    no platform device /sys/bus/platform/devices/a000000.lkd-panel: is the node in board.dtsi?
```

节点一加，设备在开机时就存在了，即使还没装任何模块（`env/lab shell ch10/2`）：

```
# cat /sys/bus/platform/devices/a000000.lkd-panel/uevent
OF_NAME=lkd-panel
OF_FULLNAME=/lkd-panel@a000000
OF_COMPATIBLE_0=lkd,panel
OF_COMPATIBLE_N=1
MODALIAS=of:Nlkd-panelT(null)Clkd,panel
```

<details><summary>提示</summary>

`reg = <0x0 0x0a000000 0x0 0x200>;`。

</details>

---

## 第 2 步　资源

**做什么**：在 `probe` 里映射寄存器，让 `magic` 读出真实的值。

**为什么**：驱动里不写任何地址。地址来自设备树，经 platform 设备的资源传进来。

**动手**：`TODO(2)`：`devm_platform_ioremap_resource(pdev, 0)`，结果用 `IS_ERR()` 检查。`magic_show` 已经写好。

**你应该看到**：`✓ 第 2 步：资源：映射寄存器`。`/proc/iomem` 里多出一行 `0a000000-0a0001ff : a000000.lkd-panel lkd-panel@a000000`。

---

## 第 3 步　属性

**做什么**：读 `lkd,label`（字符串，必须有）和 `lkd,period-ms`（数，可选，默认 500）。节点里写 `"front"` 和 `250`。

**为什么**：同一个驱动，不同板子给不同参数。

**动手**：`TODO(3)`：`device_property_read_string()`、`device_property_read_u32()`。必需属性缺失时用 `dev_err_probe()` 返回错误。`device_property_read_u32()` 失败时不改目标变量，可以先赋默认值。

**你应该看到**：`✓ 第 3 步：从设备树读属性`。

---

## 第 4 步　GPIO

**做什么**：点亮和熄灭 LED：`echo 1 > .../led`。

**为什么**：这是嵌入式里出现最多的操作。

**动手**：`TODO(4)`。
- 节点里：`led-gpios = <&{/pl061@9030000} 0 1>;`（线号 0；1 表示 `GPIO_ACTIVE_LOW`）。
- `probe`：`devm_gpiod_get(dev, "led", GPIOD_OUT_LOW)`。名字 `"led"` 对应属性 `led-gpios`。
- `led_store`：`kstrtobool()`，`gpiod_set_value_cansleep()`，记下 `led_state`。

**你应该看到**：`✓ 第 4 步：用 gpiod 控制 LED`。`/sys/kernel/debug/gpio` 里，熄灭和点亮时分别是：

```
 gpio-0   (                    |led                 ) out hi ACTIVE LOW
 gpio-0   (                    |led                 ) out lo ACTIVE LOW
```

`gpiod_set_value(1)` 是逻辑上的「开」，引脚是低电平。

---

## 第 5 步　I2C 传感器

**做什么**：在 `lkd-i2c` 节点下加传感器，写 `lkdtemp` 驱动，提供 `temp_mc`（毫摄氏度）。

**为什么**：I2C 是板子上传感器、电源芯片最常用的总线。I2C 设备也靠设备树描述。

**动手**：`TODO(5)`。
- `board.dtsi`：`temp@48 { compatible = "lkd,temp"; reg = <0x48>; };`。I2C 节点的 `reg` 是总线地址，不是内存地址。
- `lkdtemp.c`：`of_device_id` 表和 `i2c_device_id`（名字 `temp`）。
- `probe(client)`：`i2c_check_functionality()`，读 ID（`i2c_smbus_read_byte_data()`），不是 `0x5a` 返回 `-ENODEV`。
- `temp_mc`：整数 ×1000 加小数 ×1000/256；属性放进 `driver.dev_groups`。读寄存器可能返回负的错误码。

**你应该看到**：`✓ 第 5 步：I2C 传感器的驱动`。

```
# cat /sys/bus/i2c/devices/0-0048/temp_mc /sys/bus/i2c/devices/0-0048/modalias
23500
of:NtempT(null)Clkd,temp
```

<details><summary>提示</summary>

设备叫 `0-0048`：总线号 0，地址 0x48。节点 `reg` 写错，probe 里读到 `-ENXIO`（没人应答）。

</details>

---

## 第 6 步　延后 probe

**做什么**：面板通过 `lkd,sensor = <&temp>;` 指向传感器。传感器的驱动没到时，面板的 `probe` 返回 `-EPROBE_DEFER`；到了自动再试。

**为什么**：依赖别人是常态，模块装载顺序谁也不能保证。

**动手**：`TODO(6)`。
- 节点里给传感器加标签 `temp:`，面板节点加 `lkd,sensor`。
- 驱动：`of_parse_phandle()` 找节点（没有这个属性就跳过）；`of_find_i2c_device_by_node()` 找 client，`device_is_bound()` 看它绑了驱动没有，否则 `return dev_err_probe(dev, -EPROBE_DEFER, ...)`。
- 查找会拿一个引用：用 `devm_add_action_or_reset()` 记账归还。
- 绑定后让面板依赖传感器：`device_link_add(dev, &client->dev, DL_FLAG_AUTOREMOVE_CONSUMER)`。之后传感器驱动解绑，面板先被解绑。
- `sensor_mc` 直接用 `i2c_smbus_read_byte_data()` 读，不要调用 `lkdtemp` 模块里的函数，否则面板模块反过来依赖它，装载顺序就固定了。

**你应该看到**：`✓ 第 6 步：probe 延后：等传感器就绪`。先装面板、后装传感器时：

```
# insmod fakei2c.ko; insmod lkdpanel.ko
# cat /sys/kernel/debug/devices_deferred
a000000.lkd-panel	lkdpanel: sensor has no driver yet
# insmod lkdtemp.ko
# cat /sys/kernel/debug/devices_deferred
```

注意：`rmmod lkdtemp` 把面板解绑后，面板**不会**进延后名单，再装 `lkdtemp` 也不会自动回来，要手动 `echo a000000.lkd-panel > /sys/bus/platform/drivers/lkdpanel/bind`。测试就是这么做的。

---

## 做完了？

用调试内核跑一遍：`env/build-kernel.sh debug`，然后 `CONFIG=debug env/lab test ch10/2`。参考答案在 `solution/`。

## 想更进一步

- 让 `period_ms` 控制 LED 闪烁（[第 23 章](../../../ch23_bottom_half/README.md)的定时器或工作队列）。
- 在节点里加 `status = "disabled";`，看设备消失。
- 读 `drivers/hwmon/lm75.c`：真实的 I2C 温度传感器驱动。

回到：[第 10 章](../../README.md)
