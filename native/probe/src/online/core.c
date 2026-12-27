// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. Part of NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// The online core: see core.h. Two locks: g_life orders start and stop (held over the worker's join, never taken by
// the worker), g_lock guards the state, the queue and the host's table (held for copies only, never while a job, an
// edit's host call or the host's own code runs).
#include "core.h"

#include "net.h"
#include "own.h"
#include "plat.h"
#include "seatapi.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_JOBS = 32 };

static PlatLock g_life = PLAT_LOCK_INIT;
static PlatLock g_lock = PLAT_LOCK_INIT;
static OnlineSnapshot g_state;
static OnlineHost g_host;        // the running core's; zero otherwise
static int g_running, g_quit;
static PlatThread *g_thread;
static PlatEvent *g_wake;        // auto-reset, made once (plat events are never freed): a job waits, or the core stops
static struct { OnlineJob fn; void *arg; } g_jobs[MAX_JOBS];
static unsigned g_head, g_count;
static int32_t g_threads;

static OnlineHost host_now(void) {
    plat_lock_shared(&g_lock);
    OnlineHost h = g_host;
    plat_unlock_shared(&g_lock);
    return h;
}

static volatile int32_t g_went_online;   // online_core_mark_online, since the core last started

void online_core_mark_online(void) {
    if (!plat_xchg(&g_went_online, 1)) online_core_log("online: the game went online: its setup is fixed for this run");
}

int online_core_setup_locked(void) {
    plat_lock_shared(&g_lock);
    int game = g_running && g_host.where == ONLINE_HOST_GAME;
    plat_unlock_shared(&g_lock);
    return game && plat_load(&g_went_online);
}

int online_core_running(void) {
    plat_lock_shared(&g_lock);
    int on = g_running;
    plat_unlock_shared(&g_lock);
    return on;
}

int online_core_threads(void) { return (int)plat_load(&g_threads); }

void online_core_snapshot(OnlineSnapshot *out) {
    plat_lock_shared(&g_lock);
    *out = g_state;
    plat_unlock_shared(&g_lock);
}

static PlatLock g_change_lock = PLAT_LOCK_INIT;
static void (*g_change_hooks[4])(void);
static int g_nchange;

int online_core_on_change(void (*fn)(void)) {
    int kept = 0;
    plat_lock(&g_change_lock);
    for (int i = 0; i < g_nchange && !kept; i++) kept = g_change_hooks[i] == fn;
    if (!kept && fn && g_nchange < 4) g_change_hooks[g_nchange++] = fn, kept = 1;
    plat_unlock(&g_change_lock);
    return kept;
}

static void changed(void) {
    for (int i = 0;; i++) {
        plat_lock_shared(&g_change_lock);
        void (*fn)(void) = i < g_nchange ? g_change_hooks[i] : NULL;
        plat_unlock_shared(&g_change_lock);
        if (!fn) break;
        fn();
    }
}

void online_core_edit(OnlineEdit edit, void *arg) {
    plat_lock(&g_lock);
    uint32_t rev = g_state.rev;
    if (edit) edit(&g_state, arg);
    g_state.rev = rev + 1, g_state.running = g_running, g_state.where = g_running ? g_host.where : 0;   // the core's own
    void (*invalidate)(void *) = g_running ? g_host.invalidate : NULL;
    void *ctx = g_host.ctx;
    plat_unlock(&g_lock);
    if (invalidate) invalidate(ctx);
    changed();
}

int online_core_saved_get(const char *key, char *out, size_t cap) {
    OnlineHost h = host_now();
    if (cap) out[0] = 0;
    return h.setting_get ? h.setting_get(h.ctx, key, out, cap) : 0;
}

int online_core_saved_set(const char *key, const char *value) {
    OnlineHost h = host_now();
    return h.setting_set ? h.setting_set(h.ctx, key, value) : 0;
}

// ---- a server that stands in for the one in the settings: what is in use, in memory
static const char *const kInUse[] = {"server", "server_typed", "identity", "identity_name", "pin_name", "pin", "consent18", "pin_discord", "pin_slot", "own_signed_out"};
enum { IN_USE = sizeof kInUse / sizeof kInUse[0] };
static PlatLock g_stand_lock = PLAT_LOCK_INIT;
static int32_t g_standing;
static char g_stand[IN_USE][300], g_stood_for[300];   // and the setting `server` that it stands in for

static int in_use_key(const char *key) {
    for (int i = 0; i < IN_USE; i++)
        if (!strcmp(key, kInUse[i])) return i;
    return -1;
}
static void stand_end(void) {   // g_stand_lock held
    plat_store(&g_standing, 0);
    memset(g_stand, 0, sizeof g_stand), memset(g_stood_for, 0, sizeof g_stood_for);
}

void online_core_stand_in_end(void) {
    plat_lock(&g_stand_lock);
    stand_end();
    plat_unlock(&g_stand_lock);
}

int online_core_stand_in(void) {
    static char now[IN_USE][300];   // the worker's
    if (plat_load(&g_standing)) return 1;
    for (int i = 0; i < IN_USE; i++)
        if (!online_core_saved_get(kInUse[i], now[i], sizeof now[i])) now[i][0] = 0;
    plat_lock(&g_stand_lock);
    memcpy(g_stand, now, sizeof g_stand);
    memcpy(g_stood_for, now[0], sizeof g_stood_for);
    plat_store(&g_standing, now[0][0] != 0);
    plat_unlock(&g_stand_lock);
    memset(now, 0, sizeof now);
    return plat_load(&g_standing);
}

int online_core_in_use(int (*get)(const char *key, char *out, size_t cap), const char *key, char *out, size_t cap) {
    const int i = plat_load(&g_standing) ? in_use_key(key) : -1;
    if (i >= 0) {
        char server[300] = "";
        if (!get("server", server, sizeof server)) server[0] = 0;
        plat_lock(&g_stand_lock);
        if (plat_load(&g_standing) && strcmp(server, g_stood_for)) stand_end();   // the Launcher or the start screen wrote another one
        const int on = plat_load(&g_standing), some = on && g_stand[i][0];
        if (on) snprintf(out, cap, "%s", g_stand[i]);
        plat_unlock(&g_stand_lock);
        if (on) return some;
    }
    return get(key, out, cap);
}

int online_core_stood_for(char *server, size_t cap) {
    char now[300], own[300] = "";
    if (cap) server[0] = 0;
    if (!online_core_setting_get("server", now, sizeof now)) return 0;   // (it ends when the setting changed)
    plat_lock_shared(&g_stand_lock);
    const int on = plat_load(&g_standing) && seatapi_base(g_stood_for, own, sizeof own);
    plat_unlock_shared(&g_stand_lock);
    if (on && cap) snprintf(server, cap, "%s", own);
    return on;
}

int online_core_setting_get(const char *key, char *out, size_t cap) {
    if (cap) out[0] = 0;
    return host_now().setting_get ? online_core_in_use(online_core_saved_get, key, out, cap) : 0;   // (also for a job that a stop waits for)
}

int online_core_setting_set(const char *key, const char *value) {
    const int i = plat_load(&g_standing) ? in_use_key(key) : -1;
    if (i >= 0) {
        plat_lock(&g_stand_lock);
        const int on = plat_load(&g_standing);
        if (on) memset(g_stand[i], 0, sizeof g_stand[i]), snprintf(g_stand[i], sizeof g_stand[i], "%s", value ? value : "");
        plat_unlock(&g_stand_lock);
        if (on) return 1;
    }
    return online_core_saved_set(key, value);
}

void online_core_log(const char *fmt, ...) {
    OnlineHost h = host_now();
    if (!h.log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    h.log(h.ctx, line);
}

int online_core_post(OnlineJob job, void *arg) {
    int queued = 0;
    plat_lock(&g_lock);
    if (g_running && job && g_count < MAX_JOBS) {
        unsigned at = (g_head + g_count++) % MAX_JOBS;
        g_jobs[at].fn = job, g_jobs[at].arg = arg;
        queued = 1;
    }
    plat_unlock(&g_lock);
    if (queued) plat_event_set(g_wake);
    return queued;
}

int online_core_server(char *out, size_t cap) {
    char server[256] = "";
    if (cap) out[0] = 0;
    online_core_setting_get("server", server, sizeof server);
    if (seatapi_base(server, out, cap)) return 1;
    if (cap) out[0] = 0;
    return 0;
}

// ---- the account: a server's own (<id>.ini: consent18, pin_name, pin), else Infinity's
static void account_apply(OnlineSnapshot *s, void *arg) {
    const OnlineSnapshot *a = arg;
    s->account_read = 1;
    s->infinity = a->infinity, s->consent = a->consent, s->has_pin = a->has_pin;
    memcpy(s->server, a->server, sizeof s->server);
    memcpy(s->identity, a->identity, sizeof s->identity);
    memcpy(s->name, a->name, sizeof s->name);
    s->reloads++;
}

static void job_reload(void *arg) {
    (void)arg;
    OnlineSnapshot a = {0};
    char consent[8] = "", pin[SEATAPI_SECRET_MAX + 1] = "";
    online_core_server(a.server, sizeof a.server);
    online_core_setting_get("identity", a.identity, sizeof a.identity);
    online_core_setting_get("pin_name", a.name, sizeof a.name);
    online_core_setting_get("pin", pin, sizeof pin);
    if (!a.identity[0] && !own_pin_is_for(online_core_setting_get, a.server, a.name, pin)) a.name[0] = pin[0] = 0;
    a.infinity = net_plays_with_infinity(a.identity, a.name);
    if (a.infinity) {
        a.has_pin = a.consent = net_player(a.name, sizeof a.name);
    } else {
        online_core_setting_get("consent18", consent, sizeof consent);
        a.consent = !strcmp(consent, "1");
        a.has_pin = seatapi_pin_ok(pin);
    }
    memset(pin, 0, sizeof pin);
    online_core_edit(account_apply, &a);
}

int online_core_reload(void) { return online_core_post(job_reload, NULL); }

// ---- what the worker does by itself (online_core_on_tick)
static PlatLock g_tick_lock = PLAT_LOCK_INIT;
static void (*g_tick_hooks[4])(void);
static int g_ntick;

int online_core_on_tick(void (*fn)(void)) {
    int kept = 0;
    plat_lock(&g_tick_lock);
    for (int i = 0; i < g_ntick && !kept; i++) kept = g_tick_hooks[i] == fn;
    if (!kept && fn && g_ntick < 4) g_tick_hooks[g_ntick++] = fn, kept = 1;
    plat_unlock(&g_tick_lock);
    return kept;
}

static void job_tick(void *arg) {
    (void)arg;
    for (int i = 0;; i++) {
        plat_lock_shared(&g_tick_lock);
        void (*fn)(void) = i < g_ntick ? g_tick_hooks[i] : NULL;
        plat_unlock_shared(&g_tick_lock);
        if (!fn) break;
        fn();
    }
}

// ---- the worker: the queue in order, asleep between jobs
static void worker(void *arg) {
    (void)arg;
    for (;;) {
        OnlineJob fn = NULL;
        void *job_arg = NULL;
        plat_lock(&g_lock);
        int quit = g_quit;
        if (!quit && g_count) {
            fn = g_jobs[g_head].fn, job_arg = g_jobs[g_head].arg;
            g_head = (g_head + 1) % MAX_JOBS, g_count--;
        }
        plat_unlock(&g_lock);
        if (quit) break;
        if (fn) fn(job_arg);
        else if (!plat_event_wait(g_wake, ONLINE_CORE_TICK_MS)) job_tick(NULL);   // nothing to do for a while
    }
    plat_add(&g_threads, -1);
}

static void running_set(const OnlineHost *host) {   // host NULL: stopped
    plat_lock(&g_lock);
    g_running = host != NULL, g_quit = host == NULL;
    g_head = g_count = 0;
    if (host) g_host = *host;
    else memset(&g_host, 0, sizeof g_host);
    g_state.rev++;
    g_state.running = g_running, g_state.where = host ? host->where : 0;
    if (host) {   // whatever a run before read may be another player's: empty until this one reads
        g_state.account_read = g_state.infinity = g_state.consent = g_state.has_pin = 0;
        g_state.server[0] = g_state.identity[0] = g_state.name[0] = 0;
        g_state.reloads = 0;
    }
    plat_unlock(&g_lock);
}

int online_core_start(const OnlineHost *host) {
    plat_lock(&g_life);
    int on = online_core_running();
    if (!on && host) {
        if (!g_wake) g_wake = plat_event_new(0);
        if (g_wake) {
            plat_store(&g_went_online, 0);   // a core started anew: its host goes online again first (the next
                                             // Online Play in the game marks it at once)
            running_set(host);
            plat_inc(&g_threads);
            g_thread = plat_thread_new(worker, NULL);
            if (g_thread) {
                on = 1;
                online_core_reload();
                online_core_post(job_tick, NULL);
            } else {
                plat_add(&g_threads, -1);
                running_set(NULL);
            }
        }
    }
    plat_unlock(&g_life);
    return on;
}

// ---- services with their own threads: told to stop first (their own lock: fn may be registered from any thread)
enum { MAX_STOP_HOOKS = 8 };
static PlatLock g_hooks_lock = PLAT_LOCK_INIT;
static void (*g_stop_hooks[MAX_STOP_HOOKS])(void);
static int g_nhooks;

int online_core_on_stop(void (*fn)(void)) {
    int kept = 0;
    plat_lock(&g_hooks_lock);
    for (int i = 0; i < g_nhooks && !kept; i++) kept = g_stop_hooks[i] == fn;
    if (!kept && fn && g_nhooks < MAX_STOP_HOOKS) g_stop_hooks[g_nhooks++] = fn, kept = 1;
    plat_unlock(&g_hooks_lock);
    return kept;
}

void online_core_stop(void) {
    plat_lock(&g_life);
    if (online_core_running()) {
        const int start_screen = host_now().where == ONLINE_HOST_START_SCREEN;
        for (int i = 0;; i++) {   // the core still runs: a service's thread may be in a call of it
            plat_lock_shared(&g_hooks_lock);
            void (*fn)(void) = i < g_nhooks ? g_stop_hooks[i] : NULL;
            plat_unlock_shared(&g_hooks_lock);
            if (!fn) break;
            fn();
        }
        // no new jobs and no host calls from here on; the job that runs now ends on its own (not from a job: the
        // worker cannot wait for itself)
        plat_lock(&g_lock);
        g_running = 0, g_quit = 1;
        plat_unlock(&g_lock);
        plat_event_set(g_wake);
        plat_thread_join(g_thread);
        g_thread = NULL;
        if (start_screen) online_core_stand_in_end();   // the game may start in this process, and asks the player's server first
        running_set(NULL);
    }
    plat_unlock(&g_life);
}
