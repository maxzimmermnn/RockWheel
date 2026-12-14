#!/usr/bin/env python3
"""Copies the functions of apps/settings.c that save and recover config.cfg
and .resume.cfg into a file fstest.c includes, so the crash test runs them as
they are, and defines HAVE_<name> for each one found; with a third argument,
apps/file_write.c too, whole but for its #include "..." lines (fstest.c has
the headers), after apps/file_write.h, and HAVE_FILE_WRITE:

    python3 -I extract.py ../../apps/settings.c settings_fns.c [file_write.c]

With --tagcache, the database commit's swap and its recovery from
apps/tagcache.c, with the definitions they use from it and tagcache.h, and
HAVE_SWAP_WHOLE; nothing for a tree whose swap has no check:

    python3 -I extract.py --tagcache tagcache.c tagcache.h tagcache_fns.c
"""
import os
import re
import sys

NAMES = ("rename_temp_file", "settings_file_whole", "settings_file_replace",
         "settings_file_recover", "settings_save_new")


def extract(lines, name):
    start = re.compile(r"^static\b[^;]*\b%s\(" % name)
    for i, line in enumerate(lines):
        if start.match(line):
            for j in range(i, len(lines)):
                if lines[j].rstrip("\n") == "}":
                    return i, lines[i:j + 1]
    return None, None


def without_includes(path):
    with open(path, encoding="utf-8") as f:
        lines = f.readlines()
    out = ['#line 1 "%s"\n' % path]
    for line in lines:
        out.append("\n" if line.startswith('#include "') else line)
    return out


TC_FUNCTIONS = ("write_journal", "swap_names", "swap_file_size", "swap_whole",
                "remove_new_files", "commit_drop", "commit_swap",
                "commit_undo", "commit_swap_or_undo", "commit_recover")
TC_STRUCTS = ("tagcache_header", "master_header", "commit_journal")
TC_DEFINES = re.compile(r"#define (TAG_BIT|TAGCACHE_TAG_IN|TAGCACHE_NUMERIC_TAGS"
                        r"|TAGCACHE_IS_NUMERIC|TAGCACHE_SORTED_TAGS"
                        r"|TAGCACHE_IS_SORTED|TAGCACHE_FORMAT|TAGCACHE_MAGIC"
                        r"|TAGCACHE_FILE_\w+|SWAP_FILES|JOURNAL_OLD_SIZE)\b")


def block(lines, i, path):
    """the lines from i to the end of the declaration, a define's last
    continued line or a closing brace's"""
    j = i
    if lines[i].startswith("#define"):
        while lines[j].rstrip("\n").endswith("\\"):
            j += 1
    else:
        while "};" not in lines[j]:
            j += 1
    return ['#line %d "%s"\n' % (i + 1, path)] + lines[i:j + 1]


def tagcache(c, h, out):
    """the definitions, then tagcache_host.h, which stands in for what the
    functions call of the rest of tagcache.c, then the functions"""
    defs, fns = ["#define HAVE_SWAP_WHOLE\n"], ['#include "tagcache_host.h"\n']
    for path in (h, c):
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
        for i, line in enumerate(lines):
            if TC_DEFINES.match(line) or line.startswith("enum tag_type") \
                    or line.startswith("enum { JOURNAL_BUILDING") \
                    or re.match(r"struct (%s)\b[^;]*$" % "|".join(TC_STRUCTS),
                                line):
                defs.extend(block(lines, i, path))
        for name in TC_FUNCTIONS if path == c else ():
            at, body = extract(lines, name)
            if not body:
                defs = fns = []
                break
            fns.append('#line %d "%s"\n' % (at + 1, path))
            fns.extend(body)
    with open(out, "w", encoding="utf-8") as f:
        f.writelines(defs + fns)


def main():
    if sys.argv[1] == "--tagcache":
        tagcache(*sys.argv[2:5])
        return
    src, out = sys.argv[1], sys.argv[2]
    with open(src, encoding="utf-8") as f:
        lines = f.readlines()
    parts = []
    if len(sys.argv) > 3 and sys.argv[3]:
        fw = sys.argv[3]
        parts.append("#define HAVE_FILE_WRITE\n")
        parts.extend(without_includes(os.path.splitext(fw)[0] + ".h"))
        parts.extend(without_includes(fw))
    for name in NAMES:
        at, body = extract(lines, name)
        if body:
            parts.append("#define HAVE_%s\n" % name.upper())
            parts.append('#line %d "%s"\n' % (at + 1, src))
            parts.extend(body)
    with open(out, "w", encoding="utf-8") as f:
        f.writelines(parts)


main()
