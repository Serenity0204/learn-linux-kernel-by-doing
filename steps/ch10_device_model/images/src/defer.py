import _common  # noqa: F401
from draw import *

f = Fig(1200, 520, "probe 延后：依赖没到齐，先排队，有人绑定成功就再试一次",
        "面板驱动要读传感器；这里故意先装面板驱动")
f.line([(60, 260), (1150, 260)], GRAY, head=True)
f.text(1150, 290, "时间", 13, SOFT, "end")
events = [(170, "insmod lkdpanel", "probe 面板", BLUE, True),
          (400, "返回 -EPROBE_DEFER", "进 deferred 名单", RED, False),
          (640, "insmod lkdtemp", "传感器绑定成功", BLUE, True),
          (880, "driver core 触发重试", "名单里的逐个再 probe", PURPLE, False),
          (1060, "面板 probe 成功", "离开名单", GREEN, True)]
for x, a, b, c, up in events:
    f.circle(x, 260, 9, c)
    if up:
        f.line([(x, 250), (x, 208)], c)
        f.box(x - 100, 146, 200, 62, a, c, sub=b)
    else:
        f.line([(x, 270), (x, 312)], c)
        f.box(x - 110, 312, 220, 62, a, c, sub=b)
f.line([(400, 396), (880, 396)], RED, dash="6 5")
f.text(640, 420, "/sys/kernel/debug/devices_deferred 里能看到它和原因", 14, RED, "middle")
f.footer("-EPROBE_DEFER 不是失败，是「过会儿再来」；驱动因此不用关心模块的装载顺序。")
f.save(__file__, "ch10_defer")
