import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 640, "模块就是开进商场里的快闪店", "进场要过审核，接上商场的水电，店里有客人时不能撤")

# the loading dock
f.panel(32, 100, 228, 420, "仓库：磁盘", GRAY)
f.rect(62, 165, 168, 120, PALE[GOLD], GOLD)
f.text(146, 195, "打包好的摊位", 15, anchor="middle", bold=True)
f.text(146, 222, "hello.ko", 15, anchor="middle", mono=True)
f.text(146, 248, "货架、招牌、清单", 13, SOFT, "middle")
f.text(146, 268, "还没接水电", 13, SOFT, "middle")
f.person(146, 380)
f.text(146, 456, "insmod：把箱子送到门口", 13, anchor="middle")

# the gate
f.rect(296, 100, 130, 420, PALE[RED], RED, rx=12)
f.text(361, 130, "进场审核", 16, RED, "middle", bold=True)
for i, (a, b) in enumerate([("签名", "谁打的包"), ("版本", "尺寸对得上吗"), ("重名", "这家店开了吗"), ("清单", "要的水电有吗")]):
    f.rect(310, 160 + i * 84, 102, 62, WHITE, RED, rx=8, sw=1.3)
    f.text(361, 186 + i * 84, a, 15, anchor="middle", bold=True)
    f.text(361, 208 + i * 84, b, 12, SOFT, "middle")
f.arrow(232, 225, 294, 225, GOLD)
f.arrow(428, 310, 466, 310, GREEN)

# the mall
f.panel(470, 100, 698, 420, "商场：内核（一个地址空间，一套权限）", PURPLE)
f.rect(494, 152, 310, 120, PALE[GRAY], GRAY)
f.text(649, 180, "固定店铺：编进内核的部分（=y）", 14, anchor="middle", bold=True)
for i, s in enumerate(["调度器", "内存管理", "VFS"]):
    f.box(508 + i * 96, 200, 88, 46, s, GRAY, size=14)
f.rect(828, 152, 316, 120, PALE[BLUE], BLUE)
f.text(986, 180, "总服务台：导出符号表", 14, anchor="middle", bold=True)
f.text(986, 208, "_printk     在 3 号楼", 14, anchor="middle", mono=True)
f.text(986, 232, "kmalloc…    在 5 号楼", 14, anchor="middle", mono=True)
f.text(986, 258, "只有登记过的才查得到", 12, SOFT, "middle")

f.rect(494, 314, 310, 182, PALE[GREEN], GREEN)
f.text(649, 342, "快闪店：hello 模块", 15, anchor="middle", bold=True)
f.box(508, 358, 134, 50, "开业：init", GREEN, "办完就撤掉", size=14)
f.box(656, 358, 134, 50, "撤场：exit", GREEN, "rmmod 时调用", size=14)
f.person(548, 434, s=0.8)
f.person(596, 434, s=0.8)
f.text(720, 446, "店里有 2 位客人", 14, anchor="middle")
f.text(720, 468, "引用计数 = 2", 14, RED, "middle", bold=True)
f.line([(804, 380), (986, 380), (986, 274)], BLUE, head=True)
f.text(896, 372, "按清单接水电（重定位）", 13, BLUE, "middle")
f.text(986, 430, "快闪店出了事故", 14, RED, "middle", bold=True)
f.text(986, 454, "整个商场一起停业", 14, RED, "middle")
f.text(986, 478, "（模块里没有隔离）", 12, SOFT, "middle")

f.footer("模块装进去之后就是内核的一部分：权限一样大，写错了一样让整台机器出错")
f.save(__file__, "ch06_shop")
