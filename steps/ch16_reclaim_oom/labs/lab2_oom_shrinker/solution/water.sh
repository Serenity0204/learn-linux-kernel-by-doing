# usage: sh water.sh MIN_FREE_KBYTES WATERMARK_SCALE_FACTOR
# Print the watermarks (in pages) the kernel will set for the only zone of this
# machine, as one line: "min low high".  Do not write to /proc/sys.
min_kb=$1
wsf=$2
managed=$(awk '$1 == "managed" { print $2; exit }' /proc/zoneinfo)
min=$((min_kb / 4))		# pages of 4 KiB
gap=$((min / 4))
scaled=$((managed * wsf / 10000))
[ $scaled -gt $gap ] && gap=$scaled
echo "$min $((min + gap)) $((min + 2 * gap))"
