// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. From NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
#include "perflog.h"

#include "plat.h"
#include "../plat_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { INI_MAX = 1 << 20, DIR_MAX = 512 };

// The first line and the last one of what the mod writes: the same as in every version before, whose lines are taken
// away too.
static const char kPerfStart[] = "# mkwmp: performance log (Mods > MKWRecompMP > Options > Support; the mod takes these lines away when it is turned off)";
static const char kPerfEnd[] = "# mkwmp: end";

static void game_folder(const char *given, char *out, size_t cap) {
    if (given && *given) snprintf(out, cap, "%s", given);
    else if (!plat_exe_path(out, cap, "")) out[0] = 0;
    size_t n = strlen(out);
    while (n > 1 && (out[n - 1] == '/' || out[n - 1] == '\\')) out[--n] = 0;
}

static char *read_whole(const char *path, size_t max, size_t *n) {
    *n = 0;
    FILE *f = plat_fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 1 << 16, len = 0;
    char *buf = malloc(cap + 1);
    while (buf) {
        if (len == cap) {
            if (cap >= max) break;
            cap = cap * 2 > max ? max : cap * 2;
            char *more = realloc(buf, cap + 1);
            if (!more) {
                free(buf);
                buf = NULL;
                break;
            }
            buf = more;
        }
        size_t got = fread(buf + len, 1, cap - len, f);
        if (!got) break;
        len += got;
    }
    fclose(f);
    if (buf) buf[len] = 0, *n = len;
    return buf;
}

static int write_whole(const char *path, const void *data, size_t n) {
    FILE *f = plat_fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static int ini_path(const char *game_dir, char *out, size_t cap) {
    char game[600];
    game_folder(game_dir, game, sizeof game);
    return game[0] && snprintf(out, cap, "%s/mkw.ini", game) < (int)cap;
}

// The text without our block: into out (cap at least n + 1); 1 when there was one.
static int strip_block(const char *t, size_t n, char *out, size_t *out_n) {
    const char *s = strstr(t, kPerfStart), *e = s ? strstr(s, kPerfEnd) : NULL;
    if (!s || !e) {
        memcpy(out, t, n), out[n] = 0, *out_n = n;
        return 0;
    }
    e += strlen(kPerfEnd);
    while (*e == '\r' || *e == '\n') e++;
    size_t a = (size_t)(s - t);
    memcpy(out, t, a);
    size_t b = n - (size_t)(e - t);
    memcpy(out + a, e, b);
    *out_n = a + b;
    out[*out_n] = 0;
    return 1;
}

// the runtime's settings file sets trace itself (a line "trace = ...", with or without the runtime's key prefix)
static int sets_trace(const char *t) {
    for (const char *l = t; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) {
        while (*l == ' ' || *l == '\t') l++;
        const char *k = l;
        if (!strncmp(k, "MKW_", 4) || !strncmp(k, "mkw_", 4)) k += 4;
        if (strncmp(k, "trace", 5) && strncmp(k, "TRACE", 5)) continue;
        k += 5;
        while (*k == ' ' || *k == '\t') k++;
        if (*k == '=') return 1;
    }
    return 0;
}

int perflog_state(const char *game_dir) {
    char path[700];
    if (!ini_path(game_dir, path, sizeof path)) return -1;
    size_t n;
    char *t = read_whole(path, INI_MAX, &n);
    if (!t) return -1;
    int on = strstr(t, kPerfStart) != NULL;
    free(t);
    return on;
}

int perflog_set(const char *game_dir, int on) {
    char path[700], game[600];
    if (!ini_path(game_dir, path, sizeof path)) return 0;
    game_folder(game_dir, game, sizeof game);
    size_t n;
    char *t = read_whole(path, INI_MAX, &n);
    if (!t) return 0;
    char *rest = malloc(n + 1024 + 2 * sizeof game);
    if (!rest) {
        free(t);
        return 0;
    }
    size_t m;
    strip_block(t, n, rest, &m);
    if (on) {
        const char *nl = strstr(t, "\r\n") ? "\r\n" : "\n";
        if (m && rest[m - 1] != '\n') m += (size_t)sprintf(rest + m, "%s", nl);
        m += (size_t)sprintf(rest + m, "%s%s[mkwmp-perf]%s", kPerfStart, nl, nl);
        if (!sets_trace(rest)) m += (size_t)sprintf(rest + m, "trace = perf%s", nl);
        m += (size_t)sprintf(rest + m, "profile = %s%clogs%cperf%crun.prof%sprofile_slow = 50%s%s%s", game,
#ifdef _WIN32
                             '\\', '\\', '\\',
#else
                             '/', '/', '/',
#endif
                             nl, nl, kPerfEnd, nl);
        char perf[700];
        snprintf(perf, sizeof perf, "%s/logs/perf", game);
        plat_mkdirs(perf);
    }
    int ok = write_whole(path, rest, m);
    free(t), free(rest);
    return ok;
}

void perflog_fresh(const char *game_dir) {
    char game[600], perf[700];
    game_folder(game_dir, game, sizeof game);
    snprintf(perf, sizeof perf, "%s/logs/perf", game);
    PlatDirEntry *e = malloc(DIR_MAX * sizeof *e);
    int n = e ? plat_list_dir(perf, e, DIR_MAX) : -1;
    for (int i = 0; i < n; i++) {
        if (e[i].dir || strncmp(e[i].name, "run.prof", 8)) continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", perf, e[i].name);
        plat_remove(path);
    }
    free(e);
}
