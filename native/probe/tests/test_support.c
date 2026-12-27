// Options > Support > Found a Bug? (ui/page_support.c, ui/clean.c) on the host: what looks like a computer's address is
// taken out, and what only looks like one stays; and the whole report from a game's folder with the logs of an older version,
// pressed on the page. build_plugin.py (test_support) then reads the zip.   Usage: test_support <empty folder>
#undef NDEBUG
#include "fake_ui.h"

#include "../src/plat_files.h"
#include "../src/ui/clean.h"
#include "../src/ui/ui.h"
#include "plat.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void clean_text(void) {
    static const char *const both[][2] = {
        {"Pia UDP send 49152 -> 203.0.113.7:50312 (92 bytes; guest fam 2 10.0.0.4:49152)", "Pia UDP send 49152 -> <address>:50312 (92 bytes; guest fam 2 <address>:49152)"},
        {"1.2.3.4:5000 <-> (10.0.0.1), 8.8.8.8.", "<address>:5000 <-> (<address>), <address>."},
        {"peer=2001:db8::12:5 fe80::1%3 [::1]:80 ::ffff:1.2.3.4", "peer=<address> <address>%3 [<address>]:80 <address>"},
        {"remote:2001:db8:0:1:2:3:4:5: refused", "remote:<address>: refused"},
        {"GET https://play.example.net:7000/seat/v1/status failed", "GET https://<address>/seat/v1/status failed"},
        {"http://1.2.3.4:7002, http://[2001:db8::1]:80/x", "http://<address>, http://<address>/x"},
        {"https://github.com@evil.example.net/ https://notgithub.com/", "https://<address>/ https://<address>/"},
        {"https://mkwrecompmp.infinitymp.dev/a https://api.github.com/b", NULL},
        {"[12:30:11.250] 2026-12-26 12:30:11 Windows 10.0.26300, driver 32.0.15.7270, v0.1.26, 1.2.3.4.5", NULL},
        {"std::string Foo::bar 1:2 ::", NULL}, {"", NULL},
    };
    char got[300];
    for (size_t i = 0; i < sizeof both / sizeof both[0]; i++) {
        const char *want = both[i][1] ? both[i][1] : both[i][0];
        mkwmp_clean(both[i][0], got, sizeof got);
        if (strcmp(got, want)) fprintf(stderr, "%s\n  is     %s\n  not    %s\n", both[i][0], got, want);
        assert(!strcmp(got, want));
    }
    mkwmp_clean("::1 ::1", got, 6);   // no room: cut, never past the end
    assert(!strcmp(got, "<addr"));
}

static char g_path[1200];
static const char *at(const char *folder, const char *name) {
    snprintf(g_path, sizeof g_path, "%s/%s", folder, name);
    return g_path;
}
static void put(const char *folder, const char *name, const char *text) {
    FILE *f = plat_fopen(at(folder, name), "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}
static int there(const char *folder, const char *name) {
    FILE *f = plat_fopen(at(folder, name), "rb");
    if (f) fclose(f);
    return f != NULL;
}

int main(int argc, char **argv) {
    static char text[16384];
    char game[600], mod[700], logs[700], perf[800], data[600];
    if (argc != 2) return 2;
    clean_text();
    snprintf(game, sizeof game, "%s/game", argv[1]);
    snprintf(mod, sizeof mod, "%s/mods/mkwmp", game), snprintf(logs, sizeof logs, "%s/logs", game), snprintf(perf, sizeof perf, "%s/perf", logs);
    assert(plat_mkdirs(mod) && plat_mkdirs(perf));

    // what 2.0.21 and mkw-recomp left there
    put(mod, "mkwmp.log", "=== mkwmp 2.0.21 ===\r\nPia UDP peer 203.0.113.7:50312 redirected to loopback\r\nseat: status of https://play.example.net: 0\r\n");
    put(logs, "mkw.log", "bsd: connect 198.51.100.9:443\nseat: status of https://mkwrecompmp.infinitymp.dev: 200\n");
    put(logs, "mkw.1.log", "");
    FILE *f = plat_fopen(at(logs, "mkw.1.log"), "wb");
    assert(f);
    for (int i = 0; i < 5000; i++) fputs("198.51.100.9 ", f);
    fputs("\nthe end", f);
    fclose(f);
    put(perf, "run.prof.f12", "stack 1 mkw.exe+0x12\n");
    put(perf, "other.txt", "not the mod's\n");
    put(game, "mkwmp-crash.log", "=== MKWMP CRASH 1 ===\npeer 203.0.113.7\n");
    put(game, "mkwmp-crash-1.dmp", "MDMP 203.0.113.7");

    fake_ui_reset(MKW_UI_HOST_LAUNCHER, mod);
    fake_ui_setting("server", "http://192.0.2.44:7000");   // a community server at a player's home
    fake_ui_setting("pin_name", "Luz");
    fake_ui_setting("pin", "333333");
    fake_ui_setting("consent18", "1");
    assert(mkwmp_ui_start(fake_ui_api(), "9.9.9"));
    for (int i = 0; i < 2000; i++) {   // the settings are read
        fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, text, sizeof text);
        if (strstr(text, "Luz on")) break;
        plat_sleep_ms(2);
    }
    assert(fake_ui_build(MKW_UI_NAV_ITEM, "options/support", 1, text, sizeof text));
    fake_ui_press("sup.report");
    for (int i = 0; i < 5000; i++) {
        fake_ui_build(MKW_UI_NAV_ITEM, "options/support", 0, text, sizeof text);
        if (strstr(text, "sup.ready") || strstr(text, "sup.failed")) break;
        plat_sleep_ms(2);
    }
    assert(strstr(text, "sup.ready"));
    // the copies are gone and the logs are as they were
    assert(plat_getenv("MKWMP_DATA_DIR", data, sizeof data) && !there(data, "bug-0.log") && !there(data, "bug-1.log"));
    assert(there(mod, "mkwmp.log") && there(game, "mkwmp-crash-1.dmp"));
    assert(fake_ui_close() == 1);
    printf("test_support: OK\n");
    return 0;
}
