# Run by drgn on the dump:  drgn -c vmcore -s vmlinux -s lkdstore.ko analyze.py
# Every answer is printed as "key=value"; numbers may be decimal or 0x...
import re

from drgn import Object
from drgn.helpers.linux import (
    find_slab_cache, find_task, get_dmesg, list_for_each_entry, mutex_owner,
)

prog.load_debug_info()


def answer(key, value):
    print(f"{key}={value}")


log = get_dmesg(prog).decode(errors="replace")

# step 2: who crashed, where, on what address
crashed = prog.crashed_thread()
task = crashed.object
answer("crash_pid", task.pid.value_())
answer("crash_comm", task.comm.string_().decode())
pc = crashed.stack_trace()[0].pc
answer("crash_func", prog.symbol(pc).name)
address = re.search(r"at virtual address ([0-9a-f]+)", log)
answer("crash_addr", "0x" + address[1])

# step 3: which object. The function at the top of the stack still has the pointer.
cache = find_slab_cache(prog, "lkd_session")
store = prog["store"]
alive = {s.id.value_() for s in
         list_for_each_entry("struct lkd_session", store.sessions.address_of_(), "node")}
first = store.first_id.value_()
freed_id = next(i for i in range(first, first + 4) if i not in alive)
victim = crashed.stack_trace()[0]["s"].value_()
answer("object_addr", hex(victim))
answer("slab_cache", cache.name.string_().decode())
answer("freed_id", hex(freed_id))

# step 4: who freed it. SLUB keeps two "struct track" behind every object of this
# cache: the first for the last allocation, the second for the last free.
info_end = cache.inuse.value_()
if cache.offset >= cache.inuse:		# the free pointer is behind the object
    info_end += prog.type("void *").size
track = Object(prog, "struct track *", victim + info_end)[1]
freer = find_task(prog, track.pid)
answer("free_pid", track.pid.value_())
answer("free_comm", freer.comm.string_().decode())
answer("free_func", prog.symbol(track.addr).name)

# step 5: who is stuck on the lock, and who has it
waiter = next(t for t in (th.object for th in prog.threads())
              if t.comm.string_() == b"lkd_stats")
answer("waiter_pid", waiter.pid.value_())
owner = mutex_owner(store.lock.address_of_())
answer("owner_pid", owner.pid.value_())
names = [f.name for f in prog.stack_trace(owner)]
answer("owner_waits_in", next(n for n in names if n.startswith("lkd_")))
