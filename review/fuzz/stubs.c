/* What the harnesses' firmware sources call and the fuzzers don't need. */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include <strings.h>
#include <stdbool.h>

int string_option(const char *option, const char *const oplist[],
                  bool ignore_case)
{
    /* apps/misc.c's, as it is */
    const char *op;
    int (*cmp_fn)(const char*, const char*) = &strcasecmp;
    if (!ignore_case)
        cmp_fn = strcmp;
    for (int i = 0; (op = oplist[i]) != NULL; i++)
        if (cmp_fn(op, option) == 0)
            return i;
    return -1;
}

void debugf(const char *fmt, ...)
{
    static int on = -1;
    if (on < 0)
        on = getenv("FUZZ_DEBUG") != NULL;
    if (!on)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}
void yield(void) { }
__attribute__((weak)) volatile long current_tick; /* the cover decode times (resize.c) */
void panicf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "panicf: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    abort();
}
