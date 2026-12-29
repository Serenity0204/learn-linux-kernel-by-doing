# sh taint.sh <number>      number: the content of /proc/sys/kernel/tainted
# Prints one letter for every bit that is set, lowest bit first, or "clean".
value=$1
letters="P F S R M B U D A W C I O E L K X T N J"
out=
bit=0
for l in $letters; do
	[ $(((value >> bit) & 1)) = 1 ] && out=$out$l
	bit=$((bit + 1))
done
echo "${out:-clean}"
