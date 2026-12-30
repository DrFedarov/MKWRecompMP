// The mesh bookkeeping snapshot (netsnap.h): a fake game laid out with the 1.9.0 row's offsets (the race info's
// phases and masks, the host's room masks, the race-info table, the Pia stations), read through a reader that knows
// only the fake's memory; the lines; an unreadable link; a build without the row.
//
//   $zig = "C:\Users\alcmo\tools\zig-x86_64-windows-0.15.2\zig.exe"; $s = "native\probe\src"; $n = "npln\mod-core\src"
//   & $zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -Werror "-I$n" "-I$n\online" -o scratch\test_netsnap.exe `
//       native\probe\tests\test_netsnap.c native\probe\tests\stub_coff.c $s\netsnap.c $s\guesthook.c $s\gameaddrs.c `
//       $s\log.c $n\plat_win.c
//   scratch\test_netsnap.exe
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/gameaddrs.h"
#include "../src/guesthook.h"
#include "../src/netsnap.h"
#include "../src/rosterhook.h"
#include "plat.h"

RtApi g_rt;
int roster_rows(RosterRow *out, int max) { (void)out; (void)max; return -1; }

// ---- the fake game: one arena, guest addresses are host addresses inside it
static uint8_t g_mem[0x20000];
static size_t g_used = 16;
static uint64_t g_hole_lo, g_hole_hi;   // a range the reader says cannot be read

static uint8_t *alloc(size_t n) {
    g_used = (g_used + 15) & ~(size_t)15;
    assert(g_used + n <= sizeof g_mem);
    uint8_t *p = g_mem + g_used;
    g_used += n;
    return p;
}
static uint64_t ga(const void *p) { return (uint64_t)(uintptr_t)p; }
static void w64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }
static void w32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static const void *fake_at(void *user, uint64_t addr, size_t n) {
    (void)user;
    uint64_t lo = ga(g_mem), hi = lo + sizeof g_mem;
    if (addr < lo || addr + n > hi || addr + n < addr) return NULL;
    if (addr < g_hole_hi && addr + n > g_hole_lo) return NULL;
    return (const void *)(uintptr_t)addr;
}

int main(void) {
    const struct game_addrs *row = game_addrs_for(GAME_190);
    assert(row && row->ns.ri_phase == 0x28 && row->ns.g_join == 0x198 && row->ns.g_spect == 0xd990);
    assert(!game_addrs_for(GAME_180)->ns.ri_phase && !game_addrs_for(GAME_100)->ns.ri_phase);   // off there
    struct game_addrs a = *row;
    const struct raceend_layout *L = &a.rel;
    const struct kart_layout *K = &a.kl;
    const struct ac_layout *S = &a.al;

    // g and the race info: RI = [[g + ri_a] + ri_b] + ri_c
    uint8_t *gvar = alloc(8), *g = alloc(0xd9a0), *p = alloc(0x20), *q = alloc(0x100);
    w64(gvar, ga(g));
    w64(g + L->ri_a, ga(p));
    w64(p + L->ri_b, ga(q));
    uint8_t *ri = q + L->ri_c;
    int32_t phase[NETSNAP_SLOTS] = {2, 2, 2, 0, 1, 0};   // three racing, the newcomer (4) at 1
    memcpy(ri + a.ns.ri_phase, phase, sizeof phase);
    w32(ri + L->ri_race, 0x7), w32(ri + L->ri_left, 0), w32(ri + L->ri_out, 0), w32(ri + L->ri_gone, 0x8);
    // the host's room masks and the room spectator mode
    uint8_t *join = alloc(0x60), *room = alloc(0x40);
    w64(g + a.ns.g_join, ga(join));
    w32(join + a.ns.j_play, 0x17), w32(join + a.ns.j_players, 0x7), w32(join + a.ns.j_spect, 0);
    w64(g + a.ns.g_spect, ga(room));
    w32(room + a.ns.s_mask, 0), w32(room + a.ns.s_present, 0x17);
    a.re_global = ga(gvar);
    // the race-info table: the chain rel.pt (0xc0, 8, 0, 8, 0) from re_ptable; entries t_size each
    uint8_t *root = alloc(8), *x0 = alloc(0xd0), *x1 = alloc(0x10), *x2 = alloc(8), *x3 = alloc(0x10), *x4 = alloc(8);
    uint8_t *hdr = alloc(0x20), *items = alloc((size_t)K->t_size * 4);
    w64(root, ga(x0)), w64(x0 + L->pt[0], ga(x1)), w64(x1 + L->pt[1], ga(x2)), w64(x2 + L->pt[2], ga(x3));
    w64(x3 + L->pt[3], ga(x4)), w64(x4 + L->pt[4], ga(hdr));
    w32(hdr + K->t_count, 4), w64(hdr + K->t_items, ga(items));
    struct { int32_t slot, pad; uint8_t flags; } ent[4] = {
        {4, 0, 1},     // this game's player, slot 4
        {0, -1, 3},    // a remote racer: flag bit 1
        {1, -1, 3},
        {2, -1, 0},    // not active yet (its record has not come)
    };
    for (int i = 0; i < 4; i++) {
        uint8_t *e = items + (size_t)K->t_size * i;
        w32(e + K->t_a, (uint32_t)ent[i].slot), w32(e + K->t_b, (uint32_t)ent[i].pad);
        e[K->t_flags] = ent[i].flags;
    }
    a.re_ptable = ga(root);
    // the stations: [[[ac_st_g] + st_a] + st_list], count s32, items pointers
    uint8_t *sroot = alloc(8), *s0 = alloc(0x100), *s1 = alloc(0x100), *list = alloc(0x100), *sitems = alloc(8 * 4);
    w64(sroot, ga(s0)), w64(s0 + S->st_a, ga(s1)), w64(s1 + S->st_list, ga(list));
    w32(list + S->st_count, 4), w64(list + S->st_items, ga(sitems));
    for (int i = 0; i < 4; i++) {
        uint8_t *st = alloc(0x30);
        w64(st + S->st_sid, 0x1000 + (uint64_t)i), st[S->st_lid] = 0, st[S->st_aid] = (uint8_t)(i + 1);
        w64(sitems + 8 * i, ga(st));
    }
    a.ac_st_g = ga(sroot);

    // members: three named, two with a station
    static RosterRow rows[3];
    rows[0].sid = 0x1000, rows[0].lid = 0;
    rows[1].sid = 0x1002, rows[1].lid = 0;
    rows[2].sid = 0;

    NetSnap s;
    netsnap_take(&a, fake_at, NULL, rows, 3, &s);
    assert(s.ri_ok && s.phase[0] == 2 && s.phase[4] == 1 && s.race == 7 && s.gone == 8);
    assert(s.join_ok && s.play == 0x17 && s.players == 7 && s.spect == 0);
    assert(s.room_ok && s.room_present == 0x17);
    assert(s.tab_ok && s.tcount == 4 && s.n == 4 && s.n_tbl == 3 && s.local_mask == 1u << 4);
    assert(s.st_ok && s.scount == 4 && s.ns == 4 && s.st[2].aid == 3);
    assert(s.members == 3 && s.matched == 2);

    char out[NETSNAP_LINES][NETSNAP_TEXT];
    int n = netsnap_lines(&s, out);
    assert(n == 4);
    for (int i = 0; i < n; i++) printf("%s\n", out[i]), assert(strlen(out[i]) < NETSNAP_TEXT && !strncmp(out[i], NETSNAP_PREFIX, strlen(NETSNAP_PREFIX)));
    assert(!strcmp(out[0], "netsnap: phase 22201.00000.00000.00000.00000.0 ri 7/0/0/8 | play 17 racers 7 spect 0 | room spect 0 present 17"));
    assert(!strcmp(out[1], "netsnap: table 4 act 3 loc 10 | racing 7 | stations 4 | members 3 with station 2"));
    assert(!strcmp(out[2], "netsnap: entries 4/0/1 0/-1/3 1/-1/3 2/-1/0"));
    assert(!strcmp(out[3], "netsnap: station aids 1 2 3 4"));

    // an unreadable link: the stations' list; the rest still read
    g_hole_lo = ga(list), g_hole_hi = ga(list) + 0x100;
    netsnap_take(&a, fake_at, NULL, NULL, -1, &s);
    assert(s.ri_ok && s.tab_ok && !s.st_ok && s.members == -1);
    n = netsnap_lines(&s, out);
    assert(n == 3 && strstr(out[1], "stations -") && !strstr(out[1], "members"));
    g_hole_lo = g_hole_hi = 0;

    // a null station and an unreadable one are skipped, the rest kept (as achook.c does)
    uint64_t keep = 0;
    memcpy(&keep, sitems + 8, 8);
    w64(sitems + 8, 0);
    uint8_t *st3;
    memcpy(&st3, sitems + 24, 8);
    g_hole_lo = ga(st3), g_hole_hi = ga(st3) + 0x30;
    netsnap_take(&a, fake_at, NULL, rows, 3, &s);
    assert(s.st_ok && s.scount == 4 && s.ns == 2 && s.bad_stations == 2 && s.matched == 2);
    n = netsnap_lines(&s, out);
    assert(strstr(out[1], "stations 4 (2 unreadable)") && !strcmp(out[n - 1], "netsnap: station aids 1 3"));
    w64(sitems + 8, keep);
    g_hole_lo = g_hole_hi = 0;

    // a full lobby: 26 entries with slots go over two lines, none lost
    {
        uint8_t *big = alloc((size_t)K->t_size * 26);
        for (int i = 0; i < 26; i++) {
            uint8_t *e = big + (size_t)K->t_size * i;
            w32(e + K->t_a, (uint32_t)i), w32(e + K->t_b, i == 7 ? 0u : 0xffffffffu);
            e[K->t_flags] = i == 7 ? 1 : 3;
        }
        w32(hdr + K->t_count, 26), w64(hdr + K->t_items, ga(big));
        netsnap_take(&a, fake_at, NULL, NULL, -1, &s);
        assert(s.n == 26 && s.n_tbl == 26 && s.local_mask == 1u << 7);
        n = netsnap_lines(&s, out);
        int listed = 0;
        for (int i = 0; i < n; i++) {
            assert(strlen(out[i]) < NETSNAP_TEXT);
            if (strncmp(out[i], "netsnap: entries", 16)) continue;
            for (const char *q = out[i]; (q = strchr(q, '/')); q++) listed++;
            assert(!strstr(out[i], "more"));
        }
        assert(listed == 26 * 2);   // two slashes an entry
        assert(n == 5 && !strncmp(out[3], "netsnap: entries+", 17) && strstr(out[3], " 25/-1/3"));
        w32(hdr + K->t_count, 4), w64(hdr + K->t_items, ga(items));
    }

    // a phase out of 0..9 prints '?'; a huge table count stops at NETSNAP_ENTRIES (and the reads past the arena fail)
    w32(ri + a.ns.ri_phase + 4 * 5, 0xffffffffu);
    w32(hdr + K->t_count, 1000);
    netsnap_take(&a, fake_at, NULL, NULL, -1, &s);
    n = netsnap_lines(&s, out);
    assert(strstr(out[0], "phase 22201.?0000."));
    assert(s.n <= NETSNAP_ENTRIES);

    // no row for the build: nothing at all
    struct game_addrs off = *row;
    off.ns.ri_phase = 0;
    netsnap_take(&off, fake_at, NULL, NULL, -1, &s);
    assert(!s.ri_ok && !s.tab_ok && !s.st_ok);
    netsnap_take(NULL, fake_at, NULL, NULL, -1, &s);
    assert(!s.ri_ok);

    puts("netsnap: ok");
    return 0;
}
