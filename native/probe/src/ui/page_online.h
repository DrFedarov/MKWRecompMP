// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Where online play stands: the seat or the place in line, and the hacks that keep the game offline
// (docs/native-ui/PHASE3-MOD-ONLINE.md, work package M5). Cards of the Account page (ui/page_account.c), which also has
// the account and the server, and the toasts for what changes meanwhile.
//
// The seat is taken when the game asks for the network (Online Play), never before (section 8, D4). What the page
// shows of it is told to it: this file links nothing of the game (it also runs in the start screen's process).
#ifndef MKWMP_UI_PAGE_ONLINE_H
#define MKWMP_UI_PAGE_ONLINE_H

#include <stddef.h>

#include "ui.h"
#include "../seatd.h"   // SeatdSeat: the type only; nothing of seatd.c is called here

// The seat now (backend_plugin.c: seatd_on_seat's sink in native mode). Any thread, returns at once. A change of the
// state or of the place in line shows a toast with the fixed id "seat", replaced in place while the player waits.
// NULL: no seat (the game ended).
void mkwmp_online_seat(const SeatdSeat *seat);
// The hacks that keep the game offline, in words (hacks.h hacks_refusal_text), for their card. NULL or
// "": none. Any thread.
void mkwmp_online_hacks(const char *text);
// The Account page's cards: the hacks, while they keep the game offline, and in the game (the start screen has no seat)
// the seat of a player who is set up. UI thread.
void mkwmp_online_cards(const MkwUiBuilder *b);
// The player picked Online Play in the game (backend_plugin.c, npln_on_online_click; the game's thread, returns at
// once). online: the game is online now, as name (the gamertag): a toast "Playing as {name} on Infinity", and the
// setup is fixed for this run (online/core.h). Not online and the player not set up (account_text.h
// mkwmp_account_ready): a toast that says so, and the overlay opens on the tab Online (on Account: sign-in, gamertag,
// consent). Not online but set up (the server or the seat did not answer): nothing more.
void mkwmp_online_play_clicked(int online, const char *name);

#endif
