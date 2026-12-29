"""The analogy: a meeting room, a reading room and a notice board."""
import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "办公楼里的三种共享办法", "等的人坐下睡觉；看公告的人根本不用等")

# 1. meeting room = mutex
f.panel(32, 92, 360, 380, "单人会议室：mutex", PURPLE)
f.rect(60, 140, 130, 120, PALE[PURPLE], PURPLE, rx=6)
f.person(125, 172, PURPLE)
f.text(125, 250, "里面的人拿着钥匙", 13, anchor="middle")
f.rect(196, 170, 8, 60, PURPLE)
for i, x in enumerate((240, 298, 356)):
    f.rect(x - 24, 232, 48, 10, GRAY, rx=3)
    f.person(x, 188, GRAY, 0.9)
    f.text(x, 262, "zzz", 13, SOFT, "middle", mono=True)
f.text(212, 312, "门外的人按号坐着睡", 15, anchor="middle")
f.text(212, 338, "出来的人只叫醒队首的一个", 15, anchor="middle")
f.text(212, 372, "钥匙只能由拿的人交还", 14, SOFT, "middle")
f.text(212, 398, "里面的人正在忙、马上出来时，", 14, SOFT, "middle")
f.text(212, 420, "门口先站着等一会儿（乐观自旋）", 14, SOFT, "middle")

# 2. reading room = rwsem
f.panel(420, 92, 360, 380, "阅览室：rw_semaphore", BLUE)
f.rect(446, 140, 308, 120, PALE[BLUE], BLUE, rx=6)
for x in (496, 576, 656, 716):
    f.person(x, 176, BLUE, 0.9)
f.text(600, 248, "读者可以同时进很多个", 13, anchor="middle")
f.person(520, 300, ORANGE, 0.9)
f.text(560, 312, "打扫的人（写者）在门口等", 14)
f.text(560, 334, "他要一个人独占整间屋", 13, SOFT)
f.text(600, 380, "他一来排队，后来的读者", 15, anchor="middle")
f.text(600, 404, "就得排在他后面，不能插进去", 15, anchor="middle")
f.text(600, 440, "否则他可能永远等不到空屋", 14, SOFT, "middle")

# 3. notice board = RCU
f.panel(808, 92, 360, 380, "公告栏：RCU", GREEN)
f.rect(840, 144, 130, 110, PALE[GRAY], GRAY, rx=4)
f.text(905, 176, "旧公告", 16, GRAY, "middle", bold=True)
f.text(905, 204, "还有人在看", 13, SOFT, "middle")
f.text(905, 228, "等他们看完再撕", 13, SOFT, "middle")
f.rect(1006, 144, 130, 110, PALE[GREEN], GREEN, rx=4)
f.text(1071, 176, "新公告", 16, GREEN, "middle", bold=True)
f.text(1071, 204, "整张写好", 13, SOFT, "middle")
f.text(1071, 228, "再一次贴上", 13, SOFT, "middle")
f.person(905, 288, BLUE, 0.9)
f.person(1071, 288, BLUE, 0.9)
f.text(905, 350, "先来的看旧的", 13, anchor="middle")
f.text(1071, 350, "后来的看新的", 13, anchor="middle")
f.text(988, 390, "看的人不登记、不上锁、不等待", 15, anchor="middle")
f.text(988, 416, "换公告的人多干活：另写一张，", 14, SOFT, "middle")
f.text(988, 438, "并等旧读者走光（宽限期）", 14, SOFT, "middle")

f.footer("会睡的锁让 CPU 去干别的；RCU 让读的一方几乎不花钱，代价全给写的一方")
f.save(__file__, "ch21_scene")
