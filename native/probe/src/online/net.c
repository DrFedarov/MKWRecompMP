// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
#include "net.h"

#include "core.h"
#include "friendsvc.h"
#include "own.h"

#include "plat.h"
#include "seatapi.h"
#include "../ui/ui.h"
#include "infinity_load.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MKWMP_APP_ID
#error "build.py gives the App ID"
#endif

static PlatLock g_life = PLAT_LOCK_INIT;   // start and stop
static PlatLock g_lock = PLAT_LOCK_INIT;   // the texts, the list and the server's kind
static void *g_library;
static Infinity *volatile g_inf;
static int32_t g_users, g_stop, g_missing, g_measuring, g_choosing, g_playing, g_known, g_friends_rev;
static PlatThread *g_events;
static void (*g_log)(const char *line);
static char g_note[640], g_pass_why[256];
static int g_note_failed;
static NetServer g_servers[NET_SERVERS];
static int g_nservers = -1, g_list_failed;
static char g_kind_of[256];                // the server that said whose accounts it takes ...
static int g_kind_own;                     // ... and what it said

static void on_log(void *user, const char *line) {
    (void)user;
    char text[600];
    snprintf(text, sizeof text, "infinity: %s", line);
    if (g_log) g_log(text);
    else online_core_log("%s", text);
}
#define LOG(...)                                 \
    do {                                         \
        char line_[500];                         \
        snprintf(line_, sizeof line_, __VA_ARGS__); \
        on_log(NULL, line_);                     \
    } while (0)

int net_note(char *text, size_t cap, int *failed) {
    plat_lock_shared(&g_lock);
    snprintf(text, cap, "%s", g_note);
    if (failed) *failed = g_note_failed;
    plat_unlock_shared(&g_lock);
    return text[0] != 0;
}

void net_note_set(const char *text, int failed) {
    plat_lock(&g_lock);
    snprintf(g_note, sizeof g_note, "%s", text ? text : "");
    g_note_failed = failed;
    plat_unlock(&g_lock);
    ui_invalidate();
}

// ---- the library
void *net_library(void) { return g_library; }
int net_missing(void) { return plat_load(&g_missing); }

Infinity *net_hold(void) {
    plat_add(&g_users, 1);
    Infinity *inf = __atomic_load_n(&g_inf, __ATOMIC_SEQ_CST);
    if (!inf) plat_add(&g_users, -1);
    return inf;
}
void net_release(void) { plat_add(&g_users, -1); }

int net_player(char *name, size_t cap) {
    if (name && cap) name[0] = 0;
    Infinity *inf = net_hold();
    if (!inf) return 0;
    InfinityAccount a = {.size = sizeof a};
    int in = infinity_account(inf, &a) == INFINITY_OK && a.state == INFINITY_SIGNED_IN && seatapi_name_ok(a.name);
    net_release();
    if (in && name && cap) snprintf(name, cap, "%s", a.name);
    return in;
}

int net_player_wait(char *name, size_t cap, int ms) {
    for (uint64_t from = plat_ms();;) {
        if (net_player(name, cap)) return 1;
        // it told of the account once: nobody is signed in
        if (net_missing() || !__atomic_load_n(&g_inf, __ATOMIC_SEQ_CST) || plat_load(&g_known) || plat_ms() - from >= (uint64_t)ms) return 0;
        plat_sleep_ms(10);
    }
}

int net_player_known(void) { return net_missing() || plat_load(&g_known); }

int net_plays_with_infinity(const char *identity, const char *own_name) {
    return (identity && identity[0]) || !seatapi_name_ok(own_name ? own_name : "");
}

int net_pass(const char *server, char *out, size_t cap, int ms, const int32_t *stop, char *why, size_t why_cap) {
    int r = INFINITY_WAIT;
    if (why_cap) why[0] = 0;
    plat_lock(&g_lock);
    g_pass_why[0] = 0;
    plat_unlock(&g_lock);
    for (uint64_t from = plat_ms(); r == INFINITY_WAIT && plat_ms() - from < (uint64_t)ms && !(stop && plat_load((int32_t *)(uintptr_t)stop));) {
        Infinity *inf = net_hold();
        if (!inf) return INFINITY_E_SIGNED_OUT;
        r = infinity_server_pass(inf, server, out, (uint32_t)cap);
        net_release();
        // just after a sign-in it knows the player a moment before it has passes for them
        if (r == INFINITY_E_SIGNED_OUT && plat_ms() - from < 3000 && net_player(NULL, 0)) r = INFINITY_WAIT;
        if (r == INFINITY_WAIT) plat_sleep_ms(20);
    }
    if (r == INFINITY_WAIT) r = INFINITY_E_OFFLINE;
    if (r != INFINITY_OK) {
        plat_sleep_ms(100);   // the event with the words for it
        plat_lock_shared(&g_lock);
        snprintf(why, why_cap, "%s", g_pass_why);
        plat_unlock_shared(&g_lock);
    }
    return r;
}

void net_playing_on(const char *server) {
    plat_store(&g_playing, server != NULL);
    Infinity *inf = net_hold();
    if (!inf) return;
    infinity_playing_on(inf, server);
    net_release();
}
int net_is_playing(void) { return plat_load(&g_playing); }
uint32_t net_friends_rev(void) { return (uint32_t)plat_load(&g_friends_rev); }

// ---- the servers
static int nearer(const void *x, const void *y) {
    const NetServer *a = x, *b = y;
    if (a->official != b->official) return a->official ? -1 : 1;
    unsigned da = (unsigned)a->ms, db = (unsigned)b->ms;   // -1, not known, is the farthest
    return da != db ? (da < db ? -1 : 1) : strcmp(a->name, b->name);
}

int net_servers(NetServer *out, int cap, int *failed) {
    plat_lock_shared(&g_lock);
    int n = g_nservers < cap ? g_nservers : cap;
    if (n > 0) memcpy(out, g_servers, (size_t)n * sizeof *out);
    if (failed) *failed = g_list_failed;
    plat_unlock_shared(&g_lock);
    return n;
}

void net_look(void) {
    Infinity *inf = net_hold();
    if (!inf) return;
    infinity_browse(inf);
    net_release();
}

// How far the servers are: a thread of its own, as each one that is away costs its whole time.
static void measure(void *arg) {
    (void)arg;
    static NetServer s[NET_SERVERS];
    int n = net_servers(s, NET_SERVERS, NULL);
    for (int i = 0; i < n && i < 20 && !plat_load(&g_stop); i++) {
        int ms = -1;
        for (int k = 0; k < 2; k++)   // the first one connects
            if (seatapi_ping(s[i].address, 1500, &ms).status / 100 != 2) {
                ms = -1;
                break;
            }
        plat_lock(&g_lock);
        for (int k = 0; k < g_nservers; k++)
            if (!strcmp(g_servers[k].address, s[i].address)) g_servers[k].ms = ms;
        if (g_nservers > 1) qsort(g_servers, (size_t)g_nservers, sizeof g_servers[0], nearer);
        plat_unlock(&g_lock);
        ui_invalidate();
    }
    plat_store(&g_measuring, 0);
}

static void on_listings(Infinity *inf, const InfinityEvent *e) {
    static InfinityListing all[NET_SERVERS];   // the events' thread alone
    static NetServer fresh[NET_SERVERS];
    memset(all, 0, sizeof all);
    all[0].size = sizeof all[0];
    int n = e->error ? 0 : infinity_listings(inf, all, NET_SERVERS), k = 0;
    for (int i = 0; i < n && i < NET_SERVERS; i++) {
        NetServer *s = &fresh[k];
        if (all[i].kind != INFINITY_LISTING_SERVER || !seatapi_base(all[i].address, s->address, sizeof s->address)) continue;
        snprintf(s->name, sizeof s->name, "%s", all[i].name);
        snprintf(s->region, sizeof s->region, "%s", all[i].region);
        s->players = all[i].players, s->max_players = all[i].max_players, s->official = all[i].official;
        s->ms = -1;
        k++;
    }
    plat_lock(&g_lock);
    g_list_failed = e->error != 0;
    if (!e->error) {
        for (int i = 0; i < k; i++)
            for (int j = 0; j < g_nservers; j++)
                if (!strcmp(fresh[i].address, g_servers[j].address)) fresh[i].ms = g_servers[j].ms;
        memcpy(g_servers, fresh, (size_t)k * sizeof fresh[0]);
        g_nservers = k;
        if (k > 1) qsort(g_servers, (size_t)k, sizeof g_servers[0], nearer);
    }
    plat_unlock(&g_lock);
    if (e->error) LOG("the server list can't be read: %s", e->text);
    if (k && !plat_xchg(&g_measuring, 1) && !plat_thread_start(measure, NULL)) plat_store(&g_measuring, 0);
}

static void kind_set(const char *base, const char *identity) {
    plat_lock(&g_lock);
    snprintf(g_kind_of, sizeof g_kind_of, "%s", base);
    g_kind_own = !identity[0];
    plat_unlock(&g_lock);
}

int net_server_own(const char *server) {
    plat_lock_shared(&g_lock);
    int own = g_kind_of[0] && !strcmp(g_kind_of, server) ? g_kind_own : -1;
    plat_unlock_shared(&g_lock);
    return own;
}

int net_choosing(void) { return plat_load(&g_choosing); }

static char g_wanted[256];   // g_lock: what the choice that waits is about
static void choose_job(void *arg) {
    (void)arg;
    char wanted[256], base[256], now[256] = "", name[200];
    SeatApiStatus st;
    memset(&st, 0, sizeof st);
    plat_lock_shared(&g_lock);
    snprintf(wanted, sizeof wanted, "%s", g_wanted);
    plat_unlock_shared(&g_lock);
    online_core_server(now, sizeof now);
    if (!seatapi_base(wanted, base, sizeof base)) {
        net_note_set(TR("inf.e.address", "That isn't a server address."), 1);
    } else {
        SeatApiResult r = seatapi_status(base, &st);
        free(st.lobby_ca);
        if (r.status != 200 || !st.lobby[0]) {
            LOG("server: %s is not taken (%d %s)", base, r.status, r.code);
            net_note_set(r.status ? TR("inf.e.not_ours", "That server isn't one for this game.") : TR("inf.e.address_offline", "No server answers there."), 1);
        } else {
            int here = net_is_playing() && !strcmp(now, base), locked = online_core_setup_locked();
            const char *host = strstr(base, "://") ? strstr(base, "://") + 3 : base;
            if (st.name[0]) snprintf(name, sizeof name, "%.64s (%.120s)", st.name, host);
            else snprintf(name, sizeof name, "%.120s", host);
            own_select(base, st.identity);
            kind_set(base, st.identity);
            LOG("server: %s (%s) is chosen", base, st.name);
            net_note_set(here ? TR("server.here", "You are on that server already. Look for your friend in the game.") : NULL, 0);
            if (!strcmp(now, base)) ;   // no other one than before
            else if (locked) ui_toast(MKW_UI_TONE_INFO, "setup-next", name, mkwmp_setup_locked_text());
            else ui_toast(MKW_UI_TONE_INFO, "server", TR("server.changed", "Your server has changed"), name);
            online_core_reload();
            friendsvc_wake();
        }
    }
    plat_store(&g_choosing, 0);
    ui_invalidate();
}

void net_choose(const char *address) {
    if (plat_xchg(&g_choosing, 1)) return;
    plat_lock(&g_lock);
    snprintf(g_wanted, sizeof g_wanted, "%s", address ? address : "");
    plat_unlock(&g_lock);
    net_note_set(NULL, 0);
    if (!online_core_post(choose_job, NULL)) plat_store(&g_choosing, 0);
}

// ---- to where a friend plays, or what the game was started for. The address is what somebody's game says: it is followed only to
// a server that Infinity lists, which is read again for it. Any other one the player types themselves, if they trust it.
enum { LED_WAIT_MS = 20000 };
static char g_led[256];     // the events' thread: where to, until the list is there
static uint64_t g_led_at;

static int is_listed(Infinity *inf, const char *base) {
    int n = infinity_listings(inf, NULL, 0), found = 0;
    InfinityListing *all = n > 0 ? calloc((size_t)n, sizeof *all) : NULL;
    if (!all) return 0;
    all[0].size = sizeof all[0];
    int have = infinity_listings(inf, all, (uint32_t)n);
    for (int i = 0; i < n && i < have && !found; i++) {
        char address[256];
        found = all[i].kind == INFINITY_LISTING_SERVER && seatapi_base(all[i].address, address, sizeof address) && !strcmp(address, base);
    }
    free(all);
    return found;
}

static void led_to(Infinity *inf, const char *address) {
    char now[256];
    net_note_set(NULL, 0);
    if (!seatapi_base(address, g_led, sizeof g_led)) {
        g_led[0] = 0;
        net_note_set(TR("inf.e.address", "That isn't a server address."), 1);
        return;
    }
    if (online_core_server(now, sizeof now) && !strcmp(now, g_led)) {   // nothing changes
        g_led[0] = 0;
        net_choose(now);
        return;
    }
    g_led_at = plat_ms();
    infinity_browse(inf);   // INFINITY_EV_LISTINGS: led_on
}

static void led_on(Infinity *inf, int error) {
    char to[256], shown[128], text[640];
    if (!g_led[0]) return;
    snprintf(to, sizeof to, "%s", g_led);
    g_led[0] = 0;
    if (!error && is_listed(inf, to)) {
        net_choose(to);
        return;
    }
    snprintf(shown, sizeof shown, "%.120s", to);
    LOG("server: asked to go to one that %s", error ? "can't be looked up now" : "isn't in the list: not followed");
    if (error) snprintf(text, sizeof text, TR("server.list_down", "Nothing was changed: the server to join is %s, and the server list can't be read right now. Try again later."), shown);
    else snprintf(text, sizeof text, TR("server.unlisted", "Nothing was changed: the server to join is %s, which isn't in the server list. If you trust it, type its address in Options > Account."), shown);
    net_note_set(text, 1);
    ui_toast(MKW_UI_TONE_WARN, "server", "MKWRecompMP", text);
}

static void follow_job(void *arg) {
    (void)arg;
    char base[256];
    SeatApiStatus st;
    memset(&st, 0, sizeof st);
    own_official_moved();
    if (!online_core_server(base, sizeof base)) return;
    SeatApiResult r = seatapi_status(base, &st);
    free(st.lobby_ca);
    if (r.status != 200 || !st.lobby[0]) {
        LOG("server: its status was not read (%d %s)", r.status, r.code);
        return;
    }
    kind_set(base, st.identity);
    own_follow(base, st.identity);
    online_core_reload();
    friendsvc_wake();
}
void net_follow(void) { online_core_post(follow_job, NULL); }

// ---- what Infinity tells
static void account_job(void *arg) {
    (void)arg;
    static char was[32];   // the worker's: whom the game went online as was told of once
    char name[32];
    online_core_reload();
    friendsvc_wake();
    if (!online_core_setup_locked() || !net_is_playing()) {
        net_player(was, sizeof was);
        return;
    }
    net_player(name, sizeof name);
    if (!strcmp(name, was)) return;
    snprintf(was, sizeof was, "%s", name);
    ui_toast(MKW_UI_TONE_INFO, "setup-next", "MKWRecompMP", mkwmp_setup_locked_text());
}

static void on_event(Infinity *inf, const InfinityEvent *e) {
    static uint32_t was = ~0u;
    char title[200];
    switch (e->kind) {
    case INFINITY_EV_ACCOUNT: {
        InfinityAccount a = {.size = sizeof a};
        infinity_account(inf, &a);
        if (a.state != was) LOG("account state %u%s%s", (unsigned)a.state, a.message[0] ? ": " : "", a.message);
        was = a.state;
        plat_store(&g_known, 1);
        online_core_post(account_job, NULL);
        break;
    }
    case INFINITY_EV_FRIENDS:
        plat_inc(&g_friends_rev);
        friendsvc_infinity_changed();
        break;
    case INFINITY_EV_INVITE:
        snprintf(title, sizeof title, TR("friends.invited", "%s invites you to play"), e->name);
        ui_toast(MKW_UI_TONE_INFO, NULL, title, TR("friends.invited_text", "Open Friends to join."));
        friendsvc_infinity_changed();
        break;
    case INFINITY_EV_LISTINGS:
        on_listings(inf, e);
        led_on(inf, e->error);
        break;
    case INFINITY_EV_PASS:
        if (e->error && !strstr(e->text, "://")) {   // the reason; a text with an address only says which server it is about
            plat_lock(&g_lock);
            snprintf(g_pass_why, sizeof g_pass_why, "%s", e->text);
            plat_unlock(&g_lock);
        }
        break;
    case INFINITY_EV_PLAY:
        if (e->text[0]) led_to(inf, e->text);
        else LOG("asked to play in a room, which this game has none of");
        break;
    case INFINITY_EV_ASKED: friendsvc_answered(e->name, e->error, e->text); break;
    default: break;
    }
    ui_invalidate();
}

static void events(void *arg) {
    Infinity *inf = arg;
    while (!plat_load(&g_stop)) {
        InfinityEvent e = {.size = sizeof e};
        while (!plat_load(&g_stop) && infinity_poll(inf, &e)) {
            on_event(inf, &e);
            e.size = sizeof e;
        }
        if (g_led[0] && plat_ms() - g_led_at > LED_WAIT_MS) led_on(inf, INFINITY_E_OFFLINE);
        plat_sleep_ms(50);
    }
}

int net_start(const char *mod_dir, const char *version, void (*log)(const char *line)) {
    plat_lock(&g_life);
    if (g_inf || plat_load(&g_missing)) goto done;
    g_log = log;
    char path[1024], folder[700];
#ifdef _WIN32
    snprintf(path, sizeof path, "%s/infinity.dll", mod_dir && *mod_dir ? mod_dir : ".");
    for (char *c = path; *c; c++)
        if (*c == '/') *c = '\\';
#else
    snprintf(path, sizeof path, "%s/libinfinity.so", mod_dir && *mod_dir ? mod_dir : ".");
#endif
    if (!g_library) g_library = plat_dl_open(path);   // never closed: opened again by the next start. NULL on a console
    if (!g_library || !infinity_load(g_library, plat_dl_sym)) {
        LOG("%s is missing or too old (%lu): no Infinity account, friends or server list", path, plat_last_error());
        plat_store(&g_missing, 1);
        goto done;
    }
    // The game's own key: with the mod's data, not in its folder, which an update or the player may replace
    if (!plat_getenv("MKWMP_DATA_DIR", folder, sizeof folder) || !folder[0]) plat_user_data_dir(folder, sizeof folder, "mkwmp");
    plat_mkdirs(folder);
    InfinityConfig c = {.size = sizeof c, .app_key = MKWMP_APP_ID, .version = version && *version ? version : "dev", .data_folder = folder, .log = on_log};
    Infinity *inf = NULL;
    int r = infinity_open(&c, &inf);
    if (r != INFINITY_OK) {
        LOG("it could not start (%d)", r);
        plat_store(&g_missing, 1);
        goto done;
    }
    plat_store(&g_stop, 0), plat_store(&g_known, 0);
    g_led[0] = 0;
    __atomic_store_n(&g_inf, inf, __ATOMIC_SEQ_CST);
    g_events = plat_thread_new(events, inf);
    if (!g_events) LOG("no thread for what it tells");
done:;
    int on = g_inf != NULL;
    plat_unlock(&g_life);
    return on;
}

void net_stop(void) {
    plat_lock(&g_life);
    plat_store(&g_stop, 1);
    plat_store(&g_missing, 0);   // looked for again by the next start
    Infinity *inf = __atomic_exchange_n(&g_inf, NULL, __ATOMIC_SEQ_CST);
    if (inf) {
        if (g_events) plat_thread_join(g_events);
        g_events = NULL;
        for (int t = 0; plat_load(&g_users) && t < 1000; t += 10) plat_sleep_ms(10);
        if (!plat_load(&g_users)) {   // else somebody is still in a call: the process ends without the goodbye
            infinity_playing_on(inf, NULL);
            infinity_close(inf);
        }
    }
    plat_store(&g_playing, 0);
    plat_lock(&g_lock);
    g_nservers = -1, g_list_failed = 0, g_note[0] = 0;
    plat_unlock(&g_lock);
    plat_unlock(&g_life);
}
