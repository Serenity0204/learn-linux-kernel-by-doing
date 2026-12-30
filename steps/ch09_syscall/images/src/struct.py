from _common import *

f = Fig(1200, 590, "带大小的结构体：新老程序和新老内核都能对上话", "copy_struct_from_user(dst, ksize, src, usize)：usize 是用户说的大小，ksize 是内核认识的大小")
U, K = 210, 520


def row(y, title, user, kern, note, color):
    f.text(32, y + 26, title, 16, color, bold=True)
    f.text(U - 10, y + 26, "用户给的", 13, SOFT, "end")
    f.cells(U, y + 4, 52, 34, user, BLUE, 12, False)
    f.text(U - 10, y + 76, "内核看到的", 13, SOFT, "end")
    f.cells(U, y + 54, 52, 34, kern, PURPLE, 12, False)
    f.rect(690, y + 4, 478, 84, PALE[color], color)
    f.text(710, y + 36, note[0], 15, INK)
    f.text(710, y + 64, note[1], 14, SOFT)


v0 = ["flags", "src", "dst", "len"]
row(100, "一样大", v0, v0, ("整块复制", "usize == ksize"), GREEN)
row(224, "老程序", v0, v0 + [("0", GRAY)], ("内核新增的字段补 0", "usize < ksize；0 必须表示“和从前一样”"), GREEN)
row(348, "新程序", v0 + [("0", GRAY)], v0, ("尾部全是 0：没用新功能，照常办", "usize > ksize；只复制认识的部分"), GOLD)
f.text(32, 494, "尾部非 0", 16, RED, bold=True)
f.cells(U, 472, 52, 34, v0 + [("7", RED)], BLUE, 12, False)
f.rect(690, 468, 478, 42, PALE[RED], RED)
f.text(710, 495, "返回 -E2BIG：它要的东西，这个内核给不了", 15, INK)
f.footer("新字段只能加在末尾，并且全 0 表示旧行为。这样一个系统调用号能用很多年。")
f.save(__file__, "ch09_struct")
