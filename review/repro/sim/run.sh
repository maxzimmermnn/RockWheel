#!/bin/bash
# run.sh <builddir> <script> <tag>: headless ASan/UBSan simulator run, logs in ./logs/<tag>.*
B=$1; S=$(cd $(dirname $2); pwd)/$(basename $2); T=$3
L=/Users/maxzimmermann/Documents/rockwheel-classic/wt/simtests/logs; mkdir -p $L
cd $B
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DYLD_LIBRARY_PATH=/opt/homebrew/lib \
ASAN_OPTIONS=halt_on_error=0:detect_leaks=0:report_globals=0:log_path=$L/$T.asan \
UBSAN_OPTIONS=print_stacktrace=1:log_path=$L/$T.ubsan \
RBSIM_SCRIPT=$S timeout 900 ./rockboxui > $L/$T.out 2>&1
echo "rc=$?" >> $L/$T.out
mkdir -p $L/$T.dumps; mv simdisk/dump*.bmp $L/$T.dumps/ 2>/dev/null
true
