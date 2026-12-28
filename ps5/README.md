# MKWRecompMP on the PS5

Mario Kart World on a PlayStation 5, online on Infinity's servers with the players on a PC: the same accounts, friends and
rooms. It is a native port of the game with the mod built in, not an emulator.

You need a PS5 that runs homebrew, with [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) and an FTP server (for
example ftpsrv), and **your own copy of the game**, version 1.8.0 or 1.9.0, as a decrypted `.nup` file. There is nothing of the
game here, no keys, and nothing that removes a copy protection.

## Install

1. Download `MKWRecompMP-PS5-Setup.exe` from the newest [PS5 release](https://github.com/anarqz/MKWRecompMP/releases?q=ps5) and
   open it on a Windows 10 or 11 PC.
2. Type your PS5's IP address. It shows what is on the PS5: whether ShadowMountPlus runs, which version is installed, whether
   your game is there.
3. Choose your `.nup`.
4. Press Install, and leave it. It builds the package from your game, sends both to the PS5 and has ShadowMountPlus add the title.
   If the game is open on the PS5, it asks you to close it.

To play online: open the menu, **Online > Account**, Sign in, and point your phone's camera at the QR code.

A newer version is installed the same way, in minutes: your game, saves and settings stay.

**Why does my PC build it?** The package has the game's own code in it, translated for the PS5. Nobody may hand that out, so each
player's PC makes it from their own copy. Never share the package you built.

**What it puts on your PC.** The build runs in a small Linux of its own (WSL), `MKWRecompMP-PS5`: a 400 MB download, about 10 GB
once built. If WSL is off, Windows asks for your permission to turn it on, and may need a restart. To take all of it away:
`wsl --unregister MKWRecompMP-PS5`, and delete `%LOCALAPPDATA%\MKWRecompMP-PS5`.

**What it puts on your PS5.** `/data/homebrew/PPSA99180.ffpkg` and the folder `/data/homebrew/PPSA99180/mkwmp/` (your game file,
saves and settings). It deletes nothing of yours: another game file that was there is kept beside it as `.old`.

## What is here

| | |
|---|---|
| `installer/` | the installer: `app.py` (the window), `console.py` (the PS5: FTP and ShadowMountPlus), `builder.py` (the PC: WSL and the build), `make.py` (makes the `.exe`), `image/` (makes the ready Linux), `tests/` |
| `build/` | `build.sh`: a `.nup` to `PPSA99180.ffpkg`. `toolchain.sh`: the tools it needs, on a Linux of yours |
| `toolchain/` | the PS5 compiler, libraries and Vulkan driver, and how the title is linked |
| `port/` | the game's port: the recompiler (`recomp/`), the shader translator (`sm86/`, `tools/shaders/`) and what the game runs on (`runtime/`) |
| `sce_sys/`, `mkwmp.ini.ps5` | the title's name and art, and the settings of a first start |

The mod itself is `../native/probe`, the same sources as on a PC (`build_builtin.py` lists them), and Infinity's library is
`../infinity-sdk`, linked in: a console loads no libraries.

## Work on it

On Ubuntu 24.04 as root (WSL is fine), once: `bash ps5/build/toolchain.sh` (about an hour). Then, for every build:

    bash ps5/build/build.sh "/path/to/your game.nup"        # -> /work/out/PPSA99180.ffpkg

It copies the tree to `/work` and makes again only what changed. The installer, on Windows (Python 3.12 or newer):

    pip install pyinstaller backports.zstd
    python -m unittest discover ps5/installer/tests         # against a stand-in PS5, no console needed
    python ps5/installer/make.py --source                   # what app.py needs to run from the folder
    python ps5/installer/app.py
    python ps5/installer/make.py                            # -> ps5/installer/dist/MKWRecompMP-PS5-Setup.exe

`python ps5/installer/app.py --shots <folder>` takes a picture of each page. Releases: `tools/release/README.md`, "PS5 release".

## Licence

This folder is under the GNU GPL, version 3 or later (`LICENSE`): the port is a modified version of
[PortWorld-PS5](https://github.com/elmonomalvad0/PortWorld-PS5) by elmonomalvad0, itself built on
[mkw-recomp](https://github.com/adriadam10/mkw-recomp) (MIT). `NOTICE` has everyone whose work is in it. A title built from it
also has the mod, under the GNU AGPL, version 3 or later; section 13 of both licences allows the two together.