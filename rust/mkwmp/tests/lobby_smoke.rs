//! Smoke test of the real `server lobby` process: two game-like clients sign
//! in over TLS (NPLN), matchmake, both get the same assignment, open their
//! Gamesync sessions over h2c, and the UDP services answer. The game-protocol
//! details are the lobby crate's tests; this checks the wiring end to end.

use std::net::{SocketAddr, UdpSocket};
use std::process::{Child, Command, Stdio};
use std::sync::Arc;
use std::time::Duration;

mod common;

use common::*;
use lobby::value::{Fields, Value};
use lobby::wire::{self, Msg};

struct Lobby {
    child: Child,
    seat: Option<Child>,
    log: Arc<std::sync::Mutex<String>>,
    seat_port: u16,
    dir: std::path::PathBuf,
    npln: u16,
    gamesync: u16,
    turn: u16,
    nat: u16,
    voice: u16,
}

impl Drop for Lobby {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
        if let Some(s) = self.seat.as_mut() {
            let _ = s.kill();
            let _ = s.wait();
        }
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

fn start() -> (Lobby, rcgen::CertifiedKey) {
    start_with(false)
}

/// `with_seat`: also run `server seat` with signing keys and the roster
/// enabled, and point the lobby at it (sync every second).
fn start_with(with_seat: bool) -> (Lobby, rcgen::CertifiedKey) {
    // One folder per lobby: tests run in parallel.
    static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
    let n = N.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let dir = std::env::temp_dir().join(format!("mkwmp-lobby-smoke-{}-{with_seat}-{n}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let cert = rcgen::generate_simple_self_signed(vec!["lobby.test".into()]).unwrap();
    std::fs::write(dir.join("cert.pem"), cert.cert.pem()).unwrap();
    std::fs::write(dir.join("key.pem"), cert.key_pair.serialize_pem()).unwrap();
    std::fs::write(dir.join("secret"), [7u8; 32]).unwrap();
    let (npln, gamesync, turn, nat, seat_port) = (free_port(), free_port(), free_udp(), free_udp(), free_port());
    let voice = free_udp();
    std::fs::write(dir.join("lobby-tokens.txt"), "lt-smoke\n").unwrap();
    std::fs::write(dir.join("stats-token.txt"), "st-smoke\n").unwrap();
    // A fixed test key pair (`server keygen t1`).
    std::fs::write(dir.join("seat.key"), "G7pdXMxFuREdTbldNlub-3RQ2ihATuJMBrfdG9Tx7AY\n").unwrap();
    let seat_cfg = if with_seat {
        format!(
            r#"lobby_tokens_file = "lobby-tokens.txt"
stats_token_file = "stats-token.txt"
[ticket]
kid = "t1"
private_key_file = "seat.key"
public_keys = ["t1:ffHoVXEaR0CTOos3YCcffxs6uVsmPT7Vp2y3zcI025w"]
[registry]
"#
        )
    } else {
        String::new()
    };
    let roster = if with_seat {
        format!("roster_url = \"http://127.0.0.1:{seat_port}\"\nroster_token_file = \"lobby-tokens.txt\"\nroster_secs = 1\n")
    } else {
        String::new()
    };
    let toml = format!(
        r#"
[server]
name = "smoke"
bind = "127.0.0.1:0"
[seats]
capacity = 10
bind = "127.0.0.1:{seat_port}"
lobby_endpoint = "127.0.0.1:{npln}"
min_mod_version = "{FLOOR}"
{seat_cfg}
[lobby]
{roster}
npln_port = {npln}
gamesync_port = {gamesync}
turn_port = {turn}
nat_port = {nat}
voice_port = {voice}
gamesync_host = "lobby.test"
token_secret_file = "secret"
[lobby.policy]
gather_secs = 1
[tls]
cert = "cert.pem"
key = "key.pem"
"#
    );
    std::fs::write(dir.join("server.toml"), toml).unwrap();
    let cfg = dir.join("server.toml");
    let seat = with_seat.then(|| {
        let c = Command::new(env!("CARGO_BIN_EXE_server")).args(["server", cfg.to_str().unwrap()]).stdout(Stdio::null()).stderr(Stdio::null()).spawn().unwrap();
        for _ in 0..100 {
            if std::net::TcpStream::connect(("127.0.0.1", seat_port)).is_ok() {
                break;
            }
            std::thread::sleep(Duration::from_millis(50));
        }
        c
    });
    let mut child = Command::new(env!("CARGO_BIN_EXE_server"))
        .args(["lobby", cfg.to_str().unwrap()])
        .stdout(Stdio::null())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    // Keep the lobby's log for assertions (and echo it with SMOKE_LOG=1).
    let log = Arc::new(std::sync::Mutex::new(String::new()));
    let (stderr, sink) = (child.stderr.take().unwrap(), log.clone());
    std::thread::spawn(move || {
        use std::io::BufRead;
        for line in std::io::BufReader::new(stderr).lines().map_while(Result::ok) {
            if std::env::var_os("SMOKE_LOG").is_some() {
                eprintln!("{line}");
            }
            sink.lock().unwrap().push_str(&line);
            sink.lock().unwrap().push('\n');
        }
    });
    for _ in 0..100 {
        if std::net::TcpStream::connect(("127.0.0.1", gamesync)).is_ok() {
            break;
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    (Lobby { child, seat, log, seat_port, dir, npln, gamesync, turn, nat, voice }, cert)
}

#[tokio::test(flavor = "multi_thread")]
async fn two_players_reach_a_session_through_the_real_process() {
    let (lobby, cert) = start();
    let mut a = sign_in(lobby.npln, &cert, "dev").await;
    product::install(mkwmp_rules::PRODUCT);
    let mut b = sign_in(lobby.npln, &cert, &lobby::users::second_local_token()).await;
    assert_ne!(a.uid, b.uid);

    let mut ta = search(&mut a, "Battle24").await;
    let mut tb = search(&mut b, "Battle24").await;
    // Gathering (1 s here), then both trackers get the same session.
    let ma = ta.next(Duration::from_secs(5)).await.expect("assignment for A");
    let mb = tb.next(Duration::from_secs(5)).await.expect("assignment for B");
    assert_eq!(session_of(&ma), session_of(&mb));
    assert_eq!(ta.status().await, "0");

    // Gamesync over h2c: token, then the user session stream.
    let mut gs = h2c(lobby.gamesync).await;
    unary(&mut gs, ISSUE, Some(&a.token), &Msg::new().bytes(1, format!("userSessions/{}", a.uid)).bytes(2, &a.uid).0).await;
    let target = Msg::new()
        .bytes(1, "userSessions/current/targets/1")
        .msg(2, &Msg::new().bytes(1, format!("docs/__us/{}", a.uid)));
    let frame1 = Msg::new().bytes(1, "userSessions/current").msg(3, &Msg::new().msg(1, &target));
    let (mut kus, _keep) = Replies::open(&mut gs, KUS, Some(&a.token), &frame1.0, false).await;
    let mut got = 0;
    while kus.next(Duration::from_millis(500)).await.is_some() {
        got += 1;
    }
    assert_eq!(got, 4, "__us + __gs/f + current + done");

    // UDP: NAT probe and a TURN Binding.
    let u = UdpSocket::bind("127.0.0.1:0").unwrap();
    u.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
    let mut probe = [0u8; 16];
    probe[3] = 101;
    u.send_to(&probe, ("127.0.0.1", lobby.nat)).unwrap();
    let mut buf = [0u8; 256];
    let (n, _) = u.recv_from(&mut buf).unwrap();
    assert_eq!((n, &buf[..4]), (16, &[0, 0, 0, 101][..]));
    let SocketAddr::V4(me) = u.local_addr().unwrap() else { panic!() };
    assert_eq!(u16::from_be_bytes([buf[6], buf[7]]), me.port());
    let bind = gateway::turn::build(gateway::turn::msg_type(gateway::turn::BINDING, gateway::turn::REQUEST), &[1; 12], &[], None);
    u.send_to(&bind, ("127.0.0.1", lobby.turn)).unwrap();
    let (n, _) = u.recv_from(&mut buf).unwrap();
    let m = gateway::turn::parse(&buf[..n]).unwrap();
    assert_eq!(m.class, gateway::turn::SUCCESS);
    drop(b);
}

/// The mod's version a seat asks with: the server's own.
const MOD: &str = env!("CARGO_PKG_VERSION");
/// The configured minimum (`[seats] min_mod_version`): since 2.0.18 the only one, below the server's own release.
const FLOOR: &str = "2.0.17";

#[tokio::test(flavor = "multi_thread")]
async fn roster_sync_ends_a_dropped_seat() {
    let (lobby, cert) = start_with(true);
    let p = lobby.seat_port;
    let mut tickets = vec![];
    for (name, friend) in [("Ana", "bia"), ("Bia", "ana")] {
        let pin = seat_call(p, "POST", "/seat/v1/profiles", None, &format!(r#"{{"name":"{name}"}}"#))["pin"].as_str().unwrap().to_string();
        let v = seat_call(p, "POST", "/seat/v1/sessions", None, &format!(r#"{{"name":"{name}","pin":"{pin}","friends":["{friend}"],"modVersion":"{MOD}"}}"#));
        let ticket = v["ticket"]["token"].as_str().expect("seated with a ticket").to_string();
        tickets.push((v["sessionId"].as_str().unwrap().to_string(), v["sessionKey"].as_str().unwrap().to_string(), ticket));
    }
    let _a = sign_in(lobby.npln, &cert, &tickets[0].2).await;
    let _b = sign_in(lobby.npln, &cert, &tickets[1].2).await;
    // A sync confirms both alive; then Ana's seat is dropped at the seat server.
    tokio::time::sleep(Duration::from_millis(2500)).await;
    assert!(!lobby.log.lock().unwrap().contains("seat no longer alive"));
    seat_call(p, "DELETE", &format!("/seat/v1/sessions/{}", tickets[0].0), Some(&tickets[0].1), "");
    for _ in 0..40 {
        if lobby.log.lock().unwrap().contains("seat no longer alive") {
            break;
        }
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
    let log = lobby.log.lock().unwrap().clone();
    let kicked: Vec<&str> = log.lines().filter(|l| l.contains("seat no longer alive")).collect();
    assert_eq!(kicked.len(), 1, "{log}");
    assert!(kicked[0].contains("Ana"), "{}", kicked[0]);
    assert!(!log.contains("roster call"), "roster errors: {log}");
}

/// The list of live lobbies end to end: a race in a matchmade lobby, its kind and its course, as a status page reads them.
#[tokio::test(flavor = "multi_thread")]
async fn a_status_page_reads_the_race_and_its_course() {
    let (lobby, cert) = start_with(true);
    let p = lobby.seat_port;
    let mut players = vec![];
    for name in ["Ana", "Bia"] {
        let pin = seat_call(p, "POST", "/seat/v1/profiles", None, &format!(r#"{{"name":"{name}"}}"#))["pin"].as_str().unwrap().to_string();
        let v = seat_call(p, "POST", "/seat/v1/sessions", None, &format!(r#"{{"name":"{name}","pin":"{pin}","modVersion":"{MOD}"}}"#));
        players.push(sign_in(lobby.npln, &cert, v["ticket"]["token"].as_str().expect("seated with a ticket")).await);
    }
    let mut tracks = vec![];
    for player in &mut players {
        tracks.push(search(player, "Normal24").await);
    }
    for t in &mut tracks {
        t.next(Duration::from_secs(5)).await.expect("assigned");
    }
    // The first lobby the page shows, once `ready`.
    let listed = |ready: fn(&serde_json::Value) -> bool| async move {
        let mut v = serde_json::Value::Null;
        for _ in 0..50 {
            v = seat_call(p, "GET", "/seat/v1/lobbies", Some("st-smoke"), "");
            if ready(&v["lobbies"][0]) {
                break;
            }
            tokio::time::sleep(Duration::from_millis(100)).await;
        }
        v["lobbies"][0].clone()
    };
    let l = listed(|l| l["players"].as_array().is_some_and(|a| a.len() == 2)).await;
    assert_eq!((l["kind"].as_str(), l["state"].as_str()), (Some("race"), Some("waiting")), "{l}");
    assert!(l["course"].is_null() && l["raceStartedAt"].is_null(), "{l}");

    // Both join their session; the first writes the race's request, as the game does.
    let mut gs = h2c(lobby.gamesync).await;
    let (mut ussids, mut streams) = (vec![], vec![]);
    for a in &players {
        unary(&mut gs, ISSUE, Some(&a.token), &Msg::new().bytes(1, format!("userSessions/{}", a.uid)).bytes(2, &a.uid).0).await;
        let target = Msg::new().bytes(1, "userSessions/current/targets/1").msg(2, &Msg::new().bytes(1, format!("docs/__us/{}", a.uid)));
        let frame = Msg::new().bytes(1, "userSessions/current").msg(3, &Msg::new().msg(1, &target));
        let (mut kus, keep) = Replies::open(&mut gs, KUS, Some(&a.token), &frame.0, false).await;
        let first = kus.next(Duration::from_secs(5)).await.expect("the member's own document");
        let doc = wire::bytes_field(wire::bytes_field(&first, 2).unwrap().unwrap(), 3).unwrap().unwrap();
        let fields = Fields::decode(wire::bytes_field(doc, 2).unwrap().unwrap()).unwrap();
        ussids.push(fields.get("ussid").and_then(Value::as_int).unwrap());
        streams.push((kus, keep));
    }
    let request = Fields::new()
        .with("users", Value::List(ussids.iter().map(|u| Value::Int(*u)).collect()))
        .with("ussid_map", Value::Map(Fields::new().with("0", Value::Int(ussids[0])).with("1", Value::Int(ussids[1]))))
        .with("mode", Value::str("normal"))
        .with("course_id", Value::Int(2876346275))
        .with("option", Value::Map(Fields::new().with("total_player_count", Value::Int(2))));
    let doc = Msg::new()
        .bytes(1, format!("docs/@@RefereeRequest/{}/Request/2876346275_1_0_1_abcde", ussids[0]))
        .msg(2, &request.encode());
    let body = Msg::new().msg(1, &Msg::new().msg(1, &Msg::new().msg(1, &doc))).into_bytes();
    unary(&mut gs, WRITE, Some(&players[0].token), &body).await;

    let l = listed(|l| l["state"] == "racing").await;
    assert_eq!((l["kind"].as_str(), l["state"].as_str(), l["course"].as_u64()), (Some("race"), Some("racing"), Some(2876346275)), "{l}");
    assert!(l["raceStartedAt"].as_u64().is_some() && l["raceEndedAt"].is_null(), "{l}");
    let words: Vec<&str> = l.as_object().unwrap().keys().map(String::as_str).collect();
    assert_eq!(words, ["capacity", "course", "kind", "players", "raceEndedAt", "raceStartedAt", "state"], "exactly what status pages read");
    assert_eq!(seat_call(p, "GET", "/seat/v1/lobbies", None, "")["error"]["code"], "FORBIDDEN");

    // The game asks for the result, both report the same order, and the race is over.
    let listen = Msg::new().bytes(1, "userSessions/current/targets/5").msg(3, &Msg::new().bytes(1, "docs/@@RefereeResult"));
    let (kus, keep) = &mut streams[0];
    keep.send_data(frame(&Msg::new().bytes(1, "userSessions/current").msg(3, &Msg::new().msg(1, &listen)).0), false).unwrap();
    let result = loop {
        let m = kus.next(Duration::from_secs(5)).await.expect("the result's document");
        let name = b"docs/@@RefereeResult/";
        if let Some(at) = m.windows(name.len()).position(|w| w == name) {
            break String::from_utf8(m[at + name.len()..at + name.len() + 36].to_vec()).unwrap();
        }
    };
    let order = Fields::new().with("result", Value::List(vec![Value::Int(0), Value::Int(1)]));
    for (a, ussid) in players.iter().zip(&ussids) {
        let doc = Msg::new().bytes(1, format!("docs/@@RefereeReport/{result}/User/{ussid}")).msg(2, &order.encode());
        let body = Msg::new().msg(1, &Msg::new().msg(1, &Msg::new().msg(1, &doc))).into_bytes();
        unary(&mut gs, WRITE, Some(&a.token), &body).await;
    }
    let l = listed(|l| l["state"] == "choosing").await;
    assert!(l["raceEndedAt"].as_u64().is_some() && l["raceStartedAt"].is_null() && l["course"].is_null(), "{l}");
    let log = lobby.log.lock().unwrap().clone();
    assert!(log.contains("total_player_count 2, course_id 2876346275"), "{log}");
}

/// Voice relay end to end: real seat tickets, a real lobby, UDP in and out.
#[tokio::test(flavor = "multi_thread")]
async fn voice_relay_gives_matchmade_lobbies_no_voice() {
    use gateway::voice;
    let (lobby, cert) = start_with(true);
    let p = lobby.seat_port;
    // a mod below the configured minimum, or one that says no version (every mod before 2.0.9), gets no seat
    let pin = seat_call(p, "POST", "/seat/v1/profiles", None, r#"{"name":"Old"}"#)["pin"].as_str().unwrap().to_string();
    for extra in ["", r#","modVersion":"1.0.0""#, r#","modVersion":"dev""#] {
        let v = seat_call(p, "POST", "/seat/v1/sessions", None, &format!(r#"{{"name":"Old","pin":"{pin}"{extra}}}"#));
        assert_eq!(v["error"]["code"], "UPDATE_REQUIRED", "{extra}: {v}");
    }
    let s = seat_call(p, "GET", "/seat/v1/status", None, "");
    assert_eq!(s["minModVersion"], FLOOR);
    // a mod older than the server but at the minimum is seated (no forced update with every release)
    let mut tickets = vec![];
    for (name, version) in [("Vox", FLOOR), ("Ear", MOD)] {
        let pin = seat_call(p, "POST", "/seat/v1/profiles", None, &format!(r#"{{"name":"{name}"}}"#))["pin"].as_str().unwrap().to_string();
        let v = seat_call(p, "POST", "/seat/v1/sessions", None, &format!(r#"{{"name":"{name}","pin":"{pin}","modVersion":"{version}"}}"#));
        tickets.push(v["ticket"]["token"].as_str().expect("seated with a ticket").to_string());
    }
    let udp = |t: &str| {
        let u = UdpSocket::bind("127.0.0.1:0").unwrap();
        u.set_read_timeout(Some(Duration::from_millis(1500))).unwrap();
        let c = voice::Control { op: voice::OP_SUBSCRIBE, self_flags: 0, mutes: vec![], ticket: t.to_string() };
        u.send_to(&voice::write_control(&c, &[7; 12]), ("127.0.0.1", lobby.voice)).unwrap();
        u
    };
    let recv = |u: &UdpSocket| {
        let mut buf = [0u8; 1500];
        u.recv_from(&mut buf).ok().map(|(n, _)| buf[..n].to_vec())
    };
    // Not in a lobby yet: a state with no room.
    let a = udp(&tickets[0]);
    assert_eq!(voice::parse_state(&recv(&a).expect("state down")), Some((false, voice::BUNDLE, vec![])));
    // A bad ticket gets nothing.
    let x = udp("mkw1.bogus.ticket");
    assert!(recv(&x).is_none());

    let mut pa = sign_in(lobby.npln, &cert, &tickets[0]).await;
    let mut pb = sign_in(lobby.npln, &cert, &tickets[1]).await;
    let mut ta = search(&mut pa, "Battle24").await;
    let mut tb = search(&mut pb, "Battle24").await;
    ta.next(Duration::from_secs(5)).await.expect("assignment for A");
    tb.next(Duration::from_secs(5)).await.expect("assignment for B");

    // Both in one matchmade lobby: voice is only for friend rooms (VOICE_API.md §6), so the
    // relay still says "no room" and A's voice reaches nobody.
    let b = udp(&tickets[1]);
    assert_eq!(voice::parse_state(&recv(&b).expect("state for B")), Some((false, voice::BUNDLE, vec![])));
    let up = voice::write(voice::KIND_VOICE, &[1, 0, 0, 9, 0, 0, 0, 27, 1, 2, 3, 4], voice::ATTR_VOICE_UP, &[0xF8, 1, 2]);
    a.send_to(&up, ("127.0.0.1", lobby.voice)).unwrap();
    while let Some(d) = recv(&b) {
        assert_ne!(voice::kind_of(&d), Some(voice::KIND_VOICE), "no voice in matchmaking");
        if voice::parse_state(&d).is_some() {
            break;
        }
    }
}
