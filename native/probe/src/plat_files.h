// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. From NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// Files and folders with UTF-8 paths, for the performance log (online/perflog.c): plat_files_win.c, plat_files_posix.c.
#ifndef MKWMP_PLAT_FILES_H
#define MKWMP_PLAT_FILES_H

#include <stdint.h>
#include <stdio.h>

FILE *plat_fopen(const char *path, const char *mode);   // fopen with a UTF-8 path (Windows: _wfopen); NULL on failure
typedef struct {
    char name[256];    // the entry's name, UTF-8 (no folder)
    int dir;
} PlatDirEntry;
// The entries of dir (not "." or ".."), at most cap, in no particular order: how many, -1 when dir cannot be read.
int plat_list_dir(const char *dir, PlatDirEntry *out, int cap);

#endif
