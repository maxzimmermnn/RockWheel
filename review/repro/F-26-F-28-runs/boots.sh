#!/bin/bash
# boots.sh <builddir> <n> <logfile> [wait_ms]: boot the sim n times, each a
# headless run of wait_ms, logging exit code, f26.log lines and the songs header
B=$1; N=$2; LOG=$3; W=${4:-15000}
cd "$B" || exit 1
printf 'wait %s\nquit\n' "$W" > /tmp/cg-scratch/boot.script
for i in $(seq 1 "$N"); do
  : > simdisk/f26.log
  SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DYLD_LIBRARY_PATH=/opt/homebrew/lib \
    RBSIM_SCRIPT=/tmp/cg-scratch/boot.script /opt/homebrew/bin/timeout 90 ./rockboxui >/dev/null 2>&1
  rc=$?
  {
    cat simdisk/f26.log 2>/dev/null
    printf -- '--- boot%s rc=%s ' "$i" "$rc"
    if [ -f simdisk/.rockbox/covers_songs.dat ]; then
      python3 -I /tmp/cg-scratch/F26data/dump.py simdisk/.rockbox/covers_songs.dat
    else echo "no songs.dat"; fi
  } | tee -a "$LOG"
done
