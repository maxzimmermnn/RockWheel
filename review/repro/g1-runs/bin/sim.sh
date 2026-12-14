#!/bin/bash
export PATH="$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
W=/Users/maxzimmermann/Documents/rockwheel-classic/wt/g1
tag=${1:-x}
(cd $W/build-sim && make -j3 > /tmp/g1-$tag-sim.log 2>&1 && make fullinstall >> /tmp/g1-$tag-sim.log 2>&1); rc=$?
echo "sim rc=$rc warnings=$(grep -c 'warning:' /tmp/g1-$tag-sim.log)"
