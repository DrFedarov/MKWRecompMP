// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Options > About: see page_about.h. A build copies online/update.c's view and formats text; the check and the
// updater's start are jobs and calls of that file, never of a build's own.
#include "page_about.h"

#include "page_community.h"
#include "ui.h"

#include "../online/core.h"
#include "plat.h"
#include "account_text.h"
#include "infinity_update.h"

#ifdef _WIN32
#include <windows.h>

#include <wchar.h>
#endif
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define REPO_URL "https://github.com/anarqz/MKWRecompMP"
#define CREATOR "Alexandre (anarqz)"
// NobodyPlaysLonelyNow's attribution line and its license (npln/ADDITIONAL-TERMS.md, sections 1 and 3): shown as they
// are, in every language, next to the mod's own license and source.
#define NPLN_URL "https://github.com/InfinityMP/NobodyPlaysLonelyNow"
#define NPLN_CREDIT "Built on NobodyPlaysLonelyNow by anarqz, " NPLN_URL
#define NPLN_LICENSE "GNU AGPL-3.0-or-later + ADDITIONAL-TERMS.md"

// English, one table for the page (the menu language comes from strings.h).
static const struct {
    const char *title, *what, *version, *checking, *latest, *latest_text, *dev, *available, *available_text, *whats_new,
        *install, *install_now, *live_text, *live_text_open, *installed, *installed_text, *installed_reopen, *no_package, *started, *started_text, *check, *channel, *channel_desc, *stable, *alpha,
        *home, *home_text, *in_game, *license, *agpl, *creator, *not_affiliated, *links, *github,
        *github_desc, *details, *runtime, *plugin_api, *running_game, *running_start, *account, *account_desc,
        *account_on, *reading, *not_set_up, *toast_title, *toast_text;
} kAboutEn = {
    .title = K("about.title", "About"),
    .what = K("about.what", "The MKWRecompMP mod: online play for MKW in mkw-recomp on Infinity's servers, "
                            "with friends, voice and camera."),
    .version = K("updates.version", "MKWRecompMP %s"),
    .checking = K("updates.checking", "Looking for a newer version..."),
    .latest = K("about.latest", "You're on the latest version"),
    .latest_text = K("about.latest_text", "MKWRecompMP %s is the newest version."),
    .dev = K("updates.dev", "This is a development build. It is not compared with the releases."),
    .available = K("about.available", "Version %s is available"),
    .available_text = K("updates.available_text", "You have %s."),
    .whats_new = K("updates.whats_new", "What is new"),
    .install = K("updates.install", "Update and restart"),
    .install_now = K("updates.install_now", "Update"),
    .live_text = K("updates.live_text", "Downloading, checking and installing the update. mkw-recomp then closes and opens again by itself."),
    .live_text_open = K("updates.live_text_open", "Downloading, checking and installing the update. The game stays open meanwhile."),
    .installed = K("updates.installed", "MKWRecompMP %s is installed"),
    .installed_text = K("updates.installed_text", "Press Play: the game starts with the new version."),
    .installed_reopen = K("updates.installed_reopen", "Close the game and start it again to use the new version."),
    .no_package = K("updates.no_package", "This release has no package the mod can install by itself. Update MKWRecompMP the way you installed it."),
    .started = K("updates.started", "Updating to MKWRecompMP %s"),
    .started_text = K("updates.started_text", "Close the game now. The update is checked and installed once the game is closed. If the game doesn't start again by itself then, start it yourself."),
    .check = K("updates.check", "Check now"),
    .channel = K("updates.channel", "Update channel"),
    .channel_desc = K("updates.channel_desc", "Stable: finished versions. Alpha: test versions too (release candidates)."),
    .stable = K("updates.stable", "Stable"),
    .alpha = K("updates.alpha", "Alpha"),
    .home = K("updates.home", "MKWRecompMP update"),
    .home_text = K("about.home_text", "Version %s is out. Open Mods > MKWRecompMP > Options > About."),
    .in_game = K("updates.in_game", "The update is installed after the game is closed."),
    .license = K("about.license", "License"),
    .agpl = K("about.agpl", "Free software under the GNU Affero General Public License, version 3 or later (AGPL-3.0-or-later): you "
                            "may use, study, share and change it under that license. It comes with no warranty. Source code: "
                            "https://github.com/anarqz/MKWRecompMP"),
    .creator = K("about.creator", "Created by %s and contributors."),
    .not_affiliated = K("about.not_affiliated", "A fan project, not affiliated with or endorsed by the makers of the game. It contains none of the game's files."),
    .links = K("about.links", "Links"),
    .github = K("about.github", "MKWRecompMP on GitHub"),
    .github_desc = K("about.github_desc", "Opens the project's page in your browser: the source code, the releases and their notes, and where to report a problem."),
    .details = K("about.details", "Details"),
    .runtime = K("about.runtime", "Runs on mkw-recomp %s (\"ui\" extension, version %u)."),
    .plugin_api = K("about.plugin_api", "Plugin API version %u."),
    .running_game = K("about.running_game", "Running in the game."),
    .running_start = K("about.running_start", "Running in the start screen."),
    .account = K("about.account", "Account in this profile"),
    .account_desc = K("about.account_desc", "Reads the mod's settings again."),
    .account_on = K("about.account_on", "%s on %s"),
    .reading = K("about.reading", "Reading..."),
    .not_set_up = K("about.not_set_up", "Not set up"),
    .toast_title = K("about.toast_title", "MKWRecompMP update available"),
    .toast_text = K("about.toast_text", "A new update for MKWRecompMP (version %s) is available. Update it in the mod's options: Mods > MKWRecompMP > Options > About."),
};
MKWMP_STR_TABLE(kAbout, kAboutEn)
#define kAbout (*kAbout_get_())

static int g_home;   // the home card is registered

// The --live update's texts. Windows: the start screen closes and opens again by itself, and Play loads the new mod.
// Elsewhere the updater installs while the game stays open, in the game and in the start screen alike, and the new
// version runs from the game's next start (infinity-sdk/parts, infinity_update.h).
#ifdef _WIN32
#define LIVE_TEXT kAbout.live_text
#define INSTALLED_TEXT kAbout.installed_text
#else
#define LIVE_TEXT kAbout.live_text_open
#define INSTALLED_TEXT kAbout.installed_reopen
#endif

// ---- the updates: the SDK's part (infinity_update.h) finds and installs them
// Its texts are the mod's to translate: they stand in the catalogs under the keys it asks for.
static const char *const kUpdateTexts[] = {
    K("update.feed_memory", "Not enough memory to read the release list."),
    K("update.feed_unreachable", "The release list could not be reached. Check the connection and try again."),
    K("update.feed_http", "The release list could not be read (HTTP %d). Try again later."),
    K("update.feed_bad", "The release list could not be understood."),
    K("update.by_hand", "Install it by hand: download mkwmp-mod-%s.zip from github.com/anarqz/MKWRecompMP/releases and import it in the Mods page."),
    K("update.no_game", "The mod is not in the game's mods folder, so it cannot update itself."),
    K("update.no_write", "The game's folder cannot be written to, so the mod cannot update itself."),
    K("update.updater_failed", "The updater could not be started. Install MKWRecompMP again to repair it."),
    K("update.blocked", "The updater stopped without an answer (code %ld): Windows Security or an antivirus may have blocked or removed mkwmp-updater.exe."),
    K("update.no_answer", "The updater ended without an answer (code %ld)."),
    K("update.install_failed", "The update could not be installed."),
};
static const char *update_text(void *user, const char *key, const char *english) {
    (void)user;
    for (size_t i = 0; i < sizeof kUpdateTexts / sizeof kUpdateTexts[0]; i++)
        if (!strcmp(mkwmp_str_key(kUpdateTexts[i]), key)) return mkwmp_str(kUpdateTexts[i]);
    return english;
}

static void (*volatile g_quit)(void);   // the game's own way to end itself
static int32_t g_asked, g_tell;         // the run's one check: it was asked; its answer is waited for

void mkwmp_about_set_quit(void (*quit)(void)) { g_quit = quit; }

static void view(InfinityUpdate *v) {
    memset(v, 0, sizeof *v);
    v->size = sizeof *v;
    infinity_update_state(v);
}

// The update part has something new (any thread): the page builds again; the start screen's card comes or goes.
static void on_change(void *user) {
    (void)user;
    static PlatLock lock = PLAT_LOCK_INIT;
    static int told;   // an update that was installed at once: said once, wherever the player is
    InfinityUpdate v;
    char text[256];
    view(&v);
    plat_lock(&lock);
    if (v.state == INFINITY_UPDATE_AVAILABLE && mkwmp_ui_host() == MKW_UI_HOST_LAUNCHER) {
        snprintf(text, sizeof text, kAbout.home_text, v.latest);
        g_home = ui_home((MkwUiHomeItem){.kind = MKW_UI_HOME_CARD, .id = "update", UI_TITLE(kAboutEn.home), .subtitle = text,
                                         .icon = ui_icon("download"), .order = 90, .tone = MKW_UI_TONE_INFO, .page = "options"});
    } else if (g_home) {
        ui_remove(MKW_UI_HOME_ITEM, "update");
        g_home = 0;
    }
    if (v.state == INFINITY_UPDATE_INSTALLED && !told) {
        snprintf(text, sizeof text, kAbout.installed, v.latest);
        told = ui_toast(MKW_UI_TONE_OK, "mod-updated", text, INSTALLED_TEXT);
    }
    plat_unlock(&lock);
    // the game's one check answered: a newer version is told once, over whatever the player looks at; pressed (once the
    // overlay is open), the toast opens the mod's options
    if (!v.checking && plat_xchg(&g_tell, 0) && v.state == INFINITY_UPDATE_AVAILABLE) {
        snprintf(text, sizeof text, kAbout.toast_text, v.latest);
        ui_toast_page(MKW_UI_TONE_INFO, "mod-update", kAbout.toast_title, text, "options", 12.0f);
    }
    ui_invalidate();
}

static void job_check_once(void *arg) {
    (void)arg;
    InfinityUpdate v;
    view(&v);
    if (v.state == INFINITY_UPDATE_DEVELOPMENT || v.state >= INFINITY_UPDATE_STARTED) return;
    plat_store(&g_tell, 1);
    if (!infinity_update_check() && !v.checking) on_change(NULL);
}
void mkwmp_about_check_once(void) {
    if (!plat_xchg(&g_asked, 1) && !online_core_post(job_check_once, NULL)) plat_store(&g_asked, 0);
}

static void on_log(void *user, const char *line) {
    (void)user;
    online_core_log("%s", line);
}
static void on_quit(void *user) {
    (void)user;
    void (*quit)(void) = g_quit;
    if (quit) quit();
}

#ifdef _WIN32
// The start screen can't end itself: its window is asked to close, and the updater, which waits for that, starts it again
// with the mod just installed.
static BOOL CALLBACK host_window(HWND w, LPARAM out) {
    DWORD pid = 0;
    wchar_t name[32] = L"";
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
    if (!GetClassNameW(w, name, 32) || wcscmp(name, L"SDL_app")) return TRUE;   // the runtime's own, not a message box
    *(HWND *)out = w;
    return FALSE;
}
static int on_restart(void *user) {
    (void)user;
    HWND w = NULL;
    if (mkwmp_ui_host() != MKW_UI_HOST_LAUNCHER) return 0;
    EnumWindows(host_window, (LPARAM)&w);
    return w && PostMessageW(w, WM_CLOSE, 0, 0) != 0;
}
#else
#define on_restart NULL
#endif

static void updates_start(void) {
    static char data[700];
    char channel[16] = "";
    online_core_setting_get("update_channel", channel, sizeof channel);
    if (!plat_getenv("MKWMP_DATA_DIR", data, sizeof data) || !data[0]) plat_user_data_dir(data, sizeof data, "mkwmp");
    InfinityUpdateConfig c = {
        .size = sizeof c, .version = mkwmp_ui_version(), .mod_folder = mkwmp_ui_mod_dir(), .data_folder = data[0] ? data : NULL,
        // the start screen asks by itself; the game at the first Online Play (mkwmp_about_check_once)
        .flags = (mkwmp_ui_host() == MKW_UI_HOST_LAUNCHER ? INFINITY_UPDATE_ASK : 0u) | (!strcmp(channel, "alpha") ? INFINITY_UPDATE_TRIALS : 0u),
        .changed = on_change, .log = on_log, .quit = g_quit ? on_quit : NULL, .restart = on_restart, .text = update_text,
    };
    if (!infinity_update_open(&c)) online_core_log("update: it could not start");
}

static void job_channel(void *arg) {
    online_core_setting_set("update_channel", arg ? "alpha" : "stable");
    infinity_update_trials(arg != NULL);
}

// The update card and what goes with it: the state of the last check, Update and restart, Check now, the channel.
static void build_update(const MkwUiBuilder *b, const InfinityUpdate *v) {
    char line[400];
    MkwUiIcon download = ui_icon("download");
    switch (v->state) {
    case INFINITY_UPDATE_DEVELOPMENT: b->text(b, MKW_UI_TONE_DIM, kAbout.dev); break;
    case INFINITY_UPDATE_CURRENT:
        snprintf(line, sizeof line, kAbout.latest_text, v->current);
        b->card(b, "upd.current", kAbout.latest, line, &download, MKW_UI_TONE_OK);
        break;
    case INFINITY_UPDATE_FAILED: b->text(b, MKW_UI_TONE_WARN, v->error); break;
    case INFINITY_UPDATE_STARTED:
        snprintf(line, sizeof line, kAbout.started, v->latest);
        b->card(b, "upd.started", line, v->at_once ? LIVE_TEXT : kAbout.started_text, &download, MKW_UI_TONE_INFO);
        break;
    case INFINITY_UPDATE_INSTALLED:
        snprintf(line, sizeof line, kAbout.installed, v->latest);
        b->card(b, "upd.installed", line, INSTALLED_TEXT, &download, MKW_UI_TONE_OK);
        break;
    case INFINITY_UPDATE_AVAILABLE: {
        char title[120];
        snprintf(title, sizeof title, kAbout.available, v->latest);
        snprintf(line, sizeof line, kAbout.available_text, v->current);
        b->card(b, "upd.available", title, line, &download, MKW_UI_TONE_INFO);
        if (v->error[0]) b->text(b, MKW_UI_TONE_WARN, v->error);
        if (v->can_install) {
#ifdef _WIN32
            if (b->host == MKW_UI_HOST_GAME) b->text(b, MKW_UI_TONE_DIM, kAbout.in_game);
            const char *label = kAbout.install;   // the start screen closes and opens again too (on_restart)
#else
            const char *label = kAbout.install_now;   // installed while the game stays open (LIVE_TEXT)
#endif
            if (b->button(b, "upd.install", label, MKW_UI_BUTTON_PRIMARY)) infinity_update_install();
        } else {
            b->text(b, MKW_UI_TONE_DIM, kAbout.no_package);
        }
        if (v->notes[0]) {
            b->section(b, kAbout.whats_new);
            b->text(b, MKW_UI_TONE_NORMAL, v->notes);
        }
        break;
    }
    default: break;
    }
    if (v->checking) b->busy(b, kAbout.checking);
    if (v->state == INFINITY_UPDATE_DEVELOPMENT || v->state >= INFINITY_UPDATE_STARTED) return;
    if (v->checking) b->disabled(b, 1);
    if (b->button(b, "upd.check", kAbout.check, MKW_UI_BUTTON_NORMAL) && !v->checking) infinity_update_check();
    const char *names[2] = {kAbout.stable, kAbout.alpha};
    int channel = v->trials != 0;
    if (b->row_choice(b, "upd.channel", kAbout.channel, kAbout.channel_desc, names, 2, &channel) && !v->checking)
        online_core_post(job_channel, channel == 1 ? (void *)1 : NULL);
    if (v->checking) b->disabled(b, 0);
}

static void build_about(const MkwUiBuilder *b, void *user) {
    (void)user;
    if (!ui_builder_ok(b)) return;
    InfinityUpdate v;
    view(&v);
    OnlineSnapshot s;
    online_core_snapshot(&s);
    char line[400], title[120];
    MkwUiIcon info = ui_icon("info");

    b->section(b, kAbout.title);
    snprintf(title, sizeof title, kAbout.version, mkwmp_ui_version());
    b->card(b, "about.mod", title, kAbout.what, &info, MKW_UI_TONE_NORMAL);
    b->text(b, MKW_UI_TONE_DIM, TR("about.infinitymp", "MKWRecompMP is part of InfinityMP, an initiative that brings online play to games "
                                                       "through mods."));
    build_update(b, &v);

    b->section(b, kAbout.license);
    b->text(b, MKW_UI_TONE_NORMAL, kAbout.agpl);
    snprintf(line, sizeof line, kAbout.creator, CREATOR);
    b->text(b, MKW_UI_TONE_NORMAL, line);
    b->text(b, MKW_UI_TONE_NORMAL, NPLN_CREDIT);
    b->text(b, MKW_UI_TONE_DIM, NPLN_LICENSE);
    if (b->row_action(b, "about.npln", "NobodyPlaysLonelyNow", "github.com/InfinityMP/NobodyPlaysLonelyNow", NULL)) ui_open_url(NPLN_URL);
    b->text(b, MKW_UI_TONE_DIM, kAbout.not_affiliated);

    b->section(b, kAbout.links);
    if (b->row_action(b, "about.github", kAbout.github, "github.com/anarqz/MKWRecompMP", kAbout.github_desc)) ui_open_url(REPO_URL);
    if (b->row_action(b, "about.discord", TR("community.title", "MKWRecompMP on Discord"), "discord.gg/8G8DEZ9Ukr", NULL))
        ui_open_url(MKWMP_COMMUNITY_URL);

    b->section(b, kAbout.details);
    snprintf(line, sizeof line, kAbout.runtime, mkwmp_ui_port_version()[0] ? mkwmp_ui_port_version() : "?", (unsigned)mkwmp_ui_ext_version());
    b->text(b, MKW_UI_TONE_DIM, line);
    if (mkwmp_ui_plugin_api()) {
        snprintf(line, sizeof line, kAbout.plugin_api, (unsigned)mkwmp_ui_plugin_api());
        b->text(b, MKW_UI_TONE_DIM, line);
    }
    b->text(b, MKW_UI_TONE_DIM, b->host == MKW_UI_HOST_GAME ? kAbout.running_game : kAbout.running_start);
    // the account the settings hold (read by the core's worker; the row asks it to read again)
    if (!s.account_read) snprintf(line, sizeof line, "%s", kAbout.reading);
    else if (!s.name[0] || !s.has_pin) snprintf(line, sizeof line, "%s", kAbout.not_set_up);
    else {
        mkwmp_account_where(&s, title, sizeof title);
        snprintf(line, sizeof line, kAbout.account_on, s.name, title);
    }
    if (b->row_action(b, "about.account", kAbout.account, line, kAbout.account_desc)) online_core_reload();
}

// The page "update-required": opened by itself when the server refuses the seat to an outdated mod
// (mkwmp_about_update_required): why, then the same update card as Options > About, with its Update button.
static const char *const kNeedTitle = K("updates.need_title", "Update to play online");
static const char *const kNeedText = K("updates.need_text", "You need the latest version of MKWRecompMP to play online. "
                                                             "Update below, then start the game again. You can still play offline.");

static void build_required(const MkwUiBuilder *b, void *user) {
    (void)user;
    if (!ui_builder_ok(b)) return;
    InfinityUpdate v;
    view(&v);
    MkwUiIcon shield = ui_icon("shield");
    b->card(b, "need.why", mkwmp_str(kNeedTitle), mkwmp_str(kNeedText), &shield, MKW_UI_TONE_WARN);
    build_update(b, &v);
}

enum { REQUIRED_EVERY_MS = 60 * 1000 };
static uint64_t g_required_at;

const char *mkwmp_about_need_text(void) { return mkwmp_str(kNeedText); }

void mkwmp_about_update_required(void) {
    uint64_t now = plat_ms(), at = __atomic_load_n(&g_required_at, __ATOMIC_SEQ_CST);
    if (at && now - at < REQUIRED_EVERY_MS) return;   // the game asks again at once: one page, not one per try
    if (!__atomic_compare_exchange_n(&g_required_at, &at, now, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    InfinityUpdate v;
    view(&v);
    // the Update button needs the newest release known: ask now unless that answer is here or coming
    if (!v.checking && v.state != INFINITY_UPDATE_DEVELOPMENT && v.state < INFINITY_UPDATE_AVAILABLE) infinity_update_check();
    mkwmp_community_show_page("update-required");
}

int mkwmp_page_about_register(int order) {
    g_home = 0;
    ui_page((MkwUiPage){.layout = MKW_UI_LAYOUT_CONTENT, .id = "update-required", UI_TITLE(kNeedTitle), .build = build_required,
                        .present = MKW_UI_PRESENT_DRAWER, .icon = ui_icon("download")});
    int ok = ui_nav((MkwUiNavItem){.page = "options", .id = "about", UI_LABEL(kAboutEn.title), .icon = ui_icon("info"),
                                   .order = order, .build = build_about});
    online_core_on_stop(infinity_update_close);   // the mod's UI closes
    updates_start();
    on_change(NULL);   // what the kept answer says
    return ok;
}
