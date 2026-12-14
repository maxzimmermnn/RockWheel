#!/bin/bash
# build driver_old / driver_new against the worktree's sources (ipod6g sim config by default)
set -e
R=${R:-/Users/maxzimmermann/Documents/rockwheel-classic/wt/vorbis}
O=/tmp/rw-vorbis/obj${SUFFIX}
CC=/opt/homebrew/opt/llvm/bin/clang
SIMFLAGS=$(sed "s|\$(R)|$R|g" $R/review/fuzz/simflags.txt)
[ -n "$ALTBUILD" ] && SIMFLAGS=$(echo "$SIMFLAGS" | sed "s|build-review-sd-asan|$ALTBUILD|g" $EXTRA_SED)
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
CFLAGS="-g -O1 -std=gnu11 $SAN -funsigned-char -fwrapv -fno-builtin -DCONFIG_BUFLIB_BACKEND=1 -I$R/review/fuzz $SIMFLAGS $XFLAGS -w"
mkdir -p $O
objs=()
for s in review/fuzz/stubs firmware/common/unicode firmware/common/strlcpy firmware/common/strlcat \
  firmware/common/strmemccpy firmware/common/pathfuncs firmware/common/crc32 lib/fixedpoint/fixedpoint \
  firmware/common/nfc firmware/core_alloc firmware/buflib_malloc; do
  o=$O/$(echo $s | tr / _).o; $CC $CFLAGS -c $R/$s.c -o $o & objs+=($o); done
$CC $CFLAGS -Dsim_lseek=memfs_sim_lseek -c $R/review/fuzz/memfs.c -o $O/memfs.o & objs+=($O/memfs.o)
for f in $R/lib/rbcodec/metadata/*.c; do b=$(basename $f .c); [ $b = vorbis ] && continue
  x=""; [ $b = flac -o $b = ogg ] && x="-Dread_vorbis_tags=wrapped_read_vorbis_tags"
  [ $b = id3tags ] && x="-fno-sanitize=array-bounds"
  $CC $CFLAGS $x -c $f -o $O/m_$b.o & objs+=($O/m_$b.o); done
$CC $CFLAGS -c /tmp/rw-vorbis/driver.c -o $O/driver.o
$CC $CFLAGS -c /tmp/rw-vorbis/vorbis_old.c -iquote $R/lib/rbcodec/metadata -o $O/vorbis_old.o
$CC $CFLAGS -c $R/lib/rbcodec/metadata/vorbis.c -o $O/vorbis_new.o
wait
$CC $SAN -o /tmp/rw-vorbis/driver_old${SUFFIX} $O/driver.o $O/vorbis_old.o "${objs[@]}"
$CC $SAN -o /tmp/rw-vorbis/driver_new${SUFFIX} $O/driver.o $O/vorbis_new.o "${objs[@]}"
echo built
