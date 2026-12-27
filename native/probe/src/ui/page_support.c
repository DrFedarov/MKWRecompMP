// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Options > Support: see page_support.h. The settings and mkw.ini are read and written on the core's worker; the
// report's zip is made on a thread of its own (it reads and compresses some megabytes). A build only shows what they
// left.
#include "page_support.h"

#include <string.h>

int mkwmp_debug_setting_on(const char *value) { return value && !strcmp(value, "1"); }

#ifdef MKWMP_BUILTIN
int mkwmp_page_support_register(int order) {
    (void)order;
    return 1;
}
#else

#include "ui.h"

#include "clean.h"

#include "../log.h"
#include "../mkwmp_pin.h"
#include "../online/core.h"
#include "../online/datadir.h"
#include "../online/perflog.h"
#include "../plat_files.h"
#include "plat.h"
#include "account_text.h"
#include "infinity_report.h"

#include <stdio.h>
#include <stdlib.h>

static const struct {
    const char *title, *found_bug, *found_bug_caption, *saving, *failed, *ready, *step_zip, *step_zip_desktop, *open_issue,
        *open_folder, *debug, *debug_caption, *perf, *perf_desc, *next_start, *debug_on, *debug_on_body;
} kSupportEn = {
    .title = K("support.title", "Support"),
    .found_bug = K("support.found_bug", "Found a Bug?"),
    .found_bug_caption = K("support.found_bug_caption", "Saves the logs as a zip on your Desktop and opens a GitHub issue with your versions filled in"),
    .saving = K("support.saving", "Saving the logs…"),
    .failed = K("support.failed", "The logs could not be saved"),
    .ready = K("support.ready", "Bug report ready"),
    .step_zip = K("support.step_zip", "Drag this file into the GitHub issue:"),
    .step_zip_desktop = K("support.step_zip_desktop", "Drag this file from your Desktop into the GitHub issue:"),
    .open_issue = K("support.open_issue", "Open an Issue"),
    .open_folder = K("support.open_folder", "Show in Folder"),
    .debug = K("support.debug", "Debug Mode"),
    .debug_caption = K("support.debug_caption", "Add more information to your logs during your sessions. It is slow and it should be used only for debugging issues."),
    .perf = K("support.perf", "Performance log"),
    .perf_desc = K("support.perf_desc", "Writes frame timings to a file."),
    .next_start = K("support.next_start", "Changes apply the next time the game starts."),
    .debug_on = K("support.debug_on", "Debug mode is on"),
    .debug_on_body = K("support.debug_on_body", "The game will run slower and write much larger logs. Use it only while you investigate a problem."),
};
MKWMP_STR_TABLE(kSupport, kSupportEn)
#define kSupport (*kSupport_get_())

enum { IDLE, WORKING, DONE, FAILED };

static int32_t g_read, g_debug, g_perf = -1;   // g_perf: -1 no mkw.ini to change
static int32_t g_state = IDLE;
static InfinityReport g_out;                   // the worker's, until g_state says DONE or FAILED
static int g_home;                             // the start screen's card is registered

// The start screen's card while Debug Mode is on (it slows the game down: said where Play is)
static void home_update(void) {
    int want = plat_load(&g_debug) && mkwmp_ui_host() == MKW_UI_HOST_LAUNCHER;
    if (want) {
        g_home = ui_home((MkwUiHomeItem){.kind = MKW_UI_HOME_CARD, .id = "debug-mode", UI_TITLE(kSupportEn.debug_on),
                                         UI_SUBTITLE(kSupportEn.debug_on_body), .icon = ui_icon("warning"), .order = 95,
                                         .tone = MKW_UI_TONE_WARN, .page = "options"});
    } else if (g_home) {
        ui_remove(MKW_UI_HOME_ITEM, "debug-mode");
        g_home = 0;
    }
}

static void job_read(void *arg) {
    (void)arg;
    char v[8] = "";
    online_core_setting_get(MKWMP_DEBUG_SETTING, v, sizeof v);
    plat_store(&g_debug, mkwmp_debug_setting_on(v));
    plat_store(&g_perf, perflog_state(NULL));
    plat_store(&g_read, 1);
    home_update();
    ui_invalidate();
}

static void job_write_debug(void *arg) {
    online_core_setting_set(MKWMP_DEBUG_SETTING, arg ? "1" : "0");
    home_update();
}

static void job_write_perf(void *arg) {
    if (!perflog_set(NULL, arg != NULL)) mkwmp_log("support: mkw.ini could not be changed: the performance log stays as it was");
    else mkwmp_log("support: performance log %s from the next start (mkw.ini)", arg ? "on" : "off");
    plat_store(&g_perf, perflog_state(NULL));
    ui_invalidate();
}

// ---- Found a Bug? The SDK's report part packs the files and makes the issue's address (infinity_report.h). Players put the
// zip into a public issue: it gets copies of the logs without IP addresses (clean.h), made in the mod's data folder. A crash's
// minidump stays where it is: it is a piece of the game's memory, where an address can't be found and taken out.
typedef struct {
    char pin[MKWMP_PIN_MAX];   // a PIN or a whole device key: overwritten in the files
    char mod_dir[600], version[160], facts[600];
} Prep;

// The copy of a log that goes into the zip, as its file. 1: it is there.
static int clean_copy(const char *from, char *to, size_t cap, int number, InfinityReportFile *f, const char *in_zip, uint32_t flags) {
    char name[32];
    snprintf(name, sizeof name, "bug-%d.log", number);
    *f = (InfinityReportFile){to, in_zip, flags};
    return mkwmp_data_path(to, cap, name) && mkwmp_clean_copy(from, to);
}

static void report_thread(void *arg) {
    Prep *p = arg;
    log_flush();   // the session's lines so far, in mkwmp.log
    static const struct { const char *file, *in_zip; uint32_t flags; } kFiles[] = {   // from the mod's folder: the game's is two above
        {"mkwmp.log", "mkwmp.log", 0},
        {"../../logs/mkw.log", "mkw-recomp/mkw.log", 0},
        {"../../logs/launcher.log", "mkw-recomp/launcher.log", 0},
        {"../../logs/setup.log", "mkw-recomp/setup.log", 0},
        {"../../logs/warm.log", "mkw-recomp/warm.log", 0},
        {"../../mkw.ini", "mkw-recomp/mkw.ini", 0},
        {"../../setup-state.json", "mkw-recomp/setup-state.json", 0},
        {"../../mkwmp-crash.log", "crash/mkwmp-crash.log", 0},
        {"../../logs/mkw.1.log", "mkw-recomp/mkw.1.log", INFINITY_REPORT_IF_ROOM},
        {"../../logs/mkw.2.log", "mkw-recomp/mkw.2.log", INFINITY_REPORT_IF_ROOM},
        {"../../logs/mkw.3.log", "mkw-recomp/mkw.3.log", INFINITY_REPORT_IF_ROOM},
        {"../../logs/mkw.4.log", "mkw-recomp/mkw.4.log", INFINITY_REPORT_IF_ROOM},
    };
    enum { FILES = sizeof kFiles / sizeof kFiles[0], PERF = 64 };
    static struct { char path[700], in_zip[300]; } copy[FILES + PERF];   // one report at a time (g_state)
    static InfinityReportFile files[FILES + PERF];
    static PlatDirEntry perf[PERF * 2];   // logs/perf/run.prof*: the performance log
    char from[1000];
    int n = 0;
    for (int i = 0; i < FILES; i++) {
        snprintf(from, sizeof from, "%s/%s", p->mod_dir, kFiles[i].file);
        snprintf(copy[n].in_zip, sizeof copy[n].in_zip, "%s", kFiles[i].in_zip);
        n += clean_copy(from, copy[n].path, sizeof copy[n].path, n, &files[n], copy[n].in_zip, kFiles[i].flags);
    }
    snprintf(from, sizeof from, "%s/../../logs/perf", p->mod_dir);
    const int found = plat_list_dir(from, perf, PERF * 2);
    for (int i = 0; i < found && n < FILES + PERF; i++) {
        if (perf[i].dir || strncmp(perf[i].name, "run.prof", 8)) continue;
        snprintf(from, sizeof from, "%s/../../logs/perf/%s", p->mod_dir, perf[i].name);
        snprintf(copy[n].in_zip, sizeof copy[n].in_zip, "perf/%s", perf[i].name);
        n += clean_copy(from, copy[n].path, sizeof copy[n].path, n, &files[n], copy[n].in_zip, INFINITY_REPORT_IF_ROOM);
    }
    char logs[700] = "";
    const int elsewhere = plat_getenv("MKWMP_REPORT_DIR", logs, sizeof logs) && logs[0];   // the tests
    if (!elsewhere) snprintf(logs, sizeof logs, "%s/../../logs", p->mod_dir);
    const char *secrets[1] = {p->pin};
    InfinityReportConfig c = {
        .size = sizeof c, .file_count = (uint32_t)n, .files = files, .id = "mkwmp", .name = "MKWRecompMP", .version = p->version,
        .issues = "https://github.com/anarqz/MKWRecompMP/issues/new?template=bug_report.yml&labels=bug",
        .facts = p->facts, .secrets = secrets, .secret_count = p->pin[0] != 0, .folder = logs, .to_folder = (uint32_t)elsewhere,
    };
    static InfinityReport out;
    memset(&out, 0, sizeof out);
    out.size = sizeof out;
    const int made = infinity_report_make(&c, &out);
    for (int i = 0; i < n; i++) plat_remove(copy[i].path);
    if (made)
        mkwmp_log("support: bug report saved (%u files, %llu bytes%s)", (unsigned)out.files, (unsigned long long)out.bytes,
                  out.left_out ? ", some left out to stay under 25 MB" : "");
    else mkwmp_log("support: bug report not saved: %s", out.error);
    g_out = out;
    plat_store(&g_state, made ? DONE : FAILED);
    if (out.url[0]) ui_open_url(out.url);
    ui_invalidate();
    memset(p, 0, sizeof *p);
    free(p);
}

static void report_failed(const char *why) {
    memset(&g_out, 0, sizeof g_out);
    snprintf(g_out.error, sizeof g_out.error, "%s", why);
    plat_store(&g_state, FAILED);
    ui_invalidate();
}

static void job_report(void *arg) {
    (void)arg;
    Prep *p = calloc(1, sizeof *p);
    if (!p) {
        report_failed("out of memory");
        return;
    }
    char v[8] = "", where[300], server[300], host[600], text[300];
    OnlineSnapshot s;
    online_core_snapshot(&s);
    mkwmp_account_where(&s, text, sizeof text);
    mkwmp_clean(text, where, sizeof where);   // a community server may be a player's own computer
    mkwmp_server_host(s.server, server, sizeof server);
    mkwmp_clean(server, host, sizeof host);
    online_core_setting_get("pin", p->pin, sizeof p->pin);
    online_core_setting_get(MKWMP_DEBUG_SETTING, v, sizeof v);
    snprintf(p->mod_dir, sizeof p->mod_dir, "%s", mkwmp_ui_mod_dir());
    snprintf(p->version, sizeof p->version, "%s, mkw-recomp %s", mkwmp_ui_version(), mkwmp_ui_port_version()[0] ? mkwmp_ui_port_version() : "?");
    snprintf(p->facts, sizeof p->facts, "Network: MKWRecompMP server %s\nAccount: %s\nWhere: %s\nDebug mode: %s\nPerformance log: %s", host,
             !s.has_pin ? "none" : where, mkwmp_ui_host() == MKW_UI_HOST_GAME ? "in the game" : "in the start screen",
             mkwmp_debug_setting_on(v) ? "on" : "off", perflog_state(NULL) == 1 ? "on" : "off");
    if (!plat_thread_start(report_thread, p)) {
        free(p);
        report_failed("no thread to save the logs");
    }
}

static void start_report(void) {
    if (plat_load(&g_state) == WORKING) return;
    plat_store(&g_state, WORKING);
    if (!online_core_post(job_report, NULL)) {
        report_failed("the mod's worker is not running");
    }
}

static void show_folder(void) {
    static InfinityReport zip;   // without the form's address: its folder alone
    zip = g_out;
    zip.url[0] = 0;
    infinity_report_open(&zip);
}

static void build(const MkwUiBuilder *b, void *user) {
    (void)user;
    if (!ui_builder_ok(b)) return;
    if (b->opened) online_core_post(job_read, NULL);
    char line[1400];
    MkwUiIcon file = ui_icon("file"), error = ui_icon("error");

    b->section(b, kSupport.found_bug);
    b->text(b, MKW_UI_TONE_DIM, kSupport.found_bug_caption);
    int state = plat_load(&g_state);
    if (state == WORKING) b->busy(b, kSupport.saving);
    else if (b->button(b, "sup.report", kSupport.found_bug, MKW_UI_BUTTON_PRIMARY)) start_report();
    if (state == DONE) {
        snprintf(line, sizeof line, "%s\n%s", g_out.on_desktop ? kSupport.step_zip_desktop : kSupport.step_zip, g_out.zip);
        b->card(b, "sup.ready", kSupport.ready, line, &file, MKW_UI_TONE_OK);
        if (b->button(b, "sup.issue", kSupport.open_issue, MKW_UI_BUTTON_NORMAL)) ui_open_url(g_out.url);
        if (b->button(b, "sup.folder", kSupport.open_folder, MKW_UI_BUTTON_NORMAL)) show_folder();
    } else if (state == FAILED) {
        b->card(b, "sup.failed", kSupport.failed, g_out.error, &error, MKW_UI_TONE_ERROR);
        if (g_out.url[0] && b->button(b, "sup.issue", kSupport.open_issue, MKW_UI_BUTTON_NORMAL)) ui_open_url(g_out.url);
    }

    if (!plat_load(&g_read)) {
        b->busy(b, TR("about.reading", "Reading..."));
        return;
    }
    b->section(b, kSupport.debug);
    int debug = plat_load(&g_debug) != 0;
    if (b->row_toggle(b, "sup.debug", kSupport.debug, NULL, &debug)) {
        plat_store(&g_debug, debug != 0);
        online_core_post(job_write_debug, (void *)(uintptr_t)(debug != 0));
    }
    b->text(b, MKW_UI_TONE_DIM, kSupport.debug_caption);
    b->text(b, MKW_UI_TONE_DIM, kSupport.next_start);

    b->section(b, kSupport.perf);
    int perf = plat_load(&g_perf);
    if (perf < 0) b->disabled(b, 1);
    int on = perf == 1;
    if (b->row_toggle(b, "sup.perf", kSupport.perf, NULL, &on) && perf >= 0)
        online_core_post(job_write_perf, (void *)(uintptr_t)(on != 0));
    if (perf < 0) b->disabled(b, 0);
    b->text(b, MKW_UI_TONE_DIM, kSupport.perf_desc);
    b->text(b, MKW_UI_TONE_DIM, kSupport.next_start);
}

int mkwmp_page_support_register(int order) {
    plat_store(&g_read, 0);
    plat_store(&g_state, IDLE);
    g_home = 0;
    online_core_post(job_read, NULL);   // the start screen's card is right from the start
    return ui_nav((MkwUiNavItem){.page = "options", .id = "support", UI_LABEL(kSupportEn.title), .icon = ui_icon("file"),
                                 .order = order, .build = build});
}
#endif
