// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Options > About (work package M11 of docs/native-ui/PHASE3-MOD-ONLINE.md, and the old launcher's Settings > About):
// the mod's name and version, its update card (checking, "You're on the latest version", "Version X is available" with
// "Update and restart", which starts the updater (a program outside the game) and asks the host to quit; "Check now" and
// the update channel), the license (AGPL-3.0-or-later, with the source link), its creator, NobodyPlaysLonelyNow's
// attribution line and license (npln/ADDITIONAL-TERMS.md: as they are, in every language, the line opening its page), the
// GitHub repository, and the details: the mkw-recomp build and the plugin API it runs on, and the account in this profile.
// The updates are the Infinity SDK's part for them (infinity-sdk/parts, infinity_update.h). While an update is known, the
// start screen's home shows a card that opens the Options page; in the game, the first Online Play of a run checks once and
// a toast says when a newer version is out (mkwmp_about_check_once).
#ifndef MKWMP_UI_PAGE_ABOUT_H
#define MKWMP_UI_PAGE_ABOUT_H

// Registers the sidebar entry options/about (order: its place) and starts the updates for this host. 1 done.
// Called by mkwmp_ui_pages_register after the Options page exists.
int mkwmp_page_about_register(int order);
// The seat was refused with UPDATE_REQUIRED (page_online.c, the seat's sink): opens the drawer "update-required" (you
// need the latest version to play online, and the update card with its Update button) over the game, at most once a
// minute, and asks for the newest release if it is not known yet. Any thread, returns at once.
void mkwmp_about_update_required(void);
const char *mkwmp_about_need_text(void);          // the same in a line, for the seat's
// The game: how it ends itself (the plugin API's quit), for "Update and restart". Before the pages are registered.
void mkwmp_about_set_quit(void (*quit)(void));
// The player opened Online Play: one check for a newer version in this run. Any thread, returns at once.
void mkwmp_about_check_once(void);

#endif
