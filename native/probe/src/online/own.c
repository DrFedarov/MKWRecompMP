// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See own.h. After own.c of MTFRecompMP (https://github.com/InfinityMP/MTFRecompMP).
//
// The settings are those of the versions before 2.1.0: what is in use as server, identity, pin_name, pin and consent18;
// and what is kept for each place that has accounts (a server, or an Identity service) as acct.<key>.server, .name,
// .pin, .consent, .privacy and .discord, with the keys in acct.list. An older version finds them again.
#include "own.h"

#include "core.h"
#include "friendsvc.h"
#include "net.h"
#include "voicedev.h"

#include "plat.h"
#include "../ui/ui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int own_setting(const char *key, char *out, size_t cap) {
    if (online_core_setting_get(key, out, cap) && out[0]) return 1;
    out[0] = 0;
    return 0;
}
static void own_setting_set(const char *key, const char *value) {
    if (value && !*value) value = NULL;
    if (!online_core_setting_set(key, value)) online_core_log("settings: %s could not be written", key);
}

// ---- what is kept
static PlatLock g_kept = PLAT_LOCK_INIT;   // one at a time: the pages and the worker both come here
static int same(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

static void slot_key(const char *origin, const char *field, char *out, size_t cap) {
    uint64_t h = 1469598103934665603ull;   // FNV-1a, as before 2.1.0
    for (const char *p = origin; *p; p++) h = (h ^ (uint64_t)(unsigned char)tolower((unsigned char)*p)) * 1099511628211ull;
    snprintf(out, cap, "acct.%016llx.%s", (unsigned long long)h, field);
}
static void slot_get(const char *origin, const char *field, char *out, size_t cap) {
    char key[48];
    slot_key(origin, field, key, sizeof key);
    own_setting(key, out, cap);
}
static void slot_put(const char *origin, const char *field, const char *value) {
    char key[48];
    slot_key(origin, field, key, sizeof key);
    own_setting_set(key, value);
}

static int slot_read(const char *origin, OwnAccount *a) {
    char consent[8];
    memset(a, 0, sizeof *a);
    slot_get(origin, "name", a->name, sizeof a->name);
    slot_get(origin, "pin", a->pin, sizeof a->pin);
    slot_get(origin, "consent", consent, sizeof consent);
    a->consent = !strcmp(consent, "1");
    if (!seatapi_name_ok(a->name)) memset(a, 0, sizeof *a);
    if (!seatapi_pin_ok(a->pin)) a->pin[0] = 0;
    return a->name[0] != 0;
}
// acct.list = "key,key,...": the settings can't be listed.
static void list_set(const char *origin, int on) {
    enum { MOST = 16 };
    char key[48], list[MOST * 17 + 1], next[sizeof list] = "";
    slot_key(origin, "", key, sizeof key);
    char *mine = key + 5;   // after "acct."
    mine[16] = 0;
    size_t n = 0;
    int count = 0;
    own_setting("acct.list", list, sizeof list);
    for (char *t = list, *end; t && *t; t = end) {
        end = strchr(t, ',');
        if (end) *end++ = 0;
        if (strlen(t) != 16 || !strcmp(t, mine) || count == MOST) continue;
        n += (size_t)snprintf(next + n, sizeof next - n, "%s%s", n ? "," : "", t);
        count++;
    }
    if (on && count < MOST) snprintf(next + n, sizeof next - n, "%s%s", n ? "," : "", mine);
    own_setting_set("acct.list", next);
}
static void slot_write(const char *origin, int identity, const OwnAccount *a) {
    char server[300];
    list_set(origin, a->name[0] != 0);
    snprintf(server, sizeof server, "%s%s", origin, identity ? SEATAPI_IDENTITY_TAG : "");
    slot_put(origin, "server", a->name[0] ? server : NULL);
    slot_put(origin, "name", a->name);
    slot_put(origin, "pin", a->pin);
    slot_put(origin, "consent", a->name[0] ? (a->consent ? "1" : "0") : NULL);
    if (a->name[0]) return;
    static const char *const more[] = {"discord", "privacy"};   // of an older version's
    for (int i = 0; i < 2; i++) {
        char v[80];
        slot_get(origin, more[i], v, sizeof v);
        if (v[0]) slot_put(origin, more[i], NULL);
    }
}

// Where the account in use belongs to: 1, and its address. identity: it is no server's own.
static int in_use(char *origin, size_t cap, int *identity) {
    char v[256];
    *identity = own_setting("identity", v, sizeof v);
    return *identity ? seatapi_base(v, origin, cap) : online_core_server(origin, cap);
}
static void in_use_read(OwnAccount *a) {
    char v[8];
    memset(a, 0, sizeof *a);
    own_setting("pin_name", a->name, sizeof a->name);
    own_setting("pin", a->pin, sizeof a->pin);
    a->consent = own_setting("consent18", v, sizeof v) && !strcmp(v, "1");
}
static void in_use_write(const OwnAccount *a) {
    own_setting_set("pin_name", a->name);
    own_setting_set("pin", a->pin);
    own_setting_set("consent18", a->consent ? "1" : "0");
}

static int kept_read(const char *server, OwnAccount *a) {
    char base[256], origin[256];
    int identity;
    memset(a, 0, sizeof *a);
    if (!seatapi_base(server, base, sizeof base)) return 0;
    if (in_use(origin, sizeof origin, &identity) && !identity && same(origin, base)) {
        in_use_read(a);
        if (!seatapi_name_ok(a->name)) memset(a, 0, sizeof *a);
        if (!seatapi_pin_ok(a->pin)) a->pin[0] = 0;
    } else {
        slot_read(base, a);
    }
    return a->name[0] != 0;
}

int own_read(const char *server, OwnAccount *a) {
    plat_lock(&g_kept);
    int r = kept_read(server, a);
    plat_unlock(&g_kept);
    return r;
}

static void kept_write(const char *server, const OwnAccount *a) {
    char base[256], origin[256];
    int identity;
    if (!seatapi_base(server, base, sizeof base)) return;
    slot_write(base, 0, a);
    if (in_use(origin, sizeof origin, &identity) && !identity && same(origin, base)) in_use_write(a);
}

void own_keep(const char *server, const OwnAccount *a) {
    plat_lock(&g_kept);
    kept_write(server, a);
    plat_unlock(&g_kept);
}

void own_forget(const char *server) {
    OwnAccount none = {0};
    own_keep(server, &none);
}

static void kept_select(const char *server, const char *identity) {
    char was[256] = "", now[256], base[256];
    int was_identity = 0;
    OwnAccount a;
    if (!seatapi_base(server, base, sizeof base) || !seatapi_base(identity[0] ? identity : server, now, sizeof now)) return;
    int had = in_use(was, sizeof was, &was_identity);
    if (!had || !same(was, now) || was_identity != (identity[0] != 0)) {
        OwnAccount kept;
        in_use_read(&a);
        char discord[8];
        if (had && a.name[0] && !slot_read(was, &kept)) {
            slot_write(was, was_identity, &a);
            own_setting("pin_discord", discord, sizeof discord);
            slot_put(was, "discord", discord);
        }
        // what an older version reads of the account in use is this place's from here on, or nobody's
        slot_read(now, &a);
        in_use_write(&a);
        own_setting_set("identity", identity[0] ? now : NULL);
        own_setting_set("identity_name", NULL);
        slot_get(now, "discord", discord, sizeof discord);
        own_setting_set("pin_discord", discord);
        memset(&kept, 0, sizeof kept);
    }
    memset(&a, 0, sizeof a);
    if (!online_core_server(was, sizeof was) || strcmp(was, base)) own_setting_set("server", base);
}

void own_select(const char *server, const char *identity) {
    plat_lock(&g_kept);
    kept_select(server, identity);
    plat_unlock(&g_kept);
}

void own_follow(const char *server, const char *identity) {
    char base[256];
    plat_lock(&g_kept);
    if (online_core_server(base, sizeof base) && !strcmp(base, server)) kept_select(server, identity);
    plat_unlock(&g_kept);
}

void own_official_moved(void) {
    char server[256];
    plat_lock(&g_kept);
    if (own_setting("server", server, sizeof server) && seatapi_retired(server)) {
        own_setting_set("server", SEATAPI_DEFAULT_SERVER);
        online_core_log("settings: the official server's old address is replaced by the one it has now");
    }
    plat_unlock(&g_kept);
}

// ---- signing in, on the worker
static PlatLock g_lock = PLAT_LOCK_INIT;
static int32_t g_busy;
static char g_new_pin[8], g_new_pin_of[256];
static char g_policy[SEATAPI_PRIVACY_VERSION_MAX + 1], g_policy_of[256], *g_policy_text;   // what the page shows, of g_policy_of
static char g_new_policy[sizeof g_policy], g_new_policy_of[256], *g_new_policy_text;       // read since: own_view takes it
static uint32_t g_policy_rev;
static uint64_t g_policy_at;           // when it was last asked for
static int32_t g_policy_asked;         // the page waits for one, which hides none of its buttons
static char g_policy_want[256];        // of this server
typedef struct Ask { char server[256], name[17], pin[48]; int act; } Ask;
enum { ASK_SIGN_IN, ASK_CREATE, ASK_ACCEPT, ASK_DELETE };

static void say_refused(const SeatApiResult *r) {
    char wait[120];
    const char *text = r->message[0] ? r->message : r->code;
    if (!r->status) text = TR("inf.e.offline", "The server doesn't answer. Check your connection.");
    else if (r->status == 429) {
        snprintf(wait, sizeof wait, TR("inf.e.wait", "Too many tries. Wait %d s."), r->retry_after > 0 ? r->retry_after : 60);
        text = wait;
    } else if (!strcmp(r->code, "PIN_WRONG")) text = TR("inf.e.pin_wrong", "Wrong PIN.");
    else if (!strcmp(r->code, "PROFILE_NOT_FOUND")) text = TR("inf.e.no_such", "No such gamertag here.");
    else if (!strcmp(r->code, "NAME_REGISTERED") || !strcmp(r->code, "NAME_RESERVED")) text = TR("inf.e.name_taken", "That gamertag is taken. Pick another.");
    else if (!strcmp(r->code, "BANNED")) text = TR("inf.e.banned", "This gamertag is banned.");
    net_note_set(text, 1);
    online_core_log("own account: refused (%d %s)", r->status, r->code);
}

static void read_policy(const char *server) {
    enum { MOST = 128 * 1024 };
    char *text = calloc(1, MOST);
    SeatApiPrivacy p;
    memset(&p, 0, sizeof p);
    SeatApiResult r = {0};
    if (text) r = seatapi_privacy_get(server, text, MOST, &p);
    if (!text || (r.status != 200 && r.status != 404)) {   // asked again when the page is built again
        free(text);
        return;
    }
    if (r.status == 404) text[0] = 0;
    plat_lock(&g_lock);
    free(g_new_policy_text);
    g_new_policy_text = text;
    snprintf(g_new_policy, sizeof g_new_policy, "%s", p.version);
    snprintf(g_new_policy_of, sizeof g_new_policy_of, "%s", server);
    plat_unlock(&g_lock);
}

void own_policy_changed(const char *server) {
    OwnAccount a;
    plat_lock(&g_kept);
    if (kept_read(server, &a)) {
        a.consent = 0;
        kept_write(server, &a);
    }
    plat_unlock(&g_kept);
    memset(&a, 0, sizeof a);
    plat_lock(&g_lock);
    if (!strcmp(g_policy_of, server)) g_policy_of[0] = 0;   // read again; its text stays until own_view has another
    plat_unlock(&g_lock);
}

static void sign_in(const Ask *q) {
    char pin[SEATAPI_PIN_LEN + 1] = "";
    OwnAccount a, before;
    memset(&a, 0, sizeof a);
    own_read(q->server, &before);
    snprintf(a.name, sizeof a.name, "%s", q->name);
    snprintf(a.pin, sizeof a.pin, "%s", q->pin);
    if (q->act == ASK_CREATE) {
        SeatApiResult r = seatapi_register_with(q->server, q->name, q->pin[0] ? q->pin : NULL, pin);
        if (r.status / 100 != 2 || !seatapi_pin_ok(pin)) {
            say_refused(&r);
            return;
        }
        snprintf(a.pin, sizeof a.pin, "%s", pin);
        plat_lock(&g_lock);
        snprintf(g_new_pin, sizeof g_new_pin, "%s", pin);
        snprintf(g_new_pin_of, sizeof g_new_pin_of, "%s", q->server);
        plat_unlock(&g_lock);
    }
    SeatApiPresence p;
    SeatApiResult r = seatapi_sign_in(q->server, a.name, a.pin, &p);
    if (r.status == 404 && !strcmp(r.code, "PROFILE_NOT_FOUND") && q->act != ASK_CREATE && same(before.name, a.name) && !strcmp(before.pin, a.pin)) {
        r = seatapi_restore(q->server, a.name, a.pin);   // it lapsed, and it is theirs
        if (r.status / 100 == 2) r = seatapi_sign_in(q->server, a.name, a.pin, &p);
    }
    if (r.status / 100 != 2) {
        if (q->act == ASK_CREATE) own_keep(q->server, &a);   // it is made: never lose its PIN
        say_refused(&r);
        return;
    }
    if (p.name[0]) snprintf(a.name, sizeof a.name, "%s", p.name);
    a.consent = p.privacy_known ? p.privacy_accepted : (same(before.name, a.name) && before.consent);
    seatapi_presence_end(q->server, p.token);
    own_keep(q->server, &a);
    net_note_set(NULL, 0);
    online_core_log("own account: signed in on %s", q->server);
    memset(&a, 0, sizeof a), memset(&before, 0, sizeof before), memset(&p, 0, sizeof p);
}

static void accept_policy(const Ask *q) {
    OwnAccount a;
    SeatApiPresence p;
    char version[sizeof g_policy];
    if (!own_read(q->server, &a) || !a.pin[0]) return;
    plat_lock(&g_lock);
    snprintf(version, sizeof version, "%s", !strcmp(g_policy_of, q->server) ? g_policy : "");
    plat_unlock(&g_lock);
    SeatApiResult r = seatapi_sign_in(q->server, a.name, a.pin, &p);
    if (r.status / 100 == 2) {
        if (version[0]) r = seatapi_privacy_put(q->server, p.token, 1, version);
        if (r.status == 404) r.status = 204;   // a server that keeps no consent: it is kept here
        if (r.status == 409) read_policy(q->server);   // it changed: the player reads the new one first
        seatapi_presence_end(q->server, p.token);
    }
    if (r.status / 100 == 2) {
        a.consent = 1;
        own_keep(q->server, &a);
        net_note_set(NULL, 0);
    } else {
        say_refused(&r);
    }
    memset(&a, 0, sizeof a), memset(&p, 0, sizeof p);
}

static void delete_profile(const Ask *q) {
    OwnAccount a;
    if (!own_read(q->server, &a) || !a.pin[0]) return;
    SeatApiResult r = seatapi_profile_delete(q->server, a.name, a.pin);
    if (r.status / 100 == 2 || !strcmp(r.code, "PROFILE_NOT_FOUND")) {
        own_forget(q->server);
        voicedev_mutes_forget();   // the players the deleted gamertag muted go with it
        net_note_set(NULL, 0);
        online_core_log("own account: deleted on %s", q->server);
    } else {
        say_refused(&r);
    }
    memset(&a, 0, sizeof a);
}

static Ask g_ask;   // the one that waits or runs: g_busy
static void ask_job(void *arg) {
    (void)arg;
    int act = g_ask.act;
    if (act == ASK_ACCEPT) accept_policy(&g_ask);
    else if (act == ASK_DELETE) delete_profile(&g_ask);
    else sign_in(&g_ask);
    memset(&g_ask, 0, sizeof g_ask);
    plat_store(&g_busy, 0);
    online_core_reload();
    friendsvc_wake();
    ui_invalidate();
}

static void policy_job(void *arg) {
    (void)arg;
    char server[sizeof g_policy_want];
    plat_lock(&g_lock);
    memcpy(server, g_policy_want, sizeof server);
    plat_unlock(&g_lock);
    read_policy(server);
    plat_store(&g_policy_asked, 0);
    ui_invalidate();
}

static int ask(int act, const char *server, const char *name, const char *pin) {
    if (plat_xchg(&g_busy, 1)) return 0;
    g_ask.act = act;
    snprintf(g_ask.server, sizeof g_ask.server, "%s", server);
    snprintf(g_ask.name, sizeof g_ask.name, "%s", name ? name : "");
    snprintf(g_ask.pin, sizeof g_ask.pin, "%s", pin ? pin : "");
    if (online_core_post(ask_job, NULL)) return 1;
    memset(&g_ask, 0, sizeof g_ask);
    plat_store(&g_busy, 0);
    return 0;
}

void own_sign_in(const char *server, const char *name, const char *pin, int create) {
    if (!seatapi_name_ok(name)) net_note_set(TR("inf.e.name", "3 to 16 letters, digits, _ or -."), 1);
    else if (pin[0] ? !seatapi_pin_ok(pin) : !create) net_note_set(TR("inf.e.pin", "A PIN is six digits."), 1);
    else ask(create ? ASK_CREATE : ASK_SIGN_IN, server, name, pin);
}

void own_accept(const char *server) { ask(ASK_ACCEPT, server, NULL, NULL); }
void own_delete(const char *server) { ask(ASK_DELETE, server, NULL, NULL); }

void own_view(const char *server, OwnView *v) {
    memset(v, 0, sizeof *v);
    plat_lock(&g_lock);
    if (g_new_policy_text) {
        free(g_policy_text);
        g_policy_text = g_new_policy_text, g_new_policy_text = NULL, g_policy_rev++;
        memcpy(g_policy, g_new_policy, sizeof g_policy);
        memcpy(g_policy_of, g_new_policy_of, sizeof g_policy_of);
    }
    if (!strcmp(g_policy_of, server)) v->policy = g_policy_text, v->policy_rev = g_policy_rev;
    if (!strcmp(g_new_pin_of, server)) snprintf(v->new_pin, sizeof v->new_pin, "%s", g_new_pin);
    v->busy = plat_load(&g_busy) != 0;
    uint64_t now = plat_ms();
    int again = !v->policy && (!g_policy_at || now - g_policy_at > 5000 || strcmp(g_policy_want, server)) && !plat_xchg(&g_policy_asked, 1);
    if (again) g_policy_at = now, snprintf(g_policy_want, sizeof g_policy_want, "%s", server);
    plat_unlock(&g_lock);
    if (again && !online_core_post(policy_job, NULL)) plat_store(&g_policy_asked, 0);
}

void own_pin_seen(void) {
    plat_lock(&g_lock);
    memset(g_new_pin, 0, sizeof g_new_pin);
    g_new_pin_of[0] = 0;
    plat_unlock(&g_lock);
}
