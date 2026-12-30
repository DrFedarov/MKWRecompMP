// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// What the game's own mesh bookkeeping held when it posted a communication error: a few lines for mkwmp.log, and so
// for the error's server report (diag.h takes the last breadcrumbs). Read only, and only at a post.
//
// Why: a player seated into a running race gets 0x8b738f76 from AIGlobalSeqWaitMatchmake (1.9.0 main+0x1d4f970), and
// a race-start join takes whole lobbies down 25-40 s later (0x46b96f91 AIGlobalSeqSyncState, 0x17c53c70
// AIGlobalSeqWaitRaceStart). Static analysis (2026-12-30) says the first fires while the Pia station count differs
// from the race-info table's and a member publishes race phase 2 that this game's own players do not; it cannot say
// which side lags, or why. The lines say:
//   - phase: each network slot's published race phase (0xe3808a9c; 2 = racing, 3/4 = spectating), one digit a slot;
//   - the race info's masks (race, left, out, gone), and the host's room masks: play requests, JoinPlayers (the racers
//     fixed at the race start), JoinSpectators, and the room's spectator and present masks;
//   - the race-info table: entries, active ones (n_tbl: slot >= 0, flag bit 0, a local pad or flag bit 1), the local
//     players' slots (localMask), and every entry with a slot as slot/pad/flags (over two lines, the rest counted);
//   - the Pia stations (aid each), the lobby members the game named (rosterhook.h) and how many have a station.
// 0 offsets in the build's row (gameaddrs.h ns) turn it off: only 1.9.0 has them.
#ifndef MKWMP_NETSNAP_H
#define MKWMP_NETSNAP_H

#include "gameaddrs.h"
#include "roster.h"

#include <stddef.h>
#include <stdint.h>

enum { NETSNAP_SLOTS = 26, NETSNAP_ENTRIES = 32, NETSNAP_STATIONS = 32, NETSNAP_LINES = 5, NETSNAP_TEXT = 170 };
// Every line starts with this; diag.c leaves such lines out of cutting the player's own name (they hold only numbers).
#define NETSNAP_PREFIX "netsnap: "

// Guest memory: the bytes at addr when n of them can be read, else NULL.
typedef const void *(*NetSnapAt)(void *user, uint64_t addr, size_t n);

typedef struct {
    int ri_ok;
    int32_t phase[NETSNAP_SLOTS];
    uint32_t race, left, out, gone;
    int join_ok;
    uint32_t play, players, spect;          // play requests, JoinPlayers, JoinSpectators
    int room_ok;
    uint32_t room_spect, room_present;      // the room's spectator mode: spectators, connected stations
    int tab_ok;
    uint32_t tcount;                        // entries in the table
    int n;                                  // entries read (of the first NETSNAP_ENTRIES)
    int bad_entries;                        // ... that could not be read (skipped)
    struct { int32_t slot, pad; uint8_t flags; } e[NETSNAP_ENTRIES];
    int n_tbl;                              // active entries, as the wait node counts them
    uint32_t local_mask;                    // the slots of this game's own active players
    int st_ok;
    int32_t scount;
    int ns;
    int bad_stations;                       // null or unreadable stations (skipped)
    struct { uint64_t sid; uint8_t lid, aid; } st[NETSNAP_STATIONS];
    int members;                            // lobby members the game named (-1: none known)
    int matched;                            // ... with a station of the same p2p_sid and p2p_lid
} NetSnap;

// Read it (pure apart from at). rows: the lobby members (roster_rows), nrows < 0 when none are known.
void netsnap_take(const struct game_addrs *a, NetSnapAt at, void *user, const RosterRow *rows, int nrows, NetSnap *s);
// Its lines, each shorter than NETSNAP_TEXT, prefixed NETSNAP_PREFIX; returns how many (2 to NETSNAP_LINES).
int netsnap_lines(const NetSnap *s, char out[NETSNAP_LINES][NETSNAP_TEXT]);
// The running game's, from live memory (plat_mem_readable); 0 when the build has no row for it. Game thread: no
// allocation, no wait but roster_rows' short lock.
int netsnap_live(char out[NETSNAP_LINES][NETSNAP_TEXT]);

#endif
