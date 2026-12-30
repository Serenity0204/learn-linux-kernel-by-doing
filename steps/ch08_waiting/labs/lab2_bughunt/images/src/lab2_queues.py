import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 540, "bug5：poll 在一扇门口等，喊话在另一扇门口", "信箱 /dev/bug5 里有两个等待队列，地址相差 0x18")

f.panel(420, 100, 360, 320, "struct box", PURPLE)
f.box(450, 150, 300, 80, "readq", PURPLE, sub="…062840：等消息", mono=True, size=17)
f.box(450, 300, 300, 80, "writeq", PURPLE, sub="…062858：等信箱空出来", mono=True, size=17)

f.box(40, 150, 250, 80, "poll(POLLOUT)", BLUE, sub="box_poll() 只登记了 readq", mono=True)
f.arrow(290, 190, 450, 190, BLUE)
f.text(355, 178, "登记", 14, BLUE, "middle")
f.line([(165, 234), (165, 340), (450, 340)], RED, 2.2, dash="7 6", head=True)
f.text(300, 326, "缺的就是这一条登记", 14, RED, "middle", bold=True)

f.box(900, 150, 260, 80, "box_write()", GREEN, sub="放下消息后 wake_up", mono=True)
f.arrow(900, 190, 750, 190, GREEN)
f.text(828, 178, "唤醒", 14, GREEN, "middle")
f.box(900, 300, 260, 80, "take()", GREEN, sub="取走消息后 wake_up", mono=True)
f.arrow(900, 340, 750, 340, GREEN)
f.text(828, 328, "唤醒：名单是空的", 14, RED, "middle")

f.footer(".poll 能返回哪些事件，就要登记让这些事件成真时会被唤醒的所有队列")
f.save(__file__, "ch08_lab2_queues")
