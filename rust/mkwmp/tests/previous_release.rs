//! The server in the place of the released one, with the released one's files and settings: whoever plays the released
//! mod goes on as before, and the released server still opens what this one leaves (to go back).
//!
//! It needs a released server program, so it does nothing unless `MKWMP_PREVIOUS_SERVER` names one:
//!
//!   MKWMP_PREVIOUS_SERVER=/path/to/server cargo test -p mkwmp --test previous_release -- --nocapture
//!
//! Made-up players, everything on this machine: an Identity Provider, a stand-in for the server list, and the seat server
//! and the lobby with a public server's settings.

mod common;

use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use common::*;
use lobby::value::{Document, Fields, Value};
use lobby::wire::{self, Msg};
use serde_json::{json, Value as Json};

/// The address the made-up server is known by: passes are made out to it, nobody connects to it.
const PUBLIC: &str = "https://play.example.net";
/// The released mod's version, which is also the least the public server takes.
const RELEASED: &str = "2.0.21";
const TRIALS: &str = "tenants/t-e96531c6-lp1/categories/TimeAttack_123/seasons/current";
const GSS: &str = "/nn.npln.matchmaking.v1.GameSessionService/";
const PLAYERS: [&str; 4] = ["Ana", "Bia", "Cid", "Dio"];
const S5: Duration = Duration::from_secs(5);

struct Running(Child);

impl Drop for Running {
    fn drop(&mut self) {
        let _ = self.0.kill();
        let _ = self.0.wait();
    }
}

type Announced = Arc<Mutex<Vec<(String, Json)>>>;

struct Site {
    dir: PathBuf,
    cert: rcgen::CertifiedKey,
    announced: Announced,
    idp: u16,
    seat: u16,
    npln: u16,
    gamesync: u16,
    nat: u16,
    ugc: u16,
}

impl Drop for Site {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

fn wait_for(port: u16, log: &Path) {
    for _ in 0..200 {
        if std::net::TcpStream::connect(("127.0.0.1", port)).is_ok() {
            return;
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    panic!("nothing on port {port}: {}", std::fs::read_to_string(log).unwrap_or_default());
}

impl Site {
    async fn new() -> Self {
        let dir = std::env::temp_dir().join(format!("mkwmp-previous-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let cert = rcgen::generate_simple_self_signed(vec!["lobby.test".into()]).unwrap();
        std::fs::write(dir.join("cert.pem"), cert.cert.pem()).unwrap();
        std::fs::write(dir.join("key.pem"), cert.key_pair.serialize_pem()).unwrap();
        std::fs::write(dir.join("secret"), [7u8; 32]).unwrap();
        for (file, text) in [
            ("lobby-tokens.txt", "lt-previous-release-test-0123456789\n"),
            ("stats-token.txt", "st-previous-release-test-0123456789\n"),
            ("admin-token.txt", "at-previous-release-test-0123456789\n"),
            // Fixed test keys: the seat server's (`server keygen t1`), the Identity Provider's and the server list's.
            ("seat.key", "G7pdXMxFuREdTbldNlub-3RQ2ihATuJMBrfdG9Tx7AY\n"),
            ("id.key", "BQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQU\n"),
            ("list.key", "BgYGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgY\n"),
        ] {
            std::fs::write(dir.join(file), text).unwrap();
        }
        let announced: Announced = Default::default();
        let list = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let list_port = list.local_addr().unwrap().port();
        let kept = announced.clone();
        let app = axum::Router::new().fallback(move |uri: axum::http::Uri, body: String| {
            let kept = kept.clone();
            async move {
                if let Ok(b) = serde_json::from_str(&body) {
                    kept.lock().unwrap().push((uri.path().to_string(), b));
                }
                axum::Json(json!({"ok": true}))
            }
        });
        tokio::spawn(async move { axum::serve(list, app).await.unwrap() });
        let s = Self { dir, cert, announced, idp: free_port(), seat: free_port(), npln: free_port(), gamesync: free_port(), nat: free_udp(), ugc: free_port() };
        let (turn, voice) = (free_udp(), free_udp());
        let Site { idp, seat, npln, gamesync, nat, .. } = &s;
        std::fs::write(
            s.dir.join("identity.toml"),
            format!(
                r#"
[identity]
name = "Test network"
bind = "127.0.0.1:{idp}"
public_url = "http://127.0.0.1:{idp}"
[token]
kid = "id1"
private_key_file = "id.key"
[registry]
file = "identity.db"
[games]
mkwmp = "MKWRecompMP"
[game_aliases]
mkwrecompmp = "mkwmp"
"#
            ),
        )
        .unwrap();
        // The public server's settings, but for the addresses and a shorter wait for a match.
        let server = format!(
            r#"
[server]
name = "mkwmp"
bind = "127.0.0.1:{npln}"
[seats]
capacity = 50
bind = "127.0.0.1:{seat}"
max_queue = 500
heartbeat_secs = 20
seat_timeout_secs = 60
queue_poll_secs = 5
queue_timeout_secs = 30
lobby_endpoint = "127.0.0.1:{npln}"
lobby_tokens_file = "lobby-tokens.txt"
stats_token_file = "stats-token.txt"
min_mod_version = "{RELEASED}"
[registry]
file = "registry.db"
reserved_names = ["admin"]
expire_days = 30
admin_token_file = "admin-token.txt"
[ticket]
kid = "t1"
private_key_file = "seat.key"
public_keys = ["t1:ffHoVXEaR0CTOos3YCcffxs6uVsmPT7Vp2y3zcI025w"]
ttl_secs = 43200
[lobby]
host = "127.0.0.1"
public_host = "127.0.0.1"
npln_port = {npln}
gamesync_port = {gamesync}
turn_port = {turn}
voice_port = {voice}
nat_port = {nat}
require_ticket = true
roster_url = "http://127.0.0.1:{seat}"
roster_token_file = "lobby-tokens.txt"
roster_secs = 1
gamesync_host = "lobby.test"
token_secret_file = "secret"
ban_enforce = false
ban_queue_file = "lobby-bans-pending.json"
[lobby.policy]
gather_secs = 1
join_at_start_secs = 900
intermission_joins = false
late_join_spacing_secs = 5
host_by_connection = true
[privacy]
enforce = false
[tls]
cert = "cert.pem"
key = "key.pem"
"#
        );
        std::fs::write(s.dir.join("own-accounts.toml"), &server).unwrap();
        let network = format!(
            r#"
[announce]
beholder_url = "http://127.0.0.1:{list_port}"
endpoint = "{PUBLIC}"
name = "Test server"
region = "sa-east"
key_file = "list.key"
[identity]
url = "http://127.0.0.1:{idp}"
internal_url = "http://127.0.0.1:{idp}"
also_issuer = ["https://id.example.org"]
"#
        );
        std::fs::write(s.dir.join("server.toml"), server + &network).unwrap();
        s
    }

    fn run(&self, program: &Path, command: &str, config: &str, port: u16) -> Running {
        let log = self.dir.join(format!("{command}.log"));
        let out = std::fs::File::options().create(true).append(true).open(&log).unwrap();
        let child = Command::new(program)
            .args([command, self.dir.join(config).to_str().unwrap()])
            .env("MKWMP_VR_DB", self.dir.join("vr.db"))
            .env("MKWMP_UGC_PORT", self.ugc.to_string())
            .env("MKWMP_UGC_HOST", "lobby.test")
            .stdin(Stdio::null())
            .stdout(out.try_clone().unwrap())
            .stderr(out)
            .spawn()
            .unwrap();
        let child = Running(child);
        wait_for(port, &log);
        if command == "lobby" {
            wait_for(self.npln, &log);
            wait_for(self.gamesync, &log);
        }
        child
    }

    /// `server admin <args>` on the server that keeps its own accounts.
    fn admin(&self, program: &Path, args: &[&str]) {
        let out = Command::new(program).arg("admin").args(args).arg("--config").arg(self.dir.join("own-accounts.toml")).output().unwrap();
        assert!(out.status.success(), "admin {args:?}: {}", String::from_utf8_lossy(&out.stderr));
    }

    /// Every row of the databases, and every ghost.
    fn files(&self, only: &[&str]) -> Rows {
        let mut all = Rows::new();
        for db in only {
            let c = rusqlite::Connection::open(self.dir.join(db)).unwrap();
            let tables: Vec<String> = c
                .prepare("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'")
                .unwrap()
                .query_map([], |r| r.get(0))
                .unwrap()
                .map(Result::unwrap)
                .collect();
            for t in tables {
                let mut q = c.prepare(&format!("SELECT * FROM \"{t}\"")).unwrap();
                let columns: Vec<String> = q.column_names().into_iter().map(String::from).collect();
                let rows = q
                    .query_map([], |r| Ok(columns.iter().enumerate().map(|(i, n)| (n.clone(), format!("{:?}", r.get_ref(i).unwrap()))).collect()))
                    .unwrap()
                    .map(Result::unwrap)
                    .collect();
                all.insert(format!("{db}: {t}"), rows);
            }
        }
        if only.contains(&"records.db") {
            let ghosts = std::fs::read_dir(self.dir.join("ghosts")).unwrap().map(|f| {
                let f = f.unwrap();
                BTreeMap::from([("name".to_string(), format!("{:?}", f.file_name())), ("bytes".to_string(), format!("{:?}", std::fs::read(f.path()).unwrap()))])
            });
            all.insert("ghosts/".into(), ghosts.collect());
        }
        all
    }
}

/// Table -> its rows, each column's name -> its value.
type Rows = BTreeMap<String, Vec<BTreeMap<String, String>>>;

/// Every row of `before` is in `after`, with the same value in each of its columns; new tables and columns may be there.
fn all_there(before: &Rows, after: &Rows, when: &str) {
    for (table, rows) in before {
        let now = after.get(table).unwrap_or_else(|| panic!("{when}: {table} is gone"));
        assert_eq!(rows.len(), now.len(), "{when}: {table}");
        for row in rows {
            assert!(now.iter().any(|n| row.iter().all(|(k, v)| n.get(k) == Some(v))), "{when}: {table} lost or changed {row:?}");
        }
    }
}

/// What an answer is made of: each field's path with the kind of its value. An empty list says nothing of its items.
fn shape(v: &Json, at: &str, out: &mut BTreeSet<String>) {
    match v {
        Json::Object(o) => o.iter().for_each(|(k, v)| shape(v, &format!("{at}.{k}"), out)),
        Json::Array(a) => {
            out.insert(format!("{at}: list"));
            a.iter().for_each(|v| shape(v, &format!("{at}[]"), out));
        }
        Json::Null => drop(out.insert(format!("{at}: null"))),
        Json::Bool(_) => drop(out.insert(format!("{at}: bool"))),
        Json::Number(_) => drop(out.insert(format!("{at}: number"))),
        Json::String(_) => drop(out.insert(format!("{at}: text"))),
    }
}

/// What the released mod reads, by what it asked.
type Answers = BTreeMap<&'static str, BTreeSet<String>>;

fn keep(answers: &mut Answers, what: &'static str, v: &Json) {
    shape(v, "", answers.entry(what).or_default());
}

struct Seated {
    game: Player,
    session: String,
    key: String,
}

/// A game that is signed in; `new`: with the pass and the version of the mod that uses Infinity's SDK.
async fn take_seat(s: &Site, pin: &str, name: &str, new: bool, answers: &mut Answers) -> Seated {
    let signed_in = seat_call(s.idp, "POST", "/identity/v1/presence", None, &json!({"name": name, "pin": pin}).to_string());
    let bearer = signed_in["token"].as_str().unwrap_or_else(|| panic!("{name} signs in: {signed_in}"));
    // As the SDK does: it names the game to an Identity Provider that says who signed in by their account.
    let ask = if new && signed_in["uid"].is_string() { json!({"aud": PUBLIC, "game": "mkwmp"}) } else { json!({"aud": PUBLIC}) };
    let pass = seat_call(s.idp, "POST", "/identity/v1/tokens", Some(bearer), &ask.to_string());
    let pass = pass["token"].as_str().unwrap_or_else(|| panic!("{name}'s pass: {pass}"));
    let old = seat_call(s.seat, "POST", "/seat/v1/sessions", None, &json!({"identityToken": pass, "modVersion": "2.0.20"}).to_string());
    assert_eq!(old["error"]["code"], "UPDATE_REQUIRED", "{old}");
    let version = if new { "2.1.0" } else { RELEASED };
    let seat = seat_call(s.seat, "POST", "/seat/v1/sessions", None, &json!({"identityToken": pass, "modVersion": version}).to_string());
    assert_eq!(seat["state"], "seated", "{name}: {seat}");
    let (session, key) = (seat["sessionId"].as_str().unwrap().to_string(), seat["sessionKey"].as_str().unwrap().to_string());
    let here = format!("/seat/v1/sessions/{session}");
    let poll = seat_call(s.seat, "GET", &here, Some(&key), "");
    assert_eq!(poll["state"], "seated", "{poll}");
    // The pass renewed while the player is seated: 204, so no answer to read, and the seat stays.
    let renewed = seat_call(s.seat, "PUT", &format!("{here}/identity"), Some(&key), &json!({"identityToken": pass}).to_string());
    assert!(renewed.is_null(), "{renewed}");
    if !new {
        keep(answers, "a seat", &seat);
        keep(answers, "a seat's poll", &poll);
    }
    let game = sign_in(s.npln, &s.cert, seat["ticket"]["token"].as_str().expect("a ticket")).await;
    Seated { game, session, key }
}

async fn friends_in_game(p: &mut Player) -> Vec<String> {
    let me = Msg::new().bytes(1, "tenants/current/users/current").into_bytes();
    let (mut r, _send) = Replies::open(&mut p.npln, "/nn.npln.friends.v1.Friends/SubscribeFriendUsers", Some(&p.token), &me, true).await;
    let first = r.next(Duration::from_secs(25)).await.expect("the friend list");
    let user = |g: &&[u8]| wire::str_field(wire::bytes_field(g, 2).unwrap().unwrap(), 2).unwrap().unwrap();
    wire::repeated_bytes(&first, 1).unwrap().iter().map(|g| user(g).rsplit('/').next().unwrap().to_string()).collect()
}

/// The VR the game shows of a player: (raw, as shown, races).
async fn vr(p: &mut Player, uid: &str) -> (f64, i64, i64) {
    let name = format!("@@drppr_ga_scopes/normal/@@drppr_ga_users/{uid}/@@drppr_ga_profiles/Data");
    let r = unary(&mut p.npln, "/nn.npln.ugcstore.v1.Ugcstore/BulkGetDocuments", Some(&p.token), &Msg::new().bytes(2, name).into_bytes()).await;
    let doc = wire::bytes_field(&r, 1).unwrap().unwrap();
    let f = Fields::decode(wire::bytes_field(doc, 2).unwrap().unwrap()).unwrap();
    let Some(Value::Double(raw)) = f.get("Rating") else { panic!("{f:?}") };
    (*raw, f.get("RatingDisplay").and_then(Value::as_int).unwrap(), f.get("RaceCount").and_then(Value::as_int).unwrap())
}

/// The player's Gamesync session: its stream and its number there.
async fn enter(s: &Site, p: &Player) -> (Replies, h2::SendStream<bytes::Bytes>, i64, h2::client::SendRequest<bytes::Bytes>) {
    let mut gs = h2c(s.gamesync).await;
    unary(&mut gs, ISSUE, Some(&p.token), &Msg::new().bytes(1, format!("userSessions/{}", p.uid)).bytes(2, &p.uid).0).await;
    let target = Msg::new().bytes(1, "userSessions/current/targets/1").msg(2, &Msg::new().bytes(1, format!("docs/__us/{}", p.uid)));
    let first = Msg::new().bytes(1, "userSessions/current").msg(3, &Msg::new().msg(1, &target));
    let (mut kus, send) = Replies::open(&mut gs, KUS, Some(&p.token), &first.0, false).await;
    let own = kus.next(S5).await.expect("the member's own document");
    let doc = wire::bytes_field(wire::bytes_field(&own, 2).unwrap().unwrap(), 3).unwrap().unwrap();
    let fields = Fields::decode(wire::bytes_field(doc, 2).unwrap().unwrap()).unwrap();
    (kus, send, fields.get("ussid").and_then(Value::as_int).unwrap(), gs)
}

fn write(name: &str, fields: &Fields) -> Vec<u8> {
    let doc = Msg::new().bytes(1, name).msg(2, &fields.encode());
    Msg::new().msg(1, &Msg::new().msg(1, &Msg::new().msg(1, &doc))).into_bytes()
}

/// The lobby of this kind on the status page, once `ready`.
async fn card(s: &Site, kind: &str, ready: impl Fn(&Json) -> bool) -> Json {
    let mut v = Json::Null;
    for _ in 0..80 {
        v = seat_call(s.seat, "GET", "/seat/v1/lobbies", Some("st-previous-release-test-0123456789"), "");
        if let Some(l) = v["lobbies"].as_array().into_iter().flatten().find(|l| l["kind"] == kind && ready(l)) {
            return l.clone();
        }
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
    panic!("no such {kind} on the status page: {v}");
}

/// One HTTPS call to the ghost port, as the game makes it: its status and body.
async fn ghost_port(s: &Site, method: &str, uri: &str, body: &[u8]) -> (u16, Vec<u8>) {
    use tokio::io::{AsyncReadExt, AsyncWriteExt};
    let path = uri.strip_prefix(&format!("https://lobby.test:{}", s.ugc)).unwrap_or_else(|| panic!("a link to this server: {uri}"));
    let mut roots = rustls::RootCertStore::empty();
    roots.add(s.cert.cert.der().clone()).unwrap();
    let cfg = rustls::ClientConfig::builder_with_provider(Arc::new(rustls::crypto::ring::default_provider()))
        .with_safe_default_protocol_versions()
        .unwrap()
        .with_root_certificates(roots)
        .with_no_client_auth();
    let tcp = tokio::net::TcpStream::connect(("127.0.0.1", s.ugc)).await.unwrap();
    let name = rustls_pki_types::ServerName::try_from("lobby.test").unwrap();
    let mut io = tokio_rustls::TlsConnector::from(Arc::new(cfg)).connect(name, tcp).await.unwrap();
    let head = format!("{method} {path} HTTP/1.1\r\nhost: lobby.test\r\nconnection: close\r\ncontent-length: {}\r\n\r\n", body.len());
    io.write_all(head.as_bytes()).await.unwrap();
    io.write_all(body).await.unwrap();
    let mut got = Vec::new();
    let _ = tokio::time::timeout(S5, io.read_to_end(&mut got)).await;
    let end = got.windows(4).position(|w| w == b"\r\n\r\n").expect("a whole answer");
    let status = std::str::from_utf8(&got[..end]).unwrap().split(' ').nth(1).unwrap().parse().unwrap();
    (status, got[end + 4..].to_vec())
}

async fn ghost_of(s: &Site, reader: &mut Player, owner: &str) -> Vec<u8> {
    let name = format!("users/{owner}/publicItems/ghost123/attachments/ghost");
    let link = unary(&mut reader.npln, "/nn.npln.ugcstore.v1.Ugcstore/IssueAttachmentUri", Some(&reader.token), &Msg::new().bytes(1, name).varint(2, 0).into_bytes()).await;
    let (status, bytes) = ghost_port(s, "GET", &wire::str_field(&link, 1).unwrap().unwrap(), b"").await;
    assert_eq!(status, 200);
    bytes
}

/// The times on the board, best first.
async fn board(p: &mut Player) -> Vec<u64> {
    let ask = Msg::new().bytes(1, TRIALS).msg(5, &Msg::new().varint(1, 1).varint(2, 10)).into_bytes();
    let (mut r, _send) = Replies::open(&mut p.npln, "/nn.npln.leaderboard.v1.LeaderboardService/BrowseLeaderboard", Some(&p.token), &ask, true).await;
    let list = r.next(S5).await.expect("the board");
    let list = wire::bytes_field(&list, 1).unwrap().unwrap();
    wire::repeated_bytes(list, 2).unwrap().iter().map(|s| wire::varint_field(s, 3).unwrap().unwrap()).collect()
}

/// An evening on the server: seats, friends, a race that is rated, a time trial with its ghost, and a room of friends.
/// `round` counts the evenings before this one on the same files; `mixed`: Bia and Dio have the new mod.
async fn evening(s: &Site, pins: &[String], round: usize, mixed: bool) -> Answers {
    let mut answers = Answers::new();
    let status = seat_call(s.seat, "GET", "/seat/v1/status", None, "");
    assert_eq!((status["natPort"].as_u64(), status["minModVersion"].as_str()), (Some(s.nat.into()), Some(RELEASED)), "{status}");
    keep(&mut answers, "the status", &status);
    let mut seated = Vec::new();
    for (i, name) in PLAYERS.iter().enumerate() {
        seated.push(take_seat(s, &pins[i], name, mixed && i % 2 == 1, &mut answers).await);
    }
    let [ana, bia, cid, dio] = &mut seated[..] else { unreachable!() };

    // Friends, both ways, and the VR of the evenings before.
    let uids: Vec<String> = [&ana.game, &bia.game].map(|p| p.uid.clone()).into();
    assert_eq!(friends_in_game(&mut ana.game).await, [uids[1].clone()]);
    assert_eq!(friends_in_game(&mut bia.game).await, [uids[0].clone()]);
    let before = (vr(&mut bia.game, &uids[0]).await, vr(&mut ana.game, &uids[1]).await);
    assert_eq!((before.0 .2, before.1 .2), (round as i64, round as i64), "the races of the evenings before");
    if round == 0 {
        assert_eq!((before.0 .1, before.1 .1), (4500, 4500));
    }

    // A public race: both searches end in one lobby, Ana wins, and the VR moves.
    let mut searches = vec![search(&mut ana.game, "Normal24").await, search(&mut bia.game, "Normal24").await];
    let mut sessions = Vec::new();
    for t in &mut searches {
        sessions.push(session_of(&t.next(S5).await.expect("assigned")));
    }
    assert_eq!(sessions[0], sessions[1], "one lobby");
    let l = card(s, "race", |l| l["state"] == "waiting" && l["players"].as_array().is_some_and(|p| p.len() == 2)).await;
    keep(&mut answers, "a lobby's card", &l);
    let (mut kus_a, mut send_a, ua, mut gs_a) = enter(s, &ana.game).await;
    let (_kus_b, _send_b, ub, mut gs_b) = enter(s, &bia.game).await;
    let request = Fields::new()
        .with("users", Value::List(vec![Value::Int(ua), Value::Int(ub)]))
        .with("ussid_map", Value::Map(Fields::new().with("0", Value::Int(ua)).with("1", Value::Int(ub))))
        .with("mode", Value::str("normal"))
        .with("course_id", Value::Int(2876346275))
        .with("rating_enabled", Value::Bool(true))
        .with("option", Value::Map(Fields::new().with("total_player_count", Value::Int(2))));
    let listen = Msg::new().bytes(1, "userSessions/current/targets/5").msg(3, &Msg::new().bytes(1, "docs/@@RefereeResult"));
    send_a.send_data(frame(&Msg::new().bytes(1, "userSessions/current").msg(3, &Msg::new().msg(1, &listen)).0), false).unwrap();
    let race = format!("2876346275_1_0_1_round{round}");
    unary(&mut gs_a, WRITE, Some(&ana.game.token), &write(&format!("docs/@@RefereeRequest/{ua}/Request/{race}"), &request)).await;
    unary(&mut gs_b, WRITE, Some(&bia.game.token), &write(&format!("docs/@@RefereeRequest/{ub}/Request/{race}"), &request)).await;
    let result = loop {
        let m = kus_a.next(S5).await.expect("the result's document");
        let name = b"docs/@@RefereeResult/";
        if let Some(at) = m.windows(name.len()).position(|w| w == name) {
            break String::from_utf8(m[at + name.len()..at + name.len() + 36].to_vec()).unwrap();
        }
    };
    let l = card(s, "race", |l| l["state"] == "racing").await;
    assert_eq!(l["course"], 2876346275u32, "{l}");
    keep(&mut answers, "a race's card", &l);
    for p in [&*ana, &*bia] {
        let rooms = seat_call(s.seat, "PUT", &format!("/seat/v1/sessions/{}/game", p.session), Some(&p.key), r#"{"course":2876346275}"#);
        assert!(rooms["error"].is_null() && rooms.is_object(), "{rooms}");
        keep(&mut answers, "the rooms during a race", &rooms);
    }
    let order = Fields::new().with("result", Value::List(vec![Value::Int(0), Value::Int(1)]));
    unary(&mut gs_a, WRITE, Some(&ana.game.token), &write(&format!("docs/@@RefereeReport/{result}/User/{ua}"), &order)).await;
    unary(&mut gs_b, WRITE, Some(&bia.game.token), &write(&format!("docs/@@RefereeReport/{result}/User/{ub}"), &order)).await;
    // The mod says that its player's race is over too: the card waits for both.
    for p in [&*ana, &*bia] {
        seat_call(s.seat, "PUT", &format!("/seat/v1/sessions/{}/game", p.session), Some(&p.key), r#"{"course":null}"#);
    }
    let l = card(s, "race", |l| l["state"] == "choosing").await;
    keep(&mut answers, "the card after a race", &l);
    let after = (vr(&mut bia.game, &uids[0]).await, vr(&mut ana.game, &uids[1]).await);
    assert!(after.0 .0 > before.0 .0 && after.1 .0 < before.1 .0, "{before:?} -> {after:?}");
    assert_eq!((after.0 .2, after.1 .2), (round as i64 + 1, round as i64 + 1));

    // A time trial: Ana's best of the evening before and its ghost are there, a faster one replaces both.
    let (best, ms) = (90_000 - 1000 * round as u64, 89_000 - 1000 * round as u64);
    if round > 0 {
        assert_eq!(board(&mut bia.game).await, [best]);
        assert_eq!(ghost_of(s, &mut bia.game, &uids[0]).await, format!("a ghost of {best} ms").into_bytes());
    }
    let link = unary(&mut ana.game.npln, "/nn.npln.ugcstore.v1.Ugcstore/IssueUploadUri", Some(&ana.game.token), &Msg::new().bytes(1, "x").into_bytes()).await;
    let link = wire::str_field(&link, 1).unwrap().unwrap();
    assert_eq!(ghost_port(s, "PUT", &link, format!("a ghost of {ms} ms").as_bytes()).await.0, 200);
    let name = format!("users/{}/publicItems/ghost123", uids[0]);
    let fields = Fields::new().with("course", Value::Int(123)).with("msec", Value::Int(ms as i64)).with("name", Value::str("Ana"));
    let doc = Document::new(&name, fields, 0).encode();
    let commit = Msg::new().msg(1, &Msg::new().msg(1, &doc)).msg(5, &Msg::new().bytes(1, &name).bytes(2, "ghost").bytes(3, &link));
    unary(&mut ana.game.npln, "/nn.npln.ugcstore.v1.Ugcstore/CommitDocuments", Some(&ana.game.token), &Msg::new().msg(1, &Msg::new().msg(1, &commit)).into_bytes()).await;
    let props = Fields::new().with("course", Value::Int(123)).with("ugc_path", Value::str(&name)).with("name", Value::str("Ana"));
    let score = Msg::new().bytes(1, format!("{TRIALS}/scoreHolders/{}", uids[0])).varint(3, ms).msg(5, &props.encode());
    unary(&mut ana.game.npln, "/nn.npln.leaderboard.v1.LeaderboardService/RegisterScore", Some(&ana.game.token), &Msg::new().msg(1, &score).into_bytes()).await;
    assert_eq!(board(&mut bia.game).await, [ms]);
    assert_eq!(ghost_of(s, &mut bia.game, &uids[0]).await, format!("a ghost of {ms} ms").into_bytes());

    // A room of friends: Cid opens it, Dio finds it by its number and joins.
    let player = Msg::new().bytes(1, "tenants/current/users/current");
    let room = Msg::new().bytes(6, "1234").msg(11, &Msg::new().bytes(1, "attrs"));
    let ticket = Msg::new().bytes(2, "tenants/current/matchmakingConfigs/Private24").msg(3, &player).msg(6, &room);
    let made = unary(&mut cid.game.npln, &format!("{GSS}CreateGameSessionCreationTicket"), Some(&cid.game.token), &Msg::new().bytes(1, "tenants/current").msg(2, &ticket).0).await;
    let made = wire::str_field(&made, 1).unwrap().unwrap();
    let (mut track, _send) = Replies::open(&mut cid.game.npln, &format!("{GSS}TrackGameSessionCreationTicket"), Some(&cid.game.token), &Msg::new().bytes(1, &made).0, true).await;
    let created = track.next(S5).await.expect("the room");
    let session = wire::str_field(wire::bytes_field(&created, 6).unwrap().unwrap(), 1).unwrap().unwrap();
    let (_kus_c, _send_c, _, _gs_c) = enter(s, &cid.game).await;
    let number = Msg::new().bytes(1, "tenants/current").msg(2, &Msg::new().bytes(2, &session));
    let number = unary(&mut cid.game.npln, &format!("{GSS}CreateGameSessionShortAlias"), Some(&cid.game.token), &number.0).await;
    let number = wire::str_field(&number, 1).unwrap().unwrap().rsplit('/').next().unwrap().to_string();
    let found = Msg::new().bytes(1, format!("tenants/current/GameSessionShortAliases/{number}"));
    let found = unary(&mut dio.game.npln, &format!("{GSS}GetGameSessionShortAlias"), Some(&dio.game.token), &found.0).await;
    assert_eq!(wire::str_field(&found, 2).unwrap(), Some(session.clone()));
    let join = Msg::new().bytes(1, &session).bytes(2, "1234").msg(3, &player).into_bytes();
    unary(&mut dio.game.npln, &format!("{GSS}JoinGameSession"), Some(&dio.game.token), &join).await;
    let (_kus_d, _send_d, _, _gs_d) = enter(s, &dio.game).await;
    let l = card(s, "friend", |l| l["players"].as_array().is_some_and(|p| p.len() == 2)).await;
    keep(&mut answers, "a room's card", &l);
    for p in [&*cid, &*dio] {
        let rooms = seat_call(s.seat, "PUT", &format!("/seat/v1/sessions/{}/game", p.session), Some(&p.key), r#"{"course":null}"#);
        assert!(rooms["error"].is_null() && rooms.is_object(), "{rooms}");
        keep(&mut answers, "the rooms in a room", &rooms);
    }

    // The NAT check, and the seats are given back.
    let u = std::net::UdpSocket::bind("127.0.0.1:0").unwrap();
    u.set_read_timeout(Some(S5)).unwrap();
    u.send_to(&[&[0, 0, 0, 101][..], &[0; 12]].concat(), ("127.0.0.1", s.nat)).unwrap();
    assert_eq!(u.recv_from(&mut [0u8; 64]).unwrap().0, 16);
    // The VR is written a moment after the race.
    for i in 0.. {
        let c = rusqlite::Connection::open(s.dir.join("vr.db")).unwrap();
        let races: i64 = c.query_row("SELECT count(*) FROM vr WHERE race_count = ?1", [round as i64 + 1], |r| r.get(0)).unwrap_or(0);
        if races == 2 {
            break;
        }
        assert!(i < 100, "the race is not in vr.db");
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
    for p in &seated {
        seat_call(s.seat, "DELETE", &format!("/seat/v1/sessions/{}", p.session), Some(&p.key), "");
    }
    let left = seat_call(s.seat, "GET", "/seat/v1/status", None, "");
    assert_eq!(left["seated"], 0, "{left}");
    answers
}

const GAME_FILES: [&str; 3] = ["vr.db", "records.db", "registry.db"];

#[tokio::test(flavor = "multi_thread")]
async fn the_released_mod_and_its_server_s_files_go_on() {
    let Some(old) = std::env::var_os("MKWMP_PREVIOUS_SERVER").map(PathBuf::from) else {
        eprintln!("skipped: MKWMP_PREVIOUS_SERVER names no released server");
        return;
    };
    // Another program than the one built here, as for a build that runs on another system.
    let new = std::env::var_os("MKWMP_SERVER").map_or_else(|| PathBuf::from(env!("CARGO_BIN_EXE_server")), PathBuf::from);
    let s = Site::new().await;

    // The released server, first with accounts of its own (what a player's server has): two friends, one of them reported,
    // and somebody banned.
    let mut own_pins = BTreeMap::new();
    {
        let _seat = s.run(&old, "seat", "own-accounts.toml", s.seat);
        for name in ["Eva", "Fay", "Gus"] {
            let r = seat_call(s.seat, "POST", "/seat/v1/profiles", None, &json!({"name": name}).to_string());
            own_pins.insert(name, r["pin"].as_str().unwrap_or_else(|| panic!("{r}")).to_string());
        }
        let bearer = |name: &str| {
            let r = seat_call(s.seat, "POST", "/seat/v1/presence", None, &json!({"name": name, "pin": own_pins[name]}).to_string());
            r["token"].as_str().unwrap().to_string()
        };
        let (eva, fay) = (bearer("Eva"), bearer("Fay"));
        seat_call(s.seat, "POST", "/seat/v1/friends", Some(&eva), r#"{"name":"Fay"}"#);
        seat_call(s.seat, "POST", "/seat/v1/friends/Eva/accept", Some(&fay), "");
        let r = seat_call(s.seat, "POST", "/seat/v1/reports", Some(&eva), r#"{"name":"Fay","reason":"disruption","details":"made up"}"#);
        assert!(r["error"].is_null(), "{r}");
        s.admin(&old, &["ban", "Gus", "made", "up"]);
    }
    // Then as the public server, with a network's accounts.
    let mut pins = Vec::new();
    let mut answers = Vec::new();
    {
        let _idp = s.run(&old, "identity", "identity.toml", s.idp);
        for name in PLAYERS {
            let r = seat_call(s.idp, "POST", "/identity/v1/profiles", None, &json!({"name": name}).to_string());
            pins.push(r["pin"].as_str().unwrap_or_else(|| panic!("{r}")).to_string());
        }
        for (a, b) in [(0, 1), (2, 3)] {
            let bearer = |i: usize| {
                let r = seat_call(s.idp, "POST", "/identity/v1/presence", None, &json!({"name": PLAYERS[i], "pin": pins[i]}).to_string());
                r["token"].as_str().unwrap().to_string()
            };
            seat_call(s.idp, "POST", "/identity/v1/friends", Some(&bearer(a)), &json!({"name": PLAYERS[b]}).to_string());
            seat_call(s.idp, "POST", &format!("/identity/v1/friends/{}/accept", PLAYERS[a]), Some(&bearer(b)), "");
        }
        let _seat = s.run(&old, "seat", "server.toml", s.seat);
        let _lobby = s.run(&old, "lobby", "server.toml", s.ugc);
        answers.push(evening(&s, &pins, 0, false).await);
        println!("the released server: an evening of the released mod");
    }
    let old_list = s.announced.lock().unwrap().drain(..).next().expect("the released server announces itself");
    let made = s.files(&GAME_FILES);
    let accounts = s.files(&["identity.db"]);
    for t in ["vr.db: vr", "records.db: scores", "records.db: ghosts", "ghosts/", "registry.db: profiles", "registry.db: bans", "registry.db: reports"] {
        assert!(made.get(t).is_some_and(|r| !r.is_empty()), "the test has rows in {t}: {:?}", made.keys());
    }

    // Opened by the new server, and by the released one again: nothing is lost or changed.
    let open = |program: &Path| {
        let _seat = s.run(program, "seat", "own-accounts.toml", s.seat);
        let _lobby = s.run(program, "lobby", "own-accounts.toml", s.ugc);
        let _idp = s.run(program, "identity", "identity.toml", s.idp);
    };
    open(&new);
    all_there(&made, &s.files(&GAME_FILES), "opened by the new server");
    all_there(&accounts, &s.files(&["identity.db"]), "opened by the new Identity Provider");
    open(&old);
    all_there(&made, &s.files(&GAME_FILES), "opened by the released server again");
    all_there(&accounts, &s.files(&["identity.db"]), "opened by the released Identity Provider again");
    println!("every row is there after the new server, and after the released one again");

    // A player's server with its own accounts: name and PIN, friends, and the ban.
    for program in [&new, &old] {
        let _seat = s.run(program, "seat", "own-accounts.toml", s.seat);
        let seat = |name: &str| seat_call(s.seat, "POST", "/seat/v1/sessions", None, &json!({"name": name, "pin": own_pins[name], "modVersion": RELEASED}).to_string());
        assert_eq!(seat("Eva")["state"], "seated");
        assert_eq!(seat("Gus")["error"]["code"], "BANNED");
        let r = seat_call(s.seat, "POST", "/seat/v1/presence", None, &json!({"name": "Eva", "pin": own_pins["Eva"]}).to_string());
        let friends = seat_call(s.seat, "GET", "/seat/v1/friends", r["token"].as_str(), "");
        assert_eq!(friends["friends"][0]["name"], "Fay", "{friends}");
    }
    println!("accounts of the server's own: the same players, friends and bans");

    // The new server in the released one's place, with the released Identity Provider and with the new one; the released and
    // the new mod in one lobby and one room. Then the released server again.
    let rounds = [(&new, &old, false), (&new, &old, true), (&new, &new, true), (&old, &new, false), (&old, &old, false)];
    for (i, (server, identity, mixed)) in rounds.into_iter().enumerate() {
        let _idp = s.run(identity, "identity", "identity.toml", s.idp);
        let _seat = s.run(server, "seat", "server.toml", s.seat);
        let _lobby = s.run(server, "lobby", "server.toml", s.ugc);
        let which = |p: &PathBuf| if *p == new { "new" } else { "released" };
        answers.push(evening(&s, &pins, i + 1, mixed).await);
        println!("the {} server, the {} Identity Provider, {}", which(server), which(identity), if mixed { "both mods" } else { "the released mod" });
        let (path, said) = s.announced.lock().unwrap().drain(..).next().expect("it announces itself");
        assert_eq!(path, old_list.0, "the same place in the list");
        for field in ["publicKey", "name", "region", "endpoint", "capacity"] {
            assert_eq!(said[field], old_list.1[field], "{field}: {said}");
        }
    }
    // With the app's secret (a made-up one) in the key's file, the server is the app's own: listed under the app's id.
    {
        let key = std::fs::read_to_string(s.dir.join("list.key")).unwrap();
        std::fs::write(s.dir.join("app.key"), ["secret", mkwmp_rules::PRODUCT.id, "CAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAg"].join("_")).unwrap();
        let config = std::fs::read_to_string(s.dir.join("server.toml")).unwrap().replace("list.key", "app.key");
        std::fs::write(s.dir.join("official.toml"), config).unwrap();
        let _seat = s.run(&new, "seat", "official.toml", s.seat);
        for i in 0.. {
            if let Some((path, said)) = s.announced.lock().unwrap().drain(..).next() {
                assert_eq!((path.as_str(), &said["endpoint"]), ("/v2/mkwmp/announce", &json!(PUBLIC)));
                assert_ne!(said["publicKey"], old_list.1["publicKey"]);
                break;
            }
            assert!(i < 100, "it does not announce itself");
            tokio::time::sleep(Duration::from_millis(100)).await;
        }
        assert_eq!(std::fs::read_to_string(s.dir.join("list.key")).unwrap(), key, "the key of its own stays for the released server");
    }
    // The released mod and the status pages read the same answers from both.
    let (released, others) = answers.split_first().unwrap();
    for now in others {
        assert_eq!(now.keys().collect::<Vec<_>>(), released.keys().collect::<Vec<_>>());
        for (what, fields) in released {
            assert_eq!(&now[what], fields, "{what}");
        }
    }
    println!("the same answers: {:?}", released.keys().collect::<Vec<_>>());
}
