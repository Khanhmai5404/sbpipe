#!/bin/bash
# Dung: sudo ./tests/run_tests.sh        (ban dung: tat ca test)
#       sudo ./tests/run_tests.sh bug    (ban bo lock: chi stress, mong doi FAIL)
cd "$(dirname "$0")/.." || exit 1
[ "$(id -u)" = 0 ] || { echo "Can chay bang sudo"; exit 1; }
MODE=${1:-ok}
FAIL=0

report() { if [ "$1" = 0 ]; then echo "PASS $2"; else echo "FAIL $2"; FAIL=1; fi; }

uname -r
rmmod sbpipe 2>/dev/null
make clean >/dev/null || exit 1
if [ "$MODE" = bug ]; then make bug || exit 1; else make || exit 1; fi
gcc -Wall -O2 -pthread tests/test_sbpipe.c -o tests/test_sbpipe || exit 1
dmesg -C
insmod sbpipe.ko || exit 1
udevadm settle

if [ "$MODE" = bug ]; then
	./tests/test_sbpipe stress || FAIL=1
	rmmod sbpipe
	dmesg | tail -n 20
	if [ $FAIL = 1 ]; then echo "Da phat hien loi (dung mong doi)"; else echo "CHUA phat hien loi, chay lai"; fi
	exit 0
fi

./tests/test_sbpipe all || FAIL=1

exec 3>/dev/sbpipe0
! rmmod sbpipe 2>/dev/null
report $? "TC12 rmmod bi tu choi khi file dang mo"
exec 3>&-
rmmod sbpipe
report $? "TC13 rmmod sau khi dong"

! insmod sbpipe.ko capacity=32 2>/dev/null
report $? "TC14 tu choi capacity < 64"

r=0
for i in $(seq 50); do insmod sbpipe.ko && rmmod sbpipe || { r=1; break; }; done
report $r "TC15 nap/go 50 lan"

! dmesg | grep -E "BUG:|Oops|WARNING:|Call Trace"
report $? "TC16 dmesg khong co loi"
echo "--- dmesg day du ---"
dmesg
echo "--- het dmesg ---"

if [ $FAIL = 0 ]; then echo "=== TAT CA PASS ==="; else echo "=== CO TEST FAIL ==="; fi
exit $FAIL
