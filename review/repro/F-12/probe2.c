#include "config.h"
#include <stddef.h>
#include "metadata.h"
#define O(f) char off_##f[offsetof(struct mp3entry, f)+1];
O(title) O(artist) O(album) O(path) O(elapsed) O(offset) O(codectype) O(first_frame_offset) O(frequency) O(cuesheet) O(id3v2buf) O(length) O(filesize)
