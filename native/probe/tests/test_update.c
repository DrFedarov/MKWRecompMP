// Options > About with its update card (work package M11 of docs/native-ui/PHASE3-MOD-ONLINE.md): ui/page_about.c over
// the Infinity SDK's part for updates (infinity-sdk/parts, infinity_update.h), against the fake "ui" extension
// (fake_ui.h) and a fake release list on 127.0.0.1 (tests/fake_release.py serve: its address is the first argument, an
// empty folder the second). Never GitHub, never a real server; nothing is installed.
//
//   python native/probe/build_plugin.py --test-ui        (also part of --test on Linux)
//
//   - a development build asks nothing; the start screen of an installed mod asks by itself, and its answer is kept;
//   - the page per state, the home card, the notes (this version's section only), the channel in the settings;
//   - a mod that can't install by itself says why, and how to do it by hand; a release without the mod's package; a
//     list that can't be read;
//   - the game's one check when Online Play opens: a toast that opens the options, once per run;
//   - the page "Update to play online".
// The part and the updater themselves are tested where they are: infinity-sdk/parts/parts.py test.
#undef NDEBUG
#include "fake_ui.h"

#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/ui/page_about.h"
#include "../src/ui/ui.h"
#include "infinity_update.h"
#include "plat.h"
#include "plat_http.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define UPDATER_FILE "mkwmp-updater.exe"
#define START_INSTALL "Update and restart"   // the start screen closes and opens again too
#else
#define UPDATER_FILE "mkwmp-updater.sh"
#define START_INSTALL "Update"
#endif
// The text that ends every refusal or failure of the updater: the way by hand, for the release found (1.1.0 here)
#define BY_HAND "Install it by hand: download mkwmp-mod-1.1.0.zip from github.com/InfinityMP/MKWRecompMP/releases and import it in the Mods page."

static char g_text[16384], g_base[128], g_mod[700];
static int g_quits;
static void fake_quit(void) { g_quits++; }

static int hits(void) {
    char url[200], body[200];
    snprintf(url, sizeof url, "%s/hits", g_base);
    PlatHttpResult r = plat_http("GET", url, NULL, NULL, body, sizeof body, 10000);
    const char *n = strstr(body, "\"hits\":");
    assert(r.status == 200 && n);
    return atoi(n + 7);
}
static void api(const char *scenario) {
    char url[200];
    snprintf(url, sizeof url, "%s/%s", g_base, scenario);
    plat_setenv("MKWMP_UPDATE_API", url);
}
static void start(uint32_t host, const char *version) {
    fake_ui_reset(host, g_mod);
    assert(mkwmp_ui_start(fake_ui_api(), version));
}
static InfinityUpdate settled(void) {   // once no check runs
    for (uint64_t until = plat_ms() + 30000;; plat_sleep_ms(2)) {
        InfinityUpdate v = {.size = sizeof v};
        assert(infinity_update_state(&v) && plat_ms() < until);
        if (!v.checking) return v;
    }
}
static int has(const char *line) {
    for (int i = 0; i < 500; i++, plat_sleep_ms(2)) {
        assert(fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, g_text, sizeof g_text) > 0);
        if (strstr(g_text, line)) return 1;
    }
    fprintf(stderr, "no\n%s\nin\n%s\n", line, g_text);
    return 0;
}
static int without(const char *line) { return fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, g_text, sizeof g_text) > 0 && !strstr(g_text, line); }
static void press(const char *id) {
    fake_ui_press(id);
    fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, g_text, sizeof g_text);
}
// The registrations hold line (want 1) or do not (want 0), now or within a moment
static int registered(const char *line, int want) {
    for (int i = 0; i < 2000; i++, plat_sleep_ms(2)) {
        fake_ui_dump(g_text, sizeof g_text);
        if ((strstr(g_text, line) != NULL) == want) return 1;
    }
    return 0;
}
static void put(const char *name, const char *text) {
    char path[900];
    snprintf(path, sizeof path, "%s/%s", g_mod, name);
    assert(plat_write_private(path, text, strlen(text)));
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3 || strncmp(argv[1], "http://127.0.0.1:", 17)) {
        fprintf(stderr, "usage: test_update http://127.0.0.1:<port of tests/fake_release.py serve> <an empty folder>\n");
        return 2;
    }
    snprintf(g_base, sizeof g_base, "%s", argv[1]);
    // the mod in a folder that isn't the game's mods folder: whatever is pressed, no updater is started
    char data[700];
    snprintf(g_mod, sizeof g_mod, "%s/elsewhere/mkwmp", argv[2]);
    snprintf(data, sizeof data, "%s/data", argv[2]);
    assert(plat_mkdirs(g_mod) && plat_mkdirs(data));
    mkwmp_data_dir_set(data);
    plat_setenv("MKWMP_DATA_DIR", data);
    put("mod.json", "{\"version\": \"1.0.0\"}");
    put(UPDATER_FILE, "the updater");
    api("newer");

    // ---- a development build: nothing is asked, nothing can be
    int asked = hits();
    start(MKW_UI_HOST_LAUNCHER, "dev");
    assert(settled().state == INFINITY_UPDATE_DEVELOPMENT && has("text dim \"This is a development build. It is not compared with the releases.\"\n"));
    assert(without("upd.check") && fake_ui_close() == 1 && hits() == asked);

    // ---- the start screen of an installed release asks by itself
    start(MKW_UI_HOST_LAUNCHER, "1.0.0");
    InfinityUpdate v = settled();
    assert(v.state == INFINITY_UPDATE_AVAILABLE && !strcmp(v.latest, "1.1.0") && v.can_install && hits() == asked + 1);
    assert(has("card upd.available \"Version 1.1.0 is available\" \"You have 1.0.0.\" icon=download info\n"
               "button upd.install \"" START_INSTALL "\" primary\nsection \"What is new\"\n") &&
           has("Faster friends list") && without("old notes") && has("button upd.check \"Check now\" normal\n"));
    assert(registered("home update card \"MKWRecompMP update\" \"Version 1.1.0 is out. Open Mods > MKWRecompMP > Options > About.\" icon=download page=options order=90 tone=info\n", 1));
    // it can't install itself here: why, and how to do it by hand
    press("upd.install");
    assert(has("text warn \"The mod is not in the game's mods folder, so it cannot update itself. " BY_HAND "\"\n") && has("button upd.install"));
    assert(fake_ui_close() == 1);
    // the answer is kept: the next start asks nothing; another version has no answer yet
    start(MKW_UI_HOST_LAUNCHER, "1.0.0");
    assert(settled().state == INFINITY_UPDATE_AVAILABLE && hits() == asked + 1);
    assert(fake_ui_close() == 1);
    printf("start screen: a development build, the check by itself, its card, a kept answer, the way by hand\n");

    // ---- the channel, kept in the settings as before 2.1.0
    start(MKW_UI_HOST_LAUNCHER, "1.0.0");
    settled();
    fake_ui_value_int("upd.channel", 1);
    fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, g_text, sizeof g_text);
    assert(has("\"Version 1.2.0-rc.1 is available\"") && fake_ui_setting_is("update_channel", "alpha") &&
           has("row_choice upd.channel \"Update channel\" 1 [Stable|Alpha]\n"));
    assert(fake_ui_close() == 1);
    fake_ui_reset(MKW_UI_HOST_LAUNCHER, g_mod);
    fake_ui_setting("update_channel", "alpha");   // read at the start
    assert(mkwmp_ui_start(fake_ui_api(), "1.0.0"));
    v = settled();
    assert(v.trials && !strcmp(v.latest, "1.2.0-rc.1"));
    fake_ui_value_int("upd.channel", 0);
    fake_ui_build(MKW_UI_NAV_ITEM, "options/about", 0, g_text, sizeof g_text);
    assert(has("\"Version 1.1.0 is available\"") && fake_ui_setting_is("update_channel", "stable"));
    // no package of the mod's own in the release; the latest; a list that can't be read or understood
    api("nopackage");
    press("upd.check");
    assert(has("\"Version 1.3.0 is available\"") && without("upd.install"));
    api("current");
    press("upd.check");
    assert(has("card upd.current \"You're on the latest version\"") && registered("home update", 0));
    assert(fake_ui_close() == 1);
    api("broken");
    start(MKW_UI_HOST_GAME, "1.0.1");
    press("upd.check");
    assert(has("text warn \"The release list could not be read (HTTP 500). Try again later.\"\n"));
    api("garbage");
    press("upd.check");
    assert(has("text warn \"The release list could not be understood.\"\n"));
    assert(fake_ui_close() == 1);
    printf("the channel, Check now, a release without the package, the latest version, a list that can't be read\n");

    // ---- the game: nothing by itself, one check when Online Play opens, said once
    api("newer");
    asked = hits();
    mkwmp_about_set_quit(fake_quit);
    start(MKW_UI_HOST_GAME, "1.0.2");
    assert(settled().state == INFINITY_UPDATE_NONE && hits() == asked);
    mkwmp_about_check_once();
    assert(registered("toast mod-update info", 1) && hits() == asked + 1 && strstr(g_text, "(version 1.1.0) is available"));
    int toasts = fake_ui_count(MKW_UI_TOAST);
    mkwmp_about_check_once();
    plat_sleep_ms(200);
    assert(hits() == asked + 1 && fake_ui_count(MKW_UI_TOAST) == toasts && registered("home update", 0) && !g_quits);
    // a server that wants a newer mod: the page that says so, with the update on it
    mkwmp_about_update_required();
    assert(fake_ui_opened() && !strcmp(fake_ui_opened(), "update-required"));
    assert(fake_ui_build(MKW_UI_PAGE, "update-required", 1, g_text, sizeof g_text) > 0 && strstr(g_text, "\"Version 1.1.0 is available\"") &&
           strstr(g_text, mkwmp_about_need_text()));
    assert(fake_ui_close() == 1);
    printf("the game: one check when Online Play opens, its toast, the page for a server that wants a newer mod\n");
    printf("test_update: OK\n");
    return 0;
}
