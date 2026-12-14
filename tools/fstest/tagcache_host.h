/* What the database commit's functions that fstest takes from
   apps/tagcache.c (extract.py --tagcache) call of the rest of it: the
   database's files in .rockbox, its default folder. Included by the file
   extract.py makes, after the definitions and before the functions. */
#define TAGCACHE_SORT_FIELDS
#define health_note(...) do { } while (0)

static struct
{
    char db_path[MAX_PATH];
    bool ready, ramcache;
} tc_stat = { ROCKBOX_DIR, false, false };
static bool swap_pending;

/* A remove or rename that fails without doing anything, as for a read
   error: the one counted fail_op from 0 (fstest dbfail), none if -1 */
static int fail_op = -1, fs_ops;

static bool op_fails(void)
{
    if (fs_ops++ != fail_op)
        return false;
    errno = EIO;
    return true;
}

static int open_db_fd(const char *name, int mode)
{
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s/%s", tc_stat.db_path, name);
    return open(path, mode, 0666);
}

static int remove_db_file(const char *name)
{
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s/%s", tc_stat.db_path, name);
    return op_fails() ? -1 : remove(path);
}

static int rename_db_file(const char *from, const char *to)
{
    char frompath[MAX_PATH], topath[MAX_PATH];
    snprintf(frompath, sizeof frompath, "%s/%s", tc_stat.db_path, from);
    snprintf(topath, sizeof topath, "%s/%s", tc_stat.db_path, to);
    return op_fails() ? -1 : rename(frompath, topath);
}

/* the device's own byte order */
static ssize_t read_master_header(int fd, struct master_header *h)
{
    return read(fd, h, sizeof *h);
}

/* tagcache.c's, but for the state it forgets beside the files */
static void remove_files(void)
{
    char name[32];
    tc_stat.ready = tc_stat.ramcache = false;
    remove_db_file(TAGCACHE_FILE_MASTER);
    for (int i = 0; i < TAG_COUNT; i++)
    {
        if (TAGCACHE_IS_NUMERIC(i))
            continue;
        snprintf(name, sizeof name, TAGCACHE_FILE_INDEX, i);
        remove_db_file(name);
    }
    remove_db_file(TAGCACHE_FILE_SWEEP);
}

/* not failed on purpose (op_fails()): the scan's files are the next
   commit's business, not the swap's */
static void remove_scan_files(void)
{
    static const char *const names[] = {
        TAGCACHE_FILE_REPLACED, TAGCACHE_FILE_TEMP, TAGCACHE_FILE_SORT_SCAN
    };
    char path[MAX_PATH];
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
    {
        snprintf(path, sizeof path, "%s/%s", tc_stat.db_path, names[i]);
        remove(path);
    }
}
