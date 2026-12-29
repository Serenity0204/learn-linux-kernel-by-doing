import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "总线就是中介所：设备和驱动在这里登记、配对",
        "谁先到都可以：后来的一方去翻另一方的名册")
f.panel(32, 100, 320, 340, "驱动：会干活的人", BLUE)
for i, (name, skill) in enumerate([("lkdpanel", "会：lkd,panel"), ("lkdser", "会：1b36:0002"), ("lkdtemp", "会：lkd,temp")]):
    y = 170 + i * 92
    f.person(78, y, BLUE, 0.9)
    f.box(120, y - 18, 208, 58, name, BLUE, sub=skill, mono=True)
f.panel(440, 100, 320, 340, "总线：中介所（bus）", PURPLE)
f.box(470, 160, 260, 62, "match()", PURPLE, sub="名片和岗位要求对得上吗？", mono=True)
f.box(470, 250, 260, 62, "probe()", PURPLE, sub="对上了：上岗，能干下来才算数", mono=True)
f.box(470, 340, 260, 62, "名册：两份链表", PURPLE, sub="已登记的设备、已登记的驱动")
f.panel(848, 100, 320, 340, "设备：等人来管的岗位", ORANGE)
for i, (name, req) in enumerate([("a000000.lkd-panel", "要：lkd,panel"), ("0000:00:02.0", "要：1b36:0002"), ("0-0048", "要：lkd,temp")]):
    y = 152 + i * 92
    f.box(874, y, 268, 58, name, ORANGE, sub=req, mono=True)
f.arrow(352, 271, 440, 271, BLUE, label="登记")
f.arrow(848, 271, 760, 271, ORANGE, label="登记")
f.footer("驱动只说「我会什么」，设备只说「我是什么」；地址、中断号写在设备上，不写死在驱动里。")
f.save(__file__, "ch10_agency")
