"""Assemble the release's two zips and Infinity's two files (run by release.ps1).

    python tools/release/make_zips.py <version> <dir>

<dir> holds the working file mkwmp-mod-build.zip (tools/release/windows.ps1: the mod's package as
native/probe/build_plugin.py --package makes it) and the three servers release.ps1 built: `server`
(Linux x86-64, static), `server-aarch64` (Linux aarch64, static) and `server.exe` (Windows). Writes into it:

  mkwmp-mod-<version>.zip               the MKWMP mod for mkw-recomp, byte for byte the working file, checked:
    mkwmp/mod.json, mkwmp/plugin/...    everything under mkwmp/ (extracted into mkw-recomp's mods/ folder: the
                                        player's guide is docs/MKW-RECOMP.md), mod.json naming <version>, with
    mkwmp/LICENSE, NOTICE.md, licenses/ the licenses (build_plugin.py --package). It is also what the mod's own
                                        updater downloads.

  mkwmp-server-<version>.zip            the server, flat (no top folder):
    server                              Linux x86-64, static (mode 755)
    server-aarch64                      Linux aarch64, static (mode 755)
    server.exe                          Windows x86-64
    LICENSE, NOTICE.md, licenses/, README.txt

  infinity.json, infinity-texts.json    what Infinity's site and Launcher read of the game and the mod: the repository's,
                                        checked to belong together

With SHA256SUMS and SHA256SUMS.sig (sign_sums.py over these two zips) they are the whole release: nothing else. A file
with a folder of a user of this computer in it makes no zip (folders.py).
The same server is also the image ghcr.io/infinitymp/mkwrecompmp-server (.github/workflows/server-image.yml).
"""

import hashlib
import io
import json
import pathlib
import sys
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import folders  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = pathlib.Path(__file__).resolve().parent
WORK = "mkwmp-mod-build.zip"
MOD_LICENSES = ("mkwmp/LICENSE", "mkwmp/NOTICE.md", "mkwmp/licenses/infinity-licenses.txt")
# both systems' libraries (the mod's, Infinity's) and updater: a package made for one of them is no release
MOD_FILES = ("plugin/mkwmp.dll", "plugin/mkwmp.so", "infinity.dll", "libinfinity.so", "mkwmp-voice.dll", "libmkwmp-voice.so",
             "mkwmp-camera.dll", "libmkwmp-camera.so", "mkwmp-updater.exe", "mkwmp-updater", "mkwmp-updater.sh")
SERVERS = {
    "server": (b"\x7fELF", 0x003E, "Linux x86_64 executable"),
    "server-aarch64": (b"\x7fELF", 0x00B7, "Linux aarch64 executable"),
    "server.exe": (b"MZ", None, "Windows executable"),
}
SERVER_README = """mkwmp server {version}: the whole MKWRecompMP server in one program (server on Linux x86-64, server-aarch64 on Linux aarch64, server.exe on Windows).
Setup and options: https://github.com/anarqz/MKWRecompMP/blob/main/docs/HOSTING.md
On a Linux server (x86_64 or aarch64), one command sets it up:
  curl -fsSL https://raw.githubusercontent.com/anarqz/MKWRecompMP/main/deploy/deploy-mkwmp-server.sh | sudo bash
"""


def add(z, arc, data, exe=False, top=""):
    info = zipfile.ZipInfo(f"{top}{arc}", date_time=(2026, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    info.create_system = 3  # unix, so the mode below is honoured
    info.external_attr = ((0o755 if exe else 0o644) | 0o100000) << 16
    z.writestr(info, data)


def release_licenses(z, top):
    for lic in sorted((HERE / "licenses").iterdir()):
        add(z, f"licenses/{lic.name}", lic.read_bytes(), top=top)


def server_zip(version, folder):
    bins = {}
    for name, (magic, elf_machine, desc) in SERVERS.items():
        path = folder / name
        if not path.is_file():
            sys.exit(f"no {path}: release.ps1 builds the servers (rust/target/<target>/release/...)")
        data = path.read_bytes()
        if data[: len(magic)] != magic:
            sys.exit(f"{path} is not a {desc}")
        if elf_machine is not None:
            if len(data) < 20 or data[4] != 2 or data[5] != 1 or int.from_bytes(data[18:20], "little") != elf_machine:
                sys.exit(f"{path} is not a {desc}")
        bins[name] = data
    folders.refuse("the server's zip", bins.items())
    out = folder / f"mkwmp-server-{version}.zip"
    with zipfile.ZipFile(out, "w") as z:
        for name, data in bins.items():
            add(z, name, data, exe=True)
        add(z, "LICENSE", (ROOT / "LICENSE").read_bytes())
        add(z, "NOTICE.md", (ROOT / "NOTICE.md").read_bytes())
        release_licenses(z, "")
        add(z, "README.txt", SERVER_README.format(version=version).encode())
    return out


def mod_zip(version, folder):
    """The mod as its asset: the working file, unchanged, checked to be the mod's layout and this version."""
    work = folder / WORK
    if not work.is_file():
        sys.exit(f"no {work}: tools/release/windows.ps1 makes it")
    data = work.read_bytes()
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        names = zf.namelist()
        for name in names:
            parts = pathlib.PurePosixPath(name).parts
            if name.startswith("/") or "\\" in name or ":" in name or any(p in ("", ".", "..") for p in parts):
                sys.exit(f"{WORK}: unsafe path {name!r}")
        if "mkwmp/mod.json" not in names or any(not n.startswith("mkwmp/") for n in names):
            sys.exit(f"{WORK} is not the mod's package (mkwmp/mod.json, everything under mkwmp/)")
        missing = [n for n in MOD_FILES if f"mkwmp/{n}" not in names]
        if missing:
            sys.exit(f"{WORK} has no {', '.join(missing)}")
        if not set(MOD_LICENSES) <= set(names) or not any(n.startswith("mkwmp/licenses/") for n in names):
            sys.exit(f"{WORK} has no mkwmp/LICENSE, NOTICE.md and licenses/: build_plugin.py --package puts them in")
        said = json.loads(zf.read("mkwmp/mod.json")).get("version")
        if said != version:
            sys.exit(f"{WORK}: mod.json says version {said!r}, not {version}")
        folders.refuse(WORK, ((n, zf.read(n)) for n in names))
    out = folder / f"mkwmp-mod-{version}.zip"
    out.write_bytes(data)
    return out


def infinity_files(folder):
    texts = (ROOT / "infinity-texts.json").read_bytes()
    said = json.loads((ROOT / "infinity.json").read_text(encoding="utf-8"))["texts"]
    if said["size"] != len(texts) or said["sha256"] != hashlib.sha256(texts).hexdigest():
        sys.exit("infinity.json names another infinity-texts.json (its size and SHA-256 under texts)")
    for name in ("infinity.json", "infinity-texts.json"):
        (folder / name).write_bytes((ROOT / name).read_bytes())
        print(name)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    version, folder = sys.argv[1], pathlib.Path(sys.argv[2]).resolve()
    print(server_zip(version, folder).name)
    print(mod_zip(version, folder).name)
    infinity_files(folder)


if __name__ == "__main__":
    main()
