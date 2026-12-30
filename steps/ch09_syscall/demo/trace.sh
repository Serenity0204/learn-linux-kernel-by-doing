# Runs inside the VM, in the folder with the programs: watch one write() in the kernel.
cd /sys/kernel/tracing
echo __arm64_sys_write > set_graph_function
echo function_graph > current_tracer
echo 3 > max_graph_depth
echo 0 > options/funcgraph-irqs
echo $$ > set_ftrace_pid
echo 1 > tracing_on
echo hi > /dev/null
echo 0 > tracing_on
head -24 trace
echo nop > current_tracer
echo > set_graph_function
