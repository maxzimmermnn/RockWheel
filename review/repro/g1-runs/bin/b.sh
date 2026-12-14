#!/bin/bash
# build ipod6g and ipodvideo; print status and warning count
export PATH="$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
W=/Users/maxzimmermann/Documents/rockwheel-classic/wt/g1
tag=${1:-x}
for t in ipod6g ipodvideo; do
  (cd $W/build-$t && make -j3 > /tmp/g1-$tag-$t.log 2>&1); rc=$?
  echo "$t rc=$rc warnings=$(grep -c 'warning:' /tmp/g1-$tag-$t.log) errors=$(grep -c 'error:' /tmp/g1-$tag-$t.log)"
done
