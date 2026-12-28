"""What differs between a Windows and a Linux PC: where the build's own small Linux lives and how something runs in it, and a
few things of the desktop (one window at a time, no sleep meanwhile, the file dialog, opening a file or page).

The small Linux is one ready file (image/make_image.sh) with every tool in it, apart from whatever else the player has:

    Windows   a WSL distribution of the installer's own, "MKWRecompMP-PS5".  Gone with: wsl --unregister MKWRecompMP-PS5
    Linux     a folder of the player's, ~/.local/share/MKWRecompMP-PS5/linux. No root, nothing installed: it runs in a user
              namespace, or, where the system forbids those (Ubuntu since 24.04), under proot, which the AppImage carries
"""
from __future__ import annotations

import ctypes
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path
from xml.sax.saxutils import escape

from console import Problem, size_text

WINDOWS = os.name == "nt"
NAME = "MKWRecompMP-PS5"
HERE = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parent))      # the program's own files, or this folder
HOME = Path(os.environ.get("LOCALAPPDATA") if WINDOWS else os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / NAME
ROOM = 14 << 30             # the Linux with a build in it (9 GB), and what a second game version adds
NO_WINDOW = {"creationflags": 0x08000000} if WINDOWS else {}
OWN = NO_WINDOW if WINDOWS else {"start_new_session": True}     # for the build: stop() ends the whole session


def beside() -> Path:
    """The folder of the program that the player opened (of the .AppImage itself, not of what it mounts)."""
    return Path(os.environ.get("APPIMAGE") or (sys.executable if getattr(sys, "frozen", False) else __file__)).resolve().parent


def text_of(data: bytes) -> str:
    """wsl.exe's own messages are UTF-16 on some versions, whatever WSL_UTF8 says; Linux programs' are UTF-8."""
    return data.decode("utf-16-le", "ignore") if data[1:2] == b"\0" else data.decode("utf-8", "replace")


def clean_env() -> dict:
    """The environment for a program of the player's system: without the libraries and fonts that this one brings."""
    env = dict(os.environ, WSL_UTF8="1")
    if not WINDOWS and getattr(sys, "frozen", False):
        env.pop("LD_LIBRARY_PATH", None)
        if "LD_LIBRARY_PATH_ORIG" in env:
            env["LD_LIBRARY_PATH"] = env.pop("LD_LIBRARY_PATH_ORIG")
        for k in ("FONTCONFIG_FILE", "TCL_LIBRARY", "TK_LIBRARY", "SSL_CERT_FILE"):
            env.pop(k, None)
    return env


def run(argv: list[str], timeout: float = 120, stdin=subprocess.DEVNULL) -> tuple[int, str]:
    try:
        r = subprocess.run(argv, stdin=stdin, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout, env=clean_env(), **NO_WINDOW)
    except FileNotFoundError:
        return 127, ""
    except subprocess.TimeoutExpired:
        return 124, ""
    return r.returncode, text_of(r.stdout).replace("\r", "")


def roomy_folder(room: int = ROOM, what: str = "for the build") -> Path:
    """Where the large things go: the player's own folder, or on Windows the drive with the most room when that is short of it."""
    HOME.mkdir(parents=True, exist_ok=True)
    own = shutil.disk_usage(HOME).free
    if own >= room:
        return HOME
    free = {}
    for letter in "CDEFGHIJKLMNOPQRSTUVWXYZ" if WINDOWS else "":
        root = f"{letter}:\\"
        if ctypes.windll.kernel32.GetDriveTypeW(root) == 3:         # a fixed drive
            try:
                free[letter] = shutil.disk_usage(root).free
            except OSError:
                pass
    best = max(free, key=free.get, default="")
    if free.get(best, 0) < room:
        raise Problem(f"This PC needs {size_text(room)} of free space {what}, and there is {size_text(max(own, free.get(best, 0)))}. "
                      "Free some and press Try again.")
    return Path(f"{best}:\\{NAME}")


# ----- the build's Linux

class Wsl:
    """In Windows' own Linux support."""
    RESTART = ("Windows has to restart to finish turning on WSL. Restart your PC and open this again: it goes on from here. If it says "
               "this again after a restart, turn on virtualization (Intel VT-x or AMD SVM) in your PC's BIOS settings.")
    out = Path(rf"\\wsl$\{NAME}\work\out")

    def ready(self, say, log) -> None:
        if self._on():
            return
        say("Windows asks for your permission to turn on WSL, which the package is built in.")
        self._turn_on()
        say("")
        if not self._on():
            raise Problem(self.RESTART)

    @staticmethod
    def _on() -> bool:
        return run(["wsl.exe", "--status"], 60)[0] == 0

    @staticmethod
    def _turn_on() -> None:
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

    def image(self) -> int:
        """The number of the image this Linux was made from, 0 when there is none."""
        if NAME.lower() not in (line.strip().lower() for line in run(["wsl.exe", "-l", "-q"])[1].split("\n")):
            return 0
        rc, out = run(self.command("cat", "/tc/IMAGE"))
        return int(out.strip()) if rc == 0 and out.strip().isdigit() else -1

    def remove(self) -> None:
        run(["wsl.exe", "--unregister", NAME], 600)

    def unpack(self, file: Path, log) -> None:
        to = roomy_folder() / "linux"
        to.mkdir(parents=True, exist_ok=True)
        rc, out = run(["wsl.exe", "--import", NAME, str(to), str(file), "--version", "2"], 1800)
        log(out.strip())
        if rc or self.image() <= 0:
            if re.search(r"HCS|0x8037|virtuali|restart|reboot", out, re.IGNORECASE):
                raise Problem(self.RESTART)
            raise Problem(f"The build tools could not be unpacked: {out.strip()[-300:] or 'WSL did not say why'}")

    @staticmethod
    def how() -> str:
        return "in WSL"

    def command(self, *cmd: str, game: str = "") -> list[str]:
        """The program and its arguments that run cmd in there."""
        return ["wsl.exe", "-d", NAME, "-u", "root", "--cd", "/", "-e", *cmd]

    @staticmethod
    def game_path(path: str) -> str:
        """The player's game file as it is called in there."""
        m = re.match(r"^([A-Za-z]):[\\/](.*)$", str(path))
        if not m:
            raise Problem("The game file is on a network drive. Copy it to a drive of this PC first.")
        return f"/mnt/{m.group(1).lower()}/" + m.group(2).replace("\\", "/")

    def stop(self, proc: subprocess.Popen) -> None:
        run(["wsl.exe", "--terminate", NAME])       # ends what runs in it; what the build made so far stays


class Folder:
    """In a folder of the player's, on a PC with Linux."""
    ENV = ["/usr/bin/env", "-i", "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", "LANG=C.UTF-8", "TERM=dumb"]
    # As root of a user namespace, which is the player's own user outside: the folder with this PC's /dev, a /proc of its own
    # and the game file, all gone with the last process
    ENTER = ('set -e; R=$1 G=$2; shift 2; PATH=$PATH:/usr/sbin:/sbin; mount --rbind /dev "$R/dev"; mount -t proc proc "$R/proc"; '
             'if [ -n "$G" ]; then : > "$R/game.nup"; mount --bind "$G" "$R/game.nup"; fi; exec chroot "$R" "$@"')

    def __init__(self, home: Path | None = None, proot: bool | None = None):
        self.root = (home or HOME) / "linux"
        self.out = self.root / "work/out"
        self.proot = proot      # None: not known yet

    def ready(self, say, log) -> None:
        for tool in ("tar", "unshare"):
            if not shutil.which(tool):
                raise Problem(f"This PC has no `{tool}`, which this needs. Install it with your system's package manager.")

    def image(self) -> int:
        try:
            return int((self.root / "tc/IMAGE").read_text())
        except (OSError, ValueError):
            return -1 if self.root.exists() else 0

    def remove(self) -> None:
        run(["chmod", "-R", "u+rwX", str(self.root)], 600)
        shutil.rmtree(self.root)

    def unpack(self, file: Path, log) -> None:
        roomy_folder()
        part = self.root.with_name("linux.part")
        if part.exists():
            run(["chmod", "-R", "u+rwX", str(part)], 600)
            shutil.rmtree(part)
        part.mkdir(parents=True)
        rc, out = run(["tar", "-xzf", str(file), "-C", str(part), "--no-same-owner", "--exclude=dev/*", "--exclude=./dev/*"], 1800)
        if rc:
            raise Problem(f"The build tools could not be unpacked: {out.strip()[-300:]}")
        for d in ("dev", "proc", "tmp", "work/out"):
            (part / d).mkdir(parents=True, exist_ok=True)
        part.rename(self.root)

    def _names(self) -> None:
        """This PC's name servers: the build fetches one tool from NVIDIA."""
        dst = self.root / "etc/resolv.conf"
        dst.unlink(missing_ok=True)
        try:
            dst.write_bytes(Path("/etc/resolv.conf").read_bytes())
        except OSError:
            pass

    def command(self, *cmd: str, game: str = "") -> list[str]:
        if self.proot is None:
            self.proot = os.environ.get("MKWRECOMPMP_PROOT") == "1" or run(self._namespace("/bin/true"), 30)[0] != 0
        self._names()
        if not self.proot:
            return self._namespace(*self.ENV, *cmd, game=game)
        tool = str(HERE / "proot") if (HERE / "proot").is_file() else shutil.which("proot")
        if not tool:
            raise Problem("This system does not let a program use user namespaces, which the build needs. Install `proot` with your "
                          "system's package manager and press Try again.")
        binds = ["-b", "/dev", "-b", "/proc", "-b", "/sys"] + (["-b", f"{game}:/game.nup"] if game else [])
        return [tool, "--kill-on-exit", "-0", "-r", str(self.root), *binds, "-w", "/", *self.ENV, *cmd]

    def how(self) -> str:
        return "under proot" if self.proot else "in a user namespace"

    def _namespace(self, *cmd: str, game: str = "") -> list[str]:
        return ["unshare", "--user", "--map-root-user", "--mount", "--pid", "--fork", "--kill-child", "sh", "-c", self.ENTER, "sh",
                str(self.root), game, *cmd]

    @staticmethod
    def game_path(path: str) -> str:
        return "/game.nup"

    def stop(self, proc: subprocess.Popen) -> None:
        """Ends the build and everything it started: they are one session (OWN). A request to end is not enough: unshare
        ignores it, and what runs under proot outlives proot."""
        while True:
            left = []
            for p in Path("/proc").iterdir():
                if p.name.isdigit():
                    try:
                        state, _parent, _group, session = (p / "stat").read_text().rsplit(")", 1)[1].split()[:4]
                    except (OSError, ValueError):
                        continue
                    if int(session) == proc.pid and state != "Z":
                        left.append(int(p.name))
            if not left:
                break
            for pid in left:
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass
            time.sleep(0.05)
        proc.wait()


def place():
    return Wsl() if WINDOWS else Folder()


# ----- the desktop

_lock = None


def only_one() -> bool:
    """False when another window of this is open: two would write the same files. The lock goes with the process."""
    global _lock
    HOME.mkdir(parents=True, exist_ok=True)
    _lock = open(HOME / "lock", "a+b")      # noqa: SIM115  (held until the program ends)
    try:
        if WINDOWS:
            import msvcrt
            _lock.seek(0)
            msvcrt.locking(_lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        return False
    return True


class Awake:
    """Keeps the PC from going to sleep while it works."""

    def __init__(self):
        self.proc = None

    def start(self) -> None:
        if WINDOWS:
            ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
        elif not self.proc and shutil.which("systemd-inhibit"):
            # cat ends when this program does, however it ends, and the inhibition with it
            self.proc = subprocess.Popen(["systemd-inhibit", "--what=idle:sleep", "--who=MKWRecompMP", "--why=Installing on your PS5", "cat"],
                                         stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=clean_env())

    def stop(self) -> None:
        if WINDOWS:
            ctypes.windll.kernel32.SetThreadExecutionState(0x80000000)
        elif self.proc:
            self.proc.stdin.close()
            self.proc.wait()
            self.proc = None


def open_it(what: str) -> None:
    """A file or page in the player's own program for it."""
    if WINDOWS:
        os.startfile(what)
    elif shutil.which("xdg-open"):
        subprocess.Popen(["xdg-open", what], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=clean_env())


def pick_file(title: str, folder: str) -> str | None:
    """The desktop's own file dialog on Linux ("" when closed), None when there is none to use: Tk's is hard to find one's way in."""
    if WINDOWS:
        return None
    folder = folder or str(Path.home())
    kde = "KDE" in os.environ.get("XDG_CURRENT_DESKTOP", "")
    dialogs = {"kdialog": ["kdialog", "--title", title, "--getopenfilename", folder, "Game file (*.nup)"],
               "zenity": ["zenity", "--file-selection", f"--title={title}", f"--filename={folder}/", "--file-filter=Game file | *.nup"]}
    for name in ("kdialog", "zenity") if kde else ("zenity", "kdialog"):
        if shutil.which(name):
            r = subprocess.run(dialogs[name], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=clean_env())
            if r.returncode in (0, 1):      # 1: closed without a choice
                return r.stdout.decode("utf-8", "replace").strip("\n")
    return None


def fonts() -> None:
    """The AppImage's fonts, beside the system's own. Before the first window."""
    ours = Path(os.environ.get("APPDIR", "")) / "fonts"
    if WINDOWS or not getattr(sys, "frozen", False) or not ours.is_dir():
        return
    conf = HOME / "fonts.conf"
    try:
        HOME.mkdir(parents=True, exist_ok=True)
        conf.write_text(f'<?xml version="1.0"?>\n<!DOCTYPE fontconfig SYSTEM "fonts.dtd">\n<fontconfig><dir>{escape(str(ours))}</dir>'
                        '<dir>/usr/share/fonts</dir><cachedir prefix="xdg">fontconfig</cachedir></fontconfig>\n', encoding="utf-8")
        os.environ["FONTCONFIG_FILE"] = str(conf)
    except OSError:
        pass            # the system's fonts alone


def certificates() -> None:
    """Python's own list of the system's certificates is looked for where Ubuntu has it: other systems have it elsewhere."""
    if not WINDOWS and not os.environ.get("SSL_CERT_FILE"):
        for p in ("/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"):
            if os.path.isfile(p):
                os.environ["SSL_CERT_FILE"] = p
                return