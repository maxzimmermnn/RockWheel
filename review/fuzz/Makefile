# libFuzzer harnesses for the static-dynamic review (not production code).
#   make -f review/fuzz/Makefile OUT=<scratch dir> <fuzzer>
# Builds the firmware's own sources with the ipod6g simulator configuration
# (needs a configured build-review-sd-asan for autoconf.h, lang and bitmaps),
# with Homebrew LLVM's clang, libFuzzer, ASan and UBSan. char is unsigned and
# signed overflow wraps, as with arm-elf-eabi-gcc -fno-strict-overflow.
R    := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
F    := $(R)/review/fuzz
OUT  ?= /tmp/rw-fuzz
CC   := /opt/homebrew/opt/llvm/bin/clang
DOLLAR_R := $$(R)
SIMFLAGS := $(subst $(DOLLAR_R),$(R),$(shell cat $(F)/simflags.txt))
SAN  := -fsanitize=address,undefined -fno-sanitize-recover=all \
        -fno-omit-frame-pointer
CFLAGS := -g -O1 -std=gnu11 $(SAN) -fsanitize=fuzzer-no-link -funsigned-char \
        -fwrapv -fno-builtin -DCONFIG_BUFLIB_BACKEND=1 -I$(F) $(SIMFLAGS) -w
LDFLAGS := $(SAN) -fsanitize=fuzzer

$(OUT)/obj/%.o: $(R)/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(EXTRA_$(notdir $*)) -c $< -o $@

COMMON := review/fuzz/memfs review/fuzz/stubs firmware/common/unicode \
	firmware/common/strlcpy firmware/common/strlcat \
	firmware/common/strmemccpy firmware/common/pathfuncs \
	firmware/common/crc32 lib/fixedpoint/fixedpoint \
	firmware/common/nfc firmware/core_alloc firmware/buflib_malloc
COMMON_O := $(addprefix $(OUT)/obj/,$(addsuffix .o,$(COMMON)))

META := $(patsubst $(R)/%.c,%,$(wildcard $(R)/lib/rbcodec/metadata/*.c))
META_O := $(addprefix $(OUT)/obj/,$(addsuffix .o,$(META)))

$(OUT)/obj/review/fuzz/fuzz_metadata_%.o: $(F)/fuzz_metadata.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(if $(filter all,$*),,-DFUZZ_EXT=\"$*\") -c $< -o $@

fuzz_metadata_%: $(OUT)/obj/review/fuzz/fuzz_metadata_%.o $(META_O) $(COMMON_O)
	$(CC) $(LDFLAGS) -o $(OUT)/$@ $^

IMG := apps/recorder/jpeg_load apps/recorder/resize apps/recorder/bmp
IMG_O := $(addprefix $(OUT)/obj/,$(addsuffix .o,$(IMG)))

$(OUT)/obj/review/fuzz/fuzz_jpeg.o: $(F)/fuzz_image.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/obj/review/fuzz/fuzz_bmp.o: $(F)/fuzz_image.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -DFUZZ_BMP -c $< -o $@

fuzz_jpeg fuzz_bmp: %: $(OUT)/obj/review/fuzz/%.o $(IMG_O) $(META_O) $(COMMON_O)
	$(CC) $(LDFLAGS) -o $(OUT)/$@ $^

# HUFF_EXTEND(r, 0) shifts by -1 for every DC difference of 0, in every
# JPEG; the result is masked to 0 and ARM's register shift gives the same.
# Known, upstream, benign: not reported again.
EXTRA_jpeg_load := -fno-sanitize=shift-exponent

fuzz_lyrics: $(OUT)/obj/review/fuzz/fuzz_lyrics.o $(COMMON_O)
	$(CC) $(LDFLAGS) -o $(OUT)/$@ $^

fuzz_inbox: $(OUT)/obj/review/fuzz/fuzz_inbox.o $(OUT)/obj/apps/covers_table.o \
	$(COMMON_O)
	$(CC) $(LDFLAGS) -o $(OUT)/$@ $^

# read_frames() uses id3v2buf and id3v1buf, adjacent in struct mp3entry, as
# one buffer (buffersize = both): -fsanitize=array-bounds flags every frame
# that reaches into id3v1buf. By design upstream; ASan still sees the struct.
EXTRA_id3tags := -fno-sanitize=array-bounds
