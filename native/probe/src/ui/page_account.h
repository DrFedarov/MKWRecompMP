// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Account, the first entry of both sidebars: the account at Infinity (the SDK's page, infinity-sdk/parts/include/infinity_page.h, drawn with the
// runtime's builder, mkw_ui.h, in the start screen and in game alike), the servers to play on, and the account that a
// server without Infinity keeps itself (online/own.h). On a console signing in is a QR code for the player's phone, large,
// and nothing else on the page: its own browser never opens.
#ifndef MKWMP_UI_PAGE_ACCOUNT_H
#define MKWMP_UI_PAGE_ACCOUNT_H

struct MkwPluginApi;

// The entry "account" of "options" and "online" (the core runs by now). Both processes. While the player is not set up
// (account_text.h's mkwmp_account_ready) also the start screen's welcome step "online" and the WARN home card
// "online-setup" at `home_order`, both opening "options" (on Account);
// the step is not required: the start screen opens it once per player profile and never holds Play. The core's
// changes keep the two in step; in the game the runtime keeps them and shows neither.
int mkwmp_account_register(int home_order);
// Sets the step and the card after what changed (also called by the core on every change). Any thread.
void mkwmp_account_setup_refresh(void);
// The game's process (backend_plugin.c): the page's "Go race!" closes the in-game menu onto the game (menu_open).
void mkwmp_account_set_api(const struct MkwPluginApi *api);

#endif
