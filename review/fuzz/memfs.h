#ifndef MEMFS_H
#define MEMFS_H
#include <stddef.h>
void memfs_reset(void);
void memfs_put(const char *path, const void *data, size_t len);
const void *memfs_get(const char *path, size_t *len);
extern unsigned long memfs_read_calls;
#endif
