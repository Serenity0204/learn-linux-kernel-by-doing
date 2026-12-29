import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "一块缓冲区，三种地址", "本机实测的数字：没有 IOMMU，DMA 地址恰好等于物理地址（别依赖这一点）")

# driver: virtual addresses
f.panel(40, 100, 290, 440, "驱动里的指针（虚拟地址）", PURPLE)
f.box(64, 190, 242, 62, "edu->regs", PURPLE, "ioremap 来的", 15, mono=True)
f.box(64, 402, 242, 62, "edu->coherent", PURPLE, "CPU 用它读写", 15, mono=True)
f.text(185, 514, "只有 CPU 认识", 13, SOFT, "middle")

# physical address space
f.panel(440, 100, 330, 440, "CPU 一侧的物理地址空间", GRAY)
f.text(462, 156, "0x10000000", 13, SOFT, mono=True)
f.box(462, 166, 286, 96, "BAR0：1 MiB 寄存器", ORANGE, "读写它 = 访问设备", 15)
f.text(605, 305, "……", 18, SOFT, "middle")
f.text(462, 340, "0x40000000  RAM 开始", 13, SOFT, mono=True)
f.rect(462, 350, 286, 170, "#F1F5F9", GRAY, rx=6)
f.text(476, 384, "0x42320000", 13, SOFT, mono=True)
f.box(476, 394, 258, 76, "4 KiB 缓冲区", GREEN, "这就是那块内存", 15)

# what the card sees
f.panel(870, 100, 290, 440, "卡的 DMA engine 看到的", ORANGE)
f.text(890, 186, "0x40000", 13, SOFT, mono=True)
f.box(890, 196, 250, 70, "卡内 4 KiB 缓冲区", ORANGE, "只在卡里有意义", 15)
f.text(890, 396, "dma_addr_t", 13, SOFT, mono=True)
f.box(890, 406, 250, 70, "0x42320000", GREEN, "DMA 地址：写进寄存器的值", 16, mono=True)

f.arrow(308, 214, 458, 214, PURPLE)
f.arrow(308, 432, 472, 432, PURPLE)
f.arrow(888, 432, 738, 432, GREEN)
f.line([(1015, 274), (1015, 380)], ORANGE, 2.6, dash="7 5", head=True, tail=True)
f.text(1028, 332, "DMA 搬数据", 14, ORANGE)

f.footer("给 CPU 的是虚拟地址，给设备的是 DMA 地址：两个都由 dma_alloc_coherent() 一次给你")
f.save(__file__, "ch11_address")
