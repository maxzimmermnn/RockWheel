#!/bin/bash
# run the F-06 night mode config through a copy of build-sim; $1 = dir name, $2 = "default" for no config
D=/tmp/g1-f06/$1; rm -rf $D; mkdir -p $D
cd /Users/maxzimmermann/Documents/rockwheel-classic/wt/g1/build-sim && cp rockboxui $D/ && cp -R simdisk $D/
cd $D && rm -f simdisk/.rockbox/config.cfg simdisk/.rockbox/config.cfg.new simdisk/.rockbox/.resume.cfg simdisk/.rockbox/.resume.cfg.new
V=/private/tmp/claude-501/s/112905695196/scratchpad/verify-F-06/simdisk/.rockbox
[ "$2" = default ] || cp $V/config.cfg $V/.resume.cfg simdisk/.rockbox/
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DYLD_LIBRARY_PATH=/opt/homebrew/lib RBSIM_SPEED=4 RBSIM_SCRIPT=/tmp/g1-f06/script.txt timeout 120 ./rockboxui > run.log 2>&1; echo rc=$?
for f in simdisk/.rockbox/config.cfg.new simdisk/.rockbox/.resume.cfg.new; do echo "== $f"; grep -h "night\|volume" $f; done
