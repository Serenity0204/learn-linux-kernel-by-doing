#!/bin/sh
# Lab 15/1 step 5: which kernel functions handle the faults of a program?
# usage: sh trace.sh ./user/faults work /tmp/f
T=/sys/kernel/tracing
FUNCS="do_anonymous_page do_wp_page do_fault"

echo 0 > $T/tracing_on
echo > $T/trace
echo > $T/set_event_pid
for f in $FUNCS; do		# left over from an interrupted run
	[ ! -f $T/events/lkd/$f/enable ] || echo 0 > $T/events/lkd/$f/enable
done
echo > $T/kprobe_events

# TODO(5): one dynamic tracepoint (kprobe event) per function in $FUNCS,
# in the group "lkd" and with the name of the function; then enable it.

echo 1 > $T/tracing_on
# TODO(5): run the program given as "$@" so that only this process is traced.
"$@"
echo 0 > $T/tracing_on

# count what happened between the two markers
for f in $FUNCS; do
	n=$(sed -n '/BEGIN/,/END/p' $T/trace | grep -c " $f:")
	echo "$f=$n"
done

# clean up
for f in $FUNCS; do
	[ ! -f $T/events/lkd/$f/enable ] || echo 0 > $T/events/lkd/$f/enable
done
echo > $T/kprobe_events
echo > $T/set_event_pid
