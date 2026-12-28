"""The package, made on the player's PC from their own copy of the game.

It has the game's own code in it, translated, so nobody can hand it out: each player's PC makes theirs, in a small Linux of the
installer's own (machine.py: WSL on Windows, a folder on Linux) with every tool in it.
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
import threading
import types
import urllib.request
from pathlib import Path

from console import Cancelled, Problem
from machine import HERE, HOME, OWN, beside, clean_env, place, run, text_of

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


# ----- the build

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
            digest = hashlib.sha256()
            while buf := f.read(1 << 20):
                digest.update(buf)
        if digest.hexdigest() == sha256:
            part.replace(dst)
            return
        part.unlink()
        last = ValueError("it arrived damaged")
    raise Problem(f"The build tools could not be downloaded ({last}). Check the internet connection and press Try again.")


class Builder:
    """Each step does nothing when what it makes is there. progress(done, total) and say(text) go to the window."""

    def __init__(self, log=lambda line: None, linux=None):
        self.log = log
        self.linux = linux or place()
        self.proc: subprocess.Popen | None = None

    def prepare(self, progress, say, cancel: threading.Event) -> None:
        """The Linux with the tools, and this version's source in it."""
        self.linux.ready(say, self.log)
        t = tools()
        have = self.linux.image()
        if have and have != t["image"]:
            say("Taking away the build tools of the version before.")
            self.linux.remove()             # the installer's own: only builds in it
            have = 0
        if not have:
            name = f"mkwrecompmp-ps5-tools-{t['image']}.tar.gz"
            file = beside() / name if (beside() / name).is_file() else HOME / name
            if not file.is_file():
                say("Downloading the build tools, once.")
                fetch(t["url"], file, t["size"], t["sha256"], progress, cancel)
            say("Unpacking the build tools, once.")
            progress(None, None)
            self.linux.unpack(file, self.log)
            if self.linux.image() != t["image"]:
                raise Problem("The build tools are not the ones this version needs. Please report it with the log.")
            if file.parent == HOME:
                file.unlink()
        self.put_source(say)
        self.log(f"the build runs {self.linux.how()}")

    def put_source(self, say) -> None:
        source, mark = HERE / "source.tar.gz", (HERE / "source.id").read_text().strip()
        if run(self.linux.command("cat", "/src/.id"))[1].strip() == mark:
            return
        say("Unpacking MKWRecompMP.")
        with open(source, "rb") as f:
            rc, out = run(self.linux.command("sh", "-c", "rm -rf /src && mkdir -p /src && tar -xzf - -C /src && echo \"$1\" > /src/.id",
                                             "sh", mark), stdin=f, timeout=600)
        if rc:
            raise Problem(f"MKWRecompMP could not be unpacked: {out.strip()[-300:]}")

    @staticmethod
    def stamp(nup: str) -> str:
        """What a package is made from: this version's source and the player's game file."""
        st = os.stat(nup)
        return f"{(HERE / 'source.id').read_text().strip()} {st.st_size} {int(st.st_mtime)}"

    def package(self) -> tuple[Path, dict] | None:
        """The package that was built, and its record."""
        out = self.linux.out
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
        where = self.linux.game_path(nup)
        if run(self.linux.command("test", "-f", where, game=nup))[0]:
            raise Problem("The build can't reach the game file where it is. Copy it to a drive inside this PC (not a network drive "
                          "or one that was just plugged in) and choose it again.")
        total = sum(w for _, _, w in STEPS)
        names = [n for n, _, _ in STEPS]
        failed, done, weight = "", 0, 0       # the shares of the steps before this one, and this one's
        self.proc = subprocess.Popen(
            self.linux.command("env", "PROGRESS=1", "INFINITY_LIB=/src/ps5/lib/libinfinity.a", "bash", "/src/ps5/build/build.sh", where, game=nup),
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=clean_env(), **OWN)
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
        run(self.linux.command("sh", "-c", "printf '%s\\n' \"$1\" > /work/out/package.json", "sh", json.dumps(p[1])))
        return p

    def _kill_when(self, proc: subprocess.Popen, cancel: threading.Event) -> None:
        while proc.poll() is None:
            if cancel.wait(0.5):
                self.linux.stop(proc)
                return
