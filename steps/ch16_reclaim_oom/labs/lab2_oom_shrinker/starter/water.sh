# usage: sh water.sh MIN_FREE_KBYTES WATERMARK_SCALE_FACTOR
# Print the watermarks (in pages) the kernel will set for the only zone of this
# machine, as one line: "min low high".  Do not write to /proc/sys.
min_kb=$1
wsf=$2
managed=$(awk '$1 == "managed" { print $2; exit }' /proc/zoneinfo)
# TODO(4): compute min, low and high (see __setup_per_zone_wmarks() in mm/page_alloc.c)
echo "0 0 0"
