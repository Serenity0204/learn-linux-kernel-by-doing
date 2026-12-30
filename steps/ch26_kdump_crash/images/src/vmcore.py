from _common import *

f = Fig(1200, 570, "vmcore 就是一个 ELF 核心转储文件", "本章 lab 抓到的一份：384 MiB 的虚拟机，除去 128 MiB 预留区")
f.text(32, 112, "文件里的内容（从文件头到文件尾）", 15, bold=True)
parts = [(32, 150, "ELF 头", "类型 CORE", GRAY), (186, 270, "PT_NOTE", "寄存器＋vmcoreinfo", GOLD),
         (460, 180, "PT_LOAD", "内核镜像 21 MiB", PURPLE), (644, 400, "PT_LOAD", "线性映射的前段 248 MiB", BLUE),
         (1048, 120, "PT_LOAD", "后段 8 MiB", BLUE)]
for x, w, head, sub, c in parts:
    f.box(x, 126, w, 76, head, c, sub, 16, bold=True)

f.panel(32, 244, 540, 216, "NT_PRSTATUS：每个 CPU 一份", GOLD)
f.text(56, 306, "崩溃那一刻的 x0–x30、sp、pc、pstate", 14)
f.text(56, 334, "和当时运行的任务的 pid", 14)
f.text(56, 374, "崩溃的 CPU 存自己的现场；", 14, SOFT)
f.text(56, 400, "其他 CPU 被它用中断叫停时各自保存。", 14, SOFT)

f.panel(612, 244, 556, 216, "VMCOREINFO：读懂内存的“说明书”", GOLD)
for i, s in enumerate(["OSRELEASE=6.18.71", "BUILD-ID=188367fec432…", "PAGESIZE=4096",
                       "SYMBOL(_stext)=ffff800080010000", "KERNELOFFSET=0"]):
    f.text(636, 306 + 28 * i, s, 14, mono=True)
f.text(1144, 306, "哪个内核", 13, SOFT, "end")
f.text(1144, 334, "对版本用", 13, SOFT, "end")
f.text(1144, 418, "KASLR 偏移", 13, SOFT, "end")
f.footer("vmcore 只有内存和寄存器；类型、行号、结构体长什么样，要靠带调试信息的 vmlinux")
f.save(__file__, "ch26_vmcore")
