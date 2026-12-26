//! A game's client side for the tests of the real server: NPLN over TLS and Gamesync over h2c, and the seat API.
#![allow(dead_code)]

use std::net::UdpSocket;
use std::sync::Arc;
use std::time::Duration;

use bytes::Bytes;
use h2::client::SendRequest;
use lobby::wire::{self, Msg};
use tokio::net::TcpStream;

pub const SIGN_IN: &str = "/nn.npln.auth.v1.Auth/IssuePrearrangedUserToken";
pub const CREATE: &str = "/nn.npln.matchmaking.v1.Matchmaker/CreateMatchmakingTicket";
pub const TRACK: &str = "/nn.npln.matchmaking.v1.Matchmaker/TrackMatchmakingTicket";
pub const KUS: &str = "/nn.npln.gamesync.v1.Gamesync/KeepUserSession";
pub const ISSUE: &str = "/nn.npln.gamesync.v1.Gamesync/IssueToken";
pub const WRITE: &str = "/nn.npln.gamesync.v1.Gamesync/WriteDocuments";

pub fn free_port() -> u16 {
    std::net::TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap().port()
}

pub fn free_udp() -> u16 {
    UdpSocket::bind("127.0.0.1:0").unwrap().local_addr().unwrap().port()
}

pub async fn h2c(port: u16) -> SendRequest<Bytes> {
    let tcp = TcpStream::connect(("127.0.0.1", port)).await.unwrap();
    let (send, conn) = h2::client::handshake(tcp).await.unwrap();
    tokio::spawn(async move {
        let _ = conn.await;
    });
    send
}

pub async fn tls(port: u16, cert: &rcgen::CertifiedKey) -> SendRequest<Bytes> {
    let mut roots = rustls::RootCertStore::empty();
    roots.add(cert.cert.der().clone()).unwrap();
    let mut cfg = rustls::ClientConfig::builder_with_provider(Arc::new(rustls::crypto::ring::default_provider()))
        .with_safe_default_protocol_versions()
        .unwrap()
        .with_root_certificates(roots)
        .with_no_client_auth();
    cfg.alpn_protocols = vec![b"h2".to_vec()];
    let tcp = TcpStream::connect(("127.0.0.1", port)).await.unwrap();
    let name = rustls_pki_types::ServerName::try_from("lobby.test").unwrap();
    let s = tokio_rustls::TlsConnector::from(Arc::new(cfg)).connect(name, tcp).await.unwrap();
    let (send, conn) = h2::client::handshake(s).await.unwrap();
    tokio::spawn(async move {
        let _ = conn.await;
    });
    send
}

pub fn request(path: &str, bearer: Option<&str>) -> http::Request<()> {
    let mut r = http::Request::builder()
        .method("POST")
        .uri(format!("https://lobby.test{path}"))
        .header("content-type", "application/grpc")
        .header("te", "trailers");
    if let Some(b) = bearer {
        r = r.header("authorization", format!("Bearer {b}"));
    }
    r.body(()).unwrap()
}

pub fn frame(m: &[u8]) -> Bytes {
    Bytes::from(gateway::grpc::frame(m))
}

/// A streaming call's replies, one message at a time.
pub struct Replies {
    body: h2::RecvStream,
    deframer: gateway::grpc::Deframer,
    queue: std::collections::VecDeque<Vec<u8>>,
}

impl Replies {
    pub async fn open(h2: &mut SendRequest<Bytes>, path: &str, bearer: Option<&str>, body: &[u8], close: bool) -> (Self, h2::SendStream<Bytes>) {
        let (resp, mut send) = h2.send_request(request(path, bearer), false).unwrap();
        send.send_data(frame(body), close).unwrap();
        let resp = tokio::time::timeout(Duration::from_secs(5), resp).await.expect("response headers").unwrap();
        assert_eq!(resp.status(), 200, "{path}");
        (Self { body: resp.into_body(), deframer: Default::default(), queue: Default::default() }, send)
    }

    /// The next message, or None when the stream ended / nothing came in `wait`.
    pub async fn next(&mut self, wait: Duration) -> Option<Vec<u8>> {
        loop {
            if let Some(m) = self.queue.pop_front() {
                return Some(m);
            }
            let d = tokio::time::timeout(wait, self.body.data()).await.ok()??.ok()?;
            let _ = self.body.flow_control().release_capacity(d.len());
            self.queue.extend(self.deframer.push(&d).unwrap());
        }
    }

    pub async fn status(mut self) -> String {
        while self.next(Duration::from_secs(5)).await.is_some() {}
        let t = self.body.trailers().await.unwrap().unwrap();
        t["grpc-status"].to_str().unwrap().to_string()
    }
}

pub async fn unary(h2: &mut SendRequest<Bytes>, path: &str, bearer: Option<&str>, body: &[u8]) -> Vec<u8> {
    let (mut r, _send) = Replies::open(h2, path, bearer, body, true).await;
    let m = r.next(Duration::from_secs(5)).await.unwrap_or_default();
    assert_eq!(r.status().await, "0", "{path}");
    m
}

pub struct Player {
    pub npln: SendRequest<Bytes>,
    pub token: String,
    pub uid: String,
}

pub async fn sign_in(npln: u16, cert: &rcgen::CertifiedKey, seat: &str) -> Player {
    let mut npln = tls(npln, cert).await;
    let body = Msg::new().bytes(1, "tenants/t-test").msg(3, &Msg::new().bytes(1, seat)).into_bytes();
    let reply = unary(&mut npln, SIGN_IN, None, &body).await;
    let token = wire::bytes_field(&reply, 2).unwrap().unwrap();
    let user = wire::str_field(token, 1).unwrap().unwrap();
    let access = wire::str_field(token, 2).unwrap().unwrap();
    Player { npln, token: access, uid: user.rsplit('/').next().unwrap().to_string() }
}

pub async fn search(p: &mut Player, mode: &str) -> Replies {
    let player = Msg::new().bytes(1, "tenants/current/users/current").bytes(2, "attrs");
    let body = Msg::new()
        .msg(2, &Msg::new().bytes(2, format!("tenants/current/matchmakingConfigs/{mode}")).msg(4, &player))
        .into_bytes();
    let reply = unary(&mut p.npln, CREATE, Some(&p.token), &body).await;
    let name = wire::str_field(&reply, 1).unwrap().unwrap();
    let ticket = format!("tenants/current/matchmakingTickets/{}", name.rsplit('/').next().unwrap());
    let (track, _send) = Replies::open(&mut p.npln, TRACK, Some(&p.token), &Msg::new().bytes(1, &ticket).into_bytes(), true).await;
    track
}

pub fn session_of(assignment: &[u8]) -> String {
    let s = wire::bytes_field(assignment, 7).unwrap().unwrap();
    wire::str_field(s, 1).unwrap().unwrap()
}

/// Seat server JSON over plain HTTP/1.1 (std only; the test needs nothing fancy).
pub fn seat_call(port: u16, method: &str, path: &str, bearer: Option<&str>, body: &str) -> serde_json::Value {
    use std::io::{Read, Write};
    let mut s = std::net::TcpStream::connect(("127.0.0.1", port)).unwrap();
    let auth = bearer.map(|b| format!("authorization: Bearer {b}\r\n")).unwrap_or_default();
    write!(s, "{method} {path} HTTP/1.1\r\nhost: x\r\ncontent-type: application/json\r\n{auth}content-length: {}\r\nconnection: close\r\n\r\n{body}", body.len()).unwrap();
    let mut out = String::new();
    s.read_to_string(&mut out).unwrap();
    let body = out.split_once("\r\n\r\n").map(|x| x.1).unwrap_or("");
    serde_json::from_str(body).unwrap_or(serde_json::Value::Null)
}
