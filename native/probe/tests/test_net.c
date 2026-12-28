// One player of tests/online.py, with Infinity's real library: the mod's pages over the fake "ui" extension (fake_ui.h)
// and its seat (seatd.c) as the game asks for it, on this repository's own server. Built and run by
// build_plugin.py --test-online.   Usage: test_net <the mod's folder, with the library> <role> <server> <identity>
//
//   host     was on the server with 2.0.21 and an Infinity account; invites Bob until Bob is there
//   guest    has set nothing up: takes the invitation
//   fresh    has set nothing up: picks a server of Infinity's list
//   nobody   isn't signed in; banned: Infinity doesn't let them play; both are told why, and no server is asked
//   refused  is signed in, and this server doesn't let them in
//   leaves   signs out while the game is online, for longer than the server takes to ask Infinity about its players
//   other    the game went online as somebody else
//   own      plays on a server with accounts of its own, as with 2.0.21: Infinity's account is not used there
//   away     plays on a server that Infinity doesn't list
//   wary     has set nothing up, and presses Join on that friend: nothing changes, and the address is said
//   stale    the game was started for a server that isn't in the list (INFINITY_PLAY): the same
//   sent     the game was started for one that is: it is taken, and named
//   first    has set nothing up: gets the official server of the list that answers, by itself
//   down     the same while the list can't be read: is told, and gets the server once the list is there again
//   again    has a server from before, and no list: plays there
//   moved    2.0.21 left an address that nobody answers at and the list doesn't have: the list's official one stands in for it
//   back     the same on a community server, which is there again at the next start: that one is on it, with its account
//   typed    as moved, but typed that address: it stays
//   bare     as first, in a game without the mod's pages: the seat finds the server
//   renamed  as moved, with a gamertag and PIN on the official server: they are found again, and stay where 2.0.21 has them
//   found    plays elsewhere, and goes back to the official server: the same
//   unset    2.0.21 never wrote which server its account is on: the same
//   called   the game was started for the official server by a name it had before: it is the one of the list
//   unsure   the same, and the list has two official ones: nothing changes
//   here     plays on it by that name, and the game was started for the one of the list: they are there already
//   wrote    the Launcher wrote the official server's address of today, and nothing is in use there: the same
#undef NDEBUG
#include "fake_ui.h"

#include "../src/config.h"
#include "../src/natcheck.h"
#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/online/friendsvc.h"
#include "../src/online/net.h"
#include "../src/online/own.h"
#include "../src/seat.h"
#include "../src/seatd.h"
#include "../src/ui/account_text.h"
#include "../src/ui/page_online.h"
#include "../src/ui/ui.h"
#include "infinity_load.h"
#include "plat.h"
#include "seatapi.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_text[32768], g_buf[16384];

#define WAIT(ms, cond)                                                                                          \
    do {                                                                                                        \
        uint64_t until_ = plat_ms() + (ms);                                                                     \
        while (!(cond) && plat_ms() < until_) plat_sleep_ms(20);                                                \
        if (!(cond)) fprintf(stderr, "%s:%d: waited for %s\n%s\n", __FILE__, __LINE__, #cond, g_text), assert(!"it did not happen"); \
    } while (0)
#define ACCOUNT(text) (fake_ui_build(MKW_UI_NAV_ITEM, "options/account", 0, g_text, sizeof g_text), strstr(g_text, (text)))
#define FRIENDS(text) (fake_ui_build(MKW_UI_PAGE, "friends", 0, g_text, sizeof g_text), strstr(g_text, (text)))
#define TOLD(text) (fake_ui_dump(g_text, sizeof g_text), strstr(g_text, (text)))

static int is(const char *key, const char *value) {   // "": it has none
    char v[400] = "";
    if (!fake_ui_api()->setting_get(fake_ui_api()->ctx, key, v, sizeof v)) v[0] = 0;
    return !strcmp(v, value);
}
static int s_saved(const char *key, char *out, size_t cap) { return fake_ui_api()->setting_get(fake_ui_api()->ctx, key, out, cap); }
static int s_get(const char *key, char *out, size_t cap) { return online_core_in_use(s_saved, key, out, cap); }   // as backend_plugin.c
static int uses(const char *key, const char *value) {   // is: what the settings have; uses: what is in use
    char v[400] = "";
    if (!s_get(key, v, sizeof v)) v[0] = 0;
    return !strcmp(v, value);
}
static int s_set(const char *key, const char *value) { return fake_ui_api()->setting_set(fake_ui_api()->ctx, key, value); }

static int can_choose(const char *name) {   // in the page that g_text has: the server's line has the button
    const char *line = strstr(g_text, name), *end = line ? strchr(line, '\n') : NULL, *button = line ? strstr(line, "[Choose]") : NULL;
    assert(end);
    return button && button < end;
}

#define HOME "http://localhost:9"
#define OLD "http://old.localhost:9"                // where the official server was
#define KEPT(field) "acct.d7d3d6c1b5ac669f." field   // where 2.0.21 has its account
static void kept_by_2_0_21(void) {
    fake_ui_setting("acct.list", "d7d3d6c1b5ac669f");
    fake_ui_setting(KEPT("server"), OLD);
    fake_ui_setting(KEPT("name"), "Rafa");
    fake_ui_setting(KEPT("pin"), "222222");
    fake_ui_setting(KEPT("consent"), "1");
}
static int still_kept(void) { return is(KEPT("server"), OLD) && is(KEPT("name"), "Rafa") && is(KEPT("pin"), "222222") && is(KEPT("consent"), "1"); }

// The game goes online with what the settings say, as backend_plugin.c's decide_settings sets it up. 0: it can't.
static SeatdConfig g_cfg;
static int go_online(void) {
    char identity[256] = "";
    memset(&g_cfg, 0, sizeof g_cfg);
    online_core_server(g_cfg.server, sizeof g_cfg.server);
    s_get("identity", identity, sizeof identity), s_get("pin_name", g_cfg.name, sizeof g_cfg.name);
    g_cfg.infinity = net_plays_with_infinity(identity, g_cfg.name);
    if (g_cfg.infinity && !net_player_wait(g_cfg.name, sizeof g_cfg.name, 1000)) return 0;
    if (!g_cfg.infinity) s_get("pin", g_cfg.pin, sizeof g_cfg.pin);
    g_cfg.setting_get = s_get, g_cfg.setting_set = s_set;
    mkwmp_config_use_direct(g_cfg.name);
    seatd_start(&g_cfg);
    online_core_mark_online();
    return 1;
}
static SeatReply seat(void) {   // the game's question, and its heartbeat
    const char *body = NULL;
    SeatReply r;
    memset(&r, 0, sizeof r);
    int status = seatd_request("POST", "/local/v1/seat", NULL, g_buf, sizeof g_buf, &body);
    seat_parse(status, body, &r);
    return r;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 5) return 2;
    const char *role = argv[2], *server = argv[3], *identity = argv[4];
#define ROLE(name) (!strcmp(role, name))
    char data[700], line[200];
    snprintf(data, sizeof data, "%s/data", argv[1]);
    plat_mkdirs(data);
    plat_setenv("MKWMP_DATA_DIR", data);
    mkwmp_data_dir_set(data);
    plat_set_home(data);
    fake_ui_reset(MKW_UI_HOST_GAME, argv[1]);
    if (ROLE("own")) {
        fake_ui_setting("server", server);
        fake_ui_setting("pin_name", "Rafa");
        fake_ui_setting("pin", "222222");
        fake_ui_setting("consent18", "1");
    } else if (ROLE("renamed")) {
        fake_ui_setting("server", OLD);
        fake_ui_setting("pin_name", "Rafa");
        fake_ui_setting("pin", "222222");
        fake_ui_setting("consent18", "1");
        kept_by_2_0_21();
    } else if (ROLE("unset")) {
        fake_ui_setting("pin_name", "Rafa");
        fake_ui_setting("pin", "222222");
        fake_ui_setting("consent18", "1");
    } else if (ROLE("wrote")) {
        fake_ui_setting("server", server);
        kept_by_2_0_21();
    } else if (ROLE("found")) {
        fake_ui_setting("server", "http://mkwmp.localhost:9");   // (nobody plays there now)
        fake_ui_setting("server_typed", "http://mkwmp.localhost:9");
        fake_ui_setting("identity", identity);
        kept_by_2_0_21();
    } else if (ROLE("home")) {   // the player's own computer, and 2.0.21 never noted who typed it
        fake_ui_setting("server", HOME);
        fake_ui_setting("identity", identity);
    } else if (ROLE("handed")) {   // the Launcher wrote another server, and left the account of the one before
        kept_by_2_0_21();
        fake_ui_setting("server", server);
        fake_ui_setting("pin_name", "Rafa");
        fake_ui_setting("pin", "222222");
        fake_ui_setting("consent18", "1");
    } else if (ROLE("back")) {
        fake_ui_reset(MKW_UI_HOST_LAUNCHER, argv[1]);   // the start screen first
        fake_ui_setting("server", getenv("BACK"));
        fake_ui_setting("pin_name", "Rafa");
        fake_ui_setting("pin", "222222");
        fake_ui_setting("consent18", "1");
    } else if (ROLE("called") || ROLE("unsure")) {
        fake_ui_setting("server", "http://mkwmp.localhost:9");   // (nobody plays there now)
        fake_ui_setting("server_typed", "http://mkwmp.localhost:9");
        fake_ui_setting("identity", identity);
        kept_by_2_0_21();
    } else if (ROLE("here")) {
        fake_ui_setting("server", getenv("OLDER"));
        fake_ui_setting("identity", identity);
        kept_by_2_0_21();
        fake_ui_setting(KEPT("server"), getenv("OLDER"));
    } else if (ROLE("moved") || ROLE("typed")) {
        fake_ui_setting("server", OLD);
        fake_ui_setting("identity", identity);
        if (ROLE("typed")) fake_ui_setting("server_typed", OLD);
    } else if (!ROLE("first") && !ROLE("bare") && !ROLE("down") && !ROLE("guest") && !ROLE("fresh") && !ROLE("wary") && !ROLE("stale") && !ROLE("sent")) {   // what 2.0.21 leaves
        fake_ui_setting("server", server);
        fake_ui_setting("identity", identity);
        fake_ui_setting("identity_name", "Infinity");
        fake_ui_setting("pin_name", ROLE("nobody") ? "" : "Old");
        fake_ui_setting("pin", ROLE("nobody") ? "" : "d.01234567.0123456789abcdef0123456789abcdef");
        fake_ui_setting("consent18", "1");
        fake_ui_setting("pin_discord", "1");
    }
    SeatReply r;
    if (ROLE("bare")) {
        assert(net_start(argv[1], "2.1.0", NULL));
        assert(go_online() && !g_cfg.server[0]);
        WAIT(40000, seat().state == SEAT_SEATED);
        assert(is("server", server));
        seatd_stop();
        net_stop();
        printf("%s: seated on the official server\n%s: ok\n", role, role);
        return 0;
    }
    assert(mkwmp_ui_start(fake_ui_api(), "2.1.0") && !net_missing());

    if (ROLE("host") || ROLE("refused") || ROLE("leaves") || ROLE("other") || ROLE("away") || ROLE("again")) {
        const char *me = ROLE("host") || ROLE("away") || ROLE("again") ? "Ann" : ROLE("refused") ? "Bob" : "Dan";
        uint64_t from = plat_ms();
        assert(go_online() && g_cfg.infinity && !strcmp(g_cfg.name, me));   // at once: signed in already, by 2.0.21 or the Launcher
        if (ROLE("other")) snprintf(g_cfg.name, sizeof g_cfg.name, "Ann"), seatd_start(&g_cfg);
        if (ROLE("leaves")) snprintf(g_cfg.name, sizeof g_cfg.name, "dAN"), seatd_start(&g_cfg);   // the same gamertag
        r = seat();
        if (ROLE("refused")) {
            assert(r.state == SEAT_REFUSED && r.message[0] && !strstr(r.message, "://"));
            printf("%s: \"%s\"\n", role, r.message);
        } else if (ROLE("other")) {
            assert(r.state == SEAT_REFUSED && strstr(r.message, "account changed"));
            printf("%s: \"%s\"\n", role, r.message);
        } else {
            assert(r.state == SEAT_SEATED && !strncmp(r.ticket, "mkw1.", 5) && plat_ms() - from < 4000);
            assert(natcheck_port() != NATCHECK_PORT && mkwmp_config()->voice_port > 20000);   // the ports this server names
            printf("%s: seated after %u ms, NAT check port %u\n", role, (unsigned)(plat_ms() - from), natcheck_port());
            snprintf(line, sizeof line, "\"%s\"", me);
            WAIT(5000, ACCOUNT(line));
            assert(is("server", server) && is("identity", identity) && is("consent18", "1"));
        }
    }
    if (ROLE("host")) {
        WAIT(30000, FRIENDS("list_item fr.f.Bob") && strstr(g_text, "[Invite|"));   // has the game open, and is on no server
        fake_ui_press_action("fr.f.Bob", 0);
        WAIT(20000, FRIENDS("Bob is invited to where you play."));
        int came = 0;   // he is on one; asked once a second: the server answers no faster heartbeat
        for (int i = 0; i < 60 && !came; i++) plat_sleep_ms(1000), assert(seat().state == SEAT_SEATED), came = FRIENDS("[Join|Invite|") != NULL;
        assert(came);
        printf("%s: invited Bob, who came\n", role);
    } else if (ROLE("guest")) {
        WAIT(10000, ACCOUNT("\"Bob\""));
        assert(is("server", ""));
        WAIT(60000, TOLD("\"Ann invites you to play\""));
        WAIT(10000, FRIENDS("section \"Invitations\""));
        char *id = strstr(g_text, "list_item inv.") + 10, item[80];
        snprintf(item, sizeof item, "%.*s", (int)strcspn(id, " "), id);
        fake_ui_press_action(item, 0);
        WAIT(20000, FRIENDS("Bob") || is("server", server));
        WAIT(20000, is("server", server) && is("identity", identity));
        assert(go_online() && !strcmp(g_cfg.name, "Bob"));
        r = seat();
        assert(r.state == SEAT_SEATED);
        printf("%s: took the invitation, seated\n", role);
        for (int i = 0; i < 25; i++) plat_sleep_ms(1000), assert(seat().state == SEAT_SEATED);   // Ann sees it
    } else if (ROLE("fresh")) {
        WAIT(30000, ACCOUNT("section \"Community servers\"") && strstr(g_text, "1/50  "));   // one is down: no time beside it
        char *official = strstr(g_text, "section \"Official servers\""), *community = strstr(g_text, "section \"Community servers\"");
        assert(official && official < community && strstr(official, "\"Down, and official\""));
        char *id = strstr(community, "list_item srv.") + 10, item[80];
        snprintf(item, sizeof item, "%.*s", (int)strcspn(id, " "), id);
        fake_ui_press_action(item, 0);
        WAIT(20000, ACCOUNT("Alive") && is("server", server) && is("identity", identity));
        assert(go_online() && !strcmp(g_cfg.name, "Dan") && seat().state == SEAT_SEATED);
        printf("%s: picked a server of the list, seated as Dan\n", role);
    } else if (ROLE("away")) {
        for (int i = 0; i < 40; i++) plat_sleep_ms(1000), assert(seat().state == SEAT_SEATED);
    } else if (ROLE("wary")) {
        WAIT(30000, FRIENDS("list_item fr.f.Ann") && strstr(g_text, "[Join|"));
        fake_ui_press_action("fr.f.Ann", 0);
        snprintf(line, sizeof line, "the server to join is %s, which isn't in the server list.", server);
        WAIT(20000, FRIENDS(line));
        assert(TOLD(line) && is("server", "") && is("identity", "") && !net_choosing());
        plat_sleep_ms(2000);
        assert(is("server", "") && is("identity", ""));
        printf("%s: didn't follow a friend to a server that isn't listed\n", role);
    } else if (ROLE("stale")) {
        WAIT(20000, TOLD("the server to join is http://nobody.localhost:9, which isn't in the server list."));
        plat_sleep_ms(2000);
        assert(is("server", "") && is("identity", ""));
        printf("%s: stayed\n", role);
    } else if (ROLE("sent")) {
        snprintf(line, sizeof line, "(%s)", strstr(server, "://") + 3);
        WAIT(20000, is("server", server) && is("identity", identity) && TOLD("Your server has changed") && strstr(g_text, line));
        printf("%s: changed to the listed server, and named it\n", role);
    } else if (ROLE("nobody") || ROLE("banned")) {
        uint64_t from = plat_ms();
        if (ROLE("nobody")) {
            assert(!go_online() && plat_ms() - from < 3000);   // the game goes on without waiting
        } else if (go_online()) {   // Infinity hadn't said it yet: then it gives no pass
            r = seat();
            assert(r.state == SEAT_REFUSED && r.message[0] && !strstr(r.message, "://"));
            printf("%s: \"%s\"\n", role, r.message);
        }
        if (ROLE("banned")) WAIT(15000, ACCOUNT("banned") && strstr(g_text, "sign out and sign in again"));
        else WAIT(15000, ACCOUNT("Sign in"));
        assert(!net_is_playing());
        printf("%s: told why, and not seated\n", role);
    } else if (ROLE("leaves")) {
        char ticket[sizeof r.ticket];
        memcpy(ticket, r.ticket, sizeof ticket);
        assert(infinity_load(net_library(), plat_dl_sym));
        plat_sleep_ms(1000);   // the library's first event is handled by now, also when the game went online before it
        assert(!TOLD("toast setup-next"));
        Infinity *inf = net_hold();
        assert(inf);
        infinity_sign_out(inf);
        net_release();
        WAIT(15000, TOLD("toast setup-next"));   // said, and counts from the game's next start
        assert(!net_player(NULL, 0));
        int said = fake_ui_count(MKW_UI_TOAST);
        for (int i = 0; i < 14; i++) {   // two of the server's rounds of questions
            plat_sleep_ms(5000);
            r = seat();
            assert(r.state == SEAT_SEATED && !strcmp(r.ticket, ticket));
        }
        assert(fake_ui_count(MKW_UI_TOAST) == said);
        printf("%s: signed out, told once, and plays on until the game ends\n", role);
    } else if (ROLE("first")) {
        WAIT(30000, is("server", server) && is("identity", identity));
        assert(is("server_typed", "") && net_official(server) == 1 && !TOLD("Your server has changed") && !TOLD("no server to play on"));
        assert(go_online() && !strcmp(g_cfg.name, "Dan") && seat().state == SEAT_SEATED);
        printf("%s: on the official server that answers, seated\n", role);
    } else if (ROLE("down")) {
        const char *why = "The server list can't be reached, so there is no server to play on yet. The mod tries again by itself.";
        WAIT(30000, TOLD(why));
        assert(is("server", "") && ACCOUNT(why));
        fake_ui_build(MKW_UI_NAV_ITEM, "online/account", 0, g_text, sizeof g_text);
        assert(strstr(g_text, why));
        assert(go_online() && !g_cfg.server[0]);   // Online Play all the same: no seat, and why
        assert(seat().state == SEAT_UNAVAILABLE);
        mkwmp_online_play_clicked(0, "Dan");
        assert(TOLD("toast setup-needed") && strstr(strstr(g_text, "toast setup-needed"), why));
        printf("%s: told\n", role);
        WAIT(90000, is("server", server) && is("identity", identity));
        WAIT(10000, seat().state == SEAT_SEATED);
        printf("%s: seated once the list was there again\n", role);
    } else if (ROLE("moved")) {
        WAIT(40000, uses("server", server) && TOLD("old.localhost:9 doesn't answer, so you play on the official server for now."));
        WAIT(10000, ACCOUNT("text warn \"old.localhost:9 doesn't answer") && strstr(g_text, "\"Official\"") && !strstr(g_text, "srv.used"));
        assert(can_choose("\"Official\""));   // to keep it for good
        assert(is("server", OLD) && is("identity", identity) && is("server_typed", "") && !TOLD("Your server has changed"));
        assert(uses("identity", identity) && go_online() && !strcmp(g_cfg.name, "Ann") && seat().state == SEAT_SEATED);
        printf("%s: on the official server of today, seated\n", role);
        assert(is("server", OLD));
    } else if (ROLE("back")) {
        static const char *const keys[] = {"server", "server_typed", "identity", "pin_name", "pin", "consent18", "pin_discord", "pin_slot", "own_signed_out", "acct.list"};
        static char kept[10][400], slot[4][400];
        static const char *const fields[] = {"server", "name", "pin", "consent"};
        const char *mine = getenv("BACK");
        char key[64];
        WAIT(40000, uses("server", server) && uses("identity", identity) && TOLD("doesn't answer, so you play on the official server for now."));
        WAIT(10000, mkwmp_account_ready());   // with Infinity's account there
        assert(is("server", mine) && is("identity", "") && is("pin_name", "Rafa") && is("pin", "222222") && is("consent18", "1"));
        for (int i = 0; i < 10; i++)
            if (!s_saved(keys[i], kept[i], sizeof kept[i])) kept[i][0] = 0;
        for (int i = 0; i < 4; i++) {
            snprintf(key, sizeof key, "acct.%.16s.%s", kept[9], fields[i]);
            if (!s_saved(key, slot[i], sizeof slot[i])) slot[i][0] = 0;
        }
        assert(strlen(kept[9]) == 16 && !strcmp(slot[0], mine) && !strcmp(slot[2], "222222"));   // one account, and it is that server's
        assert(fake_ui_close() == 1);
        SeatApiStatus st;
        printf("%s: stood in\n", role);
        WAIT(40000, seatapi_status(mine, &st).status == 200);
        fake_ui_reset(MKW_UI_HOST_GAME, argv[1]);   // the next start, in the game
        for (int i = 0; i < 10; i++) fake_ui_setting(keys[i], kept[i]);
        for (int i = 0; i < 4; i++) snprintf(key, sizeof key, "acct.%.16s.%s", kept[9], fields[i]), fake_ui_setting(key, slot[i]);
        assert(mkwmp_ui_start(fake_ui_api(), "2.1.0") && !net_missing());
        WAIT(20000, net_server_own(mine) == 1);
        assert(uses("server", mine) && uses("pin", "222222") && is("server", mine) && !TOLD("doesn't answer"));
        assert(go_online() && !g_cfg.infinity && !strcmp(g_cfg.name, "Rafa") && !strcmp(g_cfg.server, mine) && seat().state == SEAT_SEATED);
        printf("%s: the next start is on the player's own server again, seated\n", role);
    } else if (ROLE("called")) {
        WAIT(30000, is("server", server) && is("identity", identity) && is("server_typed", ""));
        assert(!TOLD("isn't in the server list") && still_kept());
        assert(go_online() && !strcmp(g_cfg.server, server) && seat().state == SEAT_SEATED);
        printf("%s: on the listed official server, seated\n", role);
    } else if (ROLE("unsure")) {
        WAIT(20000, TOLD("the server to join is " OLD ", which isn't in the server list."));
        plat_sleep_ms(2000);
        assert(is("server", "http://mkwmp.localhost:9") && uses("server", "http://mkwmp.localhost:9"));
        printf("%s: stayed\n", role);
    } else if (ROLE("here")) {
        const char *older = getenv("OLDER");
        WAIT(30000, net_official(server) == 1 && net_server_own(older) == 0);
        WAIT(10000, ACCOUNT("section \"Official servers\"") && !strstr(g_text, "srv.used"));
        assert(!can_choose("\"Official\"") && can_choose("\"Far\""));   // the first is the one they play on
        plat_sleep_ms(5000);
        assert(is("server", older) && uses("server", older) && net_same_server(older, server) && !net_choosing());
        assert(!TOLD("Your server has changed") && !TOLD("isn't in the server list") && !TOLD("doesn't answer"));
        printf("%s: is there already\n", role);
    } else if (ROLE("handed")) {   // that server would take this PIN, were it sent
        OwnAccount a;
        WAIT(20000, is("pin", "") && is("pin_name", "") && net_server_own(server) == 1);
        assert(is("server", server) && !own_read(server, &a) && own_read(OLD, &a) && !strcmp(a.pin, "222222") && still_kept());
        s_set("server", NULL);   // the game went online before there was a server; then one is chosen, and it isn't the PIN's
        memset(&g_cfg, 0, sizeof g_cfg);
        snprintf(g_cfg.name, sizeof g_cfg.name, "Rafa"), snprintf(g_cfg.pin, sizeof g_cfg.pin, "222222");
        g_cfg.setting_get = s_get, g_cfg.setting_set = s_set;
        mkwmp_config_use_direct(g_cfg.name);
        seatd_start(&g_cfg);
        s_set("server", server);
        r = seat();
        assert(r.state == SEAT_REFUSED);
        printf("%s: the PIN of another server is not sent to this one, and stays where it belongs\n", role);
    } else if (ROLE("home") || ROLE("typed")) {
        const char *mine = ROLE("home") ? HOME : OLD;
        WAIT(30000, net_official(server) == 1);
        plat_sleep_ms(15000);
        assert(is("server", mine) && is("server_typed", ROLE("home") ? "" : OLD) && !TOLD("Your server has changed"));
        printf("%s: stayed\n", role);
    } else if (ROLE("renamed") || ROLE("wrote") || ROLE("found") || ROLE("unset")) {
        OwnAccount a;
        if (ROLE("found")) {
            WAIT(30000, net_official(server) == 1);
            assert(is("pin", ""));
            net_choose(server, 0);
        }
        WAIT(40000, uses("server", server) && uses("pin_name", "Rafa") && uses("pin", "222222") && uses("consent18", "1") && uses("identity", ""));
        assert(is("server", ROLE("renamed") ? OLD : server) && !TOLD("doesn't answer"));   // a new name of the same server: nothing to tell
        if (ROLE("unset")) assert(is(KEPT("server"), server) && is(KEPT("name"), "Rafa") && is(KEPT("pin"), "222222") && is(KEPT("consent"), "1"));
        else assert(still_kept() && own_read(OLD, &a) && !strcmp(a.pin, "222222"));
        assert(own_read(server, &a) && !strcmp(a.pin, "222222"));
        assert(!own_read("http://mkwmp.localhost:9", &a) && !a.pin[0]);
        assert(go_online() && !g_cfg.infinity && !strcmp(g_cfg.name, "Rafa") && seat().state == SEAT_SEATED);
        if (!ROLE("unset")) {   // signed out: gone from 2.0.21's slot too, and not signed in again by itself
            own_forget(server);
            assert(!own_read(server, &a) && !own_read(OLD, &a) && is("pin_name", "") && is("pin", "") && uses("pin", ""));
            assert(is(KEPT("name"), "") && is(KEPT("pin"), "") && is(KEPT("server"), "") && is("acct.list", ""));
            own_follow(server, "");
            own_select(server, "");
            assert(is("pin", "") && uses("pin", ""));
            snprintf(a.name, sizeof a.name, "Rafa"), snprintf(a.pin, sizeof a.pin, "222222"), a.consent = 1;
            own_keep(server, &a);   // and again in both
            assert(uses("pin", "222222") && is(KEPT("server"), server) && is(KEPT("name"), "Rafa") && is(KEPT("pin"), "222222"));
        }
        printf("%s: signed in with the account of 2.0.21, seated\n", role);
    } else if (ROLE("own")) {
        assert(go_online() && !g_cfg.infinity && !strcmp(g_cfg.name, "Rafa") && !strcmp(g_cfg.pin, "222222"));
        r = seat();
        assert(r.state == SEAT_SEATED && !strncmp(r.ticket, "mkw1.fake.", 10));
        WAIT(10000, ACCOUNT("button own.out") && strstr(g_text, "\"Rafa\""));
        assert(is("identity", "") && is("pin", "222222"));
        printf("%s: seated with the server's own account\n", role);
    }
    uint64_t from = plat_ms();
    seatd_stop();
    assert(fake_ui_close() == 1);
    net_stop();
    assert(plat_ms() - from < 8000);
    printf("%s: ok\n", role);
    return 0;
}
