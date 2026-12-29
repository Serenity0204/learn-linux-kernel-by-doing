import _common  # noqa: F401
from draw import *

f = Fig(1200, 700, "一个 arm64 进程的地址空间（48 位，静态链接的小程序）",
        "地址取自 vmademo layout 的一次真实输出；开着 ASLR，每次运行堆、mmap、栈的位置都不同")
X, W = 430, 340
f.text(X + W / 2, 98, "高地址　0x0001 0000 0000 0000（256 TiB）", 13, SOFT, "middle")


def seg(y, h, name, color, addr, note, dash=None):
    f.rect(X, y, W, h, PALE[color] if not dash else WHITE, color, rx=4, dash=dash)
    f.text(X + W / 2, y + h / 2 + 5, name, 15, anchor="middle", fit=W - 12)
    if addr:
        f.text(X - 16, y + h / 2 + 5, addr, 13, anchor="end", mono=True)
    if note:
        f.text(X + W + 24, y + h / 2 + 5, note, 13, SOFT)


seg(110, 46, "栈 [stack]", BLUE, "0xffffcae5e000", "向低地址长，上限 ulimit -s（常见 8 MiB）")
seg(156, 44, "空隙（随机）", GRAY, "", "", "5 4")
seg(200, 34, "[vdso]　[vvar]", PURPLE, "0xffffa6b3a000", "内核给的代码和数据：取时间不用陷入内核")
seg(238, 56, "mmap 区：大块 malloc、共享库", GREEN, "0xffffa6a39000", "新映射从 mmap_base 往低地址找空位")
seg(294, 110, "巨大的空洞", GRAY, "", "约 256 TiB 的地址，一张卡都没有：碰到就是 SIGSEGV", "5 4")
seg(404, 44, "堆 [heap]", GREEN, "0x00003c237000", "brk 往上推它")
seg(448, 24, "空隙（随机）", GRAY, "", "", "5 4")
seg(472, 36, ".bss（清零的全局变量）", BLUE, "0x0000004c2000", "匿名")
seg(508, 36, ".data / 只读数据", BLUE, "0x0000004bb000", "来自可执行文件，私有映射")
seg(544, 36, ".text（代码）r-x", BLUE, "0x000000400000", "来自可执行文件")
seg(580, 22, "", GRAY, "0", "地址 0 一带不让映射：空指针一碰就出错", "5 4")
f.arrow(X + W - 30, 158, X + W - 30, 184, BLUE)
f.arrow(X + W - 30, 402, X + W - 30, 374, GREEN)
f.footer("内核那一半地址（0xffff 0000 … 起）不在任何 VMA 里：VMA 只描述用户空间")
f.save(__file__, "ch14_layout")
