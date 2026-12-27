// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The accounts of servers that the versions before 2.1.0 copied into the file every Infinity game shares (accounts.dat),
// from which those versions sign the player in again. This one keeps them in its settings alone, and takes one out of that
// file when the player signs out.
#ifndef MKWMP_ONLINE_SHARED_H
#define MKWMP_ONLINE_SHARED_H

// The account called name of the server at origin (seatapi_base) goes from the file, marked as signed out. An Infinity
// account, another gamertag's and other servers' stay. 1: it isn't there (any more). 0: the file couldn't be read or written.
int shared_sign_out(const char *origin, const char *name);

#endif