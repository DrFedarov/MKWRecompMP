// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
//! The MKWMP server, `server` (`server.exe` on Windows): NobodyPlaysLonelyNow's server program (`npln/rust/server`, which says
//! what its commands are) as MKWMP, with MKW's rules, the players' VR (`vr.db` beside the lobby's `server.toml`, or
//! the file `MKWMP_VR_DB` names), and the time trials' records and ghosts (`records.db` and `ghosts/` beside `vr.db`;
//! the ghost port, [`ghosts`]).

mod ghosts;

use npln_server::Game;
use seat::roster::Words;

/// What the seat server calls a race that is being run: the words this server has used since 2.0, which released mods and
/// status pages read.
const WORDS: Words = Words { playing: "racing", started_at: "raceStartedAt", ended_at: "raceEndedAt", map: "course" };

#[tokio::main]
async fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let rules = mkwmp_rules::WorldRules::with_records(mkwmp_rules::vr::for_command(&args), mkwmp_rules::records::Records::for_command(&args));
    if let Some(config) = ghosts::config_for(&args) {
        tokio::spawn(ghosts::serve(config, rules.records()));
    }
    // A new release no longer refuses older mods (Alex, 2026-12-19: updates are required only for breaking changes).
    // The minimum is `[seats] min_mod_version` in the server's config, raised when a release breaks older mods.
    let seats = seat::Options { words: WORDS, ..Default::default() };
    npln_server::run_game(mkwmp_rules::PRODUCT, Game::Npln(std::sync::Arc::new(rules)), seats).await
}
