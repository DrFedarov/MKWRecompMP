// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
#include "net.h"

#include "core.h"
#include "friendsvc.h"
#include "own.h"

#include "plat.h"
#include "seatapi.h"
#include "../ui/account_text.h"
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
static int32_t g_first, g_recall;          // the list is wanted: for a game without pages, for an account kept before 2.1.0
static char g_silent[256];                 // g_lock: the server in use, when it gave no answer
static char g_plays_as[32];                // g_lock: who had the account when the player got their seat, or was told of a change since
static PlatThread *g_events;
static void (*g_log)(const char *line);
static char g_note[640], g_pass_why[256];
static int g_note_failed;
static NetServer g_servers[NET_SERVERS];
static int g_nservers = -1, g_list_failed;
static uint64_t g_looked, g_all_at;        // g_lock: when a page showed the list; when the community's servers were asked last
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
    if (server) {   // before the first of the library's events was handled, even: that one is no change of the account
        char name[32];
        net_player(name, sizeof name);
        plat_lock(&g_lock);
        snprintf(g_plays_as, sizeof g_plays_as, "%s", name);
        plat_unlock(&g_lock);
    }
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
    plat_lock(&g_lock);
    g_looked = plat_ms();
    plat_unlock(&g_lock);
    infinity_browse(inf);
    net_release();
}

uint32_t net_retry_ms(int tries, uint32_t chance) {
    enum { FIRST = 15000, MOST = 120000 };
    const uint32_t wait = tries < 3 ? FIRST << (tries < 0 ? 0 : tries) : MOST * 4 / 5;
    return wait + chance % (wait / 4 + 1);
}

int net_private(const char *base) {
    char host[256];
    unsigned a, b, c, d;
    int n = 0;
    const char *s = strstr(base, "://");
    s = s ? s + 3 : base;
    if (*s == '[') {   // IPv6
        snprintf(host, sizeof host, "%.*s", (int)strcspn(s + 1, "]"), s + 1);
        const unsigned long first = strtoul(host, NULL, 16);
        return !strcmp(host, "::1") || (strchr(host, ':') && host[0] != ':' && ((first & 0xfe00) == 0xfc00 || (first & 0xffc0) == 0xfe80));
    }
    snprintf(host, sizeof host, "%.*s", (int)strcspn(s, ":/"), s);
    size_t len = strlen(host);
    if (len && host[len - 1] == '.') host[--len] = 0;
    for (char *p = host; *p; p++)
        if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    if (sscanf(host, "%3u.%3u.%3u.%3u%n", &a, &b, &c, &d, &n) == 4 && (size_t)n == len)
        return a == 127 || a == 10 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 169 && b == 254);
    return !strchr(host, '.') || (len > 6 && !strcmp(host + len - 6, ".local"));   // (localhost has no dot)
}

int net_official(const char *address) {
    plat_lock_shared(&g_lock);
    int r = g_nservers < 0 ? -1 : 0;
    for (int i = 0; i < g_nservers && !r; i++) r = g_servers[i].official && !strcmp(g_servers[i].address, address);
    plat_unlock_shared(&g_lock);
    return r;
}

int net_older_name(const char *address, char *out, size_t cap) {
    int officials = 0, listed = 0, at = -1;
    if (!own_older_official(address)) return 0;
    plat_lock_shared(&g_lock);
    for (int i = 0; i < g_nservers; i++) {
        listed |= !strcmp(g_servers[i].address, address);
        if (g_servers[i].official) officials++, at = i;
    }
    const int found = officials == 1 && !listed;
    if (found && out) snprintf(out, cap, "%s", g_servers[at].address);
    plat_unlock_shared(&g_lock);
    return found;
}

int net_same_server(const char *a, const char *b) {
    char x[256], y[256];
    if (!net_older_name(a, x, sizeof x)) snprintf(x, sizeof x, "%s", a);
    if (!net_older_name(b, y, sizeof y)) snprintf(y, sizeof y, "%s", b);
    return !strcmp(x, y);
}

int net_stand_in(char *text, size_t cap) {
    char own[256], now[256], host[256];
    if (cap) text[0] = 0;
    if (!online_core_stood_for(own, sizeof own) || !online_core_server(now, sizeof now) || net_same_server(own, now)) return 0;
    mkwmp_server_host(own, host, sizeof host);
    snprintf(text, cap, TR("server.stands_in", "%s doesn't answer, so you play on the official server for now. Your choice is kept: the mod asks that server again at the next start."), host);
    return 1;
}

// The nearest official server that answered. 0: none, or the list can't be read now.
static int nearest(char *out, size_t cap) {
    int found = 0;
    plat_lock_shared(&g_lock);
    for (int i = 0; i < g_nservers && !g_list_failed && !found; i++)   // (sorted: nearer)
        if (g_servers[i].official && g_servers[i].ms >= 0) snprintf(out, cap, "%s", g_servers[i].address), found = 1;
    plat_unlock_shared(&g_lock);
    return found;
}

const char *net_no_server(void) {
    char best[256];
    if (net_missing() || nearest(best, sizeof best)) return NULL;   // (there is one: it is taken in a moment)
    plat_lock_shared(&g_lock);
    const int failed = g_list_failed, read = g_nservers >= 0;
    plat_unlock_shared(&g_lock);
    if (failed) return TR("server.none", "The server list can't be reached, so there is no server to play on yet. The mod tries again by itself.");
    if (!read || plat_load(&g_measuring) || plat_load(&g_choosing)) return NULL;
    return TR("server.none_answers", "No official server answers right now, so there is no server to play on yet. The mod tries again by itself.");
}

// Said once per run by itself; the pages, and Online Play, say it whenever they are asked.
static int32_t g_told;
static void tell_no_server(void) {
    const char *why = net_no_server();
    if (why && !plat_xchg(&g_told, 1)) ui_toast(MKW_UI_TONE_WARN, "server", "MKWRecompMP", why);
}

int net_first(char *out, size_t cap) {
    if (plat_load(&g_measuring) || !nearest(out, cap)) {
        plat_store(&g_first, 1);
        return 0;
    }
    plat_store(&g_first, 0);
    return 1;
}

static void settle_job(void *arg);

// How far the servers are: a thread of its own, as each one that is away costs its whole time. The official ones, as one of
// them may be taken; the community's only for a page that shows them, once a minute at most.
static void measure(void *arg) {
    (void)arg;
    static NetServer s[NET_SERVERS];
    int n = net_servers(s, NET_SERVERS, NULL);
    const uint64_t t = plat_ms();
    plat_lock(&g_lock);
    const int all = g_looked && t - g_looked < 30000 && (!g_all_at || t - g_all_at > 60000);
    if (all) g_all_at = t;
    plat_unlock(&g_lock);
    for (int i = 0; i < n && i < 20 && !plat_load(&g_stop); i++) {
        if (!s[i].official && !all) continue;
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
    if (!plat_load(&g_stop)) online_core_post(settle_job, NULL);
    ui_invalidate();
}

// All that the list has, how many ever: to be freed.
static InfinityListing *all_listed(Infinity *inf, int *count) {
    const int n = infinity_listings(inf, NULL, 0);
    InfinityListing *all = n > 0 ? calloc((size_t)n, sizeof *all) : NULL;
    *count = 0;
    if (!all) return NULL;
    all[0].size = sizeof all[0];
    const int have = infinity_listings(inf, all, (uint32_t)n);
    *count = have < n ? have : n;
    return all;
}

static void on_listings(Infinity *inf, const InfinityEvent *e) {
    static NetServer fresh[NET_SERVERS];   // the events' thread alone
    int n = 0, k = 0;
    InfinityListing *all = e->error ? NULL : all_listed(inf, &n);
    for (int official = 1; official >= 0; official--)   // the official ones are never left out of a long list
        for (int i = 0; i < n && k < NET_SERVERS; i++) {
            NetServer *s = &fresh[k];
            if ((all[i].official != 0) != official || all[i].kind != INFINITY_LISTING_SERVER || !seatapi_base(all[i].address, s->address, sizeof s->address)) continue;
            snprintf(s->name, sizeof s->name, "%s", all[i].name);
            snprintf(s->region, sizeof s->region, "%s", all[i].region);
            s->players = all[i].players, s->max_players = all[i].max_players, s->official = official;
            s->ms = -1;
            k++;
        }
    free(all);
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
    char now[256];
    if ((e->error || !k) && online_core_running() && !online_core_server(now, sizeof now)) tell_no_server();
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

static int is_silent(const char *base) {
    plat_lock_shared(&g_lock);
    const int silent = !strcmp(g_silent, base);
    plat_unlock_shared(&g_lock);
    return silent;
}

// base is the server from here on. st: its answer.
static void take(const char *base, const SeatApiStatus *st, int typed) {
    own_select(base, st->identity);
    kind_set(base, st->identity);
    plat_lock(&g_lock);
    g_silent[0] = 0;
    plat_unlock(&g_lock);
    char was[256] = "";
    online_core_setting_get("server_typed", was, sizeof was);
    if (strcmp(was, typed ? base : "")) online_core_setting_set("server_typed", typed ? base : NULL);
}
static void named(const char *base, const SeatApiStatus *st, char *name, size_t cap) {
    const char *host = strstr(base, "://") ? strstr(base, "://") + 3 : base;
    if (st->name[0]) snprintf(name, cap, "%.64s (%.120s)", st->name, host);
    else snprintf(name, cap, "%.120s", host);
}
static int answers(const char *base, SeatApiStatus *st, SeatApiResult *r) {
    memset(st, 0, sizeof *st);
    *r = seatapi_status(base, st);
    free(st->lobby_ca);
    st->lobby_ca = NULL;
    return r->status == 200 && st->lobby[0];
}

static char g_wanted[256];   // g_lock: what the choice that waits is about
static int g_wanted_typed;
static void choose_job(void *arg) {
    (void)arg;
    char wanted[256], base[256], now[256] = "", name[200];
    SeatApiStatus st;
    SeatApiResult r;
    plat_lock_shared(&g_lock);
    snprintf(wanted, sizeof wanted, "%s", g_wanted);
    const int typed = g_wanted_typed;
    plat_unlock_shared(&g_lock);
    online_core_server(now, sizeof now);
    if (!seatapi_base(wanted, base, sizeof base)) {
        net_note_set(TR("inf.e.address", "That isn't a server address."), 1);
    } else {
        if (!answers(base, &st, &r)) {
            LOG("server: %s is not taken (%d %s)", base, r.status, r.code);
            net_note_set(r.status ? TR("inf.e.not_ours", "That server isn't one for this game.") : TR("inf.e.address_offline", "No server answers there."), 1);
        } else {
            const int stood = online_core_stood_for(NULL, 0), locked = online_core_setup_locked();
            const int here = net_is_playing() && !strcmp(now, base) && !stood;
            named(base, &st, name, sizeof name);
            online_core_stand_in_end();   // the player's own choice: it goes to the settings
            take(base, &st, typed);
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

void net_choose(const char *address, int typed) {
    if (plat_xchg(&g_choosing, 1)) return;
    plat_lock(&g_lock);
    snprintf(g_wanted, sizeof g_wanted, "%s", address ? address : "");
    g_wanted_typed = typed;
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
    int n, found = 0;
    InfinityListing *all = all_listed(inf, &n);
    for (int i = 0; i < n && !found; i++) {
        char address[256];
        found = all[i].kind == INFINITY_LISTING_SERVER && seatapi_base(all[i].address, address, sizeof address) && !strcmp(address, base);
    }
    free(all);
    return found;
}

// The player is where they want to go: nothing changes.
static void stay(const char *now) {
    char typed[256] = "";
    if (online_core_stood_for(NULL, 0)) {   // it only stands in, and goes on so
        net_note_set(net_is_playing() ? TR("server.here", "You are on that server already. Look for your friend in the game.") : NULL, 0);
        return;
    }
    online_core_setting_get("server_typed", typed, sizeof typed);
    net_choose(now, !strcmp(typed, now));
}

static void led_to(Infinity *inf, const char *address) {
    char now[256];
    net_note_set(NULL, 0);
    if (!seatapi_base(address, g_led, sizeof g_led)) {
        g_led[0] = 0;
        net_note_set(TR("inf.e.address", "That isn't a server address."), 1);
        return;
    }
    // (under a name that the official server had before, the list says first where it is)
    if (online_core_server(now, sizeof now) && !strcmp(now, g_led) && !own_older_official(now)) {
        g_led[0] = 0;
        stay(now);
        return;
    }
    g_led_at = plat_ms();
    infinity_browse(inf);   // INFINITY_EV_LISTINGS: led_on
}

static void led_on(Infinity *inf, int error) {
    char to[256], now[256], shown[128], text[640];
    if (!g_led[0]) return;
    snprintf(to, sizeof to, "%s", g_led);
    g_led[0] = 0;
    // a friend's older version may call the official server what it was called before: it is the one of the list
    const int listed = !error && (net_older_name(to, to, sizeof to) || is_listed(inf, to)), used = online_core_server(now, sizeof now);
    if (listed || (error && used && !strcmp(now, to))) {
        if (used && !strcmp(now, to)) stay(now);
        else if (used && net_same_server(now, to) && !is_silent(now))
            net_note_set(net_is_playing() ? TR("server.here", "You are on that server already. Look for your friend in the game.") : NULL, 0);
        else net_choose(to, 0);
        return;
    }
    snprintf(shown, sizeof shown, "%.120s", to);
    LOG("server: asked to go to one that %s", error ? "can't be looked up now" : "isn't in the list: not followed");
    if (error) snprintf(text, sizeof text, TR("server.list_down", "Nothing was changed: the server to join is %s, and the server list can't be read right now. Try again later."), shown);
    else snprintf(text, sizeof text, TR("server.unlisted", "Nothing was changed: the server to join is %s, which isn't in the server list. If you trust it, type its address in Options > Account."), shown);
    net_note_set(text, 1);
    ui_toast(MKW_UI_TONE_WARN, "join", "MKWRecompMP", text);   // (its own: what is said of the server in use doesn't replace it)
}

// ---- the server in use, at the start and while the list is wanted (list_wanted). The worker's.
// Asks it. 1: it answers, and the settings follow what it says.
static int follow(const char *base) {
    SeatApiStatus st;
    SeatApiResult r;
    OwnAccount a;
    const int on = answers(base, &st, &r);
    plat_lock(&g_lock);
    snprintf(g_silent, sizeof g_silent, "%s", on ? "" : base);
    plat_unlock(&g_lock);
    if (!on) {
        LOG("server: its status was not read (%d %s)", r.status, r.code);
        return 0;
    }
    kind_set(base, st.identity);
    own_follow(base, st.identity);
    // no account on it: one that was kept before 2.1.0 is found again once the list says that the server is official
    if (!st.identity[0] && !own_read(base, &a) && net_official(base) < 0) plat_store(&g_recall, 1);
    memset(&a, 0, sizeof a);
    online_core_reload();
    friendsvc_wake();
    return 1;
}
static void follow_job(void *arg) {
    (void)arg;
    char base[256];
    own_settle();
    if (online_core_server(base, sizeof base)) follow(base);
}
void net_follow(void) { online_core_post(follow_job, NULL); }

// The list was read, and its servers asked.
static void settle_job(void *arg) {
    (void)arg;
    char now[256], typed[256] = "", best[256], text[640];
    SeatApiStatus st;
    SeatApiResult r;
    if (plat_load(&g_choosing)) return;   // the player chose, and is next
    own_settle();
    const int have = online_core_server(now, sizeof now);
    if (have) {
        plat_lock_shared(&g_lock);
        const int failed = g_list_failed;
        plat_unlock_shared(&g_lock);
        const int recall = plat_load(&g_recall) && !failed;
        if (recall) plat_store(&g_recall, 0);
        if (!is_silent(now) && !recall) return;
        if (follow(now) || failed || online_core_setup_locked()) return;   // (once the game went online its server is fixed)
        online_core_setting_get("server_typed", typed, sizeof typed);
        Infinity *inf = net_hold();
        if (!inf) return;
        const int stays = !strcmp(typed, now) || net_private(now) || is_listed(inf, now);
        net_release();
        if (stays) return;
    }
    if (!nearest(best, sizeof best) || !answers(best, &st, &r)) {
        if (!have) tell_no_server();
        return;
    }
    char again[256];   // the Launcher or a page may have written one meanwhile
    if (plat_load(&g_choosing) || online_core_server(again, sizeof again) != have || (have && strcmp(again, now))) return;
    // (asking took a while: the game may have gone online since) The player's server and account stay in the settings
    if (have && (online_core_setup_locked() || !online_core_stand_in())) return;
    take(best, &st, 0);
    if (!have) LOG("server: the official one of Infinity's list, %s, is the first", best);
    else LOG("server: %s doesn't answer and isn't in Infinity's list now: %s, the official one, stands in for it until the next start", now, best);
    if (net_stand_in(text, sizeof text)) ui_toast(MKW_UI_TONE_WARN, "server", "MKWRecompMP", text);   // (nothing to say of a new name)
    online_core_reload();
    friendsvc_wake();
    ui_invalidate();
}

// 1: the list is wanted: there is no server, the one there is gives no answer, or an account is looked for.
static int list_wanted(void) {
    char now[256];
    if (!online_core_running()) return plat_load(&g_first);
    if (!online_core_server(now, sizeof now) || plat_load(&g_recall)) return 1;
    return is_silent(now);
}

// ---- what Infinity tells
static void account_job(void *arg) {
    (void)arg;
    char name[32];
    online_core_reload();
    friendsvc_wake();
    if (!online_core_setup_locked() || !net_is_playing()) return;
    net_player(name, sizeof name);
    plat_lock(&g_lock);
    const int same = !strcmp(name, g_plays_as);
    snprintf(g_plays_as, sizeof g_plays_as, "%s", name);   // told once
    plat_unlock(&g_lock);
    if (same) return;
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
    uint64_t looked = 0, next = 0;
    int tries = 0;
    while (!plat_load(&g_stop)) {
        const uint64_t t = plat_ms();
        if (t - looked >= 500) {
            looked = t;
            if (!list_wanted()) {
                next = 0, tries = 0;
            } else if (t >= next) {
                infinity_browse(inf);
                uint32_t chance = (uint32_t)t;
                plat_random(&chance, sizeof chance);
                next = t + net_retry_ms(tries, chance);
                if (tries < 3) tries++;
            }
        }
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
#ifdef INFINITY_LINKED
    snprintf(path, sizeof path, "Infinity's library");
    g_library = &g_library;   // it is in this very program (the PS5's): something that isn't NULL
#else
#ifdef _WIN32
    snprintf(path, sizeof path, "%s/infinity.dll", mod_dir && *mod_dir ? mod_dir : ".");
    for (char *c = path; *c; c++)
        if (*c == '/') *c = '\\';
#else
    snprintf(path, sizeof path, "%s/libinfinity.so", mod_dir && *mod_dir ? mod_dir : ".");
#endif
    if (!g_library) g_library = plat_dl_open(path);   // never closed: opened again by the next start
#endif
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
    plat_store(&g_stop, 0), plat_store(&g_known, 0), plat_store(&g_told, 0), plat_store(&g_first, 0), plat_store(&g_recall, 0);
    g_led[0] = 0;
    g_looked = g_all_at = 0;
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
    g_nservers = -1, g_list_failed = 0, g_note[0] = g_silent[0] = 0;
    plat_unlock(&g_lock);
    plat_unlock(&g_life);
}
