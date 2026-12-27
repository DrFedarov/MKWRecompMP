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
// The name and PIN in use (pin_name, pin) were made for one server, and only the setting `server` says which: another program,
// as the Launcher, may have changed that one alone. 1: they are this server's ("": the official one's, still to be found).
// 0: they are kept for another server, and never go to this one. get reads a setting; any thread.
typedef int (*OwnGet)(const char *key, char *out, size_t cap);
int own_pin_is_for(OwnGet get, const char *server, const char *name, const char *pin);
// 1: the official server had this address in a version before, or its account was kept for it. The mod knows those addresses by their keys alone.
int own_older_official(const char *address);
// Puts that right in the settings, and notes whose the account in use is. The core's worker.
void own_settle(void);
// server is the one in use from now on; identity: whose accounts it takes ("": its own). An account that a version before
// 2.1.0 kept for the official server is found again, whatever that server's address is now.
void own_select(const char *server, const char *identity);
void own_follow(const char *server, const char *identity);   // the same, if server still is the one in use
void own_policy_changed(const char *server);   // what the player accepted is out of date: they are asked again
void own_keep(const char *server, const OwnAccount *account);
// Signed out here: that gamertag's name and PIN are erased wherever the settings have them for this server, so that no
// version signs in with them again. Other gamertags' and other servers' stay, and the account stays on the server.
void own_forget(const char *server);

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
