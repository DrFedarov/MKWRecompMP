"""The build on the player's PC: the small Linux it runs in, and the package it makes from their own copy of the game.

The package has the game's own code in it, translated, so nobody can hand it out: each player's PC makes theirs. It is
made in a Linux of the installer's own, "MKWRecompMP-PS5" in WSL, imported from one ready file (image/make_image.sh) with
every tool in it. It is apart from any other Linux the player has, and taking it away is one command:

    wsl --unregister MKWRecompMP-PS5
"""
from __future__ import annotations

import ctypes
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import types
import urllib.request
from pathlib import Path

from console import Cancelled, Problem, size_text

DISTRO = "MKWRecompMP-PS5"
HERE = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parent))      # the .exe's own files, or this folder
HOME = Path(os.environ.get("LOCALAPPDATA") or Path.home() / ".local/share") / "MKWRecompMP-PS5"
ROOM = 14 << 30             # the Linux with a build in it (9 GB), and what a second game version adds
NO_WINDOW = {"creationflags": 0x08000000} if os.name == "nt" else {}

# build.sh's steps in their order, what the player reads meanwhile, and each one's share of a first build's time (measured:
# 13 minutes with 16 threads)
STEPS = [
    ("sync", "Getting ready", 1), ("exefs", "Reading your game", 1), ("gen", "Translating the game's code", 5),
    ("spec", "Getting NVIDIA's shader tool", 2), ("extract", "Reading the game's graphics", 1),
    ("pairs", "Reading the game's graphics", 0), ("translate", "Translating the game's graphics", 24),
    ("pack", "Packing the graphics", 1), ("mod", "Adding MKWRecompMP", 0), ("build", "Building the game for the PS5", 62),
    ("link", "Putting it together", 2), ("package", "Making the package", 1),
]


def tools() -> dict:
    """tools.json: the ready Linux this version builds in {image, url, size, sha256}."""
    return json.loads((HERE / "tools.json").read_text(encoding="utf-8"))


# ----- the player's game file

def game_version(path: str) -> str:
    """ "1.9.0" for a .nup of a version this can build; Problem for any other file."""
    port = HERE / "port" if (HERE / "port").is_dir() else HERE.parent / "port"
    for p in (port / "tools/prepare", port / "recomp"):
        if str(p) not in sys.path:
            sys.path.insert(0, str(p))
    try:
        import compression.zstd     # noqa: F401  (Python 3.14, which nup.py is written for)
    except ImportError:
        from backports import zstd
        sys.modules["compression"] = types.ModuleType("compression")
        sys.modules["compression"].zstd = sys.modules["compression.zstd"] = zstd
    import nup
    import versions
    if not nup.is_nup(Path(path)):
        raise Problem("This is not a .nup file of the game, or it was not copied whole.")
    try:
        n = nup.Nup(Path(path))
        main = n.files("exefs").get("main")
        head = n.read(main)[:0x48] if main else b""
    except (ValueError, OSError, sys.modules["compression.zstd"].ZstdError) as e:
        raise Problem(f"This .nup can't be read: it may not have been copied whole ({e}).") from e
    if not main:
        raise Problem("This .nup has no game in it (only an update or extra content?).")
    try:
        v = versions.detect_id(versions.build_id_of(head))
    except ValueError:
        raise Problem("This is not Mario Kart World 1.8.0 or 1.9.0, the versions this can build.") from None
    if v.number < 180:
        raise Problem(f"This is Mario Kart World {v.name}. Update your copy to 1.8.0 or 1.9.0: only those work on the PS5.")
    return v.name


def linux_path(path: str) -> str:
    m = re.match(r"^([A-Za-z]):[\\/](.*)$", str(path))
    if not m:
        raise Problem("The game file is on a network drive. Copy it to a drive of this PC first.")
    return f"/mnt/{m.group(1).lower()}/" + m.group(2).replace("\\", "/")


# ----- WSL

def text_of(data: bytes) -> str:
    """wsl.exe's own messages are UTF-16 on some versions, whatever WSL_UTF8 says; Linux programs' are UTF-8."""
    return data.decode("utf-16-le", "ignore") if data[1:2] == b"\0" else data.decode("utf-8", "replace")


def wsl(*args: str, timeout: float = 120, stdin=subprocess.DEVNULL) -> tuple[int, str]:
    try:
        r = subprocess.run(["wsl.exe", *args], stdin=stdin, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout,
                           env=dict(os.environ, WSL_UTF8="1"), **NO_WINDOW)
    except FileNotFoundError:
        return 127, ""
    except subprocess.TimeoutExpired:
        return 124, ""
    return r.returncode, text_of(r.stdout).replace("\r", "")


def in_linux(*cmd: str) -> list[str]:
    return ["-d", DISTRO, "-u", "root", "--cd", "/", "-e", *cmd]


def has_wsl() -> bool:
    return wsl("--status", timeout=60)[0] == 0


def has_linux() -> bool:
    return DISTRO.lower() in (line.strip().lower() for line in wsl("-l", "-q")[1].split("\n"))


def linux_image() -> int:
    """The number of the image the Linux was made from, 0 when it has none."""
    rc, out = wsl(*in_linux("cat", "/tc/IMAGE"))
    return int(out.strip()) if rc == 0 and out.strip().isdigit() else 0


def install_wsl() -> None:
    """Windows' own installer for WSL, as administrator (Windows asks). Returns when it has ended."""
    class Info(ctypes.Structure):
        _fields_ = [("cbSize", ctypes.c_ulong), ("fMask", ctypes.c_ulong), ("hwnd", ctypes.c_void_p), ("lpVerb", ctypes.c_wchar_p),
                    ("lpFile", ctypes.c_wchar_p), ("lpParameters", ctypes.c_wchar_p), ("lpDirectory", ctypes.c_wchar_p),
                    ("nShow", ctypes.c_int), ("hInstApp", ctypes.c_void_p), ("lpIDList", ctypes.c_void_p),
                    ("lpClass", ctypes.c_wchar_p), ("hkeyClass", ctypes.c_void_p), ("dwHotKey", ctypes.c_ulong),
                    ("hIcon", ctypes.c_void_p), ("hProcess", ctypes.c_void_p)]
    i = Info(fMask=0x40, lpVerb="runas", lpFile="wsl.exe", lpParameters="--install --no-distribution", nShow=1)
    i.cbSize = ctypes.sizeof(i)
    if not ctypes.windll.shell32.ShellExecuteExW(ctypes.byref(i)) or not i.hProcess:
        raise Problem("Windows needs your permission to turn on WSL, the part of Windows that the package is built in. Press Try "
                      "again and answer Yes.")
    k = ctypes.windll.kernel32
    k.WaitForSingleObject(ctypes.c_void_p(i.hProcess), 0xFFFFFFFF)
    k.CloseHandle(ctypes.c_void_p(i.hProcess))


RESTART = ("Windows has to restart to finish turning on WSL. Restart your PC and open this again: it goes on from here. If it says this "
           "again after a restart, turn on virtualization (Intel VT-x or AMD SVM) in your PC's BIOS settings.")


def roomy_folder(room: int = ROOM, what: str = "for the build") -> Path:
    """Where the Linux goes: the player's own folder, or the drive with the most room when that one is short of it."""
    free = {}
    for letter in "CDEFGHIJKLMNOPQRSTUVWXYZ":
        root = f"{letter}:\\"
        if ctypes.windll.kernel32.GetDriveTypeW(root) == 3:         # a fixed drive
            try:
                free[letter] = shutil.disk_usage(root).free
            except OSError:
                pass
    own = str(HOME)[0].upper()
    if free.get(own, 0) >= room:
        return HOME
    best = max(free, key=free.get, default=own)
    if free.get(best, 0) < room:
        raise Problem(f"This PC needs {size_text(room)} of free space {what}, and the most there is on a drive is "
                      f"{size_text(free.get(best, 0))}. Free some and press Try again.")
    return Path(f"{best}:\\MKWRecompMP-PS5")


def fetch(url: str, dst: Path, size: int, sha256: str, progress, cancel: threading.Event) -> None:
    """A file from the web, going on from an earlier try, checked."""
    part = dst.with_name(dst.name + ".part")
    dst.parent.mkdir(parents=True, exist_ok=True)
    for _ in range(4):
        at = part.stat().st_size if part.exists() else 0
        if at > size:
            part.unlink()
            at = 0
        if at < size:
            try:
                req = urllib.request.Request(url, headers={"User-Agent": "mkwrecompmp-ps5", **({"Range": f"bytes={at}-"} if at else {})})
                with urllib.request.urlopen(req, timeout=60) as r:
                    if at and r.status != 206:
                        at = 0
                    with open(part, "ab" if at else "wb") as f:
                        while buf := r.read(1 << 20):
                            if cancel.is_set():
                                raise Cancelled()
                            f.write(buf)
                            at += len(buf)
                            progress(at, size)
            except OSError as e:
                last = e
                if cancel.wait(3):
                    raise Cancelled() from e
                continue
        with open(part, "rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() == sha256:
                part.replace(dst)
                return
        part.unlink()
        last = ValueError("it arrived damaged")
    raise Problem(f"The build tools could not be downloaded ({last}). Check the internet connection and press Try again.")


class Builder:
    """Each step does nothing when what it makes is there. progress(done, total) and say(text) go to the window."""

    def __init__(self, log=lambda line: None):
        self.log = log
        self.proc: subprocess.Popen | None = None

    def prepare(self, progress, say, cancel: threading.Event) -> None:
        """WSL, the Linux with the tools, and this version's source in it."""
        if not has_wsl():
            say("Windows asks for your permission to turn on WSL, which the package is built in.")
            install_wsl()
            say("")
            if not has_wsl():
                raise Problem(RESTART)
        t = tools()
        have = has_linux()
        if have and linux_image() != t["image"]:
            say("Taking away the build tools of the version before.")
            wsl("--unregister", DISTRO, timeout=600)            # the installer's own Linux: only builds in it
            have = False
        if not have:
            name = f"mkwrecompmp-ps5-tools-{t['image']}.tar.gz"
            beside = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve().parent / name
            file = beside if beside.is_file() else HOME / name
            if not file.is_file():
                say("Downloading the build tools, once.")
                fetch(t["url"], file, t["size"], t["sha256"], progress, cancel)
            say("Unpacking the build tools, once.")
            progress(None, None)
            to = roomy_folder() / "linux"
            to.mkdir(parents=True, exist_ok=True)
            rc, out = wsl("--import", DISTRO, str(to), str(file), "--version", "2", timeout=1800)
            self.log(out.strip())
            if rc or not has_linux() or linux_image() != t["image"]:
                if re.search(r"HCS|0x8037|virtuali|restart|reboot", out, re.IGNORECASE):
                    raise Problem(RESTART)
                raise Problem(f"The build tools could not be unpacked: {out.strip()[-300:] or 'WSL did not say why'}")
            if file != beside:
                file.unlink()
        self.put_source(say)

    def put_source(self, say) -> None:
        source, mark = HERE / "source.tar.gz", (HERE / "source.id").read_text().strip()
        if wsl(*in_linux("cat", "/src/.id"))[1].strip() == mark:
            return
        say("Unpacking MKWRecompMP.")
        with open(source, "rb") as f:
            rc, out = wsl(*in_linux("sh", "-c", "rm -rf /src && mkdir -p /src && tar -xzf - -C /src && echo \"$1\" > /src/.id", "sh", mark),
                          stdin=f, timeout=600)
        if rc:
            raise Problem(f"MKWRecompMP could not be unpacked: {out.strip()[-300:]}")

    @staticmethod
    def stamp(nup: str) -> str:
        """What a package is made from: this version's source and the player's game file."""
        st = os.stat(nup)
        return f"{(HERE / 'source.id').read_text().strip()} {st.st_size} {int(st.st_mtime)}"

    def package(self) -> tuple[Path, dict] | None:
        """The package that was built, and its record."""
        out = Path(rf"\\wsl$\{DISTRO}\work\out")
        try:
            record = json.loads((out / "package.json").read_text(encoding="utf-8"))
            pkg = out / "PPSA99180.ffpkg"
            return (pkg, record) if pkg.stat().st_size == record["size"] else None
        except (OSError, ValueError, KeyError):
            return None

    def build(self, nup: str, progress, say, cancel: threading.Event) -> tuple[Path, dict]:
        stamp = self.stamp(nup)
        if (p := self.package()) and p[1].get("stamp") == stamp:
            return p
        where = linux_path(nup)
        if wsl(*in_linux("test", "-f", where))[0]:
            raise Problem("The build can't reach the game file where it is. Copy it to a drive inside this PC (not a network drive "
                          "or one that was just plugged in) and choose it again.")
        total = sum(w for _, _, w in STEPS)
        names = [n for n, _, _ in STEPS]
        failed, done, weight = "", 0, 0       # the shares of the steps before this one, and this one's
        self.proc = subprocess.Popen(
            ["wsl.exe", *in_linux("env", "PROGRESS=1", "INFINITY_LIB=/src/ps5/lib/libinfinity.a", "bash", "/src/ps5/build/build.sh", where)],
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **NO_WINDOW)
        killer = threading.Thread(target=self._kill_when, args=(self.proc, cancel), daemon=True)
        killer.start()
        for raw in self.proc.stdout:
            line = text_of(raw).rstrip()
            if m := re.match(r"    (\d+) %$", line):
                progress(done + weight * int(m.group(1)) / 100, total)
                continue
            self.log(line)
            if m := re.match(r"==> (\w+)", line):
                if m.group(1) in names:
                    i = names.index(m.group(1))
                    done, weight = sum(w for _, _, w in STEPS[:i]), STEPS[i][2]
                    say(STEPS[i][1])
                    progress(done, total)
            elif line.startswith("FAILED: "):
                failed = line[8:]
        rc = self.proc.wait()
        self.proc = None
        if cancel.is_set():
            raise Cancelled()
        p = self.package()
        if rc or not p:
            if failed.startswith("spec"):
                raise Problem("NVIDIA's shader tool could not be downloaded. Check the internet connection and press Try again.")
            raise Problem(f"The build stopped at {failed or 'its start'}. The log says why: please report it with the log.")
        p[1]["stamp"] = stamp
        wsl(*in_linux("sh", "-c", "printf '%s\\n' \"$1\" > /work/out/package.json", "sh", json.dumps(p[1])))
        return p

    @staticmethod
    def _kill_when(proc: subprocess.Popen, cancel: threading.Event) -> None:
        while proc.poll() is None:
            if cancel.wait(0.5):
                wsl("--terminate", DISTRO)      # ends what runs in it; what the build made so far stays
                return
