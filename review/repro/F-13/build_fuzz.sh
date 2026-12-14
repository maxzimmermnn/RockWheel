#!/bin/bash
set -e
R=/Users/maxzimmermann/Documents/rockwheel-classic/wt/vorbis
O=/tmp/rw-vorbis/fobj
CC=/opt/homebrew/opt/llvm/bin/clang
SIMFLAGS=$(sed "s|\$(R)|$R|g" $R/review/fuzz/simflags.txt)
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
CFLAGS="-g -O1 -std=gnu11 $SAN -fsanitize=fuzzer-no-link -funsigned-char -fwrapv -fno-builtin -DCONFIG_BUFLIB_BACKEND=1 -I$R/review/fuzz $SIMFLAGS -w"
mkdir -p $O
objs=()
for s in review/fuzz/stubs review/fuzz/memfs firmware/common/unicode firmware/common/strlcpy firmware/common/strlcat \
  firmware/common/strmemccpy firmware/common/pathfuncs firmware/common/crc32 lib/fixedpoint/fixedpoint \
  firmware/common/nfc firmware/core_alloc firmware/buflib_malloc; do
  o=$O/$(echo $s | tr / _).o; $CC $CFLAGS -c $R/$s.c -o $o & objs+=($o); done
for f in $R/lib/rbcodec/metadata/*.c; do b=$(basename $f .c); x=""
  [ $b = id3tags ] && x="-fno-sanitize=array-bounds"
  $CC $CFLAGS $x -c $f -o $O/m_$b.o & objs+=($O/m_$b.o); done
REN="-Dread_vorbis_tags=old_read_vorbis_tags -Dogg_file_read=old_ogg_file_read -Dogg_file_init=old_ogg_file_init -Dbase64_decode=old_base64_decode -Dbase64_encoded_size=old_base64_encoded_size -Db64_codes=old_b64_codes"
$CC $CFLAGS $REN -iquote $R/lib/rbcodec/metadata -c /tmp/rw-vorbis/vorbis_old.c -o $O/vorbis_old_ren.o &
$CC $CFLAGS -c /tmp/rw-vorbis/fuzz_vorbis_diff.c -o $O/fuzz_vorbis_diff.o &
for e in flac ogg opus; do $CC $CFLAGS -DFUZZ_EXT=\"$e\" -c $R/review/fuzz/fuzz_metadata.c -o $O/fm_$e.o & done
wait
for e in flac ogg opus; do $CC $SAN -fsanitize=fuzzer -o /tmp/rw-vorbis/fuzz_metadata_$e $O/fm_$e.o "${objs[@]}" 2>/dev/null; done
$CC $SAN -fsanitize=fuzzer -o /tmp/rw-vorbis/fuzz_vorbis_diff $O/fuzz_vorbis_diff.o $O/vorbis_old_ren.o "${objs[@]}" 2>/dev/null
echo built
