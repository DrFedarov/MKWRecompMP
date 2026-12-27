// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Options > Account: see page_account.h. Who plays: the Infinity account, through the SDK's ready-made page
// (infinity-sdk/parts, infinity_page.h) drawn with the runtime's elements, or a gamertag of the server's own on a server
// that keeps its accounts itself. Under it the server: Infinity's list, or an address.
#include "page_account.h"

#include "account_hero.h"
#include "account_text.h"     // mkwmp_account_ready
#include "canvas.h"
#include "discord_avatar.h"
#include "page_online.h"      // mkwmp_online_lines: the seat and the hacks lock
#include "ui.h"

#include "../mkw_plugin.h"
#include "../online/core.h"   // online_core_on_change
#include "../online/net.h"
#include "../online/own.h"
#include "plat.h"
#include "infinity_load.h"
#include "infinity_page.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const struct {
    const char *nav, *play, *setup_card, *setup_card_text, *policy, *no_library;
} kAccountEn = {
    .nav = K("account.nav", "Account"),
    .play = K("account.play", "Go race!"),
    .setup_card = K("account.setup_card", "Set up online play"),
    .policy = K("inf.policy", "Privacy policy"),
    .setup_card_text = K("account.setup_card_text", "Sign in to play online. Offline play works without it."),
    .no_library = K("account.no_library", "A part of the mod is missing (the Infinity library). Install MKWRecompMP again to sign in."),
};
MKWMP_STR_TABLE(kAccount, kAccountEn)
#define kAccount (*kAccount_get_())

static const MkwPluginApi *g_api;   // the game's process: menu_open

#define API_HAS_C(a, f) ((a) && (a)->size >= offsetof(MkwPluginApi, f) + sizeof((a)->f) && (a)->f)

// The clipboard, as page_lobby.c's: the runtime's (MkwUiApi.clipboard_set) when it has one, else the system's, which the
// mod reaches on Windows only.
#ifdef _WIN32
enum { OWN_CLIPBOARD = 1 };
#else
enum { OWN_CLIPBOARD = 0 };
#endif
enum { UI_CLIPBOARD_MAX = 4095 };
static int runtime_clipboard(void) {
    const MkwUiApi *ui = ui_api();
    return ui && MKW_UI_HAS(ui, MkwUiApi, clipboard_set) && ui->clipboard_set;
}
static int ui_can_copy(void) { return OWN_CLIPBOARD || runtime_clipboard(); }
static int ui_clipboard_set(const char *text) {
    const MkwUiApi *ui = ui_api();
    if (runtime_clipboard() && strlen(text) <= UI_CLIPBOARD_MAX && ui->clipboard_set(ui->ctx, text)) return 1;
    return plat_clipboard_set(text);
}

void mkwmp_account_set_api(const MkwPluginApi *api) { g_api = api; }

static void heading(const MkwUiBuilder *b, const char *text) {
    if (MKW_UI_HAS(b, MkwUiBuilder, heading) && b->heading) b->heading(b, text);
    else b->section(b, text);
}
static int name_field(const MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *text, int cap) {
    MkwUiTextRule rule = {.size = sizeof rule, .flags = MKW_INPUT_NAME, .min_chars = 3, .max_chars = SEATAPI_NAME_MAX};
    if (MKW_UI_HAS(b, MkwUiBuilder, row_text2) && b->row_text2) return b->row_text2(b, id, label, hint, text, cap, &rule);
    return b->row_text(b, id, label, hint, text, cap, rule.flags);
}
static int pin_field(const MkwUiBuilder *b, const char *id, const char *label, char *text, int cap) {
    MkwUiTextRule rule = {.size = sizeof rule, .flags = MKW_INPUT_DIGITS | MKW_INPUT_PASSWORD, .min_chars = 6, .max_chars = 6};
    if (MKW_UI_HAS(b, MkwUiBuilder, row_text2) && b->row_text2) return b->row_text2(b, id, label, NULL, text, cap, &rule);
    return b->row_text(b, id, label, NULL, text, cap, rule.flags);
}

// ---- the SDK's account page from the runtime's builder (user is the builder)
#define B ((const MkwUiBuilder *)user)
static int g_opened, g_headed;   // the build's b->opened; the build has its hero (UI thread)

static void p_heading(void *user, const char *text) {
    if (g_headed++) heading(B, text);   // under the hero: the code to type
    else mkwmp_account_hero(B, &(AccountHero){.welcome = 1, .title = text, .tone = MKW_UI_TONE_INFO}, g_opened);
}
static uint32_t tone_of(uint32_t t) {
    static const uint32_t tones[] = {MKW_UI_TONE_NORMAL, MKW_UI_TONE_DIM, MKW_UI_TONE_OK, MKW_UI_TONE_WARN, MKW_UI_TONE_ERROR};
    return t < sizeof tones / sizeof tones[0] ? tones[t] : MKW_UI_TONE_NORMAL;
}
static void p_text(void *user, uint32_t tone, const char *text) { B->text(B, tone_of(tone), text); }
static void p_busy(void *user, const char *text) { B->busy(B, text); }
static int p_button(void *user, const char *id, const char *label, uint32_t style, uint32_t enabled) {
    if (!enabled) B->disabled(B, 1);
    const int hit = B->button(B, id, label, style == INFINITY_BUTTON_MAIN ? MKW_UI_BUTTON_PRIMARY
                                            : style == INFINITY_BUTTON_DANGER ? MKW_UI_BUTTON_DANGER : MKW_UI_BUTTON_NORMAL);
    if (!enabled) B->disabled(B, 0);
    return hit && enabled;
}
static void p_field(void *user, const char *id, const char *label, const char *hint, char *text, uint32_t cap) {
    name_field(B, id, label, hint, text, (int)cap);
}
static int p_ask(void *user, const char *id, const char *question, const char *yes, uint32_t style) {
    const char *answers[1] = {yes};
    const int r = B->ask(B, id, question, NULL, answers, 1, style == INFINITY_BUTTON_DANGER ? MKW_UI_BUTTON_DANGER : MKW_UI_BUTTON_NORMAL);
    return r > 0 ? 1 : r;
}
static void p_player(void *user, const char *name, const char *avatar_url, uint32_t tone, const char *state) {
    g_headed++;
    mkwmp_account_hero(B, &(AccountHero){.avatar = discord_avatar_texture(avatar_url), .title = name,
                                         .subtitle = state[0] ? state : "Infinity", .tone = tone_of(tone)}, g_opened);
}
static int p_open_url(void *user, const char *url) {
    (void)user;
    return ui_open_url(url);
}
static void p_play(void *user) {   // the game: the menu closes, the player picks Online Play in the game's own menu
    (void)user;
    if (API_HAS_C(g_api, menu_open)) g_api->menu_open(0);
}
static const char *p_translate(void *user, const char *key, const char *english) {
    (void)user;
    return !strcmp(key, "infinity.play") ? kAccount.play : mkwmp_str_tr(key, english);
}
// The QR code of the sign-in page (for a phone): dark modules on white with a 4-module quiet zone, on a canvas. The
// modules are copied for the canvas's draw (UI thread); each row's runs of dark modules are one rectangle.
enum { QR_MAX = 177, QR_QUADS = 12000, QR_SIDE = 260 };
static uint8_t g_qr[QR_MAX * QR_MAX];
static int g_qr_size;
static void draw_qr(const MkwUiCanvas *c, void *user) {
    (void)user;
    static MkwDrawVert vtx[QR_QUADS * 4];
    static uint16_t idx[QR_QUADS * 6];
    static MkwDrawCmd cmd[4];
    CanvasBatch b = {vtx, idx, cmd, QR_QUADS, 0, 0};
    const int n = g_qr_size;
    const float W = c->width, H = c->height, side = W < H ? W : H, clip[4] = {0, 0, W, H};
    if (n <= 0 || side <= 0) return;
    const uint32_t white = canvas_white();
    const float m = side / (float)(n + 8), x0 = (W - side) / 2 + 4 * m, y0 = (H - side) / 2 + 4 * m;
    canvas_quad(&b, white, (W - side) / 2, (H - side) / 2, (W + side) / 2, (H + side) / 2, 0, 0, 1, 1,
                CANVAS_RGBA(255, 255, 255, 255), clip);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n;) {
            if (!g_qr[y * n + x]) {
                x++;
                continue;
            }
            int e = x;
            while (e < n && g_qr[y * n + e]) e++;
            canvas_quad(&b, white, x0 + (float)x * m, y0 + (float)y * m, x0 + (float)e * m, y0 + (float)(y + 1) * m, 0, 0, 1,
                        1, CANVAS_RGBA(0, 0, 0, 255), clip);
            x = e;
        }
    canvas_flush(c, &b);
}
static void p_qr(void *user, const uint8_t *squares, uint32_t size) {
    if (!squares || !size || size > QR_MAX) return;
    memcpy(g_qr, squares, (size_t)size * size);
    g_qr_size = (int)size;
    B->canvas(B, "acc.qr", QR_SIDE, QR_SIDE, draw_qr, NULL);
}
#undef B

static void say_note(const MkwUiBuilder *b) {
    char note[640];
    int failed = 0;
    if (net_note(note, sizeof note, &failed)) b->text(b, failed ? MKW_UI_TONE_ERROR : MKW_UI_TONE_NORMAL, note);
}

static void infinity_part(const MkwUiBuilder *b) {
    static int loaded;   // infinity_load.h's table is each source file's own
    Infinity *inf = net_hold();
    if (inf && !loaded && !(loaded = infinity_load(net_library(), plat_dl_sym))) {
        net_release();
        inf = NULL;
    }
    if (!inf) {
        if (net_missing()) b->text(b, MKW_UI_TONE_WARN, kAccount.no_library);
        else b->busy(b, TR("inf.loading", "Connecting to Infinity..."));
        return;
    }
    InfinityPageUi ui = {
        .size = sizeof ui, .opened = (uint32_t)b->opened, .user = (void *)b,
        .heading = p_heading, .text = p_text, .busy = p_busy, .button = p_button, .field = p_field, .ask = p_ask,
        .player = p_player, .qr = p_qr, .open_url = p_open_url, .translate = p_translate,
        .play = b->host == MKW_UI_HOST_GAME && API_HAS_C(g_api, menu_open) ? p_play : NULL,   // the start screen has its own Play
    };
    infinity_page(inf, &ui);
    InfinityAccount a = {.size = sizeof a};
    const int held = infinity_account(inf, &a) == INFINITY_OK && a.state == INFINITY_ACCOUNT_HELD;
    net_release();
    if (held) b->text(b, MKW_UI_TONE_NORMAL, TR("inf.held", "If this should be over by now, sign out and sign in again."));
}

// ---- a server with accounts of its own
static char g_own_server[256];   // the one the page and the drawer are about (UI thread)
static const char kPolicyDoc[] = "acc-policy";
static int has_documents(const MkwUiBuilder *b) {
    const MkwUiApi *ui = ui_api();
    return ui && MKW_UI_HAS(ui, MkwUiApi, document_set) && ui->document_set && MKW_UI_HAS(b, MkwUiBuilder, document) && b->document;
}
static void policy_text(const MkwUiBuilder *b, const OwnView *v) {
    static uint32_t shown;
    static const MkwUiApi *in;   // the table the document was given to
    const MkwUiApi *ui = ui_api();
    if (!v->policy) {
        b->busy(b, TR("inf.policy_loading", "Reading the privacy policy..."));
        return;
    }
    if (!has_documents(b)) {
        b->text(b, MKW_UI_TONE_DIM, v->policy);
        return;
    }
    if ((in != ui || shown != v->policy_rev) && ui->document_set(ui->ctx, kPolicyDoc, v->policy, strlen(v->policy)))
        shown = v->policy_rev, in = ui;
    if (in == ui && shown == v->policy_rev) b->document(b, kPolicyDoc);
}
// The drawer beside the page, where the runtime has documents
static void build_policy(const MkwUiBuilder *b, void *user) {
    (void)user;
    OwnView v;
    if (!ui_builder_ok(b)) return;
    own_view(g_own_server, &v);
    policy_text(b, &v);
}

static int g_policy_page;   // the drawer page is registered
static void own_part(const MkwUiBuilder *b, const char *server) {
    static char name[SEATAPI_NAME_MAX + 1], pin[SEATAPI_PIN_LEN + 1];
    static int asking;   // 1: sign out, 2: delete
    OwnAccount a;
    OwnView v;
    char line[160], host[256];
    own_read(server, &a);
    own_view(server, &v);
    mkwmp_server_host(server, host, sizeof host);
    if (b->opened || strcmp(g_own_server, server)) {   // what was typed for one server never goes to another
        name[0] = 0, asking = 0;
        memset(pin, 0, sizeof pin);
        snprintf(g_own_server, sizeof g_own_server, "%s", server);
    }
    if (!a.name[0] || !a.pin[0]) {
        heading(b, TR("inf.danger", "Your gamertag on this server"));
        b->text(b, MKW_UI_TONE_NORMAL, TR("own.about", "This server has accounts of its own. Don't use your Infinity PIN here."));
        say_note(b);
        name_field(b, "own.name", TR("inf.gamertag", "Gamertag"), TR("inf.e.name", "3 to 16 letters, digits, _ or -."), name, (int)sizeof name);
        pin_field(b, "own.pin", TR("inf.pin", "PIN"), pin, (int)sizeof pin);
        if (v.busy) {
            b->busy(b, TR("inf.asking", "Asking the server..."));
            return;
        }
        const int in = b->button(b, "own.in", TR("inf.sign_in", "Sign in"), MKW_UI_BUTTON_PRIMARY);
        const int make = b->button(b, "own.new", TR("inf.new_gamertag", "Make a new gamertag"), MKW_UI_BUTTON_NORMAL);
        if (in || make) {
            own_sign_in(server, name, pin, make);
            memset(pin, 0, sizeof pin);
        }
        return;
    }
    mkwmp_account_hero(b, &(AccountHero){.title = a.name, .subtitle = host, .tone = a.consent ? MKW_UI_TONE_OK : MKW_UI_TONE_WARN}, g_opened);
    say_note(b);
    if (v.new_pin[0]) {
        b->section(b, TR("inf.your_pin", "Your PIN"));
        heading(b, v.new_pin);
        b->text(b, MKW_UI_TONE_WARN, TR("inf.keep_pin", "Keep it: it signs you in on another PC."));
        if (ui_can_copy() && b->button(b, "own.copy", TR("inf.copy_pin", "Copy PIN"), MKW_UI_BUTTON_NORMAL)) ui_clipboard_set(v.new_pin);
        if (b->button(b, "own.seen", TR("inf.got_it", "Got it"), MKW_UI_BUTTON_NORMAL)) own_pin_seen();
    }
    if (!a.consent) {
        b->text(b, MKW_UI_TONE_WARN, TR("inf.privacy_why", "Accept the privacy policy to play online."));
        if (v.policy && !v.policy[0]) ;   // it has none
        else if (!g_policy_page || !has_documents(b)) policy_text(b, &v);
        else if (b->button(b, "own.policy", TR("inf.read_privacy", "Read the privacy policy"), MKW_UI_BUTTON_NORMAL)) ui_open("account-policy");
        if (v.busy) b->busy(b, TR("inf.asking", "Asking the server..."));
        else if (v.policy && b->button(b, "own.accept", TR("inf.consent_switch", "I'm 18 or older and I accept the privacy policy"), MKW_UI_BUTTON_PRIMARY))
            own_accept(server);
    }
    if (b->button(b, "own.out", TR("inf.sign_out", "Sign out"), MKW_UI_BUTTON_NORMAL)) asking = 1;
    if (b->button(b, "own.delete", TR("inf.delete", "Delete my gamertag"), MKW_UI_BUTTON_DANGER) && !v.busy) asking = 2;
    if (asking) {
        const char *yes[1] = {asking == 1 ? TR("inf.sign_out", "Sign out") : TR("inf.delete_yes", "Delete")};
        if (asking == 1) snprintf(line, sizeof line, "%s", TR("inf.sign_out_q", "Sign out on this PC?"));
        else snprintf(line, sizeof line, TR("inf.delete_q", "Delete %s?"), a.name);
        const int r = b->ask(b, asking == 1 ? "own.out_ask" : "own.delete_ask", line,
                             asking == 1 ? TR("inf.sign_out_text", "Your gamertag stays on the server. Sign in again with its PIN.")
                                         : TR("inf.delete_text", "Anyone can take this gamertag afterwards. This can't be undone."),
                             yes, 1, MKW_UI_BUTTON_DANGER);
        const int what = asking;
        if (r) asking = 0;
        if (r == 1 && what == 1) own_forget(server), online_core_reload();
        else if (r == 1) own_delete(server);
    }
    memset(&a, 0, sizeof a);
}

// ---- the server
static void server_part(const MkwUiBuilder *b, const char *server, int own) {
    static NetServer list[NET_SERVERS];
    static char typed[256];
    int failed = 0, n = net_servers(list, NET_SERVERS, &failed), any = 0, known = 0;
    char host[256], listed[256], stands[640];
    const char *const choose[1] = {TR("account.choose", "Choose")};
    const int stands_in = net_stand_in(stands, sizeof stands);   // the one in use can be chosen then: it is not the player's yet
    if (net_older_name(server, listed, sizeof listed)) server = listed;   // the official server, by the name it has now
    for (int i = 0; i < n; i++) known |= !strcmp(list[i].address, server);
    if (stands_in) b->text(b, MKW_UI_TONE_WARN, stands);
    const char *none = server[0] ? NULL : net_no_server();
    if (none) {
        b->text(b, MKW_UI_TONE_WARN, none);
    } else if (n < 0 || failed || net_missing()) {
        if (failed || net_missing()) b->text(b, MKW_UI_TONE_DIM, TR("inf.list_failed", "The server list can't be read right now."));
        else b->busy(b, TR("inf.looking", "Looking for servers..."));
    }
    if (!own) say_note(b);   // else it is said with the account
    if (!known && server[0]) {   // the one in use, when the list has it not
        mkwmp_server_host(server, host, sizeof host);
        b->card(b, "srv.used", host, TR("account.server_used", "The server you play on"), NULL, MKW_UI_TONE_OK);
    }
    for (int i = 0; i < n; i++) {   // the official ones come first
        if (!i || list[i].official != list[i - 1].official) {
            if (any++) b->list_end(b);
            b->section(b, list[i].official ? TR("inf.official_servers", "Official servers") : TR("inf.community_servers", "Community servers"));
            b->list_begin(b, list[i].official ? "srv.official" : "srv.community", "");
        }
        char id[24], detail[96], ms[24] = "";
        uint32_t h = 2166136261u;
        for (const char *p = list[i].address; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
        snprintf(id, sizeof id, "srv.%08x", (unsigned)h);
        if (list[i].ms >= 0) snprintf(ms, sizeof ms, "  %d ms", list[i].ms);
        snprintf(detail, sizeof detail, "%u/%u%s", (unsigned)list[i].players, (unsigned)list[i].max_players, ms);
        const int used = !strcmp(list[i].address, server);
        int got;
        if (MKW_UI_HAS(b, MkwUiBuilder, list_item2) && b->list_item2) {
            MkwUiListItem it = {.size = sizeof it, .id = id, .title = list[i].name, .subtitle = used ? TR("account.server_used", "The server you play on") : list[i].region,
                                .detail = detail, .icon = ui_icon("globe"), .tone = used ? MKW_UI_TONE_OK : MKW_UI_TONE_DIM,
                                .actions = used && !stands_in ? NULL : choose, .n_actions = !used || stands_in};
            got = b->list_item2(b, &it);
        } else {
            got = b->list_item(b, id, list[i].name, detail, NULL, 0, used && !stands_in ? NULL : choose, !used || stands_in);
        }
        if (got && (!used || stands_in)) net_choose(list[i].address, 0);
    }
    if (any) b->list_end(b);
    b->section(b, TR("inf.advanced", "Advanced"));
    if (b->row_text(b, "srv.address", TR("own.address", "Another server's address"), "https://...", typed, (int)sizeof typed, 0) |
        ui_paste(b, "srv.paste", typed, (int)sizeof typed))
        ui_invalidate();
    if (net_choosing()) b->busy(b, TR("inf.asking", "Asking the server..."));
    else if (typed[0] && b->button(b, "srv.use", TR("own.use", "Use this server"), MKW_UI_BUTTON_NORMAL)) net_choose(typed, 1);
}

static void seat_part(const MkwUiBuilder *b) {
    char hacks[400], title[120], text[300];
    const int game = b->host == MKW_UI_HOST_GAME;
    int tone = mkwmp_online_lines(game, hacks, sizeof hacks, title, sizeof title, text, sizeof text);
    if (hacks[0]) b->card(b, "acc.hacks", TR("online.hacks", "Online play is off"), hacks, NULL, MKW_UI_TONE_ERROR);
    if (!game || !mkwmp_account_ready()) return;   // the start screen has no seat
    // seated: "In a room with 6 players. 200 seats on this server."; else the state ("In line: place 3", "No seat yet")
    const char *line = tone == MKW_UI_TONE_OK ? text : title;
    if (tone == MKW_UI_TONE_NORMAL) tone = MKW_UI_TONE_DIM;
    b->list_begin(b, "acc.status", "");
    if (MKW_UI_HAS(b, MkwUiBuilder, list_item2) && b->list_item2)
        b->list_item2(b, &(MkwUiListItem){.size = sizeof(MkwUiListItem), .id = "acc.seat", .title = TR("account.seat", "Seat"),
                                          .subtitle = line, .icon = ui_icon("signal"), .tone = (uint32_t)tone});
    else b->list_item(b, "acc.seat", TR("account.seat", "Seat"), line, NULL, 0, NULL, 0);
    b->list_end(b);
}

static void build_account(const MkwUiBuilder *b, void *user) {
    (void)user;
    if (!ui_builder_ok(b)) return;
    OnlineSnapshot s;
    online_core_snapshot(&s);
    g_opened = b->opened, g_headed = 0;
    if (b->opened) net_note_set(NULL, 0);
    net_look();   // the list is read while the page shows it
    if (!s.account_read) {
        b->busy(b, TR("about.reading", "Reading..."));
        return;
    }
    // Whose accounts does the server take? It said so itself, else what the settings know of it.
    const int kind = net_server_own(s.server), own = !s.server[0] ? 0 : kind < 0 ? !s.infinity : kind;
    if (own) own_part(b, s.server);
    else infinity_part(b);
    if (mkwmp_setup_locked(b)) b->text(b, MKW_UI_TONE_WARN, mkwmp_setup_locked_text());
    seat_part(b);
    server_part(b, s.server, own);
    b->section(b, TR("inf.privacy", "Privacy"));
    b->text(b, MKW_UI_TONE_DIM, TR("privacy.p1", "MKWRecompMP's online play, friends and voice chat are for adults: you must be 18 or older."));
    if (own)
        b->text(b, MKW_UI_TONE_DIM, TR("privacy.p2", "The server keeps your gamertag, a hash of your PIN, your friends and any report you file. "
                                                     "Unused gamertags are deleted after a month; you can delete yours any time (Options > Account)."));
    b->text(b, MKW_UI_TONE_DIM, TR("privacy.p3", "Voice chat works only in private rooms, relayed live to the players in your room; a camera "
                                                 "you turn on is shown only to mutual friends there. Neither is ever recorded."));
    b->text(b, MKW_UI_TONE_DIM, TR("privacy.p4", "The mod keeps no history of your races on this device: who is in your lobby is known only while you "
                                                 "play."));
}

// ---- the start screen's welcome step and the home card, while the player is not set up (mkwmp_account_ready). Both
// open "options", which opens on Account (pages.c's start_entry).
static PlatLock g_setup_lock = PLAT_LOCK_INIT;
static int g_setup_last = -1;   // what the step and the card were last set to; -1: not yet
static int g_setup_order;

void mkwmp_account_setup_refresh(void) {
    const MkwUiApi *ui = ui_api();
    if (!ui || !net_player_known()) return;   // the library tells in a moment: no welcome to a player who is signed in
    const int ready = mkwmp_account_ready();
    plat_lock(&g_setup_lock);
    if (g_setup_last != ready) {
        g_setup_last = ready;
        if (MKW_UI_HAS(ui, MkwUiApi, welcome) && ui->welcome) {
            MkwUiWelcome w = {.size = sizeof w, .flags = ready ? MKW_UI_WELCOME_DONE : 0, .id = "online", .page = "options",
                              .order = 10};
            ui->welcome(ui->ctx, &w);
        }
        ui_home((MkwUiHomeItem){.kind = MKW_UI_HOME_CARD, .id = "online-setup", UI_TITLE(kAccountEn.setup_card),
                                UI_SUBTITLE(kAccountEn.setup_card_text), .icon = ui_icon("globe"), .order = g_setup_order,
                                .flags = ready ? MKW_UI_HIDDEN : 0, .tone = MKW_UI_TONE_WARN, .page = "options"});
        ui_invalidate();
    }
    plat_unlock(&g_setup_lock);
}

int mkwmp_account_register(int order, int home_order) {
    g_policy_page = ui_page((MkwUiPage){.layout = MKW_UI_LAYOUT_CONTENT, .id = "account-policy", UI_TITLE(kAccountEn.policy),
                                        .build = build_policy, .present = MKW_UI_PRESENT_DRAWER, .icon = ui_icon("user")});
    const int ok = ui_nav((MkwUiNavItem){.page = "options", .id = "account", UI_LABEL(kAccountEn.nav), .icon = ui_icon("user"),
                                         .order = order, .build = build_account});
    plat_lock(&g_setup_lock);
    g_setup_last = -1;   // the runtime dropped what was registered before
    g_setup_order = home_order;
    plat_unlock(&g_setup_lock);
    online_core_on_change(mkwmp_account_setup_refresh);
    mkwmp_account_setup_refresh();
    return ok;
}
