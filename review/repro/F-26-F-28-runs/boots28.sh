#!/bin/bash
# boots28.sh <builddir> <n> <logfile>: boot the sim n times (15 s each),
# logging exit code, the injected crash lines, covers.key, the marker and
# the playlists' health notes
B=$1; N=$2; LOG=$3
cd "$B" || exit 1
printf 'wait 15000\nquit\n' > /tmp/cg-scratch/boot.script
LPD=simdisk/.rockbox/playlist_index
for i in $(seq 1 "$N"); do
  : > simdisk/f28_crashes.txt
  [ -f simdisk/.rockbox/health.log ] && cp simdisk/.rockbox/health.log /tmp/cg-scratch/health.before || : > /tmp/cg-scratch/health.before
  SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DYLD_LIBRARY_PATH=/opt/homebrew/lib \
    RBSIM_SCRIPT=/tmp/cg-scratch/boot.script /opt/homebrew/bin/timeout 90 ./rockboxui >/dev/null 2>&1
  rc=$?
  {
    cat simdisk/f28_crashes.txt
    diff /tmp/cg-scratch/health.before simdisk/.rockbox/health.log 2>/dev/null | grep -i "playlists:\|outside the library" | sed 's/^> /  health: /'
    printf -- '--- boot%s rc=%s ' "$i" "$rc"
    python3 -I - "$LPD" <<'EOF'
import struct,sys,os,glob
d=sys.argv[1]
out=[]
k=os.path.join(d,'covers.key')
if os.path.exists(k):
    b=open(k,'rb').read()
    out.append(f"covers.key {len(b)} bytes: " + b[:32].hex())
    # entries after the head: try to show the last 16 bytes
else:
    out.append("no covers.key")
m=os.path.join(d,'covers.mak')
if os.path.exists(m):
    b=open(m,'rb').read()
    if len(b)>=12:
        a,t=struct.unpack_from('<QI',b,0); out.append(f"marker album={a:#x} tries={t}")
    else: out.append(f"marker {len(b)} bytes")
else:
    out.append("no marker")
for t in sorted(glob.glob(os.path.join(d,'*.tag'))):
    b=open(t,'rb').read()
    out.append(f"{os.path.basename(t)} covers_id={struct.unpack_from('<I',b,0x2c)[0]:#x}" if len(b)>0x30 else os.path.basename(t))
print(" | ".join(out))
EOF
  } | tee -a "$LOG"
done
