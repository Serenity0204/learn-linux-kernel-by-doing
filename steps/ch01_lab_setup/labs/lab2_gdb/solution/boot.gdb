set pagination off

break start_kernel
continue

backtrace

x/s linux_banner

break run_init_process
continue
printf "current: pid=%d comm=%s\n", $lx_current().pid, $lx_current().comm

printf "init_task: pid=%d comm=%s\n", init_task.pid, init_task.comm
# tasks.next points at the list_head inside the next task_struct, not at its start
set $off = (unsigned long)&((struct task_struct *)0)->tasks
set $t = (struct task_struct *)((char *)init_task.tasks.next - $off)
printf "next task: pid=%d comm=%s\n", $t->pid, $t->comm

set $n = 1
set $k = 0
set $p = init_task.tasks.next
while $p != &init_task.tasks
  set $t = (struct task_struct *)((char *)$p - $off)
  set $n = $n + 1
  if $t->real_parent->pid == 2
    set $k = $k + 1
  end
  set $p = $p->next
end
printf "answer: tasks=%d kthreadd_children=%d\n", $n, $k
