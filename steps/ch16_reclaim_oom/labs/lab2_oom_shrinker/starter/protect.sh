# usage: sh protect.sh KEEPER_PID LEAK_PID
# A cgroup is about to run out of memory.  "keeper" holds more memory than "leak".
# TODO(2): make sure the OOM killer takes the leaking process, not keeper.
keeper=$1
leak=$2
