# Folds the output of "perf script -F comm,ip,sym" into one line per distinct stack:
#   comm;outermost;...;innermost <number of samples>
# Run: perf script -i perf.data -F comm,ip,sym | awk -f fold.awk | sort

/^$/ {			# the end of a sample
	if (comm != "")
		count[comm stack]++
	comm = ""
	stack = ""
	next
}
/^[^ \t]/ {		# the first line of a sample: the command
	comm = $1
	next
}
{			# a frame: innermost first, so put each new one in front
	stack = ";" $2 stack
}
END {
	if (comm != "")
		count[comm stack]++
	for (s in count)
		print s, count[s]
}
