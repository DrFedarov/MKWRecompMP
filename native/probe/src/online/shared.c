// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. Part of NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// See shared.h. After store.c of the mod core that 2.0.21 was built on: lines "key=value", the first one "v=1", written in
// one step under accounts.lock, as the Infinity SDK does (crates/infinity/src/account.rs).
#include "shared.h"

#include "plat.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PURPOSE "infinity/accounts/v1"
enum { MOST = 64 * 1024, MORE = 256, TRIES = 40, TRY_MS = 50, STALE_MS = 10000 };
#ifdef _WIN32
#define APP "Infinity"
#else
#define APP "infinity"
#endif

static int file_in(const char *name, char *out, size_t cap) {
    char dir[1024];
    if (plat_getenv("INFINITY_ACCOUNTS_DIR", dir, sizeof dir - 1) && dir[0]) return snprintf(out, cap, "%s/%s", dir, name) < (int)cap;
    return plat_config_dir(dir, sizeof dir, APP) && snprintf(out, cap, "%s%s", dir, name) < (int)cap;
}

static int lock_take(const char *lock) {
    for (int i = 0; i < TRIES; i++) {
        int got = plat_lock_file(lock);
        if (got) return got == 1;
        uint64_t at = 0;
        int64_t now[2];
        plat_realtime(now);
        if (plat_file_stamp(lock, &at, NULL) && (uint64_t)now[0] * 1000u > at + STALE_MS) plat_remove(lock);   // left behind
        else plat_sleep_ms(TRY_MS);
    }
    return 0;
}

// The line's value when it is key's, else NULL.
static const char *value_of(const char *line, const char *key) {
    size_t n = strlen(key);
    return !strncmp(line, key, n) && line[n] == '=' ? line + n + 1 : NULL;
}
static void value(const char *text, const char *key, char *out, size_t cap) {
    out[0] = 0;
    for (const char *line = text; line; line = strchr(line, '\n'), line = line ? line + 1 : NULL) {
        const char *v = value_of(line, key);
        if (!v) continue;
        snprintf(out, cap, "%.*s", (int)strcspn(v, "\r\n"), v);
        return;
    }
}

static int same(const char *a, const char *b) {
    for (; *a && tolower((unsigned char)*a) == tolower((unsigned char)*b); a++, b++) {}
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

// text without the account into out (text's size and MORE). 0: it has no such account.
static int without(const char *text, const char *origin, const char *name, char *out) {
    static const char *const gone[] = {"name", "pin", "consent", "privacy", "discord", "updated", "out", "out_name"};
    enum { GONE = sizeof gone / sizeof gone[0] };
    char keys[GONE][48], at[32], key[48], v[80];
    uint64_t h = 14695981039346656037ull;   // FNV-1a
    for (const char *p = origin; *p; p++) h = (h ^ (uint64_t)(unsigned char)tolower((unsigned char)*p)) * 1099511628211ull;
    snprintf(at, sizeof at, "acct.%016llx", (unsigned long long)h);
    snprintf(key, sizeof key, "%s.identity", at);
    value(text, key, v, sizeof v);
    if (!strcmp(v, "1")) return 0;   // Infinity's
    snprintf(key, sizeof key, "%s.name", at);
    value(text, key, v, sizeof v);
    if (!v[0] || !same(v, name)) return 0;
    for (int i = 0; i < GONE; i++) snprintf(keys[i], sizeof keys[i], "%s.%s", at, gone[i]);
    value(text, "rev", v, sizeof v);
    const long long rev = atoll(v) + 1;
    size_t n = 0;
    for (const char *line = text; *line;) {
        size_t len = strcspn(line, "\n");
        const int whole = line[len] == '\n';
        int drop = value_of(line, "rev") != NULL;
        for (int i = 0; i < GONE; i++) drop |= value_of(line, keys[i]) != NULL;
        if (!drop) {
            memcpy(out + n, line, len), n += len;
            out[n++] = '\n';
        }
        line += len + (size_t)whole;
    }
    int64_t now[2];
    plat_realtime(now);
    snprintf(out + n, MORE, "rev=%lld\n%s.updated=%lld\n%s.out=%lld\n%s.out_name=%.32s\n", rev, at, (long long)now[0], at, (long long)now[0], at, name);
    return 1;
}

int shared_sign_out(const char *origin, const char *name) {
    char path[1100], lock[1100], v[16];
    if (!origin[0] || !name[0]) return 1;
    if (!file_in("accounts.dat", path, sizeof path) || !plat_file_stamp(path, NULL, NULL)) return 1;
    if (!file_in("accounts.lock", lock, sizeof lock)) return 0;
    if (!lock_take(lock)) return 0;
    char *text = calloc(1, MOST + 1), *next = calloc(1, MOST + 1 + MORE);
    int done = 0;
    if (text && next) {
        long got = plat_secret_get(path, PURPOSE, text, MOST);
        value(text, "v", v, sizeof v);
        // (a newer version's file is not for this one to write, nor one with a zero byte: what is after it would be lost)
        if (got > 0 && (size_t)got == strlen(text) && !strcmp(v, "1")) {
            done = !without(text, origin, name, next);
            for (int i = 0; i < 5 && !done; i++) {   // a reader may have it open for a moment
                if (i) plat_sleep_ms(TRY_MS);
                done = plat_secret_set(path, PURPOSE, next, strlen(next));
            }
        }
        memset(text, 0, MOST + 1), memset(next, 0, MOST + 1 + MORE);
    }
    free(text), free(next);
    plat_remove(lock);
    return done;
}