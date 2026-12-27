// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// What the pages say of the account: where it is kept, and whether the player is set up for online play. The page itself
// is Options > Account (page_account.c).
#ifndef MKWMP_UI_ACCOUNT_TEXT_H
#define MKWMP_UI_ACCOUNT_TEXT_H

#include <stddef.h>

struct OnlineSnapshot;

// A server's address as the pages show it, without its scheme ("mkw.example.net"); "" for none.
void mkwmp_server_host(const char *server, char *out, size_t cap);
// Where the account is kept, for a line of text: Infinity, or the server with accounts of its own.
void mkwmp_account_where(const struct OnlineSnapshot *s, char *out, size_t cap);
// 1 when the player is set up for online play: signed in to Infinity, or, on a server with accounts of its own, a gamertag
// with its PIN there and the consent. Reads the mod's settings; any thread.
int mkwmp_account_ready(void);

#endif
