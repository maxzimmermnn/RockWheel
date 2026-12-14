/* In-memory stand-in for the simulator's sim_* file functions, for the
 * libFuzzer harnesses in review/fuzz. Files are put by path; reads, writes,
 * seeks and sizes behave like the iPod's file layer for the cases the
 * parsers use. Not production code. */
#define RB_FILESYSTEM_OS
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include "config.h"
#include "file.h"
#include "dir.h"
#include "memfs.h"

#define MEMFS_FILES 32
#define MEMFS_FDS   16
#define MEMFS_FD0   100 /* well apart from the host's */

struct mfile { char path[MAX_PATH]; unsigned char *data; size_t size, cap; int used; };
struct mfd { int used; struct mfile *f; size_t pos; int flags; };
static struct mfile files[MEMFS_FILES];
static struct mfd fds[MEMFS_FDS];
unsigned long memfs_read_calls;

void memfs_reset(void)
{
    for (int i = 0; i < MEMFS_FILES; i++)
    {
        free(files[i].data);
        memset(&files[i], 0, sizeof(files[i]));
    }
    memset(fds, 0, sizeof(fds));
    memfs_read_calls = 0;
}

static struct mfile *find(const char *path)
{
    for (int i = 0; i < MEMFS_FILES; i++)
        if (files[i].used && !strcmp(files[i].path, path))
            return &files[i];
    return NULL;
}

static struct mfile *make(const char *path)
{
    struct mfile *f = find(path);
    if (f)
        return f;
    for (int i = 0; i < MEMFS_FILES; i++)
        if (!files[i].used)
        {
            files[i].used = 1;
            snprintf(files[i].path, sizeof(files[i].path), "%s", path);
            return &files[i];
        }
    return NULL;
}

static int reserve(struct mfile *f, size_t n)
{
    if (n <= f->cap)
        return 0;
    size_t c = f->cap ? f->cap : 64;
    while (c < n)
        c *= 2;
    unsigned char *d = realloc(f->data, c);
    if (!d)
        return -1;
    f->data = d;
    f->cap = c;
    return 0;
}

void memfs_put(const char *path, const void *data, size_t len)
{
    struct mfile *f = make(path);
    if (!f)
        abort();
    f->size = 0;
    if (reserve(f, len ? len : 1))
        abort();
    if (len)
        memcpy(f->data, data, len);
    f->size = len;
}

const void *memfs_get(const char *path, size_t *len)
{
    struct mfile *f = find(path);
    if (!f)
        return NULL;
    *len = f->size;
    return f->data;
}

static struct mfd *getfd(int fd)
{
    fd -= MEMFS_FD0;
    if (fd < 0 || fd >= MEMFS_FDS || !fds[fd].used)
        return NULL;
    return &fds[fd];
}

int sim_open(const char *name, int oflag, ...)
{
    struct mfile *f = find(name);
    if (!f)
    {
        if (!(oflag & O_CREAT))
        {
            errno = ENOENT;
            return -1;
        }
        f = make(name);
        if (!f)
            return -1;
    }
    if (oflag & O_TRUNC)
        f->size = 0;
    for (int i = 0; i < MEMFS_FDS; i++)
        if (!fds[i].used)
        {
            fds[i].used = 1;
            fds[i].f = f;
            fds[i].pos = (oflag & O_APPEND) ? f->size : 0;
            fds[i].flags = oflag;
            return MEMFS_FD0 + i;
        }
    errno = EMFILE;
    return -1;
}

int sim_creat(const char *name, mode_t mode)
{
    (void)mode;
    return sim_open(name, O_WRONLY | O_CREAT | O_TRUNC);
}

int sim_close(int fd)
{
    struct mfd *d = getfd(fd);
    if (!d)
        return -1;
    d->used = 0;
    return 0;
}

ssize_t sim_read(int fd, void *buf, size_t n)
{
    struct mfd *d = getfd(fd);
    memfs_read_calls++;
    if (!d)
        return -1;
    if (d->pos >= d->f->size)
        return 0;
    size_t left = d->f->size - d->pos;
    if (n > left)
        n = left;
    memcpy(buf, d->f->data + d->pos, n);
    d->pos += n;
    return n;
}

ssize_t sim_write(int fd, const void *buf, size_t n)
{
    struct mfd *d = getfd(fd);
    if (!d)
        return -1;
    if (d->flags & O_APPEND)
        d->pos = d->f->size;
    if (reserve(d->f, d->pos + n))
        return -1;
    if (d->pos > d->f->size)
        memset(d->f->data + d->f->size, 0, d->pos - d->f->size);
    memcpy(d->f->data + d->pos, buf, n);
    d->pos += n;
    if (d->pos > d->f->size)
        d->f->size = d->pos;
    return n;
}

off_t sim_lseek(int fd, off_t off, int whence)
{
    struct mfd *d = getfd(fd);
    if (!d)
        return -1;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t)d->pos
                 : (off_t)d->f->size;
    off_t p = base + off;
    if (p < 0)
    {
        errno = EINVAL;
        return -1;
    }
    d->pos = p;
    return p;
}

int sim_ftruncate(int fd, off_t len)
{
    struct mfd *d = getfd(fd);
    if (!d || len < 0 || reserve(d->f, len ? len : 1))
        return -1;
    if ((size_t)len > d->f->size)
        memset(d->f->data + d->f->size, 0, len - d->f->size);
    d->f->size = len;
    return 0;
}

int sim_fsync(int fd) { return getfd(fd) ? 0 : -1; }

off_t sim_ffilesize(int fd)
{
    struct mfd *d = getfd(fd);
    return d ? (off_t)d->f->size : -1;
}

int sim_remove(const char *path)
{
    struct mfile *f = find(path);
    if (!f)
        return -1;
    free(f->data);
    memset(f, 0, sizeof(*f));
    return 0;
}

int sim_rename(const char *old, const char *new)
{
    struct mfile *f = find(old);
    if (!f)
        return -1;
    struct mfile *g = find(new);
    if (g && g != f)
    {
        free(g->data);
        memset(g, 0, sizeof(*g));
    }
    snprintf(f->path, sizeof(f->path), "%s", new);
    return 0;
}

int sim_modtime(const char *path, time_t t) { (void)path; (void)t; return 0; }
int sim_fsamefile(int a, int b) { return a == b; }
int sim_relate(const char *a, const char *b) { (void)a; (void)b; return 0; }
bool sim_file_exists(const char *path) { return find(path) != NULL; }

bool sim_dir_exists(const char *dir)
{
    size_t n = strlen(dir);
    for (int i = 0; i < MEMFS_FILES; i++)
        if (files[i].used && !strncmp(files[i].path, dir, n)
            && files[i].path[n] == '/')
            return true;
    return false;
}

DIR *sim_opendir(const char *dirname) { (void)dirname; return NULL; }
struct sim_dirent *sim_readdir(DIR *dirp) { (void)dirp; return NULL; }
int sim_closedir(DIR *dirp) { (void)dirp; return 0; }
int sim_mkdir(const char *path) { (void)path; return 0; }
int sim_rmdir(const char *path) { (void)path; return 0; }
