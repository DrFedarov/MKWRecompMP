// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The Account page's hero in the runtime's builder: one compact banner, a single row of the
// runtime's own (avatar, gamertag, status, a detail at the right) in a dark column over the Infinity art, with a
// glowing ring in the state's colour and sparks round the avatar (popping in when it appears), and a thin line in that
// colour along the bottom. The welcome shows the Infinity logo in the avatar's place. A runtime without columns: a
// card with the avatar. UI thread only.
#ifndef MKWMP_UI_ACCOUNT_HERO_H
#define MKWMP_UI_ACCOUNT_HERO_H

#include "../mkw_ui.h"
typedef struct AccountHero {
    int welcome;                          // nobody is signed in yet: the Infinity logo in the avatar's place
    uint32_t avatar;                      // a texture; 0: none (yet)
    const char *title, *subtitle;         // subtitle may be NULL
    uint32_t tone;                        // MKW_UI_TONE_*: the ring
} AccountHero;
// One build's hero. opened: the page just came on screen (the art is read, the face pops in again). 1 when the banner was
// pressed.
int mkwmp_account_hero(const MkwUiBuilder *b, const AccountHero *h, int opened);

#endif
