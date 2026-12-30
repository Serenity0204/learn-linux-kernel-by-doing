# Lab 29/2　最小的 KVM 程序

> **你会做出**：`kvmcon`：一个虚拟机、一个 vCPU、几条 ARM64 指令、一个只靠 MMIO 退出实现的串口，能正常关机。  
> **难度**：★★★☆（约 150 行 C 加 20 条指令）  
> **需要先会**：[第 03 章](../../../ch03_arm64_asm/README.md)的汇编、本章第 8 节

## 目标

```
✓ 第 1 步：kvm api 12, 110 bytes of guest code at 0x80000000
✓ 第 2 步：第一次退出：客户机向 0x9000000 写了 0x68（h）
✓ 第 3 步：客户机打印 hello from EL1，一个字节退出一次
✓ 第 4 步：输入 vmadhojpbl-42，客户机回显 VMADHOJPBL-42
✓ 第 5 步：客户机用 PSCI 关机，42 次 MMIO 退出和内核的记录一致
```

## 准备

```sh
env/build-kernel.sh virt        # 做过 lab 29/1 就已经有了
./env/lab test ch29/2
```

你的电脑上没有 ARM 的 KVM 也没关系：这里是套两层。QEMU 用 `-machine virtualization=on` 模拟出带 EL2 的 CPU，里面的 6.18 内核自己提供 `/dev/kvm`，你的程序在里面建“虚拟机中的虚拟机”。全程软件模拟，比真机慢很多。

测试不只看你打印了什么，还读内核的跟踪点（`kvm_mmio`、`kvm_userspace_exit`），所以字必须真的由客户机写出来。

客户机的地址表：

| 地址 | 含义 |
|---|---|
| `0x80000000` | 64 KiB 内存，程序从这里开始 |
| `0x09000000` | 写一个字节：打印 |
| `0x09000004` | 读 4 字节：下一个输入字节，输入结束返回 0 |

客户机代码是 C 文件里的一段 `asm()`。它是整块拷进客户机内存的，所以只能用相对 PC 的寻址（`adr`，不能用 `ldr x0, =标号`）。标号要保留 `.globl`：这里从 C 引用的局部标号会被链接器解析错（两个标号得到同一个地址，长度算成 0）。

## 第 1 步　虚拟机和内存

**做什么**：打开 `/dev/kvm`，检查 API 版本，建 VM，准备一块内存并放进客户机代码。向 stderr 打印 `kvm api 12, N bytes of guest code at 0x80000000`。

**为什么**：对 KVM 来说，客户机的内存就是你进程里的一段 `mmap`。

**动手**：`create_vm()`。`KVM_GET_API_VERSION`、`KVM_CREATE_VM`、`mmap(MAP_ANONYMOUS)`、`memcpy`、`KVM_SET_USER_MEMORY_REGION`。文档在内核树的 `Documentation/virt/kvm/api.rst`。

**你应该看到**：`✓ 第 1 步：kvm api 12, 110 bytes of guest code at 0x80000000`（字节数取决于你写了多少指令）

## 第 2 步　一个 vCPU，第一次退出

**做什么**：建 vCPU，把 PC 设到 `0x80000000`，跑一次，处理一次 MMIO 写。客户机先只写一个字母 `h`。

**为什么**：这是整个虚拟化的骨架：进客户机、陷出来、看为什么。

**动手**：`create_vcpu()`：`KVM_CREATE_VCPU`、`KVM_ARM_PREFERRED_TARGET`、给 `features` 置 `KVM_ARM_VCPU_PSCI_0_2`、`KVM_ARM_VCPU_INIT`、`KVM_SET_ONE_REG`（寄存器号用 `KVM_REG_ARM_CORE_REG(regs.pc)`）、按 `KVM_GET_VCPU_MMAP_SIZE` 映射 `struct kvm_run`。`run_vcpu()` 里 `KVM_RUN`，看 `exit_reason`。客户机里写串口只能用普通的 `strb w3, [x1]`，带回写的寻址会让 `KVM_RUN` 返回 `ENOSYS`。

<details><summary>提示</summary>

客户机：`mov x1, #0x09000000`，`mov w3, #'h'`，`strb w3, [x1]`，`b .`。
</details>

**你应该看到**：`✓ 第 2 步：第一次退出：客户机向 0x9000000 写了 0x68（h）`

## 第 3 步　打印一行字

**做什么**：变成循环。客户机打印 `hello from EL1`，其中的数字从 `CurrentEL` 读出来（它的位 [3:2] 是当前异常级）。

**为什么**：证明客户机代码跑在 EL1，不是你的程序代劳。

**动手**：`console()` 处理写；`run_vcpu()` 加循环。客户机读字符串可以用 `ldrb w3, [x2], #1`，内存访问用回写没问题，因为它不退出。

**你应该看到**：`✓ 第 3 步：客户机打印 hello from EL1，一个字节退出一次`

## 第 4 步　读输入

**做什么**：客户机不断读 `0x09000004`，把小写字母变大写写回去，读到 0 为止。

**为什么**：MMIO **读**和写不同：你要把值填进 `run->mmio.data`，下一次 `KVM_RUN` 时内核才把它放进客户机寄存器。

**动手**：`console()` 加读分支。

**你应该看到**：`✓ 第 4 步：输入 …，客户机回显 …`

## 第 5 步　干净地关机

**做什么**：客户机用 PSCI 的 `SYSTEM_OFF`（功能号 `0x84000008`，放在 `w0`，执行 `hvc #0`）关机；你收到 `KVM_EXIT_SYSTEM_EVENT`，打印 `guest is off after N MMIO exits`，按相反顺序释放资源，退出码 0。

**为什么**：真的固件接口也是这样；Linux 客户机关机走的就是它。

**动手**：客户机末尾加 `hvc`；`run_vcpu()` 处理 `KVM_SYSTEM_EVENT_SHUTDOWN`；写 `destroy()`。

**你应该看到**：`✓ 第 5 步：客户机用 PSCI 关机，42 次 MMIO 退出和内核的记录一致`

## 做完了？

在 `./env/lab shell ch29/2` 里打开跟踪，亲眼看一次往返：

```sh
echo 1 > /sys/kernel/tracing/events/kvm/enable
echo -n ab | ./user/kvmcon
grep -E "kvm_(entry|exit|guest_fault|mmio|userspace)" /sys/kernel/tracing/trace | head -9
```

本书环境的输出（截取，前几列省略）：

```
kvm_entry: PC: 0x0000000080000000
kvm_exit: TRAP: HSR_EC: 0x0020 (IABT_LOW), PC: 0x0000000080000000
kvm_guest_fault: ipa 0x80000000, hsr 0x82000005, hxfar 0x80000000, pc 0x00000080000000
kvm_entry: PC: 0x0000000080000000
kvm_exit: TRAP: HSR_EC: 0x0024 (DABT_LOW), PC: 0x0000000080000010
kvm_guest_fault: ipa 0x9000000, hsr 0x93030045, hxfar 0x9000000, pc 0x00000080000010
kvm_mmio: mmio write len 1 gpa 0x9000000 val 0x68
kvm_userspace_exit: reason KVM_EXIT_MMIO (6)
kvm_entry: PC: 0x0000000080000010
```

你那里可能还夹着中断引起的 `kvm_exit: IRQ`，行数和顺序会有出入。第一次缺页不是你的设备：是取第一条指令时 stage-2 还没有映射（IABT），内核自己填好就回去了。

## 想更进一步

- 把 `my/` 旁边 `vm.conf` 里的那一行改成 `QEMU_ARGS='-machine virtualization=on -cpu cortex-a76'`（看完改回来），进虚拟机看 `dmesg | grep "mode initialized"`：变成 VHE。
- 量一次退出要多久：让客户机写一万次，计时。
- 用 `KVM_IOEVENTFD` 把写串口改成不回用户态。

回到：[第 29 章](../../README.md)
