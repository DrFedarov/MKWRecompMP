"""No folder of the computer that builds is in what players get: a user's folder has their name.

The compilers are told to leave them out (REMAP for C and C++, rust() for Rust), and refuse() looks: build_plugin.py --package
and make_zips.py ask it about every file.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOME = pathlib.Path.home()
REMAP = [f"-ffile-prefix-map={HOME}=~", f"-ffile-prefix-map={ROOT}=mkwmp"]
# (/users/ in small letters is a path of the lobby's, not a folder)
A_USERS_FOLDER = re.compile(rb"(?i:[a-z]:[\\/]{1,2}users)[\\/]{1,2}[^\\/\x00-\x1f\"<>|:*?]{1,64}[\\/]|/(?:home|Users)/[\w.-]+/")


def rust():
    """The same for rustc: the values of rustflags."""
    return [f"--remap-path-prefix={HOME}=~", f"--remap-path-prefix={ROOT}=mkwmp"]


def refuse(what, files):
    """Ends the program when one of files, (name, bytes) each, has a user's folder in it. The folder itself isn't said."""
    found = [f"{name} ({n})" for name, data in files if (n := len(A_USERS_FOLDER.findall(data)))]
    if found:
        sys.exit(f"{what}: a folder of a user of this computer is in {', '.join(found)} (tools/release/folders.py)")
