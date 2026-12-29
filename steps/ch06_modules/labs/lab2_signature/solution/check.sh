# sh check.sh <module.ko> <Module.symvers>...
# Compares the CRCs a module was built with against the CRCs of the kernel and
# the modules it will be loaded next to. One line per problem; exit 1 if any.
ko=$1
shift
modprobe --dump-modversions "$ko" | awk '
	FILENAME != "-" { crc[$2] = $1; next }
	!($2 in crc) { print $2 ": nobody exports it"; bad = 1; next }
	crc[$2] != $1 { print $2 ": module has " $1 ", exporter has " crc[$2]; bad = 1 }
	END { exit bad }
' "$@" -
