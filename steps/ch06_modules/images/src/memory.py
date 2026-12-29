import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 600, "whereami.ko 装进内存以后", "地址来自本章的 demo（nokaslr）。权限相同的节归到一块，每块占整页")

# file
f.panel(32, 100, 230, 390, "文件里的节", GRAY)
secs = [(".text", PURPLE), (".rodata", BLUE), (".data / .bss", GOLD), (".init.text", GRAY), (".init.data", GRAY),
        (".rela.*  .symtab", GRAY), (".modinfo", GRAY)]
for i, (s, c) in enumerate(secs):
    f.box(52, 148 + i * 46, 190, 36, s, c, size=14, mono=True)

f.arrow(266, 296, 296, 296, PURPLE)

f.text(530, 122, "模块区（4 KiB 一格，块之间隔一个空页）", 15, anchor="middle", bold=True)
mem = [("e10000", ".text", "只读 + 可执行", PURPLE, False),
       ("e12000", ".data .bss", "可写，不可执行", GOLD, False),
       ("e14000", ".rodata", "只读", BLUE, False),
       ("e16000", ".init.text", "init() 返回后释放", GRAY, True),
       ("e18000", ".init.data", "init() 返回后释放", GRAY, True)]
for i, (addr, name, perm, c, gone) in enumerate(mem):
    y = 148 + i * 66
    f.text(318, y + 30, "0xffff800078" + addr, 14, mono=True)
    f.rect(500, y, 280, 48, WHITE if gone else PALE[c], c, dash="6 4" if gone else None)
    f.text(512, y + 30, name, 15, mono=True, bold=True)
    f.text(768, y + 30, perm, 13, RED if gone else INK, "end")
f.text(530, 502, "lsmod 的 Size 12288 = 前三块；虚线两块已经还给内核", 14, anchor="middle")

f.panel(860, 100, 308, 390, "内核镜像", PURPLE)
f.box(884, 180, 260, 52, "_printk", PURPLE, "0xffff80008009b118", mono=True)
f.line([(784, 172), (822, 172), (822, 206), (880, 206)], PURPLE, head=True)
f.text(1014, 268, "say() 里的 bl 指令", 14, anchor="middle", bold=True)
f.text(1014, 296, "文件里：94000000", 14, anchor="middle", mono=True)
f.text(1014, 322, "内存里：95ca2c38", 14, RED, "middle", mono=True)
f.text(1014, 364, "相距约 115 MiB", 14, anchor="middle")
f.text(1014, 390, "bl 最远跳 ±128 MiB", 14, anchor="middle")
f.text(1014, 426, "跳不到时经过模块的 .plt", 13, SOFT, "middle")

f.footer("装载 = 给每一节找地方、把缺的地址填进指令、收紧页权限、扔掉只用一次的部分")
f.save(__file__, "ch06_memory")
