// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 anarqz and contributors. From NobodyPlaysLonelyNow: https://github.com/InfinityMP/NobodyPlaysLonelyNow
// Free software under the GNU AGPL v3 or later (LICENSE) with the additional terms in ADDITIONAL-TERMS.md: a product
// built on this file must show "Built on NobodyPlaysLonelyNow by anarqz, https://github.com/InfinityMP/NobodyPlaysLonelyNow".
// The mod core's additional permission to link a game program applies (ADDITIONAL-TERMS.md, section 3). Changed for MKWRecompMP.
// The performance log (Options > Support): mkw-recomp's frame timings and its dumps of slow frames, turned on with a block
// of lines at the end of mkw.ini, from the next start of the game on. game_dir: the game's folder, NULL for the
// program's own (the tests name one).
#ifndef MKWMP_ONLINE_PERFLOG_H
#define MKWMP_ONLINE_PERFLOG_H

int perflog_state(const char *game_dir);           // 1 on, 0 off, -1 no mkw.ini to write to
int perflog_set(const char *game_dir, int on);     // 1 written
void perflog_fresh(const char *game_dir);          // the dumps of the run before go (logs/perf/run.prof*)

#endif
