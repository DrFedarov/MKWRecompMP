// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// What the pages say of the account: see account_text.h.
#include "account_text.h"

#include "../mkwmp_pin.h"
#include "../online/core.h"
#include "../online/net.h"
#include "../online/own.h"
#include "seatapi.h"

#include <stdio.h>
#include <string.h>

void mkwmp_server_host(const char *server, char *out, size_t cap) {
    char base[300];
    if (!cap) return;
    out[0] = 0;
    if (!seatapi_base(server, base, sizeof base)) return;
    const char *at = strstr(base, "://");
    snprintf(out, cap, "%s", at ? at + 3 : base);
}

void mkwmp_account_where(const struct OnlineSnapshot *s, char *out, size_t cap) {
    if (s->infinity) snprintf(out, cap, "Infinity");
    else mkwmp_server_host(s->server, out, cap);
}

int mkwmp_account_ready(void) {
    char pin[MKWMP_PIN_MAX] = "", name[64] = "", consent[8] = "", identity[256] = "", server[256];
    online_core_setting_get("identity", identity, sizeof identity);
    online_core_setting_get("pin_name", name, sizeof name);
    online_core_setting_get("pin", pin, sizeof pin);   // a PIN or a device key
    online_core_server(server, sizeof server);
    if (!identity[0] && !own_pin_is_for(online_core_setting_get, server, name, pin)) name[0] = pin[0] = 0;   // another server's
    if (net_plays_with_infinity(identity, name)) {
        memset(pin, 0, sizeof pin);
        return net_player(NULL, 0);
    }
    online_core_setting_get("consent18", consent, sizeof consent);
    int ready = seatapi_pin_ok(pin) && !strcmp(consent, "1");
    memset(pin, 0, sizeof pin);
    return ready;
}
