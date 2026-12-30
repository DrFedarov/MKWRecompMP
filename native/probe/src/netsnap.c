// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The game's mesh bookkeeping at a communication error (netsnap.h).
#include "netsnap.h"

#include "plat.h"
#include "rosterhook.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    NetSnapAt at;
    void *user;
    int ok;   // every read of this chain so far could be made
} Rd;

static void get(Rd *r, uint64_t addr, void *dst, size_t n) {
    const void *p = r->ok && addr ? r->at(r->user, addr, n) : NULL;
    if (p) memcpy(dst, p, n);
    else r->ok = 0, memset(dst, 0, n);
}
static uint64_t ptr(Rd *r, uint64_t a) { uint64_t v; get(r, a, &v, 8); return v; }
static uint32_t u32(Rd *r, uint64_t a) { uint32_t v; get(r, a, &v, 4); return v; }
static int32_t i32(Rd *r, uint64_t a) { int32_t v; get(r, a, &v, 4); return v; }
static uint8_t u8(Rd *r, uint64_t a) { uint8_t v; get(r, a, &v, 1); return v; }

void netsnap_take(const struct game_addrs *a, NetSnapAt at, void *user, const RosterRow *rows, int nrows, NetSnap *s) {
    memset(s, 0, sizeof *s);
    s->members = nrows < 0 ? -1 : nrows;
    if (!a || !a->ns.ri_phase || !a->re_global) return;
    const struct raceend_layout *L = &a->rel;
    const struct kart_layout *K = &a->kl;
    const struct ac_layout *S = &a->al;

    // g, then RI = [[g + ri_a] + ri_b] + ri_c (raceend.c race_info): the phases and the race masks
    Rd r = {at, user, 1};
    uint64_t g = ptr(&r, a->re_global);
    uint64_t ri = ptr(&r, ptr(&r, g + L->ri_a) + L->ri_b);
    if (r.ok && ri) {
        ri += L->ri_c;
        for (int i = 0; i < NETSNAP_SLOTS; i++) s->phase[i] = i32(&r, ri + a->ns.ri_phase + 4u * (uint64_t)i);
        s->race = u32(&r, ri + L->ri_race), s->left = u32(&r, ri + L->ri_left);
        s->out = u32(&r, ri + L->ri_out), s->gone = u32(&r, ri + L->ri_gone);
        s->ri_ok = r.ok;
    }
    // the host's room masks, as this game holds them: [g + g_join] + j_*
    Rd j = {at, user, 1};
    uint64_t join = ptr(&j, ptr(&j, a->re_global) + a->ns.g_join);
    if (j.ok && join) {
        s->play = u32(&j, join + a->ns.j_play), s->players = u32(&j, join + a->ns.j_players);
        s->spect = u32(&j, join + a->ns.j_spect);
        s->join_ok = j.ok;
    }
    Rd m = {at, user, 1};
    uint64_t room = ptr(&m, ptr(&m, a->re_global) + a->ns.g_spect);
    if (m.ok && room) {
        s->room_spect = u32(&m, room + a->ns.s_mask), s->room_present = u32(&m, room + a->ns.s_present);
        s->room_ok = m.ok;
    }
    // the race-info table (raceend.c player_table: the chain rel.pt from re_ptable); an unreadable entry is skipped
    if (a->re_ptable) {
        Rd t = {at, user, 1};
        uint64_t x = ptr(&t, a->re_ptable);
        for (int i = 0; t.ok && x && i < 5; i++) x = ptr(&t, x + L->pt[i]);
        uint32_t count = t.ok && x ? u32(&t, x + K->t_count) : 0;
        uint64_t items = t.ok && x ? ptr(&t, x + K->t_items) : 0;
        if (t.ok && items) {
            s->tab_ok = 1;
            s->tcount = count;
            for (uint32_t i = 0; i < count && i < NETSNAP_ENTRIES; i++) {
                Rd e = {at, user, 1};
                uint64_t p = items + (uint64_t)K->t_size * i;
                int32_t slot = i32(&e, p + K->t_a), pad = i32(&e, p + K->t_b);
                uint8_t flags = u8(&e, p + K->t_flags);
                if (!e.ok) { s->bad_entries++; continue; }
                s->e[s->n].slot = slot, s->e[s->n].pad = pad, s->e[s->n].flags = flags;
                s->n++;
                if (slot < 0 || !(flags & 1)) continue;
                if (pad >= 0 || (flags & 2)) s->n_tbl++;
                if (pad >= 0 && slot < 32) s->local_mask |= 1u << slot;
            }
        }
    }
    // the Pia stations (achook.c map_players); a null or unreadable one is skipped, as there
    if (a->ac_st_g) {
        Rd t = {at, user, 1};
        uint64_t list = ptr(&t, ptr(&t, ptr(&t, a->ac_st_g) + S->st_a) + S->st_list);
        int32_t count = t.ok && list ? i32(&t, list + S->st_count) : 0;
        uint64_t items = t.ok && list ? ptr(&t, list + S->st_items) : 0;
        if (t.ok && items) {
            s->st_ok = 1;
            s->scount = count;
            for (int32_t i = 0; i < count && i < NETSNAP_STATIONS; i++) {
                Rd e = {at, user, 1};
                uint64_t st = ptr(&e, items + 8ull * (uint64_t)i);
                uint64_t sid = st ? ptr(&e, st + S->st_sid) : 0;
                uint8_t lid = st ? u8(&e, st + S->st_lid) : 0, aid = st ? u8(&e, st + S->st_aid) : 0;
                if (!e.ok || !st) { s->bad_stations++; continue; }
                s->st[s->ns].sid = sid, s->st[s->ns].lid = lid, s->st[s->ns].aid = aid;
                s->ns++;
            }
        }
    }
    for (int i = 0; rows && i < nrows; i++)
        for (int k = 0; rows[i].sid && k < s->ns; k++)
            if (s->st[k].sid == rows[i].sid && s->st[k].lid == rows[i].lid) { s->matched++; break; }
}

typedef struct { char *p; size_t cap, n; } Out;
static void put(Out *o, const char *fmt, ...) {
    if (o->n + 1 >= o->cap) return;
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(o->p + o->n, o->cap - o->n, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    o->n += (size_t)k;
    if (o->n >= o->cap) o->n = o->cap - 1;
}

int netsnap_lines(const NetSnap *s, char out[NETSNAP_LINES][NETSNAP_TEXT]) {
    int nl = 0;
    // 1: phases, in groups of 5 (a run of 12 hex digits would be cut as an id on its way to the server), and masks
    {
        Out o = {out[nl], NETSNAP_TEXT, 0};
        put(&o, NETSNAP_PREFIX "phase ");
        if (s->ri_ok) {
            char d[NETSNAP_SLOTS + NETSNAP_SLOTS / 5 + 1];
            int k = 0;
            for (int i = 0; i < NETSNAP_SLOTS; i++) {
                if (i && i % 5 == 0) d[k++] = '.';
                d[k++] = s->phase[i] >= 0 && s->phase[i] <= 9 ? (char)('0' + s->phase[i]) : '?';
            }
            d[k] = 0;
            put(&o, "%s ri %x/%x/%x/%x", d, s->race, s->left, s->out, s->gone);
        } else {
            put(&o, "-");
        }
        if (s->join_ok) put(&o, " | play %x racers %x spect %x", s->play, s->players, s->spect);
        if (s->room_ok) put(&o, " | room spect %x present %x", s->room_spect, s->room_present);
        nl++;
    }
    // 2: the counts the wait node compares
    {
        uint32_t racing = 0;
        for (int i = 0; s->ri_ok && i < NETSNAP_SLOTS; i++)
            if (s->phase[i] == 2) racing |= 1u << i;
        Out o = {out[nl], NETSNAP_TEXT, 0};
        put(&o, NETSNAP_PREFIX "table ");
        if (s->tab_ok) put(&o, "%u act %d loc %x", s->tcount, s->n_tbl, s->local_mask);
        else put(&o, "-");
        if (s->bad_entries) put(&o, " (%d unreadable)", s->bad_entries);
        put(&o, " | racing %x", racing);
        if (s->st_ok) put(&o, " | stations %d", s->scount);
        else put(&o, " | stations -");
        if (s->bad_stations) put(&o, " (%d unreadable)", s->bad_stations);
        if (s->members >= 0) put(&o, " | members %d with station %d", s->members, s->matched);
        nl++;
    }
    // 3, 4: every entry with a slot, slot/pad/flags (flags bit 0 clear: not active yet), over two lines; what still does
    // not fit is counted
    if (s->tab_ok && s->n) {
        Out o = {out[nl], NETSNAP_TEXT, 0};
        put(&o, NETSNAP_PREFIX "entries");
        int lines = 1;
        for (int i = 0; i < s->n; i++) {
            if (s->e[i].slot < 0) continue;
            char item[40];
            snprintf(item, sizeof item, " %d/%d/%x", s->e[i].slot, s->e[i].pad, s->e[i].flags);
            if (o.n + strlen(item) + 12 >= o.cap) {   // room for this and a "+NN more"
                if (lines == 2) {
                    int left = 0;
                    for (int k = i; k < s->n; k++) left += s->e[k].slot >= 0;
                    put(&o, " +%d more", left);
                    break;
                }
                nl++, lines++;
                o = (Out){out[nl], NETSNAP_TEXT, 0};
                put(&o, NETSNAP_PREFIX "entries+");
            }
            put(&o, "%s", item);
        }
        nl++;
    }
    // 5: the stations' aids
    if (s->st_ok && s->ns) {
        Out o = {out[nl], NETSNAP_TEXT, 0};
        put(&o, NETSNAP_PREFIX "station aids");
        for (int i = 0; i < s->ns; i++) put(&o, " %u", s->st[i].aid);
        nl++;
    }
    return nl;
}
// ---- live memory: one readable range kept, so a chain of reads in one page asks the OS once
typedef struct { uintptr_t lo, hi; } Live;
static const void *live_at(void *user, uint64_t addr, size_t n) {
    Live *l = user;
    uintptr_t p = (uintptr_t)addr;
    if (p < 0x10000 || p + n < p) return NULL;
    if (p >= l->lo && p + n <= l->hi) return (const void *)p;
    size_t ok = plat_mem_readable((const void *)p);
    if (ok < n) return NULL;
    l->lo = p, l->hi = p + ok;
    return (const void *)p;
}

int netsnap_live(char out[NETSNAP_LINES][NETSNAP_TEXT]) {
    const struct game_addrs *a = game_addrs();
    if (!a || !a->ns.ri_phase) return 0;
    // the rows are large (a uid buffer each): static, taken by one post at a time; a second one goes without them
    static RosterRow rows[ROSTER_MAX];
    static volatile int32_t busy;
    int nrows = -1;
    int mine = plat_xchg(&busy, 1) == 0;
    if (mine) nrows = roster_rows(rows, ROSTER_MAX);
    NetSnap s;
    Live l = {0, 0};
    netsnap_take(a, live_at, &l, mine && nrows > 0 ? rows : NULL, mine ? nrows : -1, &s);
    if (mine) plat_store(&busy, 0);
    return netsnap_lines(&s, out);
}
