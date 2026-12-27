// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. Part of NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// The online core: the mod's online state without a launcher, in
// whichever process shows its pages. One state struct behind a lock, one worker thread that does what must not run
// on the UI thread (settings, later every request to a server), and a call to the host's invalidate whenever the
// state changed, so a page that shows it is built again.
//
// No runtime header here and nothing of the game: the start screen's process has no plugin API, so the
// core knows its host only through OnlineHost (the mod's UI fills it; the tests from fakes). A page's build
// callback reads the state with online_core_snapshot, which copies and never waits on the network.
//
// Life: online_core_start when the host opens the mod's UI, online_core_stop when it closes it (its on_close:
// the start screen ends or the player disabled the mod, the game ends) or the UI faulted. Stop returns with the
// worker gone, so nothing of the core runs afterwards; on Windows the start screen's process stays in memory, with
// this library loaded, for the whole game. It can be started again.
#ifndef MKWMP_ONLINE_CORE_H
#define MKWMP_ONLINE_CORE_H

#include <stddef.h>
#include <stdint.h>

enum { ONLINE_HOST_START_SCREEN = 1, ONLINE_HOST_GAME = 2 };

// What the core needs of its host. Every entry may be called from the worker thread; each gets ctx back.
typedef struct OnlineHost {
    void *ctx;
    int where;                                        // ONLINE_HOST_*
    void (*log)(void *ctx, const char *line);         // one line into the host's log; may be NULL
    // The mod's settings of the player playing (<id>.ini: the same file in both processes). May be NULL.
    int (*setting_get)(void *ctx, const char *key, char *out, size_t cap);
    int (*setting_set)(void *ctx, const char *key, const char *value);
    void (*invalidate)(void *ctx);                    // the state changed: build the shown page again; may be NULL
} OnlineHost;

// The state a page shows, copied whole. Never a secret: the PIN stays in the settings.
typedef struct OnlineSnapshot {
    uint32_t rev;         // counts the changes since the process started (kept over a stop and a start)
    int running;          // the core is started
    int where;            // ONLINE_HOST_* of the running core, else 0
    // Who plays, as the game's own sign-in reads it (backend_plugin.c decide_settings): the player's Infinity account
    // (net.h), or, on a server that keeps accounts of its own, the one they have there (own.h).
    int account_read;     // it was read at least once since the start
    int infinity;         // an Infinity account: nothing of it is in the settings
    int consent;          // the privacy policy is accepted (Infinity: by who is signed in)
    int has_pin;          // signed in: a PIN is stored, or Infinity knows the player
    char name[64];        // the gamertag; "" when none
    char server[256];     // the server in use: the player's choice, else the official one
    char identity[256];   // the accounts' address that server names, "" when it keeps its own
    uint32_t reloads;     // how often this was read since the start
} OnlineSnapshot;

// 1 when the core runs after the call (also when it ran already: host is then ignored), 0 without a worker thread.
// The account is read on the worker right away.
int online_core_start(const OnlineHost *host);
// Stops the worker and waits for it; what was queued and has not started is dropped. Nothing when it is not running.
void online_core_stop(void);
int online_core_running(void);
// A service with a thread of its own beside the worker (one that waits on a server for long: a sign-in in the
// browser, a poll): fn() is called by every online_core_stop of a running core, before the worker is stopped, on the
// stopping thread; it must return with the service's threads gone (they may still use the core until then). Kept for
// the process's life (a core started again calls it again at its next stop); the same fn twice is one. 1 kept, 0
// when 8 are there already.
int online_core_on_stop(void (*fn)(void));
// The worker threads alive now: 0 after online_core_stop returned.
int online_core_threads(void);

// The state now. Any thread; waits for nothing but the state's lock (held for a copy).
void online_core_snapshot(OnlineSnapshot *out);
// Changes the state: edit runs under the lock (it must only write *s), rev counts on, and the host is told to build
// again. Any thread.
typedef void (*OnlineEdit)(OnlineSnapshot *s, void *arg);
void online_core_edit(OnlineEdit edit, void *arg);

// Something that follows the state (a mod's home card, say): fn() runs after every
// online_core_edit, on the thread that edited (the worker, a service's thread), with no lock of the core held. It must
// be cheap and must not call online_core_edit. Kept for the process's life; the same fn twice is one. 1 kept, 0 when 4
// are there already.
int online_core_on_change(void (*fn)(void));

// Something the worker does by itself: fn() runs on the worker right after the start's first read of the settings, and
// then whenever the worker had nothing to do for ONLINE_CORE_TICK_MS (the shared account store looks whether another
// game changed it). It must be cheap when there is nothing new. Kept for the process's life; the same fn twice is one.
// 1 kept, 0 when 4 are there already.
enum { ONLINE_CORE_TICK_MS = 5000 };
int online_core_on_tick(void (*fn)(void));

// Runs job(arg) on the worker, after the jobs queued before it. 1 queued; 0 when the core is not running or 32 wait.
// A job dropped by a stop is never called: arg must not be something only the job frees.
typedef void (*OnlineJob)(void *arg);
int online_core_post(OnlineJob job, void *arg);
// Queues a fresh read of the account (a page changed the settings, Infinity told of a change, or the player asked). 1 queued.
int online_core_reload(void);
// Online play's setup (the network, the server, the account, the consent) is fixed once the game went online in this
// run: the game signed in with it. Before that it may change in the game too (a console has no start screen: the
// mod's pages in the runtime's overlay set it up, and the player's Online Play takes it; npln_engage_unconfigured).
// online_core_mark_online: the game went online (backend_plugin.c, at the Online Play that took it). Any thread.
void online_core_mark_online(void);
// 1 while the setup cannot change here: in the game's process once it went online. The start screen: never.
int online_core_setup_locked(void);

// The server in use: the setting `server`, unless another one stands in for it. 1, and its base address in out; 0: none yet
// (net.h finds the official one in Infinity's list and keeps it there). The setting `identity` says whose accounts it takes ("": its own).
int online_core_server(char *out, size_t cap);

// The host's settings and log, for the core's jobs and the pages. 0 / nothing when the core is not running.
int online_core_setting_get(const char *key, char *out, size_t cap);
int online_core_setting_set(const char *key, const char *value);

// Another server stands in for the one in the settings, which gives no answer (net.c). From online_core_stand_in on, what
// is in use (`server`, its account, whose accounts it takes) is a copy in memory: online_core_setting_get and _set are about that
// copy, and the settings keep the player's server and account as they are, for the next start and for older versions. It
// ends with the start screen's core, with the game, when the player chooses a server, and when `server` in the settings changes.
int online_core_stand_in(void);         // 1: it stands in; the caller then takes the server
void online_core_stand_in_end(void);
int online_core_stood_for(char *server, size_t cap);   // 1, and the base address of the player's own server, while another one stands in
// A setting as in use, for who reads the settings without the core (the plugin in the game, its seat): get reads them.
int online_core_in_use(int (*get)(const char *key, char *out, size_t cap), const char *key, char *out, size_t cap);
int online_core_saved_get(const char *key, char *out, size_t cap);    // as the settings have it
int online_core_saved_set(const char *key, const char *value);
void online_core_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
