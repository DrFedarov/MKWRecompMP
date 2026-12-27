// Accounts of a server's own (online/own.c), what the versions before 2.1.0 left in the settings, and Options > Account
// (ui/page_account.c) without the Infinity library, against the fake "ui" extension (fake_ui.h) and a fake seat server on
// 127.0.0.1 (tests/fake_seat.py: its address is the first argument, an empty folder the second).
//
//   python native/probe/build_plugin.py --test-ui        (also part of --test on Linux)
//
//   - the settings: whose account is in use, what is kept for each server, an Infinity account of 2.0.21 found again by
//     2.0.21 after this version ran, the official server's account under its older key, a policy that changed;
//   - signing out: the PIN goes from every slot that is that gamertag's on that server, and from the accounts file that
//     2.0.21 reads; other gamertags' and other servers' stay;
//   - the page: signing in, a wrong PIN, the policy, a new gamertag and its PIN, signing out, deleting, and no library.
// With the library: tests/online.py.
#undef NDEBUG
#include "fake_ui.h"

#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/online/friendsvc.h"
#include "../src/online/net.h"
#include "../src/online/own.h"
#include "../src/ui/ui.h"
#include "plat.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static char g_text[32768];
static const char *g_server;

#define WAIT(cond)                                                                                              \
    do {                                                                                                        \
        uint64_t until_ = plat_ms() + 15000;                                                                    \
        while (!(cond) && plat_ms() < until_) plat_sleep_ms(5);                                                 \
        if (!(cond)) fprintf(stderr, "%s:%d: waited for %s\n%s\n", __FILE__, __LINE__, #cond, g_text), assert(!"it did not happen"); \
    } while (0)
#define PAGE(opened) (fake_ui_build(MKW_UI_NAV_ITEM, "options/account", (opened), g_text, sizeof g_text), 1)
#define SAYS(text) (PAGE(0) && strstr(g_text, (text)))

static int is(const char *key, const char *value) {   // "": it has none
    char v[400] = "";
    if (!fake_ui_api()->setting_get(fake_ui_api()->ctx, key, v, sizeof v)) v[0] = 0;
    return !strcmp(v, value);
}
#define IS(key, value) is((key), (value))

static void test_settings(void) {
    const char *infinity = "https://id.example", *one = "https://one.example", *two = "https://two.example";
    const char *key = "d.01234567.0123456789abcdef0123456789abcdef";
    OwnAccount a;
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    assert(net_plays_with_infinity(infinity, "Ann") && net_plays_with_infinity("", "") && net_plays_with_infinity(NULL, NULL) &&
           !net_plays_with_infinity("", "Ann"));
    // as 2.0.21 leaves it for a player who signed in with Discord on the official server
    fake_ui_setting("server", one);
    fake_ui_setting("identity", infinity);
    fake_ui_setting("identity_name", "Infinity");
    fake_ui_setting("pin_name", "Ann");
    fake_ui_setting("pin", key);
    fake_ui_setting("consent18", "1");
    fake_ui_setting("pin_discord", "1");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));   // the settings are the core's to write
    assert(!own_read(one, &a) && !a.pin[0]);          // Infinity's: not for the server to see
    own_select(one, infinity);                        // nothing changed: nothing is touched
    assert(IS("pin_name", "Ann") && IS("pin", key) && IS("pin_discord", "1") && IS("identity_name", "Infinity") && IS("acct.list", ""));

    own_select(two, "");                              // a server with accounts of its own
    assert(IS("server", two) && IS("identity", "") && IS("pin_name", "") && IS("pin", "") && IS("pin_discord", ""));
    assert(!own_read(two, &a) && !a.pin[0]);
    snprintf(a.name, sizeof a.name, "Bob"), snprintf(a.pin, sizeof a.pin, "246810"), a.consent = 1;
    own_keep(two, &a);
    assert(IS("pin_name", "Bob") && IS("pin", "246810") && IS("consent18", "1"));
    assert(own_read(two, &a) && !strcmp(a.pin, "246810") && a.consent);
    assert(!own_read(one, &a) && !a.pin[0]);          // nor for another server

    own_select(one, infinity);                        // back: as 2.0.21 left it, and finds it when it is put back
    assert(IS("server", one) && IS("identity", infinity) && IS("pin_name", "Ann") && IS("pin", key) && IS("consent18", "1") && IS("pin_discord", "1"));
    assert(own_read(two, &a) && !strcmp(a.name, "Bob") && !strcmp(a.pin, "246810"));

    own_select(one, "");                              // the server in use takes accounts of its own from now on
    assert(IS("identity", "") && IS("pin", "") && !own_read(one, &a));
    own_select(two, "");
    own_follow(one, infinity);                        // about a server that isn't in use any more
    assert(IS("server", two) && IS("identity", ""));
    own_policy_changed(two);
    assert(own_read(two, &a) && !a.consent && !strcmp(a.pin, "246810") && IS("consent18", "0"));
    own_forget(two);
    assert(IS("pin_name", "") && IS("pin", "") && !own_read(two, &a));

    assert(fake_ui_close() == 1);

    // the official server's account of 2.0.21, which has it under one key whatever the address: for the address it was kept
    // for, and for no other server while Infinity's list doesn't call it official (with the list: tests/online.py)
#define KEPT "acct.d7d3d6c1b5ac669f."
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    fake_ui_setting("acct.list", "d7d3d6c1b5ac669f");
    fake_ui_setting(KEPT "server", one);
    fake_ui_setting(KEPT "name", "Ann");
    fake_ui_setting(KEPT "pin", "135790");
    fake_ui_setting(KEPT "consent", "1");
    fake_ui_setting("server", two);
    fake_ui_setting("identity", infinity);
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    assert(!own_read(two, &a) && !own_read("https://three.example", &a) && own_read(one, &a) && !strcmp(a.pin, "135790"));
    own_select(one, "");
    assert(IS("server", one) && IS("pin_name", "Ann") && IS("pin", "135790") && IS("consent18", "1"));
    snprintf(a.name, sizeof a.name, "Eve"), snprintf(a.pin, sizeof a.pin, "975310"), a.consent = 0;
    own_keep(one, &a);
    assert(IS("pin", "975310") && IS(KEPT "name", "Eve") && IS(KEPT "pin", "975310") && IS(KEPT "server", one) && IS(KEPT "consent", "0"));   // 2.0.21 has it too
    assert(fake_ui_close() == 1);

    // an account in use and no server: the official one's, whom 2.0.21 never made choose. Another server never gets it
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    fake_ui_setting("pin_name", "Ann");
    fake_ui_setting("pin", "135790");
    fake_ui_setting("consent18", "1");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    own_select(two, "");
    assert(IS("server", two) && IS("pin", "") && !own_read(two, &a) && IS(KEPT "name", "Ann") && IS(KEPT "pin", "135790"));
    assert(fake_ui_close() == 1);
    printf("settings: whose account it is, one kept per server, 2.0.21 finds its own again, the official server's older key\n");
}

// ---- signing out
#define ONE "https://one.example"
#define TWO "https://two.example"
static const char *slot_key(const char *server, const char *field) {   // as own.c's slot_of
    static char key[2][48];
    static int turn;
    uint64_t h = 1469598103934665603ull;
    for (const char *p = server; *p; p++) h = (h ^ (uint64_t)(unsigned char)*p) * 1099511628211ull;
    turn = !turn;
    snprintf(key[turn], sizeof key[turn], "acct.%016llx.%s", (unsigned long long)h, field);
    return key[turn];
}
static void keep_slot(const char *server, const char *name, const char *pin) {   // server NULL: the older key
    char list[200] = "", key[17];
    fake_ui_api()->setting_get(fake_ui_api()->ctx, "acct.list", list, sizeof list);
    snprintf(key, sizeof key, "%s", server ? slot_key(server, "") + 5 : "d7d3d6c1b5ac669f");
    snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", list[0] ? "," : "", key);
    fake_ui_setting("acct.list", list);
    fake_ui_setting(server ? slot_key(server, "server") : KEPT "server", server ? server : ONE);
    fake_ui_setting(server ? slot_key(server, "name") : KEPT "name", name);
    fake_ui_setting(server ? slot_key(server, "pin") : KEPT "pin", pin);
    fake_ui_setting(server ? slot_key(server, "consent") : KEPT "consent", "1");
}
// The accounts file that 2.0.21 shares with other games: an account for each server, and the player's Infinity account.
static void shared_path(char *out, size_t cap) {
    char dir[600];
    assert(plat_getenv("INFINITY_ACCOUNTS_DIR", dir, sizeof dir) && dir[0] && plat_mkdirs(dir));   // never the user's own
    snprintf(out, cap, "%s/accounts.dat", dir);
}
static void shared_line(char *text, size_t cap, const char *server, const char *field, const char *value) {
    uint64_t h = 14695981039346656037ull;
    for (const char *p = server; *p; p++) h = (h ^ (uint64_t)(unsigned char)*p) * 1099511628211ull;
    snprintf(text + strlen(text), cap - strlen(text), "acct.%016llx.%s=%s\n", (unsigned long long)h, field, value);
}
static void shared_write(const char *one_name) {
    char path[700], text[2000] = "v=1\nrev=7\nlater.version=a = b\n";
    shared_line(text, sizeof text, ONE, "origin", ONE), shared_line(text, sizeof text, ONE, "name", one_name);
    shared_line(text, sizeof text, ONE, "pin", "135790"), shared_line(text, sizeof text, ONE, "consent", "1");
    shared_line(text, sizeof text, TWO, "name", "Ann"), shared_line(text, sizeof text, TWO, "pin", "135790");
    shared_line(text, sizeof text, "https://id.example", "identity", "1");
    shared_line(text, sizeof text, "https://id.example", "name", "Ann"), shared_line(text, sizeof text, "https://id.example", "pin", "135790");
    shared_path(path, sizeof path);
    assert(plat_secret_set(path, "infinity/accounts/v1", text, strlen(text)));
}
static int shared_has(const char *server, const char *field, const char *value) {
    char path[700], text[2000] = "", line[200] = "";
    shared_path(path, sizeof path);
    assert(plat_secret_get(path, "infinity/accounts/v1", text, sizeof text - 1) > 0);
    assert(!strncmp(text, "v=1\n", 4) && strstr(text, "\nlater.version=a = b\n"));
    shared_line(line, sizeof line, server, field, value);
    return strstr(text, line) != NULL;
}

static void test_sign_out(void) {
    enum { OLD_SLOT = 1, OWN_SLOT = 2, OTHER = 4 };   // where the account is; OTHER: the older key has another gamertag's
    static const int cases[] = {OLD_SLOT, OWN_SLOT, OLD_SLOT | OWN_SLOT, OWN_SLOT | OTHER};
    OwnAccount a;
    for (int i = 0; i < 4; i++)
        for (int elsewhere = 0; elsewhere < 2; elsewhere++) {   // the server is in use, or another one is
            const int c = cases[i];
            fake_ui_reset(MKW_UI_HOST_GAME, NULL);
            if (c & OLD_SLOT) keep_slot(NULL, "Ann", "135790");
            if (c & OTHER) keep_slot(NULL, "Bob", "246810");
            if (c & OWN_SLOT) keep_slot(ONE, "ann", "135790");
            keep_slot(TWO, "Ann", "135790");   // the same gamertag, even the same PIN: it is another server's
            fake_ui_setting("server", TWO);
            fake_ui_setting("pin_discord", "1");
            shared_write("Ann");
            assert(mkwmp_ui_start(fake_ui_api(), "test"));
            if (!elsewhere) {
                own_select(ONE, "");
                assert(IS("pin", "135790"));
            }
            assert(own_read(ONE, &a) && !strcmp(a.pin, "135790"));
            own_forget(ONE);
            // this version: not by itself, not when the server is asked again
            if (elsewhere && (c & OTHER)) assert(own_read(ONE, &a) && !strcmp(a.name, "Bob"));
            else assert(!own_read(ONE, &a) && !a.pin[0]);
            own_follow(ONE, "");
            own_select(ONE, "");
            if (!elsewhere) {
                own_follow(ONE, "");
                assert(IS("pin_name", "") && IS("pin", "") && IS("pin_discord", "") && IS("consent18", "0"));
            }
            assert(IS(slot_key(ONE, "name"), "") && IS(slot_key(ONE, "pin"), "") && IS(slot_key(ONE, "server"), ""));
            // 2.0.21: nothing under its key, nor in the file that it takes accounts from
            if (c & OTHER) assert(IS(KEPT "name", "Bob") && IS(KEPT "pin", "246810") && IS(KEPT "server", ONE) && IS(KEPT "consent", "1"));
            else assert(IS(KEPT "name", "") && IS(KEPT "pin", "") && IS(KEPT "server", "") && IS(KEPT "consent", ""));
            assert(!shared_has(ONE, "name", "Ann") && !shared_has(ONE, "pin", "135790") && shared_has(ONE, "out_name", c & OWN_SLOT ? "ann" : "Ann"));
            // others' are as they were
            assert(IS(slot_key(TWO, "name"), "Ann") && IS(slot_key(TWO, "pin"), "135790") && own_read(TWO, &a) && !strcmp(a.pin, "135790"));
            assert(shared_has(TWO, "pin", "135790") && shared_has("https://id.example", "pin", "135790"));
            own_select(TWO, "");
            assert(IS("pin_name", "Ann") && IS("pin", "135790"));
            own_select(ONE, "");
            assert(IS("pin", c & OTHER ? "246810" : ""));   // chosen again: the other gamertag is still there
            // signed in again: 2.0.21 has it too
            snprintf(a.name, sizeof a.name, "Ann"), snprintf(a.pin, sizeof a.pin, "135790"), a.consent = 1;
            own_keep(ONE, &a);
            own_follow(ONE, "");
            assert(IS("pin", "135790") && IS(slot_key(ONE, "pin"), "135790"));
            assert(fake_ui_close() == 1);
        }
    // the accounts file has somebody else for that server
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    keep_slot(ONE, "Ann", "135790");
    fake_ui_setting("server", TWO);
    shared_write("Bob");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    own_forget(ONE);
    assert(!own_read(ONE, &a) && shared_has(ONE, "name", "Bob") && shared_has(ONE, "pin", "135790"));
    assert(fake_ui_close() == 1);
    printf("signing out: from the older key, the server's own, both; other gamertags' and other servers' stay\n");
}

// A file with a zero byte in it, which only a fault can write: what is after it is somebody's too, and it is left as it is.
static void test_cut_file(void) {
    char path[700], before[2000] = "", after[2000] = "";
    OwnAccount a;
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    keep_slot(ONE, "Ann", "135790");
    fake_ui_setting("server", TWO);
    shared_write("Ann");
    shared_path(path, sizeof path);
    long n = plat_secret_get(path, "infinity/accounts/v1", before, sizeof before - 1);
    assert(n > 100);
    before[n - 40] = 0;
    assert(plat_secret_set(path, "infinity/accounts/v1", before, (size_t)n));
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    own_forget(ONE);
    assert(!own_read(ONE, &a));   // here it is erased all the same
    assert(plat_secret_get(path, "infinity/accounts/v1", after, sizeof after - 1) == n && !memcmp(before, after, (size_t)n));
    assert(fake_ui_close() == 1);
    printf("signing out: an accounts file with a zero byte is not written\n");
}

// ---- another server stands in for the player's own (net.c decides it; with the list: tests/online.py)
static int get(const char *key, char *out, size_t cap);
static int in_use(const char *key, const char *value) {   // as the core and the plugin in the game read it
    char v[400] = "", w[400] = "";
    if (!online_core_setting_get(key, v, sizeof v)) v[0] = 0;
    if (!online_core_in_use(get, key, w, sizeof w)) w[0] = 0;
    assert(!strcmp(v, w));
    return !strcmp(v, value);
}
static int as_it_was(void) {
    return IS("server", ONE) && IS("identity", "") && IS("pin_name", "Ann") && IS("pin", "135790") && IS("consent18", "1") && IS("pin_discord", "1");
}
static void test_stand_in(void) {
    char base[256];
    OwnAccount a;
    for (int end = 0; end < 3; end++) {   // the player chooses, the Launcher writes another server, the start screen closes
        fake_ui_reset(MKW_UI_HOST_LAUNCHER, NULL);
        fake_ui_setting("server", ONE);
        fake_ui_setting("pin_name", "Ann");
        fake_ui_setting("pin", "135790");
        fake_ui_setting("consent18", "1");
        fake_ui_setting("pin_discord", "1");
        keep_slot(TWO, "Bob", "246810");
        assert(mkwmp_ui_start(fake_ui_api(), "test"));
        assert(!online_core_stood_for(base, sizeof base) && !base[0] && !online_core_stood_for(NULL, 0));
        own_settle();
        assert(online_core_stand_in());
        own_select(TWO, "");
        assert(as_it_was() && online_core_stood_for(base, sizeof base) && !strcmp(base, ONE));
        assert(online_core_server(base, sizeof base) && !strcmp(base, TWO));
        assert(in_use("server", TWO) && in_use("pin_name", "Bob") && in_use("pin", "246810") && in_use("pin_discord", ""));
        // each one's account is its own, also when it changes meanwhile
        assert(own_read(ONE, &a) && !strcmp(a.pin, "135790") && own_read(TWO, &a) && !strcmp(a.pin, "246810"));
        own_forget(TWO);
        assert(in_use("pin", "") && !own_read(TWO, &a) && as_it_was());
        snprintf(a.name, sizeof a.name, "Eve"), snprintf(a.pin, sizeof a.pin, "975310"), a.consent = 1;
        own_keep(TWO, &a);
        assert(in_use("pin", "975310") && IS(slot_key(TWO, "pin"), "975310") && as_it_was());
        own_follow(TWO, "https://id.example");   // whose accounts it takes is the settings' own matter too
        assert(in_use("identity", "https://id.example") && in_use("pin", "") && as_it_was());
        own_follow(TWO, "");
        assert(in_use("identity", "") && in_use("pin", "975310") && as_it_was());
        if (end == 0) {
            online_core_stand_in_end();
            assert(in_use("server", ONE) && in_use("pin", "135790"));
            own_select(TWO, "");
            assert(IS("server", TWO) && IS("pin_name", "Eve") && IS("pin", "975310") && own_read(ONE, &a) && !strcmp(a.pin, "135790"));
        } else if (end == 1) {
            fake_ui_setting("server", "https://three.example");
            assert(in_use("server", "https://three.example") && !online_core_stood_for(NULL, 0));
        }
        assert(fake_ui_close() == 1);
        if (end == 2) assert(as_it_was());
        fake_ui_setting("server", ONE);
        online_core_in_use(get, "server", base, sizeof base);
        assert(!strcmp(base, ONE));   // the next start asks the player's own
    }
    // the older names of the official server: by their keys, and the one that its account was kept for
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    keep_slot(NULL, "Ann", "135790");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    assert(own_older_official(ONE) && own_older_official("https://ONE.example/") && !own_older_official(TWO) && !own_older_official("no address"));
    assert(!net_older_name(ONE, NULL, 0) && net_same_server(ONE, ONE) && !net_same_server(ONE, TWO));   // no list yet
    assert(fake_ui_close() == 1);
    printf("standing in: the player's server and account stay in the settings, until they choose\n");
}

// ---- a PIN goes only to the server it was made for
static int get(const char *key, char *out, size_t cap) { return fake_ui_api()->setting_get(fake_ui_api()->ctx, key, out, cap); }
static void test_whose_pin(void) {
    OwnAccount a;
    // `server` was changed alone, by another program: the account in use is still the one of the server before
    for (int kept = 0; kept < 2; kept++) {   // 1: there is an account for the new one too
        fake_ui_reset(MKW_UI_HOST_GAME, NULL);
        keep_slot(ONE, "Ann", "135790");
        if (kept) keep_slot(TWO, "Bob", "246810");
        fake_ui_setting("server", TWO);
        fake_ui_setting("pin_name", "Ann");
        fake_ui_setting("pin", "135790");
        fake_ui_setting("consent18", "1");
        assert(!own_pin_is_for(get, TWO, "Ann", "135790") && own_pin_is_for(get, ONE, "ann", "135790") && !own_pin_is_for(get, "", "Ann", "135790"));
        assert(own_pin_is_for(get, TWO, "Ann", "111111") && own_pin_is_for(get, TWO, "", ""));   // kept nowhere, or none
        assert(mkwmp_ui_start(fake_ui_api(), "test"));   // nobody answers there, and it is put right all the same
        WAIT(IS("pin", kept ? "246810" : "") && IS("pin_name", kept ? "Bob" : ""));
        assert(own_read(TWO, &a) == kept && (!kept || !strcmp(a.pin, "246810")) && own_read(ONE, &a) && !strcmp(a.pin, "135790"));
        own_select(ONE, "");
        assert(IS("pin", "135790") && IS("pin_name", "Ann"));
        assert(fake_ui_close() == 1);
    }
    // an account that is kept in no slot: it is noted at the start, before the server changes
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    fake_ui_setting("server", ONE);
    fake_ui_setting("pin_name", "Ann");
    fake_ui_setting("pin", "135790");
    fake_ui_setting("consent18", "1");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    WAIT(IS(slot_key(ONE, "pin"), "135790") && !IS("pin_slot", ""));
    fake_ui_setting("acct.list", "");   // even when the list has no room for it
    fake_ui_setting("server", TWO);
    assert(!own_pin_is_for(get, TWO, "Ann", "135790") && !own_read(TWO, &a));
    own_settle();
    assert(IS("pin", "") && IS("pin_name", "") && own_read(ONE, &a) && !strcmp(a.pin, "135790"));
    assert(fake_ui_close() == 1);
    // the official server's, under the older key: for its address; for another one, only the list can say that it moved there
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    keep_slot(NULL, "Ann", "135790");
    assert(own_pin_is_for(get, ONE, "Ann", "135790") && own_pin_is_for(get, "", "Ann", "135790") && !own_pin_is_for(get, TWO, "Ann", "135790"));
    // the same gamertag and PIN on both: each has its own
    keep_slot(TWO, "Ann", "135790");
    assert(own_pin_is_for(get, ONE, "Ann", "135790") && own_pin_is_for(get, TWO, "Ann", "135790"));

    // ---- the search during an outage, and the player's own network
    const uint32_t from[] = {15000, 30000, 60000, 96000, 96000}, to[] = {18750, 37500, 75000, 120000, 120000};
    for (int i = 0; i < 5; i++)
        for (uint32_t chance = 0; chance < 200000; chance += 777) assert(net_retry_ms(i, chance) >= from[i] && net_retry_ms(i, chance) <= to[i]);
    assert(net_retry_ms(0, 1) != net_retry_ms(0, 2) && net_retry_ms(0, 0xffffffffu) <= 18750);
    static const char *const mine[] = {"http://localhost:7000", "https://LOCALHOST", "http://127.0.0.1:9", "http://10.1.2.3", "http://172.16.0.1:7000", "http://172.31.255.1",
                                       "http://192.168.0.5:7000", "http://169.254.7.7", "http://[::1]:7000", "http://[fc00::1]:7000", "http://[fdab:1::2]", "http://[fe80::1%25eth0]:7000",
                                       "http://[febf::1]", "http://pc.local:7000", "http://PC.Local.", "http://my-pc:7000"};
    static const char *const others[] = {"https://one.example", "http://172.15.0.1", "http://172.32.0.1", "http://192.169.0.1", "http://169.253.0.1", "http://11.0.0.1:7000", "http://8.8.8.8",
                                         "http://10.example.com", "http://10.0.0.1.example.com", "http://local.example", "http://notlocal.example", "http://[2001:db8::1]:7000", "http://[fec0::1]", "http://[::ffff:1]"};
    for (size_t i = 0; i < sizeof mine / sizeof mine[0]; i++) assert(net_private(mine[i]));
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) assert(!net_private(others[i]));
    printf("whose the PIN in use is; how the search for a server waits; the player's own network\n");
}

static void test_page(void) {
    char base[300], token[160], pin[8] = "";
    // ---- no server, and no library to find one: the account can't be reached, and that is said
    fake_ui_reset(MKW_UI_HOST_LAUNCHER, NULL);
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    PAGE(1);
    WAIT(SAYS("text warn \"A part of the mod is missing (the Infinity library). Install MKWRecompMP again to sign in.\"\n"));
    assert(strstr(g_text, "text dim \"The server list can't be read right now.\"\n") && !strstr(g_text, "srv.used"));
    // an address that is none, and a server that isn't there
    fake_ui_value_text("srv.address", "no address");
    PAGE(0);
    PAGE(0);
    fake_ui_press("srv.use");
    WAIT(SAYS("text error \"That isn't a server address.\"\n"));
    fake_ui_value_text("srv.address", "http://127.0.0.1:9");
    PAGE(0);
    PAGE(0);
    fake_ui_press("srv.use");
    WAIT(SAYS("text error \"No server answers there.\"\n"));
    assert(IS("server", ""));

    // ---- a server with accounts of its own, by its address
    fake_ui_value_text("srv.address", g_server);
    PAGE(0);
    PAGE(0);
    fake_ui_press("srv.use");
    WAIT(SAYS("heading") || SAYS("section \"Your gamertag on this server\"\n"));
    assert(IS("server", g_server) && IS("server_typed", g_server) && strstr(g_text, "text normal \"This server has accounts of its own. Don't use your Infinity PIN here.\"\n"));
    // a wrong PIN, then a banned gamertag, then the right one
    fake_ui_value_text("own.name", "Rafa");
    fake_ui_value_text("own.pin", "999999");
    PAGE(0);
    fake_ui_press("own.in");
    WAIT(SAYS("text error \"Wrong PIN.\"\n") && strstr(g_text, "own.in"));   // (the button is there again a moment later)
    assert(IS("pin", "") && !strstr(g_text, "999999"));
    fake_ui_value_text("own.name", "t_banned");
    fake_ui_value_text("own.pin", "222222");
    PAGE(0);
    fake_ui_press("own.in");
    WAIT(SAYS("text error \"This gamertag is banned.\"\n") && strstr(g_text, "own.in"));
    fake_ui_value_text("own.name", "rafa");
    fake_ui_value_text("own.pin", "222222");
    PAGE(0);
    fake_ui_press("own.in");
    // the policy comes first: nothing is taken for granted
    WAIT(SAYS("text warn \"Accept the privacy policy to play online.\"\n") && strstr(g_text, "own.accept"));
    assert(IS("pin_name", "Rafa") && IS("pin", "222222") && IS("consent18", "0") && !strstr(g_text, "222222"));
    fake_ui_press("own.accept");
    WAIT(SAYS("own.out") && !strstr(g_text, "Accept the privacy policy"));
    assert(IS("consent18", "1"));
    WAIT(friendsvc_presence(base, sizeof base, token, sizeof token) && !strcmp(base, g_server));   // friends are the server's
    // signing out asks first; the gamertag stays on the server
    fake_ui_press("own.out");
    PAGE(0);
    WAIT(SAYS("ask own.out_ask \"Sign out on this PC?\""));
    fake_ui_answer("own.out_ask", 0);
    PAGE(0);
    WAIT(SAYS("own.in"));
    assert(IS("pin_name", "") && IS("pin", ""));

    // ---- a new gamertag: its PIN is shown until the player has it, and kept
    fake_ui_value_text("own.name", "Zoe");
    PAGE(0);
    fake_ui_press("own.new");
    WAIT(SAYS("section \"Your PIN\"\n"));
    for (int i = 0; i < 1000000 && !pin[0]; i++) {
        char try[8];
        snprintf(try, sizeof try, "%06d", i);
        if (IS("pin", try)) memcpy(pin, try, sizeof pin);
    }
    assert(pin[0] && strstr(g_text, pin));
    fake_ui_press("own.seen");
    PAGE(0);
    WAIT(SAYS("own.delete") && !strstr(g_text, pin));
    // deleted, on the server too
    fake_ui_press("own.delete");
    PAGE(0);
    WAIT(SAYS("ask own.delete_ask \"Delete Zoe?\""));
    fake_ui_answer("own.delete_ask", 0);
    PAGE(0);
    WAIT(SAYS("own.in"));
    assert(IS("pin_name", "") && IS("pin", ""));
    SeatApiPresence who;
    assert(!strcmp(seatapi_sign_in(g_server, "Zoe", pin, &who).code, "PROFILE_NOT_FOUND"));
    assert(fake_ui_close() == 1 && online_core_threads() == 0);
    printf("page: no library, an address, a wrong PIN, the policy, signing out, a new gamertag, deleting it\n");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3 || strncmp(argv[1], "http://127.0.0.1:", 17)) {
        fprintf(stderr, "usage: test_own http://127.0.0.1:<port of tests/fake_seat.py> <an empty folder>\n");
        return 2;
    }
    g_server = argv[1];
    mkwmp_data_dir_set(argv[2]);   // never the user's own files
    test_settings();
    test_sign_out();
    test_cut_file();
    test_stand_in();
    test_whose_pin();
    test_page();
    printf("test_own: OK\n");
    return 0;
}
