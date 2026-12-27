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
#undef NDEBUG
#include "fake_ui.h"

#include "../src/config.h"
#include "../src/natcheck.h"
#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/online/friendsvc.h"
#include "../src/online/net.h"
#include "../src/seat.h"
#include "../src/seatd.h"
#include "../src/ui/ui.h"
#include "infinity_load.h"
#include "plat.h"
#include "seatapi.h"

#include <assert.h>
#include <stdio.h>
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
static int s_get(const char *key, char *out, size_t cap) { return fake_ui_api()->setting_get(fake_ui_api()->ctx, key, out, cap); }
static int s_set(const char *key, const char *value) { return fake_ui_api()->setting_set(fake_ui_api()->ctx, key, value); }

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
    } else if (!ROLE("guest") && !ROLE("fresh") && !ROLE("wary") && !ROLE("stale") && !ROLE("sent")) {   // what 2.0.21 leaves
        fake_ui_setting("server", server);
        fake_ui_setting("identity", identity);
        fake_ui_setting("identity_name", "Infinity");
        fake_ui_setting("pin_name", ROLE("nobody") ? "" : "Old");
        fake_ui_setting("pin", ROLE("nobody") ? "" : "d.01234567.0123456789abcdef0123456789abcdef");
        fake_ui_setting("consent18", "1");
        fake_ui_setting("pin_discord", "1");
    }
    assert(mkwmp_ui_start(fake_ui_api(), "2.1.0") && !net_missing());
    SeatReply r;

    if (ROLE("host") || ROLE("refused") || ROLE("leaves") || ROLE("other") || ROLE("away")) {
        const char *me = ROLE("host") || ROLE("away") ? "Ann" : ROLE("refused") ? "Bob" : "Dan";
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
