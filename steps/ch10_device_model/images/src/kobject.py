import _common  # noqa: F401
from draw import *

f = Fig(1200, 580, "一层套一层：kobject 管生死，并在 sysfs 里占一个目录",
        "左：内存里的结构体（container_of 从里往外找）；右：它在 /sys 里的样子")
f.rect(32, 100, 560, 372, PALE[BLUE], BLUE, rx=14)
f.text(52, 130, "struct lkd_device      （你的总线）", 16, BLUE, bold=True, mono=True)
f.text(52, 158, "type = \"echo\"", 14, mono=True)
f.rect(62, 176, 500, 278, PALE[PURPLE], PURPLE, rx=12)
f.text(82, 204, "struct device dev     （driver core）", 15, PURPLE, bold=True, mono=True)
f.text(82, 232, "bus    driver    release    devres", 14, mono=True)
f.rect(92, 252, 440, 182, WHITE, GOLD, rx=10)
f.text(112, 280, "struct kobject kobj", 15, GOLD, bold=True, mono=True)
rows = [("kref", "引用计数，到 0 调 release"), ("parent", "父对象，决定目录放在哪"),
        ("ktype", "这类对象的 release 和属性读写"), ("sd", "sysfs 里的目录节点")]
for i, (a, b) in enumerate(rows):
    y = 312 + i * 30
    f.text(112, y, a, 14, mono=True)
    f.text(190, y, b, 14, SOFT)
f.panel(668, 100, 500, 372, "/sys", GRAY)
tree = [(0, "devices/", INK), (1, "dev0/          ← kobj 的目录", GOLD), (2, "type  driver_override  uevent", SOFT),
        (2, "driver  -> ../../bus/lkd/drivers/lkdecho", SOFT), (0, "bus/lkd/", INK),
        (1, "devices/dev0  -> 上面那个目录", SOFT), (1, "drivers/lkdecho/", SOFT)]
for i, (depth, s, c) in enumerate(tree):
    f.text(694 + depth * 28, 168 + i * 40, s, 14, c, mono=True)
f.arrow(532, 298, 716, 214, GOLD)
f.footer("拿到指针就 get，用完就 put；最后一个 put 才会调 release，那里才能 kfree。")
f.save(__file__, "ch10_kobject")
