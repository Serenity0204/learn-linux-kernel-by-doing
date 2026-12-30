# Run by drgn on the dump:  drgn -c vmcore -s vmlinux -s lkdstore.ko analyze.py
# Every answer is printed as "key=value"; numbers may be decimal or 0x...
# Find the answers in the dump, not by reading bug/lkdstore.c.
from drgn.helpers.linux import get_dmesg

prog.load_debug_info()


def answer(key, value):
    print(f"{key}={value}")


log = get_dmesg(prog).decode(errors="replace")

# TODO(2): who crashed, where, on what address
answer("crash_pid", "")
answer("crash_comm", "")
answer("crash_func", "")
answer("crash_addr", "")

# TODO(3): which object was used, from which slab cache, and which session id was it
answer("object_addr", "")
answer("slab_cache", "")
answer("freed_id", "")

# TODO(4): who freed the object
answer("free_pid", "")
answer("free_comm", "")
answer("free_func", "")

# TODO(5): the task stuck on a mutex, the owner of the mutex, where the owner sleeps
answer("waiter_pid", "")
answer("owner_pid", "")
answer("owner_waits_in", "")
