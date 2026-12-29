# usage: sh trace.sh COMMAND...
# Runs the command and prints who did the reclaim while it ran.
T=/sys/kernel/tracing
ev=$T/events/vmscan
vm() { awk -v k="$1" '$1 == k { print $2 }' /proc/vmstat; }

echo > $T/trace
echo 1 > $ev/mm_vmscan_kswapd_wake/enable
echo 1 > $ev/mm_vmscan_direct_reclaim_begin/enable
k0=$(vm pgsteal_kswapd)
d0=$(vm pgsteal_direct)

"$@"

echo 0 > $ev/mm_vmscan_kswapd_wake/enable
echo 0 > $ev/mm_vmscan_direct_reclaim_begin/enable
echo "kswapd_wake $(grep -c mm_vmscan_kswapd_wake: $T/trace)"
echo "direct_begin $(grep -c mm_vmscan_direct_reclaim_begin: $T/trace)"
echo "pgsteal_kswapd $(($(vm pgsteal_kswapd) - k0))"
echo "pgsteal_direct $(($(vm pgsteal_direct) - d0))"
