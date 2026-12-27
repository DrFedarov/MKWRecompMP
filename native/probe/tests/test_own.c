// Accounts of a server's own (online/own.c), what the versions before 2.1.0 left in the settings, and Options > Account
// (ui/page_account.c) without the Infinity library, against the fake "ui" extension (fake_ui.h) and a fake seat server on
// 127.0.0.1 (tests/fake_seat.py: its address is the first argument, an empty folder the second).
//
//   python native/probe/build_plugin.py --test-ui        (also part of --test on Linux)
//
//   - the settings: whose account is in use, what is kept for each server, an Infinity account of 2.0.21 found again by
//     2.0.21 after this version ran, the official server's account under its older key, a policy that changed;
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
    own_forget(one);
    assert(!own_read(one, &a) && IS("pin", "") && IS(KEPT "pin", "135790"));
    own_follow(one, "");
    own_select(two, "");
    own_select(one, "");
    assert(!own_read(one, &a) && IS("pin", ""));   // signed out is signed out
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
    WAIT(SAYS("text error \"Wrong PIN.\"\n"));
    assert(IS("pin", "") && !strstr(g_text, "999999"));
    fake_ui_value_text("own.name", "t_banned");
    fake_ui_value_text("own.pin", "222222");
    PAGE(0);
    fake_ui_press("own.in");
    WAIT(SAYS("text error \"This gamertag is banned.\"\n"));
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
    test_page();
    printf("test_own: OK\n");
    return 0;
}
