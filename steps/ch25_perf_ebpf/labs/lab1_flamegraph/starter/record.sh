#!/bin/sh
# Usage: sh record.sh <records>
# Must profile "user/load <records>" with call chains and write perf.data.
# Then put the name of the function with the largest share of the samples into hot.txt.
# TODO(2): one perf record command.
N=$1
