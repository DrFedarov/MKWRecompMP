"""No folder of the computer that builds is in what players get: a user's folder has their name. And no game server's
address: which servers there are, and which is official, is Beholder's list alone.

The compilers are told to leave them out (REMAP for C and C++, rust() for Rust), and refuse() looks: build_plugin.py --package
and make_zips.py ask it about every file.
"""
import ipaddress
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOME = pathlib.Path.home()
REMAP = [f"-ffile-prefix-map={HOME}=~", f"-ffile-prefix-map={ROOT}=mkwmp"]
# (/users/ in small letters is a path of the lobby's, not a folder)
A_USERS_FOLDER = re.compile(rb"(?i:[a-z]:[\\/]{1,2}users)[\\/]{1,2}[^\\/\x00-\x1f\"<>|:*?]{1,64}[\\/]|/(?:home|Users)/[\w.-]+/")
# Infinity's own addresses, which the library has: accounts, and the list of servers. d and r are their last letters: a
# compiler compares a text 16 bytes at a time and keeps such an end of it ("d.infinitymp.dev") as a constant of its own.
SERVICES = (b"id", b"beholder", b"d", b"r")
# Such an end may stand right behind the constants of Rust's hash tables (SipHash's "somepseudorandomlygeneratedbytes", eight
# letters at a time and backwards), in any order: one word to see, so they are taken out first.
HASH_CONSTANTS = re.compile(rb"uespemos|modnarod|arenegyl|setybdet")
NOT_SERVERS = (b"1.1.1.1",)   # the library asks the system which way out it has, and sends nothing there
A_HOST = re.compile(rb"(?i)([a-z0-9-]+)\.(?:infinitymp|anarqz)\.dev")
AN_ADDRESS = re.compile(rb"(?i)(https?://)?(?<![\d.])(\d{1,3}(?:\.\d{1,3}){3})(?![\d.])(:\d{2,5}\b)?")


def rust():
    """The same for rustc: the values of rustflags. Cargo doesn't count a remap as another build and would take crates it
    has from before, with the folders in them: the cfg, which nothing asks for, makes it one."""
    return [f"--remap-path-prefix={HOME}=~", f"--remap-path-prefix={ROOT}=mkwmp", "--cfg=no_folders"]


def servers(data):
    """The game servers that data names: a host of Infinity's domains but its own two services, or a public IPv4 address as
    a server has it (http://... or with a port)."""
    hosts = [m[0] for m in A_HOST.finditer(HASH_CONSTANTS.sub(b"\0", data)) if m[1].lower() not in SERVICES]
    ips = [m[0] for m in AN_ADDRESS.finditer(data) if (m[1] or m[3]) and m[2] not in NOT_SERVERS and public(m[2])]
    return sorted({n.decode() for n in hosts + ips})


def public(ip):
    try:
        return ipaddress.ip_address(ip.decode()).is_global
    except ValueError:   # 1.2.3.400, or 01.2.3.4: no address
        return False


def refuse(what, files):
    """Ends the program when one of files, (name, bytes) each, has a user's folder or a game server's address in it. The
    folder itself isn't said."""
    folders, named = [], []
    for name, data in files:
        if n := len(A_USERS_FOLDER.findall(data)):
            folders.append(f"{name} ({n})")
        if s := servers(data):
            named.append(f"{name} ({', '.join(s)})")
    if folders:
        sys.exit(f"{what}: a folder of a user of this computer is in {', '.join(folders)} (tools/release/folders.py)")
    if named:
        sys.exit(f"{what}: a game server's address is in {', '.join(named)}: they come from Beholder's list alone (tools/release/folders.py)")
