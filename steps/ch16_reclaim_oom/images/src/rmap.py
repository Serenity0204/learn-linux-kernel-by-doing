import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "反向映射：要收走一页，先找到所有指向它的页表项",
        "页表是“虚拟地址 → 页”；回收需要倒过来查。folio->mapping 和 folio->index 就是线索")

f.text(40, 112, "匿名页（fork 之后父子共享）", 16, BLUE, bold=True)
f.box(40, 128, 190, 56, "父进程的 PTE", BLUE)
f.box(40, 204, 190, 56, "子进程的 PTE", BLUE)
f.box(470, 160, 230, 70, "folio", ORANGE, "mapping 最低位置 1", bold=True)
f.arrow(232, 156, 466, 184, GRAY, "正向", dy=-10)
f.arrow(232, 232, 466, 208, GRAY)
f.box(900, 160, 250, 70, "anon_vma", PURPLE, "一棵树：可能映射它的 VMA", mono=True)
f.arrow(702, 195, 896, 195, GREEN, "① folio->mapping")
f.line([(1025, 158), (1025, 122), (250, 122), (250, 142), (234, 142)], GREEN, 2.2, "7 5", head=True)
f.line([(1025, 232), (1025, 264), (250, 264), (250, 246), (234, 246)], GREEN, 2.2, "7 5", head=True)
f.text(640, 284, "② 对每个 VMA：用 index 算出虚拟地址，走页表找到 PTE", 14, GREEN, "middle")

f.line([(32, 308), (1168, 308)], LINE, 1.5)

f.text(40, 340, "文件页（两个进程 mmap 同一个文件）", 16, GRAY, bold=True)
f.box(40, 356, 190, 56, "进程 A 的 PTE", BLUE)
f.box(40, 432, 190, 56, "进程 B 的 PTE", BLUE)
f.box(470, 388, 230, 70, "folio", ORANGE, "mapping 最低位为 0", bold=True)
f.arrow(232, 384, 466, 412, GRAY)
f.arrow(232, 460, 466, 436, GRAY)
f.box(900, 388, 250, 70, "address_space", PURPLE, "i_mmap：映射此文件的 VMA", mono=True)
f.arrow(702, 423, 896, 423, GREEN, "① folio->mapping")
f.line([(1025, 386), (1025, 348), (250, 348), (250, 370), (234, 370)], GREEN, 2.2, "7 5", head=True)
f.line([(1025, 460), (1025, 492), (250, 492), (250, 474), (234, 474)], GREEN, 2.2, "7 5", head=True)

f.footer("找到每个 PTE 之后：看访问位（最近用过吗），要回收就把 PTE 清掉或换成 swap 条目")
f.save(__file__, "ch16_rmap")
