// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See own.h. After own.c of MTFRecompMP (https://github.com/InfinityMP/MTFRecompMP).
//
// The settings are those of the versions before 2.1.0: what is in use as server, identity, pin_name, pin and consent18;
// and what is kept for each place that has accounts (a server, or an Identity service) as acct.<key>.server, .name,
// .pin, .consent, .privacy and .discord, with the keys in acct.list. An older version finds them again. The official
// server's is under one key more, kOfficialSlot, where those versions have it. Moving to another address or version loses
// none of it; signing out erases that gamertag's name and PIN wherever they are kept for that server.
#include "own.h"

#include "core.h"
#include "friendsvc.h"
#include "net.h"
#include "shared.h"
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
static void own_setting_put(int (*set)(const char *key, const char *value), const char *key, const char *value) {
    if (value && !*value) value = NULL;
    if (!set(key, value)) online_core_log("settings: %s could not be written", key);
}
static void own_setting_set(const char *key, const char *value) { own_setting_put(online_core_setting_set, key, value); }

// ---- what is kept
static PlatLock g_kept = PLAT_LOCK_INIT;   // one at a time: the pages and the worker both come here
static int same(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

// The versions up to 2.0.21 kept the account of the official server under this key, whatever its address became.
static const char kOfficialSlot[] = "d7d3d6c1b5ac669f";

// The keys (slot_of) of all the addresses it had in those versions.
static const char *const kOlderOfficial[] = {kOfficialSlot, "b707223be6a38a7d", "a1e6e396210f7e02", "78bb9f40b7f4bc98"};

typedef struct Slot { char key[17]; } Slot;
static Slot slot_of(const char *origin) {
    Slot s;
    uint64_t h = 1469598103934665603ull;   // FNV-1a, as before 2.1.0
    for (const char *p = origin; *p; p++) h = (h ^ (uint64_t)(unsigned char)tolower((unsigned char)*p)) * 1099511628211ull;
    snprintf(s.key, sizeof s.key, "%016llx", (unsigned long long)h);
    return s;
}
static void slot_get_by(OwnGet get, const char *slot, const char *field, char *out, size_t cap) {
    char key[48];
    snprintf(key, sizeof key, "acct.%s.%s", slot, field);
    if (!get(key, out, cap)) out[0] = 0;
}
static void slot_get(const char *slot, const char *field, char *out, size_t cap) { slot_get_by(own_setting, slot, field, out, cap); }
static void slot_put(const char *slot, const char *field, const char *value) {
    char key[48];
    snprintf(key, sizeof key, "acct.%s.%s", slot, field);
    own_setting_set(key, value);
}

static int slot_read(const char *slot, OwnAccount *a) {
    char consent[8];
    memset(a, 0, sizeof *a);
    slot_get(slot, "name", a->name, sizeof a->name);
    slot_get(slot, "pin", a->pin, sizeof a->pin);
    slot_get(slot, "consent", consent, sizeof consent);
    a->consent = !strcmp(consent, "1");
    if (!seatapi_name_ok(a->name)) memset(a, 0, sizeof *a);
    if (!seatapi_pin_ok(a->pin)) a->pin[0] = 0;
    return a->name[0] != 0;
}
// acct.list = "key,key,...": the settings can't be listed.
static void list_set(const char *mine, int on) {
    enum { MOST = 16 };
    char list[MOST * 17 + 1], next[sizeof list] = "";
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
static void slot_write(const char *slot, const char *origin, int identity, const OwnAccount *a) {
    char server[300];
    list_set(slot, 1);
    snprintf(server, sizeof server, "%s%s", origin, identity ? SEATAPI_IDENTITY_TAG : "");
    slot_put(slot, "server", server);
    slot_put(slot, "name", a->name);
    slot_put(slot, "pin", a->pin);
    slot_put(slot, "consent", a->consent ? "1" : "0");
}
static void slot_erase(const char *slot) {
    static const char *const fields[] = {"server", "name", "pin", "consent", "discord", "privacy", "official"};
    char v[300];
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        slot_get(slot, fields[i], v, sizeof v);
        if (v[0]) slot_put(slot, fields[i], NULL);
    }
    list_set(slot, 0);
}

// ---- the official server's older key
// 1: what is under kOfficialSlot is for this server: Infinity's list has it as official, or it is the address that the
// account was kept for.
static int is_official_by(OwnGet get, const char *origin) {
    char v[300], base[256];
    if (net_official(origin) == 1) return 1;
    slot_get_by(get, kOfficialSlot, "server", v, sizeof v);
    return v[0] && seatapi_base(v, base, sizeof base) && same(base, origin);
}
static int is_official(const char *origin) { return is_official_by(own_setting, origin); }
int own_older_official(const char *address) {
    char v[300], base[256];
    if (!seatapi_base(address, base, sizeof base)) return 0;
    const Slot slot = slot_of(base);
    for (size_t i = 0; i < sizeof kOlderOfficial / sizeof kOlderOfficial[0]; i++)
        if (!strcmp(slot.key, kOlderOfficial[i])) return 1;
    slot_get(kOfficialSlot, "server", v, sizeof v);
    return v[0] && seatapi_base(v, base, sizeof base) && !strcmp(slot_of(base).key, slot.key);
}
// The same for an account that the player has or makes there: it is the official server's under its older names too.
static int is_official_now(const char *origin) { return is_official(origin) || net_older_name(origin, NULL, 0); }
// This server's own slot is for the account under kOfficialSlot too (.official): signing out finds it there when the
// server has moved since, or is official no more.
static void official_mark(const char *origin) { slot_put(slot_of(origin).key, "official", "1"); }
static int official_marked(const char *slot) {
    char v[8];
    slot_get(slot, "official", v, sizeof v);
    return !strcmp(v, "1");
}
static int slot_has(OwnGet get, const char *slot, const char *name, const char *pin) {
    char v[64];
    slot_get_by(get, slot, "name", v, sizeof v);
    if (!same(v, name)) return 0;
    slot_get_by(get, slot, "pin", v, sizeof v);
    const int r = !strcmp(v, pin);
    memset(v, 0, sizeof v);
    return r;
}
static int official_has(const OwnAccount *a) { return slot_has(own_setting, kOfficialSlot, a->name, a->pin); }
// origin: where the player has this account now ("": not known). The address it was kept for first stays: with the list's
// official one, both find it.
static void official_write(const char *origin, const OwnAccount *a) {
    char v[300];
    slot_get(kOfficialSlot, "name", v, sizeof v);
    if (!same(v, a->name)) slot_put(kOfficialSlot, "discord", NULL), slot_put(kOfficialSlot, "privacy", NULL);
    slot_get(kOfficialSlot, "server", v, sizeof v);
    list_set(kOfficialSlot, 1);
    if (!v[0]) slot_put(kOfficialSlot, "server", origin);
    slot_put(kOfficialSlot, "name", a->name);
    slot_put(kOfficialSlot, "pin", a->pin);
    slot_put(kOfficialSlot, "consent", a->consent ? "1" : "0");
    if (origin[0]) official_mark(origin);
}

// What is kept for a server, or for an Identity service, and in which slot it is.
static int place_read(const char *origin, int identity, OwnAccount *a, Slot *slot) {
    *slot = slot_of(origin);
    if (slot_read(slot->key, a)) return 1;
    if (identity || !is_official(origin) || !slot_read(kOfficialSlot, a)) return 0;
    memcpy(slot->key, kOfficialSlot, sizeof slot->key);
    return 1;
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
// The slot that the account in use is kept in too. Every version keeps it in one, with its server's address: this is what
// tells whose it is when `server` was changed alone.
static const char kPinSlot[] = "pin_slot";
int own_pin_is_for(OwnGet get, const char *server, const char *name, const char *pin) {
    char base[256] = "", list[16 * 17 + 1], v[32];
    if (!get || !name[0] || !pin[0]) return 1;
    if (server && server[0] && !seatapi_base(server, base, sizeof base)) return 1;   // (no address: nobody is asked)
    if (base[0] && slot_has(get, slot_of(base).key, name, pin)) return 1;
    if (slot_has(get, kOfficialSlot, name, pin)) return !base[0] || is_official_by(get, base);
    if (get(kPinSlot, v, sizeof v) && v[0] && slot_has(get, v, name, pin)) return 0;
    if (!get("acct.list", list, sizeof list)) return 1;
    for (char *t = list, *end; t && *t; t = end) {
        end = strchr(t, ',');
        if (end) *end++ = 0;
        if (strlen(t) == 16 && slot_has(get, t, name, pin)) return 0;
    }
    return 1;   // kept nowhere: whoever wrote them wrote the server too
}
// The server in use, once the player signed out there: no other account that is kept for it takes the place by itself.
static const char kSignedOut[] = "own_signed_out";
static void in_use_put(int (*set)(const char *key, const char *value), const OwnAccount *a, const char *slot) {
    own_setting_put(set, kPinSlot, a->name[0] ? slot : NULL);
    own_setting_put(set, kSignedOut, NULL);
    own_setting_put(set, "pin_name", a->name);
    own_setting_put(set, "pin", a->pin);
    own_setting_put(set, "consent18", a->consent ? "1" : "0");
}
static void in_use_write(const OwnAccount *a, const char *slot) { in_use_put(online_core_setting_set, a, slot); }
// While the official server stands in for its own older name, the settings have the same account in use under that name:
// 1, and the name. gamertag: only that one's (NULL: any).
static int older_in_settings(const char *base, char *older, size_t cap, const char *gamertag) {
    char v[256];
    if (!online_core_stood_for(older, cap) || !net_same_server(older, base) || (online_core_saved_get("identity", v, sizeof v) && v[0])) return 0;
    return !gamertag || (online_core_saved_get("pin_name", v, sizeof v) && same(v, gamertag));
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
        if (own_pin_is_for(own_setting, base, a->name, a->pin)) return a->name[0] != 0;
    }
    Slot slot;
    place_read(base, 0, a, &slot);
    return a->name[0] != 0;
}

static void kept_settle(void) {
    char base[256], v[8];
    OwnAccount a, kept;
    Slot slot;
    if (own_setting("identity", v, sizeof v)) return;
    in_use_read(&a);
    if (!seatapi_name_ok(a.name) || !seatapi_pin_ok(a.pin)) goto done;
    const int have = online_core_server(base, sizeof base);
    if (!own_pin_is_for(own_setting, have ? base : "", a.name, a.pin)) {   // kept where it belongs: only the place in use changes
        online_core_log("own account: the one in use is another server's: it stays there");
        char discord[8] = "";
        memset(&a, 0, sizeof a);
        if (have && place_read(base, 0, &a, &slot)) slot_get(slot.key, "discord", discord, sizeof discord);
        in_use_write(&a, a.name[0] ? slot.key : NULL);
        own_setting_set("pin_discord", discord);
        goto done;
    }
    if (!have) goto done;
    // Noted before anybody changes the server; and the official one's where older versions, and its next address, find it
    slot = slot_of(base);
    if (slot_has(own_setting, slot.key, a.name, a.pin)) ;
    else if (official_has(&a)) official_mark(base), memcpy(slot.key, kOfficialSlot, sizeof slot.key);
    else slot_write(slot.key, base, 0, &a);
    if (net_official(base) == 1 || net_older_name(base, NULL, 0)) {
        if (!slot_read(kOfficialSlot, &kept)) official_write(base, &a);
        else if (official_has(&a) && !official_marked(slot_of(base).key)) official_mark(base);
        memset(&kept, 0, sizeof kept);
    }
    char was[32];
    own_setting(kPinSlot, was, sizeof was);
    if (strcmp(was, slot.key)) own_setting_set(kPinSlot, slot.key);
done:
    memset(&a, 0, sizeof a);
}

void own_settle(void) {
    plat_lock(&g_kept);
    kept_settle();
    plat_unlock(&g_kept);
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
    kept_settle();
    slot_write(slot_of(base).key, base, 0, a);
    if (is_official_now(base)) official_write(base, a);
    else if (!net_official(base) && official_marked(slot_of(base).key) && !official_has(a)) slot_put(slot_of(base).key, "official", NULL);
    if (in_use(origin, sizeof origin, &identity) && !identity && same(origin, base)) in_use_write(a, slot_of(base).key);
    if (older_in_settings(base, origin, sizeof origin, NULL)) {
        slot_write(slot_of(origin).key, origin, 0, a);
        official_mark(origin);
        in_use_put(online_core_saved_set, a, slot_of(origin).key);
    }
}

// The gamertag's name and PIN go from this slot, and from what 2.0.21 copied of it (shared.h).
static void slot_sign_out(const char *slot, const char *name) {
    char server[300], base[256];
    OwnAccount a;
    if (slot_read(slot, &a) && same(a.name, name)) {
        slot_get(slot, "server", server, sizeof server);
        slot_erase(slot);
        if (server[0] && !seatapi_is_identity(server) && seatapi_base(server, base, sizeof base) && !shared_sign_out(base, name))
            online_core_log("own account: the accounts file could not be written (sign-out)");
    }
    memset(&a, 0, sizeof a);
}
static void kept_forget(const char *server) {
    char base[256], origin[256], list[16 * 17 + 1], old[300], was[256], now[256];
    int identity, older = 0;
    OwnAccount a;
    if (!seatapi_base(server, base, sizeof base)) return;
    const Slot own = slot_of(base);
    kept_settle();
    if (kept_read(server, &a)) {
        older = older_in_settings(base, now, sizeof now, a.name);
        // one account, under each address the server had (while the list isn't read: the same gamertag and PIN)
        if (is_official_now(base) || official_marked(own.key) || (net_official(base) < 0 && official_has(&a))) {
            slot_get(kOfficialSlot, "server", old, sizeof old);
            if (old[0] && seatapi_base(old, was, sizeof was)) slot_sign_out(slot_of(was).key, a.name);
            slot_sign_out(kOfficialSlot, a.name);
            own_setting("acct.list", list, sizeof list);
            for (char *t = list, *end; t && *t; t = end) {
                end = strchr(t, ',');
                if (end) *end++ = 0;
                if (strlen(t) == 16 && official_marked(t)) slot_sign_out(t, a.name);
            }
        }
        slot_sign_out(own.key, a.name);
        if (older) slot_sign_out(slot_of(now).key, a.name);
        if (!shared_sign_out(base, a.name) || (older && !shared_sign_out(now, a.name))) online_core_log("own account: the accounts file could not be written (sign-out)");
    }
    memset(&a, 0, sizeof a);
    if (in_use(origin, sizeof origin, &identity) && !identity && same(origin, base)) {
        in_use_write(&a, NULL);
        own_setting_set("pin_discord", NULL);
        own_setting_set(kSignedOut, base);
    }
    if (older) {
        in_use_put(online_core_saved_set, &a, NULL);
        own_setting_put(online_core_saved_set, "pin_discord", NULL);
        own_setting_put(online_core_saved_set, kSignedOut, now);
    }
}

void own_keep(const char *server, const OwnAccount *a) {
    plat_lock(&g_kept);
    kept_write(server, a);
    plat_unlock(&g_kept);
}

void own_forget(const char *server) {
    plat_lock(&g_kept);
    kept_forget(server);
    plat_unlock(&g_kept);
}

static void kept_select(const char *server, const char *identity) {
    char was[256] = "", now[256], base[256];
    int was_identity = 0;
    OwnAccount a;
    if (!seatapi_base(server, base, sizeof base) || !seatapi_base(identity[0] ? identity : server, now, sizeof now)) return;
    kept_settle();
    const int had = in_use(was, sizeof was, &was_identity), other = !had || !same(was, now) || was_identity != (identity[0] != 0);
    char discord[8];
    Slot slot;
    in_use_read(&a);
    if (other) {
        OwnAccount kept;
        own_setting("pin_discord", discord, sizeof discord);
        if (had && a.name[0] && !slot_read(slot_of(was).key, &kept)) {
            slot_write(slot_of(was).key, was, was_identity, &a);
            slot_put(slot_of(was).key, "discord", discord);
            if (!was_identity && is_official(was)) official_mark(was);
        }
        // the official server's, and that of a player whom an older version never made choose a server
        if (a.name[0] && (had ? !was_identity && is_official(was) : 1) && !slot_read(kOfficialSlot, &kept)) {
            official_write(had ? was : net_official(base) == 1 ? base : "", &a);
            slot_put(kOfficialSlot, "discord", discord);
        }
        memset(&kept, 0, sizeof kept);
    }
    // what an older version reads of the account in use is this place's from here on, or nobody's
    char out[256];
    own_setting(kSignedOut, out, sizeof out);
    if (other || (!identity[0] && !a.name[0] && !same(out, now))) {
        const int found = place_read(now, identity[0] != 0, &a, &slot);
        if (found && !strcmp(slot.key, kOfficialSlot)) official_mark(now);
        if (other || found) {
            in_use_write(&a, slot.key);
            slot_get(slot.key, "discord", discord, sizeof discord);
            own_setting_set("pin_discord", discord);
        }
        if (other) own_setting_set("identity", identity[0] ? now : NULL), own_setting_set("identity_name", NULL);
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
