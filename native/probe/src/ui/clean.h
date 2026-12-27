// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// What goes from the logs into a bug report names no computer: neither another player's nor a community server's. Everybody
// can read a report that is attached to an issue, and the logs name the players' IP addresses, whichever version wrote them.
#ifndef MKWMP_UI_CLEAN_H
#define MKWMP_UI_CLEAN_H

#include <stddef.h>

// in without IPv4 and IPv6 addresses and without the hosts of URLs, but the ones everybody knows: "<address>" instead.
void mkwmp_clean(const char *in, char *out, size_t cap);
// A copy of a log, line by line, without them; of a very long one its end. 1 made.
int mkwmp_clean_copy(const char *from, const char *to);

#endif
