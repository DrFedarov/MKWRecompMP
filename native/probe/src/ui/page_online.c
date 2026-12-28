// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The seat, the hacks and the player's Online Play: see page_online.h. A build copies this file's own seat state and
// formats text. Nothing is asked of a server here.
#include "page_online.h"

#include "ui.h"

#include "../online/core.h"
#include "../online/net.h"
#include "../online/own.h"
#include "account_text.h"   // mkwmp_account_ready
#include "discord_link.h"
#include "page_about.h"       // UPDATE_REQUIRED: the page "update-required"
#include "page_community.h"
#include "plat.h"

#include <stdio.h>
#include <string.h>

// English, one table for the page (the menu language comes from strings.h).
static const struct {
    const char *seat_none, *seat_none_game, *seat_idle, *seated, *seated_text,
        *seated_room, *queued, *queued_text, *refused, *unavailable, *unavailable_text, *hacks, *toast_queue, *toast_queue_text,
        *toast_seated, *toast_seated_text, *toast_offline;
    const char *refusal[6];   // DISCORD_REQUIRED: mkwmp_discord_link_text (page_community.c)
    const char *signed_out, *infinity_no;
} kOnlineEn = {
    .seat_none = K("online.seat_none", "No seat yet"),
    .seat_none_game = K("online.seat_none_game", "A seat is taken when you choose Online Play."),
    .seat_idle = K("online.seat_idle", "Your seat was given back when you left Online Play."),
    .seated = K("online.seated", "You have a seat"),
    .seated_text = K("online.seated_text", "%d seats on this server."),
    .seated_room = K("online.seated_room", "In a room with %d players. %d seats on this server."),
    .queued = K("online.queued", "In line: place %d"),
    .queued_text = K("online.queued_text", "All %d seats are taken. You get one as soon as it is free."),
    .refused = K("online.refused", "The server refused the seat"),
    .unavailable = K("online.unavailable", "The server cannot be reached"),
    .unavailable_text = K("online.unavailable_text", "You play offline until it answers again."),
    .hacks = K("online.hacks", "Online play is off"),
    .toast_queue = K("online.toast_queue", "In line for a seat"),
    .toast_queue_text = K("online.toast_queue_text", "You are #%d in line (%d seats)."),
    .toast_seated = K("online.toast_seated", "Connected"),
    .toast_seated_text = K("online.toast_seated_text", "You have a seat on the server."),
    .toast_offline = K("online.toast_offline", "Server not reachable"),
    .refusal = {K("online.refusal.0", "Wrong PIN for this gamertag. Check it in Mods > MKWRecompMP > Options > Account."),
                K("online.refusal.1", "This gamertag is not registered on this server. Register it in Mods > MKWRecompMP > Options > Account."),
                K("online.refusal.2", "This gamertag is already online from somewhere else."),
                K("online.refusal.3", "Your gamertag expired and someone else registered it. Pick another in Mods > MKWRecompMP > Options > Account."),
                K("online.refusal.4", "Accept the server's privacy policy first (Mods > MKWRecompMP > Options > Account)."),
                K("online.refusal.5", "This server does not let this gamertag or this connection in (banned).")},
    .signed_out = K("online.signed_out", "Sign in to play online (Mods > MKWRecompMP > Options > Account)."),
    .infinity_no = K("online.infinity_no", "Infinity doesn't let you play on this server."),
};
MKWMP_STR_TABLE(kOnline, kOnlineEn)
#define kOnline (*kOnline_get_())

enum { SEAT_STALE_MS = 45000 };   // the heartbeat is every 15 s: a seat not heard of for this long was given back

static PlatLock g_lock = PLAT_LOCK_INIT;
static struct {
    SeatdSeat seat;
    uint64_t at;         // when it was told
    char hacks[400];
} S;

static const char *refusal_text(const SeatdSeat *s) {
    static const char *const kCodes[6] = {"PIN_WRONG", "PROFILE_NOT_FOUND", "NAME_TAKEN", "NAME_REGISTERED", "PRIVACY_REQUIRED", "BANNED"};
    for (int i = 0; i < 6; i++)
        if (!strcmp(s->code, kCodes[i])) return kOnline.refusal[i];
    if (!strcmp(s->code, "DISCORD_REQUIRED")) return mkwmp_discord_link_text();
    if (!strcmp(s->code, "SIGNED_OUT")) return kOnline.signed_out;
    if (!strcmp(s->code, "ACCOUNT_CHANGED")) return mkwmp_setup_locked_text();
    if (!strcmp(s->code, "UPDATE_REQUIRED")) return mkwmp_about_need_text();
    if (!strcmp(s->code, "INFINITY_REFUSED") && !s->message[0]) return kOnline.infinity_no;
    return s->message[0] ? s->message : s->code;
}

static const char *unavailable_text(const SeatdSeat *s) {   // the server's, or that there is none (seatd.c)
    const char *why = strcmp(s->code, "NO_SERVER") ? NULL : net_no_server();
    return why ? why : kOnline.unavailable_text;
}

static void job_policy_changed(void *arg) {
    (void)arg;
    char server[256];
    if (!online_core_server(server, sizeof server)) return;
    own_policy_changed(server);
    online_core_reload();
}

void mkwmp_online_seat(const SeatdSeat *seat) {
    SeatdSeat now = {0}, was;
    if (seat) now = *seat;
    plat_lock(&g_lock);
    was = S.seat;
    S.seat = now, S.at = plat_ms();
    plat_unlock(&g_lock);
    int moved = was.state != now.state;
    char text[240];
    switch (now.state) {
    case SEATD_SEAT_QUEUED:   // one toast, replaced in place as the line moves
        if (moved || was.position != now.position) {
            snprintf(text, sizeof text, kOnline.toast_queue_text, now.position, now.total);
            ui_toast(MKW_UI_TONE_INFO, "seat", kOnline.toast_queue, text);
        }
        break;
    case SEATD_SEAT_SEATED:
        if (moved) ui_toast(MKW_UI_TONE_OK, "seat", kOnline.toast_seated, kOnline.toast_seated_text);
        break;
    case SEATD_SEAT_REFUSED:
        if (moved || strcmp(was.code, now.code)) ui_toast(MKW_UI_TONE_ERROR, "seat", kOnline.refused, refusal_text(&now));
        if (!strcmp(now.code, "PRIVACY_REQUIRED")) online_core_post(job_policy_changed, NULL);   // the pages ask for it again
        if (!strcmp(now.code, "DISCORD_REQUIRED")) mkwmp_discord_required();         // the page "discord-link"
        if (!strcmp(now.code, "UPDATE_REQUIRED")) mkwmp_about_update_required();     // the page "update-required"
        break;
    case SEATD_SEAT_UNAVAILABLE:
        if (moved) ui_toast(MKW_UI_TONE_WARN, "seat", kOnline.toast_offline, unavailable_text(&now));
        break;
    default: break;
    }
    if (moved || was.position != now.position || was.room_players != now.room_players) ui_invalidate();
}

void mkwmp_online_hacks(const char *text) {
    plat_lock(&g_lock);
    int moved = strcmp(S.hacks, text ? text : "") != 0;
    snprintf(S.hacks, sizeof S.hacks, "%s", text ? text : "");
    plat_unlock(&g_lock);
    if (moved) ui_invalidate();
}

// The seat's line: title, text and tone.
static int seat_line(const SeatdSeat *seat, uint64_t at, char *title, size_t tcap, char *text, size_t xcap) {
    int state = seat->state;
    int stale = (state == SEATD_SEAT_SEATED || state == SEATD_SEAT_QUEUED) && plat_ms() - at > SEAT_STALE_MS;
    switch (stale ? -1 : state) {
    case SEATD_SEAT_SEATED:
        snprintf(title, tcap, "%s", kOnline.seated);
        if (seat->room_players > 0) snprintf(text, xcap, kOnline.seated_room, seat->room_players, seat->total);
        else snprintf(text, xcap, kOnline.seated_text, seat->total);
        return MKW_UI_TONE_OK;
    case SEATD_SEAT_QUEUED:
        snprintf(title, tcap, kOnline.queued, seat->position);
        snprintf(text, xcap, kOnline.queued_text, seat->total);
        return MKW_UI_TONE_INFO;
    case SEATD_SEAT_REFUSED:
        snprintf(title, tcap, "%s", kOnline.refused);
        snprintf(text, xcap, "%s", refusal_text(seat));
        return MKW_UI_TONE_ERROR;
    case SEATD_SEAT_UNAVAILABLE:
        snprintf(title, tcap, "%s", kOnline.unavailable);
        snprintf(text, xcap, "%s", unavailable_text(seat));
        return MKW_UI_TONE_WARN;
    default:
        snprintf(title, tcap, "%s", kOnline.seat_none);
        snprintf(text, xcap, "%s", stale ? kOnline.seat_idle : kOnline.seat_none_game);
        return MKW_UI_TONE_NORMAL;
    }
}

void mkwmp_online_cards(const MkwUiBuilder *b) {
    SeatdSeat seat;
    uint64_t at;
    char hacks[sizeof S.hacks], title[120], text[300];
    plat_lock_shared(&g_lock);
    seat = S.seat, at = S.at;
    memcpy(hacks, S.hacks, sizeof hacks);
    plat_unlock_shared(&g_lock);
    const MkwUiIcon shield = ui_icon("shield"), signal = ui_icon("signal");
    if (hacks[0]) b->card(b, "on.hacks", kOnline.hacks, hacks, &shield, MKW_UI_TONE_ERROR);
    if (b->host != MKW_UI_HOST_GAME || !mkwmp_account_ready()) return;
    const int tone = seat_line(&seat, at, title, sizeof title, text, sizeof text);
    b->card(b, "on.seat", title, text, &signal, (uint32_t)tone);
}

// ---- the player's Online Play in the game
void mkwmp_online_play_clicked(int online, const char *name) {
    if (!mkwmp_ui_running()) return;
    if (online) {
        online_core_mark_online();   // the game signed in with this setup: fixed for this run
        char title[200];
        snprintf(title, sizeof title, TR("online.playing_as", "Playing as %s on %s"), name && name[0] ? name : "?", "Infinity");
        ui_toast(MKW_UI_TONE_INFO, "playing-as", title, "");
        return;
    }
    char server[256];
    const char *why = online_core_server(server, sizeof server) ? NULL : net_no_server();
    if (why) {   // nothing for the player to set up: the mod looks for a server
        ui_toast(MKW_UI_TONE_WARN, "setup-needed", kOnline.toast_offline, why);
        return;
    }
    if (mkwmp_account_ready()) return;   // set up, but the server or the session did not answer: their notices say why
    ui_toast(MKW_UI_TONE_WARN, "setup-needed", TR("online.setup_first", "Set up online play first"),
             TR("online.setup_first_text", "Choose your server and your account here, then pick Online Play again."));
    ui_open("online");   // the overlay opens on the tab Online (ui/pages.c), whose first entry is Account
}
