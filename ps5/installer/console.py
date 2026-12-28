"""The player's PS5: what is on it now, and putting MKWRecompMP there.

Files go over the console's FTP server (ftpsrv, port 2121; other loaders use 1337), and ShadowMountPlus, which mounts the
package as a title, is driven over its HTTP API (port 10101). Python's standard library only.

Nothing of the player's is deleted. A file is sent under a name nobody reads (.part) and gets its own once it is whole, so
a transfer that stops leaves the PS5 as it was and goes on from there the next time.
"""
from __future__ import annotations

import ftplib
import io
import json
import re
import socket
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path

TITLE = "PPSA99180"
HOMEBREW = "/data/homebrew"
DATA = f"{HOMEBREW}/{TITLE}/mkwmp"          # saves, settings and the game file
PACKAGE = f"{HOMEBREW}/{TITLE}.ffpkg"
RECORD = f"{DATA}/installer.json"           # what this installer put there last
# Where the title looks for the game file, the first one with a .nup wins (port/runtime/platform/ps5_sys.c root_with_game)
DATA_DIRS = ([f"/mnt/usb{n}/mkwmp" for n in range(8)] + ["/mnt/ext0/mkwmp", "/mnt/ext1/mkwmp"]
             + [f"{d}/homebrew/{TITLE}/mkwmp" for d in ("/mnt/ext0", "/mnt/ext1", "/data")])
FTP_PORTS = (2121, 1337)
API_PORT = 10101
BLOCK = 1 << 20


class Problem(Exception):
    """Something the player can act on: the message is shown as it is."""


class Cancelled(Exception):
    pass


def parse_address(text: str) -> tuple[str, int | None]:
    """ "192.168.1.20", "192.168.1.20:2121" or "ftp://192.168.1.20:2121/" as (host, port or None)."""
    t = re.sub(r"^\s*(ftp|http)://", "", text.strip(), flags=re.IGNORECASE).strip("/ ")
    m = re.fullmatch(r"([A-Za-z0-9.-]+)(?::(\d{1,5}))?", t)
    if not m or (m.group(2) and not 0 < int(m.group(2)) < 65536):
        raise Problem("That is not an address. It looks like 192.168.1.20, and your PS5 shows it in Settings > Network > "
                      "Connection Status > View Connection Status.")
    if re.fullmatch(r"[\d.]+", m.group(1)):
        parts = m.group(1).split(".")
        if len(parts) != 4 or any(not p or int(p) > 255 for p in parts):
            raise Problem("That address is not complete: it has four numbers, like 192.168.1.20.")
    return m.group(1), int(m.group(2)) if m.group(2) else None


def size_text(n: float) -> str:
    for unit in ("bytes", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n:.0f} {unit}" if unit in ("bytes", "KB") else f"{n:.1f} {unit}"
        n /= 1024
    return ""


def parse_list(lines) -> list[tuple[str, int | None, bool]]:
    """[(name, size, is folder)] from LIST lines ("-rwxrwxrwx 1 0 0 23541004803 Dec 03 16:15 Mario Kart World.nup")."""
    out = []
    for line in lines:
        p = line.split(None, 8)
        if len(p) < 9 or p[0][:1] not in ("-", "d", "l") or p[8] in (".", ".."):
            continue
        folder = p[0][0] == "d"
        out.append((p[8], None if folder or not p[4].isdigit() else int(p[4]), folder))
    return out


class Ftp:
    """The few FTP operations this needs, over an ftplib.FTP."""

    def __init__(self, ftp):
        self.ftp = ftp

    @classmethod
    def connect(cls, host: str, port: int, timeout: float = 20) -> "Ftp":
        ftp = ftplib.FTP(encoding="utf-8")
        ftp.connect(host, port, timeout=timeout)
        ftp.login()                 # anonymous: what the console's FTP servers take
        ftp.set_pasv(True)
        return cls(ftp)

    def close(self) -> None:
        try:
            self.ftp.close()
        except OSError:
            pass

    def size(self, path: str) -> int | None:
        """A file's size, None when there is none."""
        try:
            self.ftp.voidcmd("TYPE I")
            n = self.ftp.size(path)
            return None if n is None else int(n)
        except ftplib.error_perm:
            return None

    def is_folder(self, path: str) -> bool:
        try:
            self.ftp.cwd(path)
        except ftplib.error_perm:
            return False
        self.ftp.cwd("/")
        return True

    def list(self, path: str) -> list[tuple[str, int | None, bool]] | None:
        """What is in a folder, None when there is none. Taken from inside it: ftpsrv 0.22 lists the current folder
        whatever path MLSD names, and has no NLST."""
        try:
            self.ftp.cwd(path)
        except ftplib.error_perm:
            return None
        try:
            lines: list[str] = []
            try:
                self.ftp.retrlines("LIST", lines.append)
            except ftplib.error_perm:       # an empty folder, for some servers
                return []
            return parse_list(lines)
        finally:
            self.ftp.cwd("/")

    def make_folders(self, path: str) -> None:
        at = ""
        for part in path.strip("/").split("/"):
            at += "/" + part
            if not self.is_folder(at):
                try:
                    self.ftp.mkd(at)
                except ftplib.error_perm:
                    if not self.is_folder(at):
                        raise Problem(f"The PS5 does not let this make the folder {at}. Is the FTP server running with full access?")

    def rename(self, a: str, b: str) -> None:
        self.ftp.rename(a, b)

    def delete(self, path: str) -> bool:
        try:
            self.ftp.voidcmd(f"DELE {path}")     # not ftplib's delete(): ftpsrv answers 226, which that takes for an error
            return True
        except ftplib.error_perm:
            return False

    def read(self, path: str, limit: int = 65536) -> bytes | None:
        out = io.BytesIO()
        try:
            self.ftp.retrbinary(f"RETR {path}", lambda b: out.write(b) if out.tell() < limit else None)
        except ftplib.error_perm:
            return None
        return out.getvalue()

    def write(self, path: str, data: bytes) -> None:
        self.ftp.storbinary(f"STOR {path}", io.BytesIO(data))

    def send(self, src, path: str, offset: int, on_sent, cancel: threading.Event) -> None:
        """The rest of the open file src, from offset, to path."""
        self.ftp.voidcmd("TYPE I")
        src.seek(offset)
        if offset:
            try:
                conn = self.ftp.transfercmd(f"STOR {path}", rest=offset)
            except ftplib.error_perm:
                conn = self.ftp.transfercmd(f"APPE {path}")
        else:
            conn = self.ftp.transfercmd(f"STOR {path}")
        sent = offset
        try:
            while buf := src.read(BLOCK):
                if cancel.is_set():
                    raise Cancelled()
                conn.sendall(buf)
                sent += len(buf)
                on_sent(sent)
        finally:
            conn.close()
        self.ftp.voidresp()

    def receive(self, path: str, dst, offset: int, on_got, cancel: threading.Event) -> None:
        """The rest of the PS5's file path, from offset, onto the end of the open file dst."""
        self.ftp.voidcmd("TYPE I")
        conn = self.ftp.transfercmd(f"RETR {path}", rest=offset or None)
        got = offset
        try:
            while buf := conn.recv(BLOCK):
                if cancel.is_set():
                    raise Cancelled()
                dst.write(buf)
                got += len(buf)
                on_got(got)
        finally:
            conn.close()
        self.ftp.voidresp()


class ShadowMount:
    """ShadowMountPlus's HTTP API (its docs/api.md)."""

    def __init__(self, host: str, port: int = API_PORT, timeout: float = 15):
        self.base, self.timeout = f"http://{host}:{port}/api/v1/", timeout
        self.open = urllib.request.build_opener(urllib.request.ProxyHandler({})).open   # the home network: no proxy

    def call(self, route: str, **body) -> tuple[int, dict]:
        """(HTTP status, the answer); status 0: it does not answer."""
        req = urllib.request.Request(self.base + route, json.dumps(body).encode(), {"Content-Type": "application/json"})
        try:
            with self.open(req, timeout=self.timeout) as r:
                return r.status, json.loads(r.read())
        except urllib.error.HTTPError as e:
            try:
                return e.code, json.loads(e.read())
            except ValueError:
                return e.code, {}
        except (OSError, ValueError):
            return 0, {}

    def version(self) -> str | None:
        status, a = self.call("version")
        return str(a.get("shadowmount_version") or "?") if status == 200 else None

    def title(self) -> dict | None:
        """The console's record of the title, {} when it has none, None when ShadowMountPlus does not answer."""
        status, a = self.call("games")
        if status != 200:
            return None
        return next((g for g in a.get("games", []) if g.get("title_id") == TITLE), {})

    def release(self) -> str:
        """Lets go of the package so that it can be replaced: "ok", "running" (the player has it open) or "busy"."""
        status, a = self.call("games/unmount", title_id=TITLE)
        if status in (200, 404, 0):         # 404: not one of its titles yet
            return "ok"
        why = json.dumps(a)
        return "running" if "game_active" in why else "busy" if status == 409 else "ok"

    def rescan(self) -> bool:
        return self.call("scan", reset_attempts=True)[0] in (200, 202)


@dataclass
class GameFile:
    folder: str
    name: str
    size: int

    @property
    def path(self) -> str:
        return f"{self.folder}/{self.name}"


@dataclass
class Status:
    host: str
    ftp_port: int
    homebrew: bool = False
    shadowmount: str | None = None          # its version; None: it does not answer
    shadowmount_seen: bool = False          # its folder is there: it ran on this PS5 before
    package: int | None = None              # bytes
    folder_install: bool = False            # an older install as a loose folder
    registered: bool = False
    record: dict = field(default_factory=dict)
    game: GameFile | None = None            # the one the title would read
    free: int | None = None

    def installed_text(self) -> str:
        if self.package is None and not self.folder_install:
            return "Not installed yet"
        v = self.record.get("version")
        g = self.record.get("game")
        return "Installed" + (f": version {v}" if v else "") + (f", for game {g}" if g else "")


class Console:
    def __init__(self, host: str, ftp_port: int, connect=Ftp.connect, api: ShadowMount | None = None, sleep=time.sleep):
        self.host, self.port, self._connect, self._sleep = host, ftp_port, connect, sleep
        self.api = api or ShadowMount(host)

    @classmethod
    def find(cls, address: str) -> "Console":
        """The PS5 at an address the player typed. Problem: says what to do."""
        host, port = parse_address(address)
        for p in (port,) if port else FTP_PORTS:
            try:
                Ftp.connect(host, p, timeout=5).close()
                return cls(host, p)
            except ftplib.Error as e:
                raise Problem(f"Something answers at {host}, but it is not the PS5's FTP server ({e}).")
            except (OSError, EOFError):
                continue
        if ShadowMount(host, timeout=4).version():
            raise Problem("Your PS5 is there, but its FTP server is not running. Start it on the PS5 (for example ftpsrv), "
                          "then press Connect again.")
        raise Problem(f"Nothing answers at {host}. Check that the PS5 is on (not in rest mode), on the same network as this PC, that "
                      "its FTP server is running, and that the address is right.")

    def ftp(self) -> Ftp:
        try:
            return self._connect(self.host, self.port)
        except (OSError, EOFError, ftplib.Error) as e:
            raise Problem(f"The PS5's FTP server does not answer any more ({e}). Is the PS5 still on? What was sent is kept.") from e

    def status(self) -> Status:
        s = Status(self.host, self.port)
        f = self.ftp()
        try:
            top = f.list(HOMEBREW)
            s.homebrew = top is not None
            s.package = next((n for name, n, d in top or [] if name == f"{TITLE}.ffpkg" and not d), None)
            s.folder_install = f.size(f"{HOMEBREW}/{TITLE}/eboot.bin") is not None
            s.shadowmount_seen = f.is_folder("/data/shadowmount")
            s.game = self.game_file(f)
            try:
                s.record = json.loads(f.read(RECORD) or b"{}")
            except ValueError:
                pass
            if s.record.get("size") != s.package:   # another tool put the package there since
                s.record = {}
        finally:
            f.close()
        s.shadowmount = self.api.version()
        if s.shadowmount:
            s.registered = bool(self.api.title())
            _, a = self.api.call("storage")
            s.free = next((d.get("available_bytes") for d in a.get("destinations", []) if d.get("path") == HOMEBREW), None)
        return s

    @staticmethod
    def game_file(f: Ftp) -> GameFile | None:
        for folder in DATA_DIRS:
            for name, size, is_dir in f.list(folder) or []:
                if not is_dir and name.lower().endswith(".nup"):
                    return GameFile(folder, name, size or 0)
        return None

    # ----- installing

    def wait_closed(self, say, cancel: threading.Event) -> None:
        """Returns once the game is not running; say(text) asks the player to close it, say("") takes that back."""
        asked = False
        while (state := self.api.release()) != "ok":
            say("MKWRecompMP is open on your PS5. Close it there (Options button > Close Game), and this goes on by itself."
                if state == "running" else "Your PS5 is busy with another game or installation. This goes on when it is done.")
            asked = True
            if cancel.wait(3):
                raise Cancelled()
        if asked:
            say("")

    def _send(self, src, size: int, path: str, progress, cancel) -> None:
        """An open local file to path, by way of path + ".part"; goes on where an earlier try stopped, and tries again by
        itself when the connection breaks."""
        part = path + ".part"
        tries = 0
        while True:
            f = self.ftp()
            at = 0
            try:
                at = f.size(part) or 0
                if at > size:
                    f.delete(part)
                    at = 0
                if at < size:
                    progress(at, size)
                    f.send(src, part, at, lambda n: progress(n, size), cancel)
                got = f.size(part)
                if got == size:
                    f.rename(part, path)
                    return
                raise OSError(f"{got} of {size} bytes arrived")
            except (OSError, EOFError, ftplib.Error) as e:
                f.close()
                tries += 1
                now = 0
                try:
                    g = self.ftp()
                    now = g.size(part) or 0
                    g.close()
                except Problem:
                    pass
                if now > at + 64 * BLOCK:   # it got further: a flaky network, not a full disk
                    tries = 1
                if tries >= 4:
                    raise Problem(f"The transfer to the PS5 keeps stopping ({e}). Is there room on the PS5, and is it awake? "
                                  "What was sent is kept: try again and it goes on from there.") from e
                if cancel.wait(3 * tries):
                    raise Cancelled() from e
            finally:
                f.close()

    def fetch_game(self, game: GameFile, folder: Path, progress, cancel: threading.Event) -> Path:
        """The game file on the PS5, copied to a folder of this PC; one that was copied before is taken as it is."""
        dst = folder / (re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", game.name.removesuffix(".nup")) + ".nup")
        if dst.is_file() and dst.stat().st_size == game.size:
            return dst
        part = dst.with_name(dst.name + ".part")
        folder.mkdir(parents=True, exist_ok=True)
        tries = 0
        while True:
            at = part.stat().st_size if part.exists() else 0
            if at > game.size:
                part.unlink()
                at = 0
            try:
                if at < game.size:
                    f = self.ftp()
                    try:
                        with open(part, "ab") as out:
                            f.receive(game.path, out, at, lambda n: progress(n, game.size), cancel)
                    finally:
                        f.close()
                if part.stat().st_size == game.size:
                    part.replace(dst)
                    return dst
                raise OSError("the PS5 stopped sending")
            except (OSError, EOFError, ftplib.Error) as e:
                tries = tries + 1 if not part.exists() or part.stat().st_size <= at else 1
                if tries >= 4:
                    raise Problem(f"The game file could not be copied from the PS5 ({e}). What arrived is kept: try again and it "
                                  "goes on from there.") from e
                if cancel.wait(3 * tries):
                    raise Cancelled() from e

    def send_game(self, src, name: str, size: int, progress, cancel: threading.Event, note=lambda t: None) -> bool:
        """The player's game file to where the title reads it. False: that very file (by size) is there already. Another
        one is set aside under a name the title does not read: same drive, so nothing is copied and nothing is lost."""
        f = self.ftp()
        try:
            f.make_folders(DATA)
            have = self.game_file(f)
            while have and have.size != size:
                kept = f"{have.path}.old"
                if f.size(kept) is not None:
                    kept = f"{have.path}.{int(time.time())}.old"
                f.rename(have.path, kept)
                note(f"The game file that was there is kept as {kept} ({size_text(have.size)}). Delete it when you like.")
                have = self.game_file(f)
            if have:
                return False
        finally:
            f.close()
        self._send(src, size, f"{DATA}/{name}", progress, cancel)
        return True

    def send_package(self, src, record: dict, progress, say, cancel: threading.Event) -> None:
        """The package beside the one that is there, then in its place, once the game is closed. The unfinished copy's name
        has the package's own hash in it: only the same package is ever continued."""
        size, mark = record["size"], record["sha256"][:12]
        ready = f"{HOMEBREW}/{TITLE}.{mark}"
        f = self.ftp()
        try:
            f.make_folders(HOMEBREW)
            for name, _n, is_dir in f.list(HOMEBREW) or []:     # unfinished copies of other packages of ours
                if not is_dir and re.fullmatch(rf"{TITLE}\.[0-9a-f]{{12}}(\.part)?", name) and not name.startswith(f"{TITLE}.{mark}"):
                    f.delete(f"{HOMEBREW}/{name}")
            there = f.size(ready) == size
        finally:
            f.close()
        if not there:
            self._send(src, size, ready, progress, cancel)
        self.wait_closed(say, cancel)
        f = self.ftp()
        try:
            f.make_folders(DATA)
            self._set_folder_install_aside(f)
            if f.size(PACKAGE) is not None:
                f.delete(PACKAGE + ".old")
                f.rename(PACKAGE, PACKAGE + ".old")
            try:
                f.rename(ready, PACKAGE)
            except ftplib.Error:
                if f.size(PACKAGE + ".old") is not None:
                    f.rename(PACKAGE + ".old", PACKAGE)
                raise
            f.delete(PACKAGE + ".old")
            f.write(RECORD, json.dumps(record).encode() + b"\n")
        except (OSError, ftplib.Error) as e:
            raise Problem(f"The PS5 did not let the new package take the old one's place ({e}). Close the game, and try again.") from e
        finally:
            f.close()

    @staticmethod
    def _set_folder_install_aside(f: Ftp) -> None:
        """An install as a loose folder is the same title: ShadowMountPlus wants one of the two. Its saves stay."""
        home = f"{HOMEBREW}/{TITLE}"
        if f.size(f"{home}/eboot.bin") is None:
            return
        aside = f"{home}/older-install-{int(time.time())}"
        f.make_folders(aside)
        for item in ("eboot.bin", "sce_sys", "sce_module"):
            if f.size(f"{home}/{item}") is not None or f.is_folder(f"{home}/{item}"):
                f.rename(f"{home}/{item}", f"{aside}/{item}")

    def register(self, cancel: threading.Event, wait: float = 120) -> bool:
        """Has ShadowMountPlus take the package in, and waits until the console has the title. False: it doesn't answer, so
        it does that by itself the next time it runs."""
        if self.api.version() is None:
            return False
        self.api.rescan()
        until = time.monotonic() + wait
        again = time.monotonic() + 25       # a new file is left alone for some seconds: ask once more after them
        while time.monotonic() < until:
            t = self.api.title()
            if t and t.get("installed") and t.get("source_available") and t.get("path") == PACKAGE:
                return True
            if time.monotonic() > again:
                self.api.rescan()
                again += 25
            if cancel.is_set():
                raise Cancelled()
            self._sleep(2)
        raise Problem("Everything is on your PS5, but ShadowMountPlus has not added the title yet. Open its page "
                      f"(http://{self.host}:{API_PORT}) to see why, or restart ShadowMountPlus and press Try again.")


def local_address_hint() -> str:
    """The start of this PC's own address ("192.168.1."), as a hint for the PS5's; "" when unknown. Sends nothing."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.0.2.1", 9))     # a documentation address: only picks the network card
            return s.getsockname()[0].rsplit(".", 1)[0] + "."
    except OSError:
        return ""
