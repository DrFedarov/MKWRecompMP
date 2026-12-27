// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Servers that keep name-and-PIN accounts of their own: which one the player has there, signing in, the server's
// privacy policy, and what the settings keep for each server. Such an account is for that one server, and its PIN is
// never sent to another one. Everybody else plays with their Infinity account (net.h).
#ifndef MKWMP_ONLINE_OWN_H
#define MKWMP_ONLINE_OWN_H

#include "seatapi.h"

#include <stdint.h>

typedef struct OwnAccount {
    char name[SEATAPI_NAME_MAX + 1], pin[SEATAPI_SECRET_MAX + 1];
    int consent;                        // to the server's privacy policy, 18 or older
} OwnAccount;
// The player's account on this server, never another server's or Infinity's. 1 with a name.
int own_read(const char *server, OwnAccount *out);
// server is the one in use from now on; identity: whose accounts it takes ("": its own). An account that a version before
// 2.1.0 kept for the official server is found again, whatever that server's address is now.
void own_select(const char *server, const char *identity);
void own_follow(const char *server, const char *identity);   // the same, if server still is the one in use
void own_policy_changed(const char *server);   // what the player accepted is out of date: they are asked again
void own_keep(const char *server, const OwnAccount *account);
void own_forget(const char *server);    // signed out here; the account stays on the server

// For the pages: each starts a job on the core's worker, and own_view says how it goes. What went wrong: net_note.
void own_sign_in(const char *server, const char *name, const char *pin, int create);
void own_accept(const char *server);    // the privacy policy that own_view shows
void own_delete(const char *server);    // the account, on the server
typedef struct OwnView {
    int busy;
    char new_pin[8];                    // of an account that was made now: to be written down (own_pin_seen)
    const char *policy;                 // the server's privacy policy, "" when it has none; NULL: not read yet. Good
                                        // until the next own_view, which only the pages' thread calls
    uint32_t policy_rev;
} OwnView;
void own_view(const char *server, OwnView *out);
void own_pin_seen(void);

#endif
