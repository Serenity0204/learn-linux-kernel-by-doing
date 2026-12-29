import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 560, "Identify 交回的 4096 字节", "控制器按固定偏移填好一整页；驱动照偏移取字段（图中的值是 QEMU 8.2.2 给的）")


def row(y, offset, name, value, note, color):
    f.rect(52, y, 90, 36, PALE[color], color, rx=4, sw=1.4)
    f.text(97, y + 23, offset, 14, INK, "middle", mono=True)
    f.rect(142, y, 100, 36, PALE[color], color, rx=4, sw=1.4)
    f.text(192, y + 23, name, 14, INK, "middle", mono=True, bold=True)
    f.text(258, y + 23, value, 13, INK, mono=True, fit=300)
    f.text(52, y + 52, note, 12, SOFT, fit=520)


f.panel(32, 90, 560, 380, "CNS = 1：Identify Controller（控制器是谁）", PURPLE)
row(134, "4", "sn", '"lkd0001             "', "20 字节，空格补满，没有结尾的 NUL", PURPLE)
row(198, "24", "mn", '"QEMU NVMe Ctrl      …"', "40 字节，型号", PURPLE)
row(262, "64", "fr", '"8.2.2   "', "8 字节，固件版本", PURPLE)
row(326, "77", "mdts", "7", "一条命令最多传 2^7 个最小页 = 512 KiB；0 表示不限", ORANGE)
row(390, "525", "vwc", "bit 0 = 1", "有易失写缓存：掉电前要靠 flush 落盘", ORANGE)

f.panel(608, 90, 560, 380, "CNS = 0：Identify Namespace（这块盘多大）", GREEN)


def nrow(y, offset, name, value, note, color):
    f.rect(628, y, 90, 36, PALE[color], color, rx=4, sw=1.4)
    f.text(673, y + 23, offset, 14, INK, "middle", mono=True)
    f.rect(718, y, 100, 36, PALE[color], color, rx=4, sw=1.4)
    f.text(768, y + 23, name, 14, INK, "middle", mono=True, bold=True)
    f.text(834, y + 23, value, 13, INK, mono=True, fit=320)


nrow(134, "0", "nsze", "262144", "", GREEN)
f.text(628, 186, "容量，单位是逻辑块（不是字节，也不一定是 512 字节扇区）", 12, SOFT, fit=520)
nrow(198, "26", "flbas", "低 4 位 = 0", "", GREEN)
f.text(628, 250, "当前用第几种 LBA 格式", 12, SOFT)
nrow(262, "128", "lbaf[0]", "ms = 0, ds = 9", "", GREEN)
nrow(302, "132", "lbaf[1]", "……（其他可选格式）", "", GRAY)
f.text(628, 356, "ds 是块大小的以 2 为底对数：9 → 512 字节；ms 是每块附带的元数据字节数", 12, SOFT, fit=520)
f.line([(848, 234), (900, 234), (900, 258)], GREEN, head=True)
f.text(912, 250, "flbas 选中 lbaf[0]", 13, GREEN)

f.text(628, 404, "容量（字节） = nsze << ds = 262144 × 512 = 128 MiB", 14, INK, mono=False, bold=True, fit=520)
f.text(628, 434, "正好是 vm.conf 里那个磁盘映像的大小", 13, SOFT)
f.footer("一页缓冲区问两次：先问控制器（能做什么），再问 namespace（能放多少）")
f.save(__file__, "identify")
