# sh taint.sh <number>      number: the content of /proc/sys/kernel/tainted
# Prints one letter for every bit that is set, lowest bit first, or "clean".
value=$1
# TODO(4): the letters are in Documentation/admin-guide/tainted-kernels.rst
echo "?"
