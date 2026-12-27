// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. From NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// plat_files.h on Linux (and other POSIX systems).
#define _GNU_SOURCE
#include "plat_files.h"

#include <dirent.h>
#include <string.h>
#include <sys/stat.h>

FILE *plat_fopen(const char *path, const char *mode) { return path && mode ? fopen(path, mode) : NULL; }

int plat_list_dir(const char *dir, PlatDirEntry *out, int cap) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    int n = 0;
    struct dirent *de;
    while (n < cap && (de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || strlen(de->d_name) >= sizeof out->name) continue;
        char path[4096];
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(path, &st)) continue;
        PlatDirEntry *e = &out[n++];
        snprintf(e->name, sizeof e->name, "%s", de->d_name);
        e->dir = S_ISDIR(st.st_mode);
    }
    closedir(d);
    return n;
}
