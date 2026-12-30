from _common import *

f = Fig(1200, 560, "现场坏了，就别让现场里的人拍照", "kdump 事先留一间锁好的小屋，出事时换一个没受伤的内核来取证")

# the wrecked building: the old kernel's memory
f.rect(32, 96, 790, 350, WHITE, RED, rx=12, shadow=True)
f.text(52, 126, "出事的大楼：原来的内核占用的内存（它已经信不过）", 16, RED, bold=True)
rooms = [(60, 150, "进程的栈"), (250, 150, "task_struct"), (440, 150, "slab 对象"), (630, 150, "锁"),
         (60, 270, "页表"), (250, 270, "模块代码"), (440, 270, "内核日志"), (630, 270, "页缓存")]
for x, y, s in rooms:
    f.box(x, y, 165, 92, s, GRAY)
f.line([(150, 150), (175, 185), (160, 205), (190, 242)], RED, 3)
f.line([(505, 150), (480, 190), (515, 212), (500, 242)], RED, 3)
f.text(427, 412, "一个字节都不改，原样当证物", 15, SOFT, "middle")

# the reserved room
f.rect(860, 96, 308, 350, PALE[GREEN], GREEN, rx=12, shadow=True)
f.text(1014, 126, "预留的小屋 crashkernel=", 16, GREEN, "middle", bold=True)
f.person(940, 196, GREEN, 1.3)
f.rect(990, 206, 84, 56, INK, rx=8)
f.circle(1032, 234, 19, PALE[BLUE], WHITE)
f.text(1014, 300, "捕获内核＋小根文件系统", 15, INK, "middle")
f.text(1014, 326, "平时锁着，谁也不用", 14, SOFT, "middle")
f.box(886, 352, 256, 64, "照片：vmcore", GOLD, "带回自己的电脑慢慢看")

f.arrow(822, 214, 858, 214, RED)
f.footer("取证的工具要事先装好、放在出事者碰不到的地方：崩溃之后再装就晚了")
f.save(__file__, "ch26_scene")
