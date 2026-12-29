# sh check.sh <module.ko> <Module.symvers>...
# Compares the CRCs a module was built with against the CRCs of the kernel and
# the modules it will be loaded next to. One line per problem; exit 1 if any.
ko=$1
shift
# TODO(5): modprobe --dump-modversions "$ko" prints "<crc> <symbol>" lines,
# a Module.symvers line starts with "<crc> <symbol>"
echo "check.sh: not written yet" >&2
exit 2
