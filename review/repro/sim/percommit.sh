#!/bin/bash
# Build every commit of base..tip for ipod6g and ipodvideo (incremental), log warnings/errors.
# usage: percommit.sh <base> <tip> <logfile>
export PATH="$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
R=/Users/maxzimmermann/Documents/rockwheel-classic/RockWheel
W=/Users/maxzimmermann/Documents/rockwheel-classic/wt/percommit
base=$1; tip=$2; log=$3
[ -d $W ] || git -C $R worktree add -q --detach $W $base
cd $W && git checkout -q --detach $base
for t in ipod6g ipodvideo; do mkdir -p $W/build-$t; (cd $W/build-$t; [ -f Makefile ] || ../tools/configure --target=$t --type=n </dev/null >/dev/null 2>&1; make -j6 >/dev/null 2>&1); done
: > $log
for c in $(git -C $R rev-list --reverse $base..$tip); do
  git checkout -q --detach $c
  line="$(git log -1 --format='%h %s' $c)"
  for t in ipod6g ipodvideo; do
    (cd $W/build-$t; make -j6 > make.out 2>&1); rc=$?
    w=$(grep -c 'warning:' $W/build-$t/make.out)
    line="$line | $t rc=$rc warn=$w"
  done
  echo "$line" >> $log
done
echo DONE >> $log
