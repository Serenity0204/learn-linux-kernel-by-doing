# GDB commands that watch the kernel boot. host-test.sh has already run
# "file vmlinux" and "target remote" for you: the CPU is stopped before its first instruction.
set pagination off

# TODO(1): stop at start_kernel

# TODO(2): show how we got here

# TODO(3): print the kernel's version banner from its memory

# TODO(4): stop when the kernel is about to run /init, print who is running:
#          current: pid=<pid> comm=<name>

# TODO(5): read two task_structs:
#          init_task: pid=<pid> comm=<name>
#          next task: pid=<pid> comm=<name>

# TODO(6): count tasks, then print:
#          answer: tasks=<n> kthreadd_children=<m>
