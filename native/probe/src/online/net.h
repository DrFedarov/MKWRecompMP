// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Infinity in the mod: the player's account, friends, invitations and the list of servers, over the Infinity SDK
// (infinity-sdk/include/infinity.h). Its library, infinity.dll or libinfinity.so in the mod's folder, is loaded when
// the mod starts, in the start screen and in the game; without it only servers with accounts of their own work (own.h).
//
// Threads: one of its own hands out what Infinity tells. What waits on a server runs on the online core's worker.
#ifndef MKWMP_ONLINE_NET_H
#define MKWMP_ONLINE_NET_H

#include <stddef.h>
#include <stdint.h>

#include "infinity.h"

// Starts it, once: in the game with the mod itself, in the start screen with the mod's pages. log: NULL is the online
// core's. 1 when the library is there and runs.
int net_start(const char *mod_dir, const char *version, void (*log)(const char *line));
void net_stop(void);                    // the game ends, or the start screen's pages close
int net_missing(void);                  // 1: started, and the library is not there
void *net_library(void);                // for infinity_load, in each source file that calls the library
// The library's handle, which stays open until net_release. NULL: Infinity isn't there; then don't release.
Infinity *net_hold(void);
void net_release(void);

// The player's gamertag when they are signed in and may play: 1. 0: they are not. name may be NULL.
int net_player(char *name, size_t cap);
int net_player_wait(char *name, size_t cap, int ms);   // the same, given a moment: the library reads the account after it opened
int net_player_known(void);              // 0: the library has not read the account yet since it opened
// Who plays: Infinity's account, unless the server in use keeps accounts of its own and the player has one there
// (the settings identity and pin_name).
int net_plays_with_infinity(const char *identity, const char *own_name);
// A pass that proves to this server who the player is, waited for at most ms or until *stop. INFINITY_OK, or an
// INFINITY_E_* with why, in words for the player ("" when there are none).
int net_pass(const char *server, char *out, size_t cap, int ms, const int32_t *stop, char *why, size_t why_cap);
// The player has a seat there: friends see it and can follow. NULL: nowhere.
void net_playing_on(const char *server);
int net_is_playing(void);

// ---- the servers of this game that Infinity lists
typedef struct NetServer {
    char name[64], region[20], address[256];
    uint32_t players, max_players, official;
    int ms;                             // how far: -1 not known
} NetServer;
enum { NET_SERVERS = 60 };
void net_look(void);                    // a page shows the list: it is read again now and then
int net_servers(NetServer *out, int cap, int *failed);   // the official ones first, then the nearest; -1: not read yet
// 1: Infinity's list has it as an official server, 0: it doesn't, -1: the list was not read yet. Nothing else says so.
int net_official(const char *address);
// The official server under a name that it had before (own_older_official), when the list has not that name, and exactly one
// official server: 1, and the address it is listed at (out may be NULL).
int net_older_name(const char *address, char *out, size_t cap);
int net_same_server(const char *a, const char *b);   // the same address, or two names of the official server
// No server's address is in the mod. A player without one gets the official one of the list: of those that answer, the
// nearest; the setting `server` keeps it, so the next start needs no list. Only the player changes it from there on. When it
// gives no answer, isn't in the list, wasn't typed in by the player and isn't in their own network, the official one stands
// in for it (core.h) until the game or the start screen closes: the next start asks the player's own first. Until there is
// a server the list is read again and again.
// 1, and the words for it, while another server than the player's own is in use.
int net_stand_in(char *text, size_t cap);
// Why there is no server to play on, in words for the player; NULL: one is being looked for, or there is no library.
const char *net_no_server(void);
// How long after the tries-th time (0: the first) the list is asked for again: 15 s, twice as long each time, 2 minutes at
// most, and by chance (any number) a little more, so that the players of an outage don't all come back at once.
uint32_t net_retry_ms(int tries, uint32_t chance);
// 1: an address of the player's own computer or network. Infinity never lists one, and it is never replaced by itself.
int net_private(const char *base);
// For the game without the mod's pages (seatd.c), nothing waits: 1 and the official server, when there is one.
int net_first(char *out, size_t cap);
// The player wants to play there: the server is asked who it is, then taken. How it went is net_note's. typed: the player
// wrote the address themselves, and it is theirs to change.
void net_choose(const char *address, int typed);
// Counts up when Infinity says that the friends changed. Asking the library for them makes it read them from the network every
// few seconds: who only keeps them asks when this moved.
uint32_t net_friends_rev(void);
// The server in use says whose accounts it takes: the settings follow it (own.h). At each start.
void net_follow(void);
// 1: that server keeps accounts of its own, 0: it takes Infinity's, -1: it has not said yet.
int net_server_own(const char *server);
int net_choosing(void);

// What the last question to a server came to, for the page that asked: 1 with a text. failed may be NULL.
int net_note(char *text, size_t cap, int *failed);
void net_note_set(const char *text, int failed);   // NULL: gone

#endif
