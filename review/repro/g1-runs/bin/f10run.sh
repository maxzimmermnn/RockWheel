#!/bin/bash
# seek-to-end runs through warble; $1 = label
W=/Users/maxzimmermann/Documents/rockwheel-classic/wt/g1/tests/build/warble/warble.ipodvideo
F=/private/tmp/claude-501/s/112905695196/scratchpad/f10
O=/tmp/g1-f10/$1; mkdir -p $O
for spec in seek.flac:441000:180000 seek.flac:441000:179999 b48.flac:480000:60000 b48ns.flac:480000:60000 sil.flac:441000:60000 sil.flac:441000:59990 silns.flac:441000:60000; do
  IFS=: read f w s <<< "$spec"
  ASAN_OPTIONS=detect_leaks=0 $W -c wait=$w:seek=$s $F/$f $O/$f-$s.wav > $O/$f-$s.log 2>&1; rc=$?
  sz=$(stat -f %z $O/$f-$s.wav 2>/dev/null)
  echo "$f seek=$s after $w samples: rc=$rc wav=$sz bytes $(grep -m1 -o 'ERROR: AddressSanitizer: [a-z-]*' $O/$f-$s.log)"
done
