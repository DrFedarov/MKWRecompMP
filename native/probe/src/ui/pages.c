// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// What the mod registers with the runtime (ui.h's helpers over mkw_ui.h), in both hosts:
//   - the page "options": the runtime opens it from Mods > MKWMP > Options. [sidebar | content], one entry per
//     subject;
//   - the page "online" and the in-game overlay's tab "Online" that shows it: everything "options" has, and what is only
//     there while playing (Friends, Current Lobby). Account is the first of both, so both open on it;
//   - the page "friends" (a drawer) and the home screen's dock icon and Y shortcut that open it.
// Each file registers its own entries; where they stand is ui.h's ORDER_*. Texts: strings.h.
//
// A build callback runs on the runtime's UI thread, guarded: it only copies the core's snapshot and formats text. No
// request, no file, no wait.
#include "ui.h"

#include "page_account.h"
#include "page_about.h"
#include "page_anticheat.h"
#include "page_community.h"
#include "page_friends.h"
#include "page_lobby.h"
#include "page_whatsnew.h"
#include "page_support.h"
#include "page_voice.h"

static const char kOnlineTitle[] = K("pages.online", "Online");

int mkwmp_ui_pages_register(void) {
    // Mods > MKWMP > Options, and the in-game overlay's tab
    if (!ui_page((MkwUiPage){.layout = MKW_UI_LAYOUT_SIDEBAR_CONTENT, .id = "options", .title = "MKWRecompMP"})) return 0;
    ui_page((MkwUiPage){.layout = MKW_UI_LAYOUT_SIDEBAR_CONTENT, .id = "online", UI_TITLE(kOnlineTitle)});
    ui_tab((MkwUiTab){.where = MKW_UI_TAB_OVERLAY, .id = "online", UI_TITLE(kOnlineTitle), .icon = ui_icon("globe"),
                      .page = "online"});

    mkwmp_account_register(-10);       // who plays, the seat and the server; the welcome step and the WARN home card open it
    mkwmp_page_friends_register();     // Friends (the page "friends", its home items, the entry in "online"), Notifications
    mkwmp_page_lobby_register();       // Current Lobby, "player", "report"
    mkwmp_page_voice_register();       // Voice & Camera, "camera-test"
    mkwmp_page_anticheat_register();   // the real-time cheat checks' switch
    mkwmp_page_whatsnew_register();    // the changelog, a card per release, and "whatsnew-notes"
    mkwmp_page_support_register();     // Found a Bug?, Debug Mode, Performance log
    mkwmp_page_about_register();       // the mod, its update check and updater, license, links
    mkwmp_page_community_register();   // Infinity, the Discord invitation ("community")
    return 1;
}
