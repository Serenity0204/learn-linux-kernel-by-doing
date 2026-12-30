# Folds the output of "perf script -F comm,ip,sym" into one line per distinct stack:
#   comm;outermost;...;innermost <number of samples>
# Run: perf script -i perf.data -F comm,ip,sym | awk -f fold.awk | sort
#
# TODO(3): the input is one block per sample:
#   a line with the name of the command,
#   one line per frame (address and function name), innermost first,
#   an empty line.
# Count how often each whole stack occurs and print the counts at the end.
