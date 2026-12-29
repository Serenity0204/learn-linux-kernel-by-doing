# usage: sh protect.sh KEEPER_PID LEAK_PID
# A cgroup is about to run out of memory.  "keeper" holds more memory than "leak".
keeper=$1
leak=$2
echo -500 > /proc/$keeper/oom_score_adj
echo 500 > /proc/$leak/oom_score_adj
