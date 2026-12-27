# SPDX-License-Identifier: AGPL-3.0-or-later
# Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
"""Players with Infinity accounts on this repository's own server, all on this computer: a whole Infinity (infinity-sdk's
infinity-dev), the server's seats and lobby on 127.0.0.1, and tests/test_net.c as each player with Infinity's real
library. The players are made up, and everything is in one temporary folder.

Run by build_plugin.py --test-online, which builds the parts:
  online.py <test_net> <the library> <server> <infinity-dev> <its first port of four>
"""
import http.server
import json
import os
import pathlib
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

GAME = "mkwmp"
DIRECT = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def free(kind=socket.SOCK_STREAM):
    """A port nobody has, above 20000."""
    while True:
        with socket.socket(socket.AF_INET, kind) as s:
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
        if port > 20000:
            return port


SEAT_PORT = free()
SEAT = f"http://mkwmp.localhost:{SEAT_PORT}"   # a name, as Infinity lists no server at an address like 127.0.0.1
# Every name that the tests use, those where nobody answers too: one that isn't known fails otherwise than a server that is down
NAMES = [f"{name}.localhost" for name in ("mkwmp", "own", "back", "older", "old", "gone", "nobody")]
USUAL = [("Alive", False, SEAT), ("Down, and official", True, "http://gone.localhost:9")]
LIST = [USUAL]   # Infinity's list of servers: (name, official, address) each; None: it can't be read


def answers(url, process, seconds=30):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if process.poll() is not None:
            raise RuntimeError(f"it ended with {process.returncode} before {url} answered")
        try:
            with DIRECT.open(url, timeout=2):
                return
        except urllib.error.HTTPError:
            return   # an answer too
        except OSError:
            time.sleep(0.2)
    raise RuntimeError(f"{url} never answered")


def ask(url, body=None, bearer=None, method=None):
    """The status and the JSON of an answer."""
    headers = {"content-type": "application/json", **({"authorization": f"Bearer {bearer}"} if bearer else {})}
    q = urllib.request.Request(url, None if body is None else json.dumps(body).encode(), headers, method=method)
    try:
        with DIRECT.open(q, timeout=20) as r:
            return r.status, json.loads(r.read() or b"{}")
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")


def lists(beholder):
    """The network's Beholder, with servers in its list."""
    class Lists(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            self.answer(None)

        def do_POST(self):
            self.answer(self.rfile.read(int(self.headers.get("content-length") or 0)))

        do_PUT = do_POST
        do_DELETE = do_GET

        def answer(self, body):
            if self.path.split("?")[0].endswith("/listings"):
                status, said = 503, b"{}"
                if LIST[0] is not None:
                    status, said = 200, json.dumps({"kind": "server", "items": [
                        {"id": f"S{n}", "name": name, "region": "test", "version": "1", "players": int(endpoint == SEAT), "capacity": 50,
                         "endpoint": endpoint, "official": official, "meta": {}} for n, (name, official, endpoint) in enumerate(LIST[0])]}).encode()
            else:
                headers = {k: v for k, v in self.headers.items() if k.lower() not in ("host", "content-length", "connection")}
                try:
                    with DIRECT.open(urllib.request.Request(beholder + self.path, body, headers, method=self.command), timeout=40) as r:
                        status, said = r.status, r.read()
                except urllib.error.HTTPError as e:
                    status, said = e.code, e.read()
            self.send_response(status)
            self.send_header("content-type", "application/json")
            self.send_header("content-length", str(len(said)))
            self.end_headers()
            self.wfile.write(said)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Lists)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def passes(identity):
    """What the server takes, as players of 2.0.21 and of other games send it."""
    who = {"name": "Dan", "pin": "246810"}
    status, me = ask(identity + "/identity/v1/presence", who)
    assert status == 200, (status, me)

    def seat(body):
        status, v = ask(SEAT + "/seat/v1/sessions", body)
        if status // 100 == 2:
            assert ask(f"{SEAT}/seat/v1/sessions/{v['sessionId']}", None, v["sessionKey"], "DELETE")[0] == 204
        return status, v.get("error", {}).get("code")

    def token(**game):
        status, v = ask(identity + "/identity/v1/tokens", {"aud": SEAT, **game}, me["token"])
        assert status == 200, (status, v)
        return {"identityToken": v["token"]}

    assert seat(who) == (201, None), "name and PIN"
    assert seat(token()) == (201, None), "2.0.21's own token names no game"
    assert seat(token(game=GAME)) == (201, None)
    assert seat(token(game="another-game")) == (401, "TOKEN_INVALID"), "a pass for another game"
    print("passes: this game's and 2.0.21's are taken, another game's is not", flush=True)


def ports_of(toml):
    """server.toml with everything on 127.0.0.1 and at ports nobody has."""
    lobby = free()
    first = free(socket.SOCK_DGRAM)
    for old, new in (('"0.0.0.0:8905"', f'"127.0.0.1:{lobby}"'), ('"127.0.0.1:8905"', f'"127.0.0.1:{lobby}"'), ('"0.0.0.0"', '"127.0.0.1"'),
                     ("turn_port = 3478", f"turn_port = {free(socket.SOCK_DGRAM)}\nnat_port = {free(socket.SOCK_DGRAM)}\nnpln_port = {lobby}\ngamesync_port = {free()}"),
                     ("voice_port = 8907", f"voice_port = {free(socket.SOCK_DGRAM)}"),
                     ('relay_ports = "49152:49407"', f'relay_ports = "{min(first, 65000)}:{min(first, 65000) + 60}"')):
        assert old in toml, f"{old} is not in server.toml"
        toml = toml.replace(old, new)
    assert "beholder_url" not in toml, "it would announce itself"
    return toml


def run(player_exe, library, server_exe, dev_exe, port):
    """Raises when something isn't as it should be."""
    for name in NAMES:
        try:
            known = socket.gethostbyname(name) == "127.0.0.1"
        except OSError:
            known = False
        if not known:
            raise RuntimeError(f"this system doesn't know {name}: add \"127.0.0.1 {' '.join(NAMES)}\" to its hosts file")
    here = pathlib.Path(__file__).resolve().parent
    identity, beholder, records = (f"http://127.0.0.1:{port + n}" for n in (0, 1, 3))
    started, listing = [], lists(beholder)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        tmp = pathlib.Path(tmp).resolve()
        env = {k: v for k, v in os.environ.items() if not k.startswith(("MKWMP_", "INFINITY_"))}
        nowhere = str(tmp / "config")
        env.update(NO_PROXY="127.0.0.1", no_proxy="127.0.0.1", TEMP=str(tmp), TMP=str(tmp), TMPDIR=str(tmp), APPDATA=nowhere,
                   XDG_CONFIG_HOME=nowhere, MKWMP_NO_BROWSER="1", INFINITY_NO_BROWSER="1", NPLN_NO_BROWSER="1", MKWMP_UPDATE_API="http://127.0.0.1:9",
                   MKWMP_UGC_PORT=str(free()))
        logs = tmp / "logs"
        logs.mkdir()

        def start(name, cmd, cwd=tmp, **more):
            with open(logs / f"{name}.log", "wb") as log:
                p = subprocess.Popen([str(c) for c in cmd], cwd=cwd, stdout=log, stderr=subprocess.STDOUT, **{"env": env, **more})
            started.append(p)
            return p

        try:
            network = start("network", [dev_exe, "servers", GAME], stdin=subprocess.PIPE)
            answers(identity, network)
            network.stdin.write(b"friends Ann Bob\nban Cid\n")
            network.stdin.flush()
            data = tmp / "server"
            subprocess.run([str(server_exe), "host", "--public-ip", "127.0.0.1", "--name", "test", "--seat-bind", f"127.0.0.1:{SEAT_PORT}",
                            "--identity", identity, "--endpoint", SEAT, "--data", str(data), "--init-only"],
                           check=True, env=env, cwd=tmp, stdout=subprocess.DEVNULL)
            (data / "test.toml").write_text(ports_of((data / "server.toml").read_text(encoding="utf-8")), encoding="utf-8")
            seat = start("seat", [server_exe, "seat", "test.toml"], cwd=data)
            lobby = start("lobby", [server_exe, "lobby", "test.toml"], cwd=data)
            answers(SEAT + "/seat/v1/status", seat)
            passes(identity)

            at = tmp / "port-own"
            own = start("own", [sys.executable, "-I", here / "fake_seat.py", at])
            while not (at.exists() and at.read_text().strip()):
                if own.poll() is not None:
                    raise RuntimeError("the fake server ended")
                time.sleep(0.1)
            own_at = "http://own.localhost:" + at.read_text().strip()
            answers(own_at + "/seat/v1/status", own)

            back = free()   # a community server that is away: nobody answers there until it is started below
            back_at = f"http://back.localhost:{back}"

            def play(player, role):
                folder = tmp / f"player-{role}"
                folder.mkdir()
                shutil.copy2(library, folder / library.name)
                return start(role, [player_exe, folder, role, own_at if role in OWN else SEAT, identity],
                             env=dict(env, **PLAY.get(role, {}), INFINITY_IDENTITY=identity, INFINITY_RECORDS=records, INFINITY_BEHOLDER=f"http://127.0.0.1:{listing.server_port}",
                                      INFINITY_ACCOUNTS_DIR=str(tmp / "infinity-dev" / player.lower())))

            PLAY = {"stale": {"INFINITY_PLAY": "http://nobody.localhost:9"}, "sent": {"INFINITY_PLAY": SEAT}, "back": {"BACK": back_at},
                    "called": {"INFINITY_PLAY": "http://old.localhost:9"}, "unsure": {"INFINITY_PLAY": "http://old.localhost:9"},
                    "here": {"INFINITY_PLAY": SEAT, "OLDER": f"http://older.localhost:{SEAT_PORT}"}}
            OWN = ("own", "renamed", "found", "wrote", "unset", "handed")   # on the server with accounts of its own
            LISTS = {   # what Infinity lists while these play, if not USUAL
                "wary": USUAL[1:],
                "first": [("Not official", False, own_at), ("Down, and official", True, "http://gone.localhost:9"), ("Official", True, SEAT)],
                "bare": [("Far", False, own_at), ("Down, and official", True, "http://gone.localhost:9"), ("Official", True, SEAT)],
                "renamed": [("Official", True, own_at), ("Alive", False, SEAT)],
                "back": [("Official", True, SEAT)],
                "called": [("Far", False, own_at), ("Official", True, SEAT)],
                "unsure": [("Official", True, SEAT), ("Down, and official", True, "http://gone.localhost:9")],
                "down": None}
            wrong, roles = [], []
            for together in ([("Dan", "first"), ("Ann", "moved"), ("Bob", "typed"), ("Bob", "home"), ("new", "handed")], [("Dan", "bare")], [("Dan", "renamed"), ("Ann", "found"), ("Bob", "wrote"), ("new", "unset")], [("Dan", "down"), ("Ann", "again")],
                             [("Ann", "host"), ("Bob", "guest")], [("Cid", "banned"), ("new", "nobody"), ("Dan", "fresh")],
                             [("Dan", "other"), ("Ann", "own")], [("Ann", "away"), ("Bob", "wary")], [("Dan", "stale")], [("Dan", "sent")],
                             [("Ann", "back")], [("Dan", "called"), ("Ann", "here")], [("Dan", "unsure")], [("Dan", "leaves")], [("Bob", "refused")]):
                LIST[0] = next((LISTS[role] for _, role in together if role in LISTS), USUAL)
                if ("Bob", "refused") in together:   # this server's own ban
                    key = (data / "keys" / "lobby-tokens.txt").read_text(encoding="utf-8").split()[0]
                    assert ask(SEAT + "/seat/v1/lobby/bans", {"bans": [{"name": "Bob", "reason": "test"}]}, key)[0] // 100 == 2
                playing = [(role, play(player, role)) for player, role in together]
                if ("Dan", "down") in together:   # the list is there again once the player was told that it isn't
                    end = time.monotonic() + 60
                    while b"down: told" not in (logs / "down.log").read_bytes() and time.monotonic() < end and playing[0][1].poll() is None:
                        time.sleep(0.2)
                    LIST[0] = LISTS["first"]
                if ("Ann", "back") in together:   # the community server is there again, and in the list, once the player had another one
                    end = time.monotonic() + 60
                    while b"back: stood in" not in (logs / "back.log").read_bytes() and time.monotonic() < end and playing[0][1].poll() is None:
                        time.sleep(0.2)
                    LIST[0] = [("Back", False, back_at), ("Official", True, SEAT)]
                    start("fake-back", [sys.executable, "-I", here / "fake_seat.py", tmp / "port-back", str(back)])
                for role, p in playing:
                    roles.append(role)
                    try:
                        if p.wait(timeout=150):
                            wrong.append(role)
                    except subprocess.TimeoutExpired:
                        wrong.append(role)
            wrong += [name for name, p in (("network", network), ("seat", seat), ("lobby", lobby)) if p.poll() is not None]
            for role in roles:
                said = (logs / f"{role}.log").read_text(encoding="utf-8", errors="replace")
                print("".join(line + "\n" for line in said.splitlines() if line.startswith(role + ": ")), end="", flush=True)
            if wrong:
                raise RuntimeError("wrong: " + ", ".join(wrong))
        except Exception:
            for f in sorted(logs.glob("*.log")):
                print(f"---- {f.name}\n{f.read_text(encoding='utf-8', errors='replace')[-6000:]}")
            raise
        finally:
            listing.shutdown()
            listing.server_close()
            for p in reversed(started):
                if p.poll() is None:
                    p.kill()
                p.wait()
    print("online tests: ok")


if __name__ == "__main__":
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    run(*(pathlib.Path(a).resolve() for a in sys.argv[1:5]), int(sys.argv[5]))
