# usage: sh trace.sh COMMAND...
# Runs the command and prints who did the reclaim while it ran, one "name number" per line:
#   kswapd_wake N       times the tracepoint vmscan:mm_vmscan_kswapd_wake fired
#   direct_begin N      times vmscan:mm_vmscan_direct_reclaim_begin fired
#   pgsteal_kswapd N    pages that kswapd reclaimed (difference in /proc/vmstat)
#   pgsteal_direct N    pages that allocating tasks reclaimed themselves
T=/sys/kernel/tracing

# TODO(5): remember the counters, empty $T/trace, enable the two events

"$@"

# TODO(5): disable the events and print the four lines
