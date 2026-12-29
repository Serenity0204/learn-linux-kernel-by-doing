# usage: sh group.sh CGROUP_DIR
# The processes in this cgroup only make sense together: if the OOM killer takes
# one of them, it must take all of them.
cg=$1
echo 1 > "$cg/memory.oom.group"
