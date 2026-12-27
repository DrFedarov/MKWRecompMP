// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. From NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// plat_files.h on Windows.
#include "plat_files.h"

#include <windows.h>

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int wide(const char *s, wchar_t *out, int cap) { return s && MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0; }
static int narrow(const wchar_t *s, char *out, size_t cap) {
    return WideCharToMultiByte(CP_UTF8, 0, s, -1, out, (int)cap, NULL, NULL) > 0;
}

FILE *plat_fopen(const char *path, const char *mode) {
    wchar_t p[MAX_PATH * 2], m[16];
    if (!wide(path, p, MAX_PATH * 2) || !wide(mode, m, 16)) return NULL;
    return _wfopen(p, m);
}

int plat_list_dir(const char *dir, PlatDirEntry *out, int cap) {
    char pattern[MAX_PATH * 2];
    wchar_t w[MAX_PATH * 2];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    if (!wide(pattern, w, MAX_PATH * 2)) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    int n = 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (n >= cap) break;
        PlatDirEntry *e = &out[n];
        if (!narrow(fd.cFileName, e->name, sizeof e->name)) continue;
        e->dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
