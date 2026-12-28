"""MKWRecompMP for PS5: one window that takes a player from their own copy of the game to a title on their PS5.

    1. Your PS5       its address; what is on it now
    2. Your game      the player's .nup; an update may skip it, and the game on the PS5 stays as it is
    3. Install        builds the package on this PC, sends it and the game, has ShadowMountPlus add it
    4. Ready to play

    python app.py [GAME.nup]    the window (Python 3.10+; players get it as one .exe or .AppImage, make.py). The game file, or the
                                folder it is in, fills in page 2: for a launcher that knows it
    python app.py --go ADDRESS GAME.nup     the same, and it presses the buttons itself (for trying a release)
    python app.py --shots DIR   a picture of each page with made-up contents, for looking at a change

console.py does the PS5's part, builder.py the PC's and machine.py what differs between Windows and Linux; this file only shows them. Work runs in threads, which never touch
a widget: they queue what is to be shown.
"""
from __future__ import annotations

import collections
import ctypes
import json
import os
import queue
import sys
import threading
import time
import tkinter as tk
import traceback
from pathlib import Path
from tkinter import filedialog, font, messagebox

import builder
import console
import machine
from console import Cancelled, Console, Problem, Status, size_text

NAME = "MKWRecompMP for PS5"
HELP = "https://github.com/anarqz/MKWRecompMP/tree/main/ps5"
BG, CARD, LINE, TEXT, MUTED = "#12151e", "#1b202c", "#2b3242", "#f2f5fa", "#9aa6ba"
ACCENT, ACCENT_HI, ON_ACCENT, GOOD, WARN, BAD = "#5cb8ff", "#8accff", "#0f1a26", "#5fd38a", "#ffc061", "#ff7b7b"
FONT = "Segoe UI" if machine.WINDOWS else "Noto Sans"      # the AppImage brings Noto (make.py)
SETTINGS = machine.HOME / "settings.json"
LOG = machine.HOME / "log.txt"


def duration(seconds: float) -> str:
    m = max(1, round(seconds / 60))
    return f"about {m} min" if m < 60 else f"about {m // 60} h {m % 60:02d} min"


def same_game(path: str, game: console.GameFile) -> bool:
    """Whether a file of this PC is the game that is on the PS5 (by size, as Console.send_game tells it)."""
    return bool(path) and os.path.isfile(path) and os.path.getsize(path) == game.size


class Pace:
    """What is left of a transfer, from the last 20 seconds."""

    def __init__(self):
        self.seen: collections.deque = collections.deque()

    def text(self, done: int, total: int) -> str:
        now = time.monotonic()
        self.seen.append((now, done))
        while now - self.seen[0][0] > 20:
            self.seen.popleft()
        (t0, d0) = self.seen[0]
        out = f"{size_text(done)} of {size_text(total)}"
        if now - t0 > 3 and done > d0:
            speed = (done - d0) / (now - t0)
            out += f"  ·  {size_text(speed)}/s  ·  {duration((total - done) / speed)} left"
        return out


class Button(tk.Label):
    def __init__(self, parent, text, command, main=True):
        super().__init__(parent, text=text, font=(FONT, 11, "bold"), padx=22, pady=9, cursor="hand2", takefocus=1,
                         highlightthickness=2, highlightbackground=parent["bg"], highlightcolor=TEXT)
        self.command, self.main, self.on = command, main, True
        self.bind("<Button-1>", lambda _e: self.press())
        self.bind("<Return>", lambda _e: self.press())
        self.bind("<space>", lambda _e: self.press())
        self.bind("<Enter>", lambda _e: self.paint(True))
        self.bind("<Leave>", lambda _e: self.paint(False))
        self.paint(False)

    def press(self):
        if self.on:
            self.command()

    def paint(self, over):
        if not self.on:
            self.configure(bg=LINE, fg=MUTED, cursor="arrow")
        elif self.main:
            self.configure(bg=ACCENT_HI if over else ACCENT, fg=ON_ACCENT, cursor="hand2")
        else:
            self.configure(bg="#3a4358" if over else LINE, fg=TEXT, cursor="hand2")

    def enable(self, on):
        self.on = on
        self.paint(False)


class Bar(tk.Canvas):
    """A progress bar: a share, or a moving piece while nothing can be told (None)."""

    def __init__(self, parent):
        super().__init__(parent, height=6, bg=LINE, highlightthickness=0)
        self.share: float | None = 0
        self.at = 0
        self.bind("<Configure>", lambda _e: self.draw())

    def set(self, share):
        moving = self.share is None
        self.share = share
        self.draw()
        if share is None and not moving:
            self.move_on()

    def move_on(self):
        if self.share is None and self.winfo_exists():
            self.at = (self.at + 2) % 130
            self.draw()
            self.after(40, self.move_on)

    def draw(self):
        w = self.winfo_width()
        a, b = (0, self.share * w) if self.share is not None else ((self.at - 30) / 100 * w, self.at / 100 * w)
        self.delete("all")
        self.create_rectangle(a, 0, b, 8, fill=ACCENT, width=0)


class Row(tk.Frame):
    """One line of the installation: a mark, what it is, how it goes."""
    MARKS = {"wait": ("○", MUTED), "run": ("●", ACCENT), "ask": ("!", WARN), "done": ("✓", GOOD), "failed": ("✕", BAD)}

    def __init__(self, parent, title):
        super().__init__(parent, bg=CARD, padx=16, pady=9)
        self.mark = tk.Label(self, bg=CARD, font=(FONT, 13, "bold"), width=2)
        self.mark.grid(row=0, column=0, rowspan=2, sticky="n")
        self.title = tk.Label(self, text=title, bg=CARD, font=(FONT, 11, "bold"), anchor="w")
        self.title.grid(row=0, column=1, sticky="w")
        self.note = tk.Label(self, bg=CARD, fg=MUTED, font=(FONT, 10), anchor="w", justify="left", wraplength=520)
        self.note.grid(row=1, column=1, sticky="ew")
        self.bar = Bar(self)
        self.columnconfigure(1, weight=1)
        self.base, self.says = "", ""
        self.pace = Pace()
        self.state("wait")

    def state(self, s, note=None):
        text, color = self.MARKS[s]
        self.now = s
        self.mark.configure(text=text, fg=color)
        self.title.configure(fg=MUTED if s == "wait" else TEXT)
        if note is not None:
            self.note.configure(text=note, fg=WARN if s == "ask" else BAD if s == "failed" else MUTED)
        if s == "run":
            self.bar.grid(row=2, column=1, sticky="ew", pady=(6, 2))
        elif s != "ask":
            self.bar.grid_remove()

    def say(self, text):
        self.says = text
        self.state("run", text)

    def ask(self, text):
        self.state("ask" if text else "run", text)

    def progress(self, done, total, transfer=False):
        self.bar.set(None if not total else done / total)
        if transfer and total:
            self.state("run", ((self.says + "  ") if self.says else "") + self.pace.text(done, total))


class App:
    PAGES = ("Your PS5", "Your game", "Install", "Play")
    ART = ("step-server.png", "step-game.png", "step-online.png", "step-done.png")

    def __init__(self, root: tk.Tk):
        self.root = root
        self.todo: queue.Queue = queue.Queue()
        self.cancel = threading.Event()
        self.lines: collections.deque = collections.deque(maxlen=4000)
        self.busy = False
        self.console: Console | None = None
        self.status: Status | None = None
        self.version = ""
        self.update = False         # page 2 was skipped: the game on the PS5 is left alone
        self.notes: list[str] = []
        self.awake = machine.Awake()
        try:
            self.settings = json.loads(SETTINGS.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            self.settings = {}
        root.title(NAME)
        root.configure(bg=BG)
        if FONT not in font.families():
            globals()["FONT"] = font.nametofont("TkDefaultFont").actual("family")
        s = self.scale = max(1.0, root.winfo_fpixels("1i") / 96)
        w, h = int(1000 * s), int(660 * s)
        root.geometry(f"{w}x{h}+{(root.winfo_screenwidth() - w) // 2}+{max(0, (root.winfo_screenheight() - h) // 2 - 20)}")
        root.minsize(int(900 * s), int(620 * s))
        art = machine.HERE / "art" if (machine.HERE / "art").is_dir() else machine.HERE.parent.parent / "assets/launcher"
        self.pictures = [tk.PhotoImage(file=self.find(art, n)) for n in self.ART]
        self.logo = tk.PhotoImage(file=self.find(art, "logo.png")).subsample(4)
        try:
            if machine.WINDOWS:
                root.iconbitmap(self.find(art, "mkwmp.ico"))
            else:
                self.icon = tk.PhotoImage(file=self.find(art, "mkwmp-256.png"))
                root.iconphoto(True, self.icon)
        except (tk.TclError, StopIteration):
            pass
        self.side = tk.Frame(root, bg=BG, width=int(400 * s))
        self.side.pack(side="left", fill="y", padx=(24, 0))
        self.side.pack_propagate(False)
        tk.Label(self.side, image=self.logo, bg=BG).pack(anchor="w", pady=(26, 0))
        self.picture = tk.Label(self.side, bg=BG)
        self.picture.pack(expand=True)
        steps = tk.Frame(self.side, bg=BG)
        steps.pack(side="bottom", anchor="w", pady=(0, 28))
        self.steps = []
        for i, n in enumerate(self.PAGES):
            lab = tk.Label(steps, text=f"{i + 1}  {n}", bg=BG, font=(FONT, 10, "bold"))
            lab.pack(side="left", padx=(0, 16))
            self.steps.append(lab)
        self.body = tk.Frame(root, bg=BG)
        self.body.pack(side="left", fill="both", expand=True, padx=28, pady=26)
        self.closing = "by its button"
        root.protocol("WM_DELETE_WINDOW", self.closed_by_desktop)
        self.poll()
        self.page_ps5()

    @staticmethod
    def find(art: Path, name: str) -> str:
        return str(next(p for p in (art / name, art / "Art" / name) if p.is_file()))

    # ----- plumbing

    def ui(self, fn, *args):
        self.todo.put((fn, args))

    def poll(self):
        try:
            for _ in range(200):
                fn, args = self.todo.get_nowait()
                try:
                    fn(*args)
                except tk.TclError:     # a widget of a page that is gone
                    pass
        except queue.Empty:
            pass
        self.root.after(50, self.poll)

    def log(self, line: str):
        if not line:
            return
        self.lines.append(line)
        try:
            LOG.parent.mkdir(parents=True, exist_ok=True)
            with open(LOG, "a", encoding="utf-8") as f:
                f.write(f"{time.strftime('%H:%M:%S')} {line}\n")
        except OSError:
            pass

    def remember(self, **kw):
        self.settings.update(kw)
        try:
            SETTINGS.parent.mkdir(parents=True, exist_ok=True)
            SETTINGS.write_text(json.dumps(self.settings, indent=1), encoding="utf-8")
        except OSError:
            pass

    def work(self, fn, done, failed):
        """fn in a thread, then done(result) or failed(message) in the window."""
        def run():
            try:
                r = fn()
            except Cancelled:
                self.ui(failed, "")
            except Problem as e:
                self.log(f"problem: {e}")
                self.ui(failed, str(e))
            except Exception as e:      # noqa: BLE001  (a thread must not end in silence)
                self.log(traceback.format_exc())
                self.ui(failed, f"Something went wrong: {e}")
            else:
                self.ui(done, r)
        threading.Thread(target=run, daemon=True).start()

    def closed_by_desktop(self):
        self.closing = "by the desktop"
        self.close()
        self.closing = "by its button"

    def close(self):
        if self.busy and not messagebox.askyesno(NAME, "The installation is not done yet. Close anyway?\n\nWhat was built and sent is "
                                                       "kept: next time it goes on from there.", parent=self.root):
            return
        self.log("closed" + (" while it worked" if self.busy else "") + f", {self.closing}")
        self.cancel.set()
        self.root.after(700 if self.busy else 0, self.root.destroy)

    # ----- pages

    def page(self, n: int, title: str, text: str):
        for w in self.body.winfo_children():
            w.destroy()
        for i, lab in enumerate(self.steps):
            lab.configure(fg=ACCENT if i == n else TEXT if i < n else MUTED)
        self.picture.configure(image=self.pictures[n])
        self.head = tk.Label(self.body, text=title, bg=BG, fg=TEXT, font=(FONT, 22, "bold"), anchor="w")
        self.head.pack(fill="x")
        self.lead = tk.Label(self.body, text=text, bg=BG, fg=MUTED, font=(FONT, 11), anchor="w", justify="left", wraplength=int(520 * self.scale))
        self.lead.pack(fill="x", pady=(4, 16))
        self.foot = tk.Frame(self.body, bg=BG)
        self.foot.pack(side="bottom", fill="x")
        self.main = tk.Frame(self.body, bg=BG)
        self.main.pack(fill="both", expand=True)

    def card(self, parent=None):
        f = tk.Frame(parent or self.main, bg=CARD, padx=18, pady=14)
        f.pack(fill="x", pady=(0, 12))
        return f

    def text(self, parent, text, color=TEXT, size=11, bold=False, **pack):
        lab = tk.Label(parent, text=text, bg=parent["bg"], fg=color, font=(FONT, size, "bold" if bold else "normal"), anchor="w",
                       justify="left", wraplength=int(480 * self.scale))
        lab.pack(fill="x", **pack)
        return lab

    # 1: the PS5

    def page_ps5(self):
        self.page(0, "Connect to your PS5", "On the PS5, start your homebrew, ShadowMountPlus and an FTP server (for example ftpsrv). Then type the "
                                            "PS5's IP address: it is in Settings > Network > Connection Status > "
                                            "View Connection Status.")
        c = self.card()
        self.text(c, "PS5 IP address", MUTED, 10)
        line = tk.Frame(c, bg=CARD)
        line.pack(fill="x", pady=(4, 0))
        box = tk.Frame(line, bg=BG, padx=10)
        box.pack(side="left", padx=(0, 12))
        self.address = tk.Entry(box, font=(FONT, 15), bg=BG, fg=TEXT, insertbackground=TEXT, relief="flat", width=17, highlightthickness=0)
        self.address.insert(0, self.settings.get("ps5") or console.local_address_hint())
        self.address.icursor("end")
        self.address.pack(side="left", ipady=8)
        self.address.bind("<Return>", lambda _e: self.connect())
        self.address.focus_set()
        self.b_connect = Button(line, "Connect", self.connect)
        self.b_connect.pack(side="left")
        self.found = tk.Frame(self.main, bg=BG)
        self.found.pack(fill="x")
        self.b_next = Button(self.foot, "Next", self.page_game)
        self.b_next.pack(side="right")
        self.b_next.enable(False)

    def connect(self):
        if not self.b_connect.on:
            return
        typed = self.address.get()
        for w in self.found.winfo_children():
            w.destroy()
        self.b_connect.enable(False)
        self.b_next.enable(False)
        self.text(self.found, "Looking at your PS5...", MUTED)

        def look():
            c = Console.find(typed)
            return c, c.status()
        self.work(look, self.connected, self.not_connected)

    def not_connected(self, why):
        for w in self.found.winfo_children():
            w.destroy()
        self.b_connect.enable(True)
        c = self.card(self.found)
        self.text(c, why, BAD)

    def connected(self, result):
        self.console, self.status = result
        s = self.status
        self.remember(ps5=self.address.get().strip())
        for w in self.found.winfo_children():
            w.destroy()
        self.b_connect.enable(True)
        c = self.card(self.found)
        for ok, name, what in self.findings(s):
            r = tk.Frame(c, bg=CARD)
            r.pack(fill="x", pady=3)
            mark, color = {True: ("✓", GOOD), None: ("–", MUTED), False: ("!", WARN)}[ok]
            tk.Label(r, text=mark, bg=CARD, fg=color, font=(FONT, 12, "bold"), width=2).pack(side="left", anchor="n")
            tk.Label(r, text=name, bg=CARD, fg=TEXT, font=(FONT, 11, "bold"), width=16, anchor="w").pack(side="left", anchor="n")
            tk.Label(r, text=what, bg=CARD, fg=MUTED if ok is not False else WARN, font=(FONT, 11), anchor="w", justify="left",
                     wraplength=int(320 * self.scale)).pack(side="left", fill="x")
        self.b_next.enable(True)
        self.b_next.focus_set()

    @staticmethod
    def findings(s: Status):
        yield True, "PS5", f"Connected ({s.host})"
        if s.shadowmount:
            yield True, "ShadowMountPlus", f"Running, version {s.shadowmount}"
        else:
            yield False, "ShadowMountPlus", ("It is not running. Start it on the PS5 and press Connect again." if s.shadowmount_seen else
                                             "It was not found. The PS5 needs it to run MKWRecompMP: install it, start it, and press Connect again.")
        yield (True if s.package is not None or s.folder_install else None), "MKWRecompMP", s.installed_text()
        yield (True if s.game else None), "Your game", f"On the PS5 ({size_text(s.game.size)})" if s.game else "Not on the PS5 yet"
        if s.free is not None:
            need = (2 << 30) + (0 if s.game else 24 << 30)
            yield s.free > need, "Free space", size_text(s.free) + ("" if s.free > need else f": this needs about {size_text(need)}")

    # 2: the game

    def page_game(self):
        self.page(1, "Choose your game", "Your own copy of Mario Kart World 1.8.0 or 1.9.0, as one .nup file (about 22 GB). The PS5's version is built "
                                         "from it on this PC.")
        c = self.card()
        self.game_name = self.text(c, "No file chosen", bold=True)
        self.game_note = self.text(c, "", MUTED, 10, pady=(2, 10))
        line = tk.Frame(c, bg=CARD)
        line.pack(fill="x")
        Button(line, "Choose file...", self.pick, main=False).pack(side="left")
        self.b_fetch = Button(line, "Copy it from my PS5", self.fetch_game, main=False)
        if self.status and self.status.game:
            self.b_fetch.pack(side="left", padx=10)
        self.fetch_bar = Bar(c)
        self.b_skip = None
        if self.status and self.status.game and (self.status.package is not None or self.status.folder_install):
            c = self.card()
            self.b_skip = Button(c, "Skip", self.skip_game, main=False)
            self.b_skip.pack(side="right", padx=(12, 0))
            self.text(c, "Skip if you're just updating", bold=True)
            self.skip_note = self.text(c, "", MUTED, 10, pady=(2, 0))
            self.skip_note.configure(wraplength=int(360 * self.scale))
            self.say_skip()
        self.b_next = Button(self.foot, "Next", self.choose_game)
        self.b_next.pack(side="right")
        Button(self.foot, "Back", self.leave_game, main=False).pack(side="right", padx=10)
        self.b_next.enable(False)
        if (p := self.settings.get("game")) and os.path.isfile(p):
            self.look_at(p)

    def choose_game(self):
        self.update = False
        self.page_install()

    def say_skip(self):
        """What Skip does, by whether this PC has the game that is on the PS5."""
        text = "The game on your PS5 stays as it is."
        if not same_game(self.settings.get("game", ""), self.status.game):
            text += (" This PC needs a copy of it to build the update: it is copied from your PS5 first, once "
                     f"({size_text(self.status.game.size)}).")
        self.skip_note.configure(text=text)

    def skip_game(self):
        self.update = True
        self.page_install()

    def pick(self):
        title, folder = "Your copy of Mario Kart World", os.path.dirname(self.settings.get("game", ""))
        p = machine.pick_file(title, folder)
        if p is None:
            p = filedialog.askopenfilename(parent=self.root, title=title, filetypes=[("Game file", "*.nup")], initialdir=folder or None)
        if p:
            self.look_at(os.path.normpath(p))

    def leave_game(self):
        self.cancel.set()       # a copy from the PS5; it goes on from there the next time
        self.page_ps5()

    def fetch_game(self):
        """For who has the game on the PS5 only: the build reads it on this PC."""
        if not self.b_fetch.on:
            return
        self.b_fetch.enable(False)
        self.b_next.enable(False)
        if self.b_skip:
            self.b_skip.enable(False)       # it may copy the same file
        self.cancel = threading.Event()
        game, cancel, pace, last = self.status.game, self.cancel, Pace(), [0.0]
        self.game_name.configure(text=game.name)
        self.game_note.configure(text="Copying it from your PS5...", fg=MUTED)
        self.fetch_bar.pack(fill="x", pady=(12, 0))
        note, bar, buttons = self.game_note, self.fetch_bar, [b for b in (self.b_fetch, self.b_skip) if b]

        def show(done, total):
            note.configure(text="Copying it from your PS5:  " + pace.text(done, total))
            bar.set(done / total)

        def progress(done, total):
            if time.monotonic() - last[0] > 0.25 or done == total:
                last[0] = time.monotonic()
                self.ui(show, done, total)

        def go():
            return self.game_from_ps5(game, progress, cancel)

        def ok(path):
            bar.pack_forget()
            for b in buttons:
                b.enable(True)
            self.look_at(path)

        def bad(why):
            for b in buttons:
                b.enable(True)
            note.configure(text=why or "Stopped. What was copied is kept.", fg=BAD if why else MUTED)
        self.work(go, ok, bad)

    def game_from_ps5(self, game, progress, cancel) -> str:
        home = machine.HOME / "game"
        folder = home if home.is_dir() else machine.roomy_folder(game.size + machine.ROOM, "for your game and the build") / "game"
        return str(self.console.fetch_game(game, folder, progress, cancel))

    def look_at(self, path):
        self.b_next.enable(False)
        self.game_name.configure(text=os.path.basename(path), fg=TEXT)
        self.game_note.configure(text="Reading it...", fg=MUTED)

        def ok(version):
            self.version = version
            self.remember(game=path)
            size = os.path.getsize(path)
            here = self.status and self.status.game
            text = f"Mario Kart World {version}  ·  {size_text(size)}"
            other = here and here.size != size
            if other:
                there = self.status.record.get("game")
                text += (f"\nThis is not the game file on your PS5{f', which is {there}' if there and there != version else ''}. If you go on, "
                         "this one takes its place, and the other is kept beside it.")
            elif here:
                text += "\nIt is on your PS5 already."
            self.game_note.configure(text=text, fg=WARN if other else GOOD)
            self.b_next.enable(True)
            self.b_next.focus_set()
            if self.b_skip:
                self.say_skip()

        def bad(why):
            self.game_note.configure(text=why, fg=BAD)
        self.work(lambda: builder.game_version(path), ok, bad)

    # 3: installing

    def page_install(self):
        self.page(2, "Install", "Press Install and leave the rest to this window. The first time takes 15 minutes to an hour, by the speed of "
                                "this PC and your network; keep both on. Later versions take minutes.")
        game = ("game", "Your game, on the PS5 already" if self.update else "Send your game to the PS5")
        self.rows = {k: Row(self.main, t) for k, t in (
            ("tools", "Prepare this PC"), ("build", "Build the package from your game"), game,
            ("package", "Send MKWRecompMP to the PS5"), ("add", "Add it to the PS5's home screen"))}
        for r in self.rows.values():
            r.pack(fill="x", pady=(0, 6))
        self.trouble = self.text(self.main, "", BAD, 10, pady=(4, 0))
        self.b_go = Button(self.foot, "Install", self.install)
        self.b_go.pack(side="right")
        self.b_back = Button(self.foot, "Back", self.page_game, main=False)
        self.b_back.pack(side="right", padx=10)
        self.b_log = Button(self.foot, "Log", lambda: LOG.exists() and machine.open_it(str(LOG)), main=False)
        self.b_log.pack(side="left")
        self.b_go.focus_set()

    def install(self):
        self.busy = True
        self.cancel.clear()
        self.notes = []
        self.trouble.configure(text="")
        self.b_go.enable(False)
        self.b_back.configure(text="Stop")
        self.b_back.command = self.stop
        for r in self.rows.values():
            r.state("wait", "")
            r.says = ""
        LOG.unlink(missing_ok=True)
        path = self.settings.get("game", "")
        self.log(f"{NAME}: {(machine.HERE / 'source.id').read_text().strip() if (machine.HERE / 'source.id').is_file() else 'dev'}, "
                 + ("an update with the game on the PS5" if self.update else f"game {self.version}"))
        self.awake.start()
        self.work(lambda: self.install_all(path), self.installed, self.stopped)

    def stop(self):
        self.b_back.enable(False)
        self.cancel.set()

    def report(self, key, transfer=False):
        """progress and say of one row, for the workers."""
        row = self.rows[key]
        last = [0.0]

        def progress(done, total):
            now = time.monotonic()
            if transfer and now - last[0] < 0.25 and done != total:
                return
            last[0] = now
            self.ui(row.progress, done, total, transfer)
        return progress, lambda text: self.ui(row.say, text)

    def install_all(self, path):
        """The PC's part and the game's 22 GB go side by side; then the package, which needs both. An update leaves the game on
        the PS5 alone: the build reads the same file on this PC, copied from there when it isn't here."""
        b = builder.Builder(self.log)
        rows, errors, made = self.rows, [], []
        source = [] if self.update else [path]
        have_source = threading.Event()
        if source:
            have_source.set()

        def part(fn):
            def run():
                try:
                    fn()
                except Exception as e:      # noqa: BLE001  (told by the thread that waits)
                    errors.append(e)
                    self.cancel.set()
            t = threading.Thread(target=run, daemon=True)
            t.start()
            return t

        def on_this_pc():
            self.ui(rows["tools"].state, "run", "")
            p, say = self.report("tools", True)
            try:
                b.prepare(p, say, self.cancel)
            except Exception:
                self.ui(rows["tools"].state, "failed")
                raise
            self.ui(rows["tools"].state, "done", "")
            while not have_source.wait(0.3):
                if self.cancel.is_set():
                    raise Cancelled()
            self.ui(rows["build"].state, "run", "")
            p, say = self.report("build")
            try:
                made.append(b.build(source[0], p, say, self.cancel))
            except Exception:
                self.ui(rows["build"].state, "failed")
                raise
            self.ui(rows["build"].state, "done", f"{size_text(made[0][1]['size'])}, for your copy only: don't share it")

        def the_game():
            self.ui(rows["game"].state, "run", "")
            p, _ = self.report("game", True)
            try:
                with open(path, "rb") as f:
                    sent = self.console.send_game(f, os.path.basename(path), os.path.getsize(path), p, self.cancel, self.notes.append)
            except Exception:
                self.ui(rows["game"].state, "failed")
                raise
            self.ui(rows["game"].state, "done", "" if sent else "It was there already")

        def the_game_stays():
            game, found = self.status.game, path
            try:
                if not same_game(path, game):
                    p, say = self.report("game", True)
                    say("Copying it to this PC, for the build.")
                    found = self.game_from_ps5(game, p, self.cancel)
                self.log(f"game {builder.game_version(found)}")
            except Exception:
                self.ui(rows["game"].state, "failed")
                raise
            self.ui(self.remember_game, found)
            source.append(found)
            have_source.set()
            self.ui(rows["game"].state, "done", "Skipped: it stays as it is")

        for t in [part(on_this_pc), part(the_game_stays if self.update else the_game)]:
            t.join()
        if errors:
            raise next((e for e in errors if not isinstance(e, Cancelled)), errors[0])
        pkg, record = made[0]
        self.ui(rows["package"].state, "run", "")
        p, _ = self.report("package", True)
        try:
            with open(pkg, "rb") as f:
                self.console.send_package(f, record, p, lambda t: self.ui(rows["package"].ask, t), self.cancel)
        except Exception:
            self.ui(rows["package"].state, "failed")
            raise
        self.ui(rows["package"].state, "done", "")
        self.ui(rows["add"].state, "run", "ShadowMountPlus is adding it. This takes up to a minute.")
        self.ui(rows["add"].progress, None, None)
        try:
            added = self.console.register(self.cancel)
        except Exception:
            self.ui(rows["add"].state, "failed")
            raise
        self.ui(rows["add"].state, "done", "")
        return added

    def remember_game(self, path):
        self.remember(game=path)

    def finish(self):
        self.busy = False
        self.awake.stop()

    def stopped(self, why):
        self.finish()
        for r in self.rows.values():
            if r.now in ("run", "ask"):
                r.state("wait", "Stopped")
        self.trouble.configure(text=why or "Stopped. What was built and sent is kept.", fg=BAD if why else MUTED)
        self.b_go.configure(text="Try again" if why else "Go on")
        self.b_go.enable(True)
        self.b_back.configure(text="Back")
        self.b_back.command = self.page_game
        self.b_back.enable(True)

    def installed(self, added):
        self.finish()
        self.log("installed" if added else "sent; ShadowMountPlus does not run")
        self.page_done(added)

    # 4: ready

    def page_done(self, added):
        self.page(3, "Ready to play" if added else "Almost there",
                  "It is on your PS5's home screen, as MKWMP." if added else
                  "Everything is on your PS5. Start ShadowMountPlus there, and MKWMP shows up on the home screen within a minute.")
        c = self.card()
        for i, t in enumerate(("Open MKWMP on the PS5. The first start takes some minutes: it prepares the graphics.",
                               "To play online, open the menu, go to Online > Account and press Sign in.",
                               "Point your phone's camera at the QR code and sign in with Discord. The PS5 goes on by itself."), 1):
            r = tk.Frame(c, bg=CARD)
            r.pack(fill="x", pady=5)
            tk.Label(r, text=str(i), bg=CARD, fg=ACCENT, font=(FONT, 14, "bold"), width=2).pack(side="left", anchor="n")
            tk.Label(r, text=t, bg=CARD, fg=TEXT, font=(FONT, 11), anchor="w", justify="left", wraplength=int(440 * self.scale)).pack(side="left", fill="x")
        for n in self.notes:
            self.text(self.main, n, MUTED, 10, pady=(0, 6))
        Button(self.foot, "Close", self.close).pack(side="right")
        Button(self.foot, "Help", lambda: machine.open_it(HELP), main=False).pack(side="right", padx=10)


def shots(folder: str) -> None:
    """Every page with made-up contents, as a PNG each: nothing is asked of a PS5 or built."""
    from PIL import ImageGrab
    global SETTINGS, LOG
    SETTINGS = LOG = Path(folder) / "none" / "x"
    root = tk.Tk()
    app = App(root)
    app.settings = {}
    root.attributes("-topmost", True)

    def shot(name):
        for _ in range(12):
            root.update()
            time.sleep(0.03)
        x, y = root.winfo_rootx(), root.winfo_rooty()
        ImageGrab.grab((x, y, x + root.winfo_width(), y + root.winfo_height())).save(Path(folder) / f"{name}.png")
    app.remember = lambda **kw: app.settings.update(kw)
    app.address.delete(0, "end")
    app.address.insert(0, "192.168.1.20")
    app.connected((None, Status("192.168.1.20", 2121, True, "1.7", True, 1518895104, False, True,
                                {"version": "2.1.0", "game": "1.8.0"}, console.GameFile("", "a.nup", 23 << 30), 280 << 30)))
    shot("1-ps5")
    app.not_connected("Nothing answers at 192.168.1.20. Check that the PS5 is on (not in rest mode), on the same network as this PC, that its "
                      "FTP server is running, and that the address is right.")
    shot("1-ps5-problem")
    app.page_game()
    app.game_name.configure(text="Mario Kart World.nup")
    app.game_note.configure(text="Mario Kart World 1.9.0  ·  21.9 GB\nIt is on your PS5 already.", fg=GOOD)
    app.b_next.enable(True)
    shot("2-game")
    app.skip_game()
    app.rows["game"].state("done", "Skipped: it stays as it is")
    shot("3-install-update")
    app.update = False
    app.page_install()
    r = app.rows
    r["tools"].state("done", "")
    r["build"].say("Translating the game's graphics")
    r["build"].progress(23, 100)
    r["game"].state("run", "")
    r["game"].progress(9 << 30, 22 << 30, True)
    shot("3-install")
    r["build"].state("done", "1.4 GB, for your copy only: don't share it")
    r["game"].state("done", "It was there already")
    r["package"].state("run", "")
    r["package"].progress(1, 1)
    r["package"].ask("MKWRecompMP is open on your PS5. Close it there (Options button > Close Game), and this goes on by itself.")
    shot("3-install-close")
    app.page_done(True)
    shot("4-done")
    root.destroy()


def go_through(app: App, address: str, nup: str) -> None:
    """Presses what a player would, each button once it can be pressed."""
    app.address.delete(0, "end")
    app.address.insert(0, address)
    app.settings["game"] = nup
    app.connect()

    def when_next(page, then):
        if app.b_next.on:
            then()
            page and app.root.after(200, page)
        elif app.b_next.winfo_exists():
            app.root.after(200, when_next, page, then)
    when_next(lambda: when_next(lambda: app.b_go.press(), app.page_install), app.page_game)


def given_game(args: list[str]) -> str:
    """The game file named when this was started, or the only one in the folder that was named; "" for none."""
    for a in args:
        if os.path.isfile(a) and a.lower().endswith(".nup"):
            return os.path.abspath(a)
        if os.path.isdir(a):
            found = [f for f in os.listdir(a) if f.lower().endswith(".nup")]
            if len(found) == 1:
                return os.path.abspath(os.path.join(a, found[0]))
    return ""


def main() -> None:
    machine.certificates()
    machine.fonts()
    if machine.WINDOWS:
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)      # sharp text on a scaled screen
        except (AttributeError, OSError):
            pass
    if "--shots" in sys.argv:
        shots(sys.argv[sys.argv.index("--shots") + 1])
        return
    root = tk.Tk(className="MKWRecompMP-PS5")
    if not machine.only_one():
        root.withdraw()
        messagebox.showinfo(NAME, "This is open already, in another window.")
        return
    app = App(root)
    if "--go" in sys.argv:
        go_through(app, *sys.argv[sys.argv.index("--go") + 1:][:2])
    elif game := given_game(sys.argv[1:]):
        app.settings["game"] = game
    root.mainloop()
    app.log("ended")


if __name__ == "__main__":
    main()
